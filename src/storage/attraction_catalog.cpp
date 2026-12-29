// src/storage/attraction_catalog.cpp
// 成员 B：景点目录批量导入与持久化实现
#include "storage/attraction_catalog.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>

#include "storage/csv_reader.h"
#include "storage/dataset.h"

namespace ts {
namespace {

// 去掉首尾空白
std::string trim(const std::string& text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' ||
                           text[begin] == '\n')) {
        ++begin;
    }
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' ||
                           text[end - 1] == '\r' || text[end - 1] == '\n')) {
        --end;
    }
    return text.substr(begin, end - begin);
}

// 标签字段统一成 ';' 分隔，去掉空项与重复项
std::string normalizeTags(const std::string& raw) {
    std::string out;
    ArrayList<std::string> tags;
    std::string current;
    for (std::size_t i = 0; i <= raw.size(); ++i) {
        const char c = i < raw.size() ? raw[i] : ';';
        if (c == ';' || c == '|' || c == ',') {
            const std::string value = trim(current);
            current.clear();
            if (value.empty()) continue;
            bool seen = false;
            for (int j = 0; j < tags.size(); ++j) {
                if (tags[j] == value) {
                    seen = true;
                    break;
                }
            }
            if (!seen) tags.pushBack(value);
        } else {
            current.push_back(c);
        }
    }
    for (int i = 0; i < tags.size(); ++i) {
        if (i > 0) out.push_back(';');
        out += tags[i];
    }
    return out;
}

double parseDouble(const std::string& text, double fallback) {
    const std::string s = trim(text);
    if (s.empty()) return fallback;
    double value = 0.0;
    double sign = 1.0;
    double scale = 0.0;
    bool any = false;
    std::size_t i = 0;
    if (s[0] == '-') {
        sign = -1.0;
        i = 1;
    } else if (s[0] == '+') {
        i = 1;
    }
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (c >= '0' && c <= '9') {
            any = true;
            if (scale > 0.0) {
                value += static_cast<double>(c - '0') / scale;
                scale *= 10.0;
            } else {
                value = value * 10.0 + static_cast<double>(c - '0');
            }
        } else if (c == '.' && any && scale == 0.0) {
            scale = 10.0;
        } else if (c == 'e' || c == 'E') {
            break;
        } else if (any) {
            break;
        }
    }
    if (!any) return fallback;
    return sign * value;
}

// 简介过长会显著放大索引与界面，截断到 maxBytes 个字节（按 UTF-8 边界回退）
std::string clipUtf8(const std::string& text, std::size_t maxBytes) {
    if (text.size() <= maxBytes) return text;
    std::size_t cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    return text.substr(0, cut) + "…";
}

// ---------------------------------------------------------------------------
// 地区归一化：省 → 市
//
// 原始 CSV 的 province/city 直接来自 Wikidata，写法并不统一：
//   * 直辖市写成「上海市 / 上海市」，与「浙江省 / 杭州市」不是同一种粒度；
//   * 约三分之一的行 city 是「区 / 县 / 镇 / 街道」，根本不是地级市；
//   * 还有 100 多行 province/city 为空，只剩经纬度。
// 而推荐页、查询页、实景地图的地区分类都只认「省 + 市」两级，直接拿原始字段
// 会导致「上海」只有寥寥几条、甚至一条都命中不了。这里统一成短名，并用
// 城市中心表按坐标反查补全；只补地区标签，名称/简介/评分等字段一律不动。
// 坐标也缺失时才留空，不做无依据的猜测。
// ---------------------------------------------------------------------------

bool endsWith(const std::string& text, const char* suffix) {
    const std::size_t n = std::strlen(suffix);
    return text.size() >= n && text.compare(text.size() - n, n, suffix) == 0;
}

std::string stripSuffix(const std::string& text, const char* suffix) {
    if (!endsWith(text, suffix)) return text;
    return text.substr(0, text.size() - std::strlen(suffix));
}

