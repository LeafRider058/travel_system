// src/storage/attraction_catalog.cpp
// 成员 B：景点目录批量导入与持久化实现
#include "storage/attraction_catalog.h"

#include <string>

#include "storage/csv_reader.h"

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
        // 地区：优先「省 市」组合，避免只写城市导致同名歧义
        const std::string province = trim(table.get(r, "province"));
        const std::string city = trim(table.get(r, "city"));
        if (!province.empty() && !city.empty() && province != city) {
            poi.region = province + " " + city;
        } else if (!province.empty()) {
            poi.region = province;
        } else {
            poi.region = city;
        }
        poi.summary = clipUtf8(trim(table.get(r, "summary")), 600);
        poi.hours = trim(table.get(r, "opening_hours"));
        poi.ticket = trim(table.get(r, "ticket"));
        poi.tags = normalizeTags(table.get(r, "tags"));
        poi.longitude = parseDouble(table.get(r, "longitude"), 0.0);
        poi.latitude = parseDouble(table.get(r, "latitude"), 0.0);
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
        fields.pushBack(std::string());  // website 未进 PoiCandidate
        fields.pushBack(poi.qid);
        fields.pushBack(poi.name);
        text += CsvTable::joinRow(fields);
        text.push_back('\n');
    }
    return writeTextFile(path, text);
}

}  // namespace ts