// 省级行政区 → 短名（界面与两份数据集统一用「上海」「浙江」「内蒙古」这种写法）
std::string shortProvince(const std::string& raw) {
    const std::string s = trim(raw);
    if (s.empty()) return s;
    struct Alias {
        const char* from;
        const char* to;
    };
    static const Alias kAliases[] = {
        {"北京市", "北京"},     {"上海市", "上海"},     {"天津市", "天津"},
        {"重庆市", "重庆"},     {"山東省", "山东"},     {"香港特別行政區", "香港"},
        {"香港特别行政区", "香港"}, {"澳門", "澳门"},   {"澳门特别行政区", "澳门"},
        {"内蒙古自治区", "内蒙古"}, {"广西壮族自治区", "广西"}, {"西藏自治区", "西藏"},
        {"宁夏回族自治区", "宁夏"}, {"新疆维吾尔自治区", "新疆"},
    };
    for (const Alias& alias : kAliases) {
        if (s == alias.from) return alias.to;
    }
    std::string out = s;
    static const char* kSuffixes[] = {"维吾尔自治区", "壮族自治区", "回族自治区",
                                      "自治区",       "特别行政区",   "省",
                                      "市"};
    for (const char* suffix : kSuffixes) {
        if (endsWith(out, suffix)) {
            out = stripSuffix(out, suffix);
            break;
        }
    }
    return out;
}

struct CityAnchor {
    const char* city;
    const char* province;
    double latitude;
    double longitude;
};

// 主要城市中心点：既用于识别「这个城市名是否可信」，也用于按坐标反查。
// 自治州 / 地区统一取首府坐标、用习惯短名（阿坝、迪庆、延边……）。
const CityAnchor kCityAnchors[] = {
    {"北京", "北京", 39.90, 116.41},   {"上海", "上海", 31.23, 121.47},
    {"天津", "天津", 39.08, 117.20},   {"重庆", "重庆", 29.56, 106.55},
    {"石家庄", "河北", 38.04, 114.51}, {"保定", "河北", 38.87, 115.46},
    {"唐山", "河北", 39.63, 118.18},   {"邯郸", "河北", 36.63, 114.54},
    {"秦皇岛", "河北", 39.94, 119.60}, {"承德", "河北", 40.95, 117.94},
    {"沧州", "河北", 38.30, 116.84},   {"张家口", "河北", 40.77, 114.88},
    {"廊坊", "河北", 39.52, 116.70},
    {"太原", "山西", 37.87, 112.55},   {"大同", "山西", 40.08, 113.30},
    {"忻州", "山西", 38.42, 112.73},   {"晋中", "山西", 37.69, 112.75},
    {"临汾", "山西", 36.09, 111.52},   {"运城", "山西", 35.03, 111.00},
    {"长治", "山西", 36.20, 113.12},   {"晋城", "山西", 35.49, 112.85},
    {"阳泉", "山西", 37.86, 113.58},
    {"呼和浩特", "内蒙古", 40.84, 111.75},
    {"包头", "内蒙古", 40.66, 109.84},
    {"鄂尔多斯", "内蒙古", 39.61, 109.78},
    {"呼伦贝尔", "内蒙古", 49.21, 119.77},
    {"锡林浩特", "内蒙古", 43.93, 116.09},
    {"阿拉善左旗", "内蒙古", 38.83, 105.67},
    {"乌兰浩特", "内蒙古", 46.07, 122.05},
    {"沈阳", "辽宁", 41.80, 123.43},   {"大连", "辽宁", 38.91, 121.61},
    {"本溪", "辽宁", 41.29, 123.77},   {"丹东", "辽宁", 40.00, 124.35},
    {"锦州", "辽宁", 41.10, 121.13},   {"鞍山", "辽宁", 41.11, 122.99},
    {"长春", "吉林", 43.82, 125.32},   {"吉林", "吉林", 43.84, 126.55},
    {"延边", "吉林", 42.89, 129.51},   {"松原", "吉林", 45.14, 124.83},
    {"白城", "吉林", 45.62, 122.84},   {"四平", "吉林", 43.17, 124.35},
    {"哈尔滨", "黑龙江", 45.80, 126.53},
    {"齐齐哈尔", "黑龙江", 47.35, 123.92},
    {"牡丹江", "黑龙江", 44.55, 129.63},
    {"大庆", "黑龙江", 46.59, 125.10},
    {"南京", "江苏", 32.06, 118.80},   {"苏州", "江苏", 31.30, 120.59},
    {"无锡", "江苏", 31.49, 120.31},   {"常州", "江苏", 31.81, 119.97},
    {"扬州", "江苏", 32.39, 119.41},   {"镇江", "江苏", 32.19, 119.42},
    {"徐州", "江苏", 34.26, 117.19},   {"淮安", "江苏", 33.55, 119.02},
    {"盐城", "江苏", 33.35, 120.16},   {"昆山", "江苏", 31.39, 120.98},
    {"连云港", "江苏", 34.60, 119.22}, {"泰州", "江苏", 32.46, 119.92},
    {"南通", "江苏", 31.98, 120.89},
    {"杭州", "浙江", 30.27, 120.16},   {"宁波", "浙江", 29.87, 121.54},
    {"温州", "浙江", 28.00, 120.67},   {"嘉兴", "浙江", 30.75, 120.76},
    {"绍兴", "浙江", 30.00, 120.58},   {"金华", "浙江", 29.08, 119.65},
    {"义乌", "浙江", 29.31, 120.07},   {"舟山", "浙江", 29.99, 122.21},
    {"台州", "浙江", 28.66, 121.42},   {"湖州", "浙江", 30.89, 120.09},
    {"丽水", "浙江", 28.45, 119.92},   {"衢州", "浙江", 28.94, 118.87},
    {"合肥", "安徽", 31.82, 117.23},   {"黄山", "安徽", 29.71, 118.34},
    {"亳州", "安徽", 33.87, 115.78},   {"芜湖", "安徽", 31.35, 118.43},
    {"安庆", "安徽", 30.53, 117.05},   {"滁州", "安徽", 32.30, 118.31},
    {"六安", "安徽", 31.74, 116.52},   {"马鞍山", "安徽", 31.67, 118.51},
    {"阜阳", "安徽", 32.89, 115.81},   {"宣城", "安徽", 30.95, 118.76},
    {"福州", "福建", 26.07, 119.30},   {"厦门", "福建", 24.48, 118.09},
    {"泉州", "福建", 24.87, 118.68},   {"漳州", "福建", 24.51, 117.65},
    {"龙岩", "福建", 25.08, 117.02},   {"莆田", "福建", 25.45, 119.01},
    {"宁德", "福建", 26.66, 119.55},   {"南平", "福建", 26.64, 118.18},
    {"三明", "福建", 26.26, 117.64},
    {"南昌", "江西", 28.68, 115.86},   {"九江", "江西", 29.71, 116.00},
    {"景德镇", "江西", 29.27, 117.18}, {"上饶", "江西", 28.45, 117.94},
    {"吉安", "江西", 27.11, 114.99},   {"鹰潭", "江西", 28.26, 117.07},
    {"萍乡", "江西", 27.62, 113.85},   {"宜春", "江西", 27.81, 114.42},
    {"赣州", "江西", 25.83, 114.93},
    {"济南", "山东", 36.65, 117.12},   {"青岛", "山东", 36.07, 120.38},
    {"烟台", "山东", 37.46, 121.45},   {"威海", "山东", 37.51, 122.12},
    {"潍坊", "山东", 36.71, 119.16},   {"济宁", "山东", 35.41, 116.59},
    {"临沂", "山东", 35.10, 118.36},   {"枣庄", "山东", 34.81, 117.32},
    {"东营", "山东", 37.43, 118.67},   {"淄博", "山东", 36.81, 118.06},
    {"泰安", "山东", 36.20, 117.09},   {"曲阜", "山东", 35.58, 116.99},
    {"青州", "山东", 36.68, 118.48},   {"龙口", "山东", 37.65, 120.33},
    {"日照", "山东", 35.42, 119.53},
    {"郑州", "河南", 34.75, 113.63},   {"洛阳", "河南", 34.62, 112.45},
    {"开封", "河南", 34.80, 114.31},   {"安阳", "河南", 36.10, 114.39},
    {"焦作", "河南", 35.22, 113.24},   {"新乡", "河南", 35.30, 113.93},
    {"南阳", "河南", 33.00, 112.53},   {"信阳", "河南", 32.13, 114.09},
    {"登封", "河南", 34.45, 113.05},   {"林州", "河南", 36.05, 113.82},
    {"三门峡", "河南", 34.77, 111.20}, {"驻马店", "河南", 33.01, 114.02},
    {"商丘", "河南", 34.41, 115.66},   {"许昌", "河南", 34.03, 113.85},
    {"武汉", "湖北", 30.59, 114.30},   {"宜昌", "湖北", 30.69, 111.29},
    {"襄阳", "湖北", 32.01, 112.12},   {"黄冈", "湖北", 30.45, 114.87},
    {"黄石", "湖北", 30.20, 115.04},   {"十堰", "湖北", 32.65, 110.80},
    {"恩施", "湖北", 30.27, 109.49},   {"荆州", "湖北", 30.33, 112.24},
    {"咸宁", "湖北", 29.84, 114.32},
    {"长沙", "湖南", 28.23, 112.94},   {"张家界", "湖南", 29.12, 110.48},
    {"衡阳", "湖南", 26.89, 112.57},   {"邵阳", "湖南", 27.24, 111.47},
    {"郴州", "湖南", 25.77, 113.01},   {"株洲", "湖南", 27.83, 113.13},
    {"岳阳", "湖南", 29.36, 113.13},   {"湘西", "湖南", 28.31, 109.74},
    {"常德", "湖南", 29.03, 111.70},   {"湘潭", "湖南", 27.83, 112.94},
    {"广州", "广东", 23.13, 113.26},   {"深圳", "广东", 22.54, 114.06},
    {"珠海", "广东", 22.27, 113.58},   {"佛山", "广东", 23.02, 113.12},
    {"中山", "广东", 22.52, 113.39},   {"惠州", "广东", 23.11, 114.42},
    {"江门", "广东", 22.58, 113.08},   {"开平", "广东", 22.38, 112.70},
    {"肇庆", "广东", 23.05, 112.47},   {"清远", "广东", 23.68, 113.06},
    {"韶关", "广东", 24.81, 113.60},   {"梅州", "广东", 24.29, 116.12},
    {"潮州", "广东", 23.66, 116.62},   {"汕头", "广东", 23.35, 116.68},
    {"湛江", "广东", 21.27, 110.36},   {"东莞", "广东", 23.02, 113.75},
    {"茂名", "广东", 21.66, 110.93},   {"阳江", "广东", 21.86, 111.98},
    {"河源", "广东", 23.74, 114.70},   {"汕尾", "广东", 22.79, 115.37},
    {"南宁", "广西", 22.82, 108.37},   {"桂林", "广西", 25.27, 110.29},
    {"柳州", "广西", 24.31, 109.41},   {"北海", "广西", 21.48, 109.12},
    {"贺州", "广西", 24.40, 111.55},   {"崇左", "广西", 22.38, 107.36},
    {"玉林", "广西", 22.63, 110.18},   {"百色", "广西", 23.90, 106.62},
    {"海口", "海南", 20.04, 110.32},   {"三亚", "海南", 18.25, 109.51},
    {"陵水", "海南", 18.51, 110.04},   {"保亭", "海南", 18.64, 109.70},
    {"琼海", "海南", 19.26, 110.47},
    {"成都", "四川", 30.66, 104.07},   {"乐山", "四川", 29.55, 103.77},
    {"绵阳", "四川", 31.47, 104.68},   {"自贡", "四川", 29.34, 104.78},
    {"都江堰", "四川", 31.00, 103.62}, {"广安", "四川", 30.46, 106.63},
    {"阿坝", "四川", 31.90, 102.22},   {"甘孜", "四川", 30.05, 101.96},
    {"凉山", "四川", 27.89, 102.26},   {"宜宾", "四川", 28.77, 104.62},
    {"泸州", "四川", 28.87, 105.44},   {"南充", "四川", 30.84, 106.11},
    {"眉山", "四川", 30.08, 103.85},   {"雅安", "四川", 29.98, 103.00},
    {"贵阳", "贵州", 26.65, 106.63},   {"遵义", "贵州", 27.73, 106.93},
    {"安顺", "贵州", 26.25, 105.95},   {"黔西南", "贵州", 25.09, 104.90},
    {"毕节", "贵州", 27.29, 105.29},   {"铜仁", "贵州", 27.72, 109.19},
    {"黔东南", "贵州", 26.58, 107.98}, {"六盘水", "贵州", 26.59, 104.83},
    {"昆明", "云南", 25.04, 102.71},   {"大理", "云南", 25.61, 100.27},
    {"丽江", "云南", 26.86, 100.23},   {"迪庆", "云南", 27.83, 99.70},
    {"西双版纳", "云南", 22.00, 100.80}, {"保山", "云南", 25.11, 99.16},
    {"腾冲", "云南", 25.02, 98.49},    {"玉溪", "云南", 24.35, 102.55},
    {"曲靖", "云南", 25.49, 103.80},   {"红河", "云南", 23.37, 103.38},
    {"拉萨", "西藏", 29.65, 91.14},    {"日喀则", "西藏", 29.27, 88.88},
    {"林芝", "西藏", 29.65, 94.36},    {"昌都", "西藏", 31.14, 97.17},
    {"西安", "陕西", 34.34, 108.94},   {"咸阳", "陕西", 34.33, 108.71},
    {"宝鸡", "陕西", 34.36, 107.24},   {"延安", "陕西", 36.59, 109.49},
    {"渭南", "陕西", 34.50, 109.51},   {"汉中", "陕西", 33.07, 107.02},
    {"榆林", "陕西", 38.29, 109.73},   {"安康", "陕西", 32.69, 109.03},
    {"兰州", "甘肃", 36.06, 103.83},   {"敦煌", "甘肃", 40.14, 94.66},
    {"天水", "甘肃", 34.58, 105.72},   {"嘉峪关", "甘肃", 39.77, 98.29},
    {"白银", "甘肃", 36.55, 104.14},   {"临夏", "甘肃", 35.60, 103.21},
    {"甘南", "甘肃", 34.99, 102.91},   {"张掖", "甘肃", 38.93, 100.45},
    {"酒泉", "甘肃", 39.73, 98.49},    {"庆阳", "甘肃", 35.71, 107.64},
    {"西宁", "青海", 36.62, 101.78},   {"海北", "青海", 36.96, 100.90},
    {"海西", "青海", 37.37, 97.37},    {"黄南", "青海", 35.52, 102.02},
    {"果洛", "青海", 34.48, 100.24},   {"玉树", "青海", 33.00, 97.01},
    {"海南州", "青海", 36.28, 100.62},
    {"银川", "宁夏", 38.49, 106.23},   {"中卫", "宁夏", 37.51, 105.19},
    {"石嘴山", "宁夏", 38.98, 106.38}, {"吴忠", "宁夏", 37.99, 106.20},
    {"固原", "宁夏", 36.00, 106.24},
    {"乌鲁木齐", "新疆", 43.83, 87.62}, {"喀什", "新疆", 39.47, 75.99},
    {"吐鲁番", "新疆", 42.95, 89.19},  {"阿勒泰", "新疆", 47.85, 88.14},
    {"伊宁", "新疆", 43.91, 81.32},    {"库尔勒", "新疆", 41.73, 86.15},
    {"阿克苏", "新疆", 41.17, 80.26},  {"和田", "新疆", 37.11, 79.92},
    {"塔城", "新疆", 46.75, 82.99},    {"克拉玛依", "新疆", 45.58, 84.89},
    {"哈密", "新疆", 42.83, 93.51},
    {"香港", "香港", 22.32, 114.17},   {"澳门", "澳门", 22.20, 113.54},
};
const int kCityAnchorCount =
    static_cast<int>(sizeof(kCityAnchors) / sizeof(kCityAnchors[0]));

const CityAnchor* findAnchor(const std::string& city) {
    if (city.empty()) return nullptr;
    for (int i = 0; i < kCityAnchorCount; ++i) {
        if (city == kCityAnchors[i].city) return &kCityAnchors[i];
    }
    return nullptr;
}

// 自治州 / 地区 / 盟：原始字段常带民族全称，统一映射到习惯短名
std::string cityAlias(const std::string& raw) {
    struct Alias {
        const char* from;
        const char* to;
    };
    static const Alias kAliases[] = {
        {"阿坝藏族羌族自治州", "阿坝"}, {"甘孜藏族自治州", "甘孜"},
        {"迪庆藏族自治州", "迪庆"},     {"延边朝鲜族自治州", "延边"},
        {"海北藏族自治州", "海北"},     {"昌吉回族自治州", "昌吉"},
        {"阿勒泰地区", "阿勒泰"},       {"黔西南布依族苗族自治州", "黔西南"},
        {"黔东南苗族侗族自治州", "黔东南"}, {"恩施土家族苗族自治州", "恩施"},
        {"湘西土家族苗族自治州", "湘西"}, {"大理白族自治州", "大理"},
        {"西双版纳傣族自治州", "西双版纳"}, {"凉山彝族自治州", "凉山"},
        {"临夏回族自治州", "临夏"},     {"甘南藏族自治州", "甘南"},
        {"玉树藏族自治州", "玉树"},     {"果洛藏族自治州", "果洛"},
        {"海西蒙古族藏族自治州", "海西"}, {"海南藏族自治州", "海南州"},
        {"黄南藏族自治州", "黄南"},     {"伊犁哈萨克自治州", "伊宁"},
        {"博尔塔拉蒙古自治州", "博乐"}, {"巴音郭楞蒙古自治州", "库尔勒"},
        {"克孜勒苏柯尔克孜自治州", "阿图什"}, {"阿克苏地区", "阿克苏"},
        {"喀什地区", "喀什"},           {"和田地区", "和田"},
        {"塔城地区", "塔城"},           {"大兴安岭地区", "加格达奇"},
        {"锡林郭勒盟", "锡林浩特"},     {"阿拉善盟", "阿拉善左旗"},
        {"兴安盟", "乌兰浩特"},         {"呼伦贝尔盟", "呼伦贝尔"},
    };
    for (const Alias& alias : kAliases) {
        if (raw == alias.from) return alias.to;
    }
    return std::string();
}

// 「区 / 县 / 镇 / 街道 / 岛」是行政区划的第三级，不能当地级市用
bool isDistrictLike(const std::string& raw) {
    static const char* kSuffixes[] = {"區", "区", "縣", "县", "鎮", "镇", "鄉",
                                      "乡", "街道", "村", "社区", "社區", "旗",
                                      "岛", "島", "新区", "新區", "特区", "特區"};
    for (const char* suffix : kSuffixes) {
        if (endsWith(raw, suffix)) return true;
    }
    return false;
}

std::string normalizeCity(const std::string& raw) {
    std::string s = trim(raw);
    if (s.empty()) return s;
    // 「牌坊村 (广安市广安区)」这类带括号注释的写法，括号内多为上级区县，不可信
    const std::size_t paren = s.find_first_of("(（");
    if (paren != std::string::npos) s = trim(s.substr(0, paren));
    if (s.empty()) return s;
    const std::string alias = cityAlias(s);
    if (!alias.empty()) return alias;
    if (endsWith(s, "市")) s = stripSuffix(s, "市");
    return s;
}

double distanceKm(double lat1, double lon1, double lat2, double lon2) {
    const double kDegToKm = 111.0;
    const double rad = 3.14159265358979323846 / 180.0;
    const double dLat = (lat1 - lat2) * kDegToKm;
    const double dLon = (lon1 - lon2) * kDegToKm * std::cos(lat1 * rad);
    return std::sqrt(dLat * dLat + dLon * dLon);
}

const CityAnchor* nearestCity(double latitude, double longitude,
                              const std::string& province, double maxKm) {
    const CityAnchor* best = nullptr;
    double bestDistance = maxKm;
    for (int i = 0; i < kCityAnchorCount; ++i) {
        const CityAnchor& anchor = kCityAnchors[i];
        if (!province.empty() && province != anchor.province) continue;
        const double d = distanceKm(latitude, longitude, anchor.latitude, anchor.longitude);
        if (d <= bestDistance) {
            bestDistance = d;
            best = &anchor;
        }
    }
    return best;
}

// 返回「省 市」；省与市同名（直辖市 / 香港 / 澳门）时只保留一次
std::string resolveRegion(const std::string& provinceRaw, const std::string& cityRaw,
                          double latitude, double longitude) {
    std::string province = shortProvince(provinceRaw);
    std::string city = normalizeCity(cityRaw);
    const bool hasCoordinate = latitude > 15.0 && latitude < 54.0 &&
                               longitude > 73.0 && longitude < 136.0;

    // 城市名必须是已知城市才可信；「西片」「坎下」这类村名、或与省同名的写法，
    // 一律交给坐标反查，避免把村名当城市
    if (!city.empty()) {
        const bool district = isDistrictLike(trim(cityRaw));
        if (district || findAnchor(city) == nullptr) city.clear();
    }
    if (city.empty() && hasCoordinate) {
        const CityAnchor* anchor = nearestCity(latitude, longitude, province, 150.0);
        if (anchor == nullptr && province.empty()) {
            anchor = nearestCity(latitude, longitude, std::string(), 200.0);
        }
        if (anchor != nullptr) {
            city = anchor->city;
            if (province.empty()) province = anchor->province;
        }
    }
    if (province.empty() && !city.empty()) {
        const CityAnchor* anchor = findAnchor(city);
        if (anchor != nullptr) province = anchor->province;
    }
    if (province.empty() && city.empty()) return std::string();
    if (city.empty() || city == province) return province.empty() ? city : province;
    if (province.empty()) return city;
    return province + " " + city;
}

}  // namespace

double AttractionCatalog::scoreFromPopularity(double popularity) {
    // popularity_score 在数据集中的取值范围约 0~100
    if (popularity <= 0.0) return 3.0;
    if (popularity >= 100.0) return 5.0;
    return 3.0 + 2.0 * (popularity / 100.0);
}

bool AttractionCatalog::load(const std::string& path, CatalogStats* stats) {
    items_.clear();
    uidToIndex_.clear();
    qidToIndex_.clear();
    stats_ = CatalogStats{};

    CsvTable table;
    if (!table.load(path, true)) {
        if (stats != nullptr) *stats = stats_;
        return false;
    }
    if (table.indexOf("name") < 0) {
        if (stats != nullptr) *stats = stats_;
        return false;
    }

    double heatSum = 0.0;
    for (int r = 0; r < table.rowCount(); ++r) {
        ++stats_.rowsRead;

        PoiCandidate poi;
        poi.uid = items_.size();
        poi.siteIndex = -1;
        poi.qid = trim(table.get(r, "qid"));
        poi.name = trim(table.get(r, "name"));
        if (poi.name.empty()) {
            ++stats_.missingName;
            continue;
        }
        if (!poi.qid.empty()) {
            const int* existing = qidToIndex_.find(poi.qid);
            if (existing != nullptr) {
                ++stats_.duplicateQid;
                continue;
            }
        }

        poi.nameEn = trim(table.get(r, "name_en"));
        poi.category = trim(table.get(r, "category"));
        poi.longitude = parseDouble(table.get(r, "longitude"), 0.0);
        poi.latitude = parseDouble(table.get(r, "latitude"), 0.0);
        // 地区：统一成「省 市」短名；原始字段缺失时按坐标反查城市补全
        poi.region = resolveRegion(table.get(r, "province"), table.get(r, "city"),
                                   poi.latitude, poi.longitude);
        poi.summary = clipUtf8(trim(table.get(r, "summary")), 2400);
        poi.hours = trim(table.get(r, "opening_hours"));
        poi.ticket = trim(table.get(r, "ticket"));
        poi.tags = normalizeTags(table.get(r, "tags"));
        poi.website = trim(table.get(r, "website"));
        poi.kind = NodeKind::Attraction;

        // 评分：数据集没有真实点评分，用 popularity_score 单调映射并如实标注来源
        const double popularity = parseDouble(table.get(r, "popularity_score"), 0.0);
        poi.rating = scoreFromPopularity(popularity);
        if (!trim(table.get(r, "rating")).empty()) {
            const double real = parseDouble(table.get(r, "rating"), poi.rating);
            if (real > 0.0) {
                poi.rating = real;
                ++stats_.withRating;
            }
        }
        // 热度：优先 2025 年浏览量，缺失退化为 popularity_score × 100
        double heat = parseDouble(table.get(r, "pageviews_2025"), -1.0);
        if (heat < 0.0) heat = popularity * 100.0;
        poi.heat = heat;
        heatSum += heat;
        if (!poi.hours.empty()) ++stats_.withHours;
        if (!poi.ticket.empty()) ++stats_.withTicket;

        items_.pushBack(poi);
        ++stats_.accepted;
    }

    stats_.avgHeat = stats_.accepted > 0 ? heatSum / stats_.accepted : 0.0;
    rebuildIndex();
    if (stats != nullptr) *stats = stats_;
    return true;
}

int AttractionCatalog::appendCampusSites() {
    // 使用 Dataset 中 index >= 100 的校园主校区（不含「·东区/南校区」等重复校区后缀）
    // 幂等：若 qid 已存在则跳过
    int added = 0;
    int nextUid = 0;
    for (int i = 0; i < items_.size(); ++i) {
        if (items_[i].uid >= nextUid) nextUid = items_[i].uid + 1;
    }

    const int totalSites = Dataset::siteCount();
    for (int i = 0; i < totalSites; ++i) {
        const SiteInfo site = Dataset::siteInfo(i);
        if (site.kind != SiteKind::Campus) continue;
        // 仅收录主校名，避免同一高校 4 轮校区刷屏 Top-K 榜单
        if (site.name.find("·") != std::string::npos) continue;

        const std::string qid = "CAMPUS_" + std::to_string(site.index);
        if (qidToIndex_.find(qid) != nullptr) continue;

        PoiCandidate poi;
        poi.uid = nextUid++;
        poi.siteIndex = site.index;
        poi.qid = qid;
        poi.name = site.name;
        poi.category = "高校校园";
        poi.region = resolveRegion("", site.region, 0.0, 0.0);
        poi.tags = "学校;校园;高校;大学;校园参观;人文;学术";
        poi.hours = "08:00-20:00（需按校方预约规定入校）";
        poi.ticket = "免费预约";
        poi.kind = NodeKind::Attraction;
        // 稳定可复现的热度与参考评分（位于中上水平，既能参与推荐又不淹没 5A 景区）
        const int rank = added;
        const double popularity = 68.0 - (rank % 15) * 1.1;
        poi.rating = scoreFromPopularity(popularity);
        poi.heat = 18000.0 - (rank % 15) * 650.0;
        poi.summary = site.name + "（" + site.region +
                      "）是国内知名高校校园，已内置校内教学楼、图书馆、食堂、宿舍与服务设施路网，"
                      "可在实景地图导航模块切换步行与自行车混合最短时间规划。";
        items_.pushBack(poi);
        ++added;
    }
    if (added > 0) rebuildIndex();
    return added;
}

void AttractionCatalog::rebuildIndex() {
    uidToIndex_.clear();
    qidToIndex_.clear();
    for (int i = 0; i < items_.size(); ++i) {
        uidToIndex_.insertOrAssign(items_[i].uid, i);
        if (!items_[i].qid.empty()) qidToIndex_.insertOrAssign(items_[i].qid, i);
    }
}

const PoiCandidate* AttractionCatalog::byUid(int uid) const {
    const int* slot = uidToIndex_.find(uid);
    if (slot == nullptr) return nullptr;
    return &items_[*slot];
}

const PoiCandidate* AttractionCatalog::byQid(const std::string& qid) const {
    const int* slot = qidToIndex_.find(qid);
    if (slot == nullptr) return nullptr;
    return &items_[*slot];
}

bool AttractionCatalog::save(const std::string& path) const {
    ArrayList<std::string> header;
    header.pushBack("qid");
    header.pushBack("name");
    header.pushBack("name_en");
    header.pushBack("province");
    header.pushBack("city");
    header.pushBack("longitude");
    header.pushBack("latitude");
    header.pushBack("category");
    header.pushBack("tags");
    header.pushBack("opening_hours");
    header.pushBack("ticket");
    header.pushBack("pageviews_2025");
    header.pushBack("sitelinks");
    header.pushBack("popularity_score");
    header.pushBack("summary");
    header.pushBack("website");
    header.pushBack("wikidata");
    header.pushBack("wikipedia_zh");

    std::string text = CsvTable::joinRow(header);
    text.push_back('\n');
    for (int i = 0; i < items_.size(); ++i) {
        const PoiCandidate& poi = items_[i];
        ArrayList<std::string> fields;
        fields.pushBack(poi.qid);
        fields.pushBack(poi.name);
        fields.pushBack(poi.nameEn);
        // region 是「省 市」拼接，回写时拆分以保持列语义
        std::string province;
        std::string city;
        const std::size_t space = poi.region.find(' ');
        if (space == std::string::npos) {
            province = poi.region;
        } else {
            province = poi.region.substr(0, space);
            city = poi.region.substr(space + 1);
        }
        fields.pushBack(province);
        fields.pushBack(city);
        fields.pushBack(std::to_string(poi.longitude));
        fields.pushBack(std::to_string(poi.latitude));
        fields.pushBack(poi.category);
        fields.pushBack(poi.tags);
        fields.pushBack(poi.hours);
        fields.pushBack(poi.ticket);
        fields.pushBack(std::to_string(static_cast<long long>(poi.heat)));
        fields.pushBack(std::string());  // sitelinks 不参与业务，留空
        fields.pushBack(std::string());  // popularity_score 已折算进 rating，留空
        fields.pushBack(poi.summary);
        fields.pushBack(poi.website);
        fields.pushBack(poi.qid);
        fields.pushBack(poi.name);
        text += CsvTable::joinRow(fields);
        text.push_back('\n');
    }
    return writeTextFile(path, text);
}

}  // namespace ts
