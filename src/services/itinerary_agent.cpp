// src/services/itinerary_agent.cpp
// 功能：可执行行程 Agent 编排服务实现（JSON/中文约束解析 + 候选 POI 选择 + 双算法求解 + 报告生成）
#include "services/itinerary_agent.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ts {

namespace {

bool isAsciiSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool isAsciiDigit(char c) {
    return c >= '0' && c <= '9';
}

char toLowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string trimStr(const std::string& s) {
    size_t l = 0;
    while (l < s.size() && isAsciiSpace(s[l])) ++l;
    size_t r = s.size();
    while (r > l && isAsciiSpace(s[r - 1])) --r;
    return s.substr(l, r - l);
}

bool containsStr(const std::string& hay, const std::string& needle) {
    if (needle.empty() || hay.size() < needle.size()) return false;
    const size_t limit = hay.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (toLowerAscii(hay[i + j]) != toLowerAscii(needle[j])) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

size_t findStr(const std::string& hay, const std::string& needle, size_t startPos = 0) {
    if (needle.empty() || startPos >= hay.size() || hay.size() - startPos < needle.size()) {
        return std::string::npos;
    }
    const size_t limit = hay.size() - needle.size();
    for (size_t i = startPos; i <= limit; ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (hay[i + j] != needle[j]) {
                ok = false;
                break;
            }
        }
        if (ok) return i;
    }
    return std::string::npos;
}

void pushUniqueStr(ArrayList<std::string>& list, const std::string& val) {
    const std::string t = trimStr(val);
    if (t.empty()) return;
    for (int i = 0; i < list.size(); ++i) {
        if (list[i] == t) return;
    }
    list.pushBack(t);
}

bool containsNodeId(const ArrayList<ItineraryCandidate>& list, NodeId nid) {
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].nodeId == nid) return true;
    }
    return false;
}

double clampDouble(double v, double lo, double hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

std::string formatClock(double seconds) {
    int totalMin = static_cast<int>(std::floor(seconds / 60.0 + 0.5));
    totalMin %= (24 * 60);
    if (totalMin < 0) totalMin += 24 * 60;
    const int hh = totalMin / 60;
    const int mm = totalMin % 60;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", hh, mm);
    return std::string(buf);
}

std::string formatDurationMin(double seconds) {
    if (seconds < 60.0) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.0f 秒", seconds);
        return std::string(buf);
    }
    const double mins = seconds / 60.0;
    char buf[32];
    if (std::fabs(mins - std::round(mins)) < 0.05) {
        std::snprintf(buf, sizeof(buf), "%.0f 分钟", std::round(mins));
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f 分钟", mins);
    }
    return std::string(buf);
}

std::string formatDistance(double meters) {
    char buf[32];
    if (meters >= 1000.0) {
        std::snprintf(buf, sizeof(buf), "%.2f km", meters / 1000.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%.0f m", meters);
    }
    return std::string(buf);
}

std::string metricFriendlyLabel(Metric m, SiteKind kind) {
    switch (m) {
        case Metric::Distance:
            return "最短距离";
        case Metric::Time:
            return "纯步行最快";
        case Metric::MultimodalTime:
            return (kind == SiteKind::Campus) ? "混合交通(步行+自行车)" : "混合交通(步行+电瓶车)";
    }
    return "混合交通";
}

// 常见高校与景区简称映射
struct SiteAlias {
    const char* alias;
    const char* canonical;
};

const SiteAlias kSiteAliases[] = {
    {"北邮", "北京邮电大学"},
    {"清华", "清华大学"},
    {"北大", "北京大学"},
    {"北航", "北京航空航天大学"},
    {"北理", "北京理工大学"},
    {"人大", "中国人民大学"},
    {"浙大", "浙江大学"},
    {"武大", "武汉大学"},
    {"厦大", "厦门大学"},
    {"上交", "上海交通大学"},
    {"复旦", "复旦大学"},
    {"南大", "南京大学"},
    {"同济", "同济大学"},
    {"中科大", "中国科学技术大学"},
    {"东大", "东南大学"},
    {"西交", "西安交通大学"},
    {"哈工大", "哈尔滨工业大学"},
    {"华科", "华中科技大学"},
    {"中大", "中山大学"},
    {"川大", "四川大学"},
    {"南开", "南开大学"},
    {"天大", "天津大学"},
    {"山大", "山东大学"},
    {"吉大", "吉林大学"},
    {"湖大", "湖南大学"},
    {"重大", "重庆大学"},
    {"兰大", "兰州大学"},
    {"郑大", "郑州大学"},
    {"苏大", "苏州大学"},
    {"深大", "深圳大学"},
    {"漓江", "桂林漓江"},
    {"天池", "天山天池"},
    {"平遥", "平遥古城"},
    {"丽江", "丽江古城"},
    {"朱家角", "朱家角古镇"},
    {"三河", "三河古镇"},
    {"玉龙", "玉龙雪山"},
    {"城墙", "西安城墙"},
};

// 从 prompt 中提取紧邻在某单位关键词前面的数值（支持整数、小数与“半”）
bool parseNumberBeforeUnit(const std::string& s, const char* unit, double* outVal) {
    size_t pos = 0;
    while ((pos = findStr(s, unit, pos)) != std::string::npos) {
        size_t end = pos;
        while (end > 0 && isAsciiSpace(s[end - 1])) --end;

        // 跳过“个”（如“2个小时” -> “2”）
        if (end >= 3 && s[end - 3] == '\xe4' && s[end - 2] == '\xb8' && s[end - 1] == '\xaa') {
            end -= 3;
            while (end > 0 && isAsciiSpace(s[end - 1])) --end;
        }

        // 处理“1个半小时” / “一个半小时” / “半小时”
        bool hasHalf = false;
        if (end >= 3 && s[end - 3] == '\xe5' && s[end - 2] == '\x8d' && s[end - 1] == '\x8a') {
            hasHalf = true;
            end -= 3;
            while (end > 0 && isAsciiSpace(s[end - 1])) --end;
            if (end >= 3 && s[end - 3] == '\xe4' && s[end - 2] == '\xb8' && s[end - 1] == '\xaa') {
                end -= 3;
                while (end > 0 && isAsciiSpace(s[end - 1])) --end;
            }
        }

        size_t start = end;
        while (start > 0 && (isAsciiDigit(s[start - 1]) || s[start - 1] == '.')) --start;

        if (start < end) {
            const double num = std::strtod(s.substr(start, end - start).c_str(), nullptr);
            if (num > 0.0) {
                *outVal = num + (hasHalf ? 0.5 : 0.0);
                return true;
            }
        } else if (hasHalf) {
            // 识别“一个半”、“两个半”、“三个半”或纯“半”
            double base = 0.0;
            if (end >= 3 && s.substr(end - 3, 3) == "一") base = 1.0;
            else if (end >= 3 && s.substr(end - 3, 3) == "两") base = 2.0;
            else if (end >= 3 && s.substr(end - 3, 3) == "二") base = 2.0;
            else if (end >= 3 && s.substr(end - 3, 3) == "三") base = 3.0;
            else if (end >= 3 && s.substr(end - 3, 3) == "四") base = 4.0;
            *outVal = base + 0.5;
            return true;
        }
        pos += std::strlen(unit);
    }
    return false;
}

// 从中文常见时刻表达式中解析出发小时数
bool parseDepartHour(const std::string& prompt, double* outHour) {
    // 1) 优先匹配 HH:MM 或 HH：MM
    for (size_t i = 0; i + 3 < prompt.size(); ++i) {
        if (!isAsciiDigit(prompt[i])) continue;
        size_t hEnd = i;
        while (hEnd < prompt.size() && isAsciiDigit(prompt[hEnd])) ++hEnd;
        if (hEnd - i > 2 || hEnd >= prompt.size()) continue;
        size_t sepLen = 0;
        if (prompt[hEnd] == ':') {
            sepLen = 1;
        } else if (hEnd + 2 < prompt.size() && prompt.substr(hEnd, 3) == "：") {
            sepLen = 3;
        } else {
            continue;
        }
        size_t mStart = hEnd + sepLen;
        size_t mEnd = mStart;
        while (mEnd < prompt.size() && isAsciiDigit(prompt[mEnd])) ++mEnd;
        if (mEnd - mStart == 0 || mEnd - mStart > 2) continue;

        const int hh = std::atoi(prompt.substr(i, hEnd - i).c_str());
        const int mm = std::atoi(prompt.substr(mStart, mEnd - mStart).c_str());
        if (hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59) {
            double h = static_cast<double>(hh) + static_cast<double>(mm) / 60.0;
            if (h < 12.0 && (containsStr(prompt, "下午") || containsStr(prompt, "傍晚") ||
                             containsStr(prompt, "晚上"))) {
                h += 12.0;
            }
            *outHour = clampDouble(h, 5.0, 22.5);
            return true;
        }
    }

    // 2) 匹配“8点半” / “14点” / “下午2点”
    size_t pos = 0;
    while ((pos = findStr(prompt, "点", pos)) != std::string::npos) {
        size_t end = pos;
        while (end > 0 && isAsciiSpace(prompt[end - 1])) --end;
        size_t start = end;
        while (start > 0 && isAsciiDigit(prompt[start - 1])) --start;
        if (start < end && end - start <= 2) {
            int hh = std::atoi(prompt.substr(start, end - start).c_str());
            if (hh >= 0 && hh <= 23) {
                double mm = 0.0;
                const size_t after = pos + 3;  // "点" UTF-8 3 字节
                if (after + 2 < prompt.size() && prompt.substr(after, 3) == "半") {
                    mm = 30.0;
                }
                double h = static_cast<double>(hh) + mm / 60.0;
                if (h < 12.0 && start >= 6) {
                    const std::string pre = prompt.substr(start >= 9 ? start - 9 : 0,
                                                          start >= 9 ? 9 : start);
                    if (containsStr(pre, "下午") || containsStr(pre, "傍晚") ||
                        containsStr(pre, "晚上")) {
                        h += 12.0;
                    }
                }
                *outHour = clampDouble(h, 5.0, 22.5);
                return true;
            }
        }
        pos += 3;
    }
    return false;
}

// ---------- 极简手写 JSON 解析辅助（无第三方依赖） ----------

void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && isAsciiSpace(s[i])) ++i;
}

bool parseJsonString(const std::string& s, size_t& i, std::string* out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    std::string val;
    while (i < s.size()) {
        const char c = s[i++];
        if (c == '"') {
            if (out != nullptr) *out = val;
            return true;
        }
        if (c == '\\' && i < s.size()) {
            const char esc = s[i++];
            switch (esc) {
                case '"': val.push_back('"'); break;
                case '\\': val.push_back('\\'); break;
                case '/': val.push_back('/'); break;
                case 'n': val.push_back('\n'); break;
                case 'r': val.push_back('\r'); break;
                case 't': val.push_back('\t'); break;
                default: val.push_back(esc); break;
            }
        } else {
            val.push_back(c);
        }
    }
    return false;
}

bool parseJsonNumber(const std::string& s, size_t& i, double* out) {
    skipWs(s, i);
    const size_t start = i;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
    bool hasDigit = false;
    while (i < s.size() && isAsciiDigit(s[i])) {
        hasDigit = true;
        ++i;
    }
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && isAsciiDigit(s[i])) {
            hasDigit = true;
            ++i;
        }
    }
    if (!hasDigit) return false;
    if (out != nullptr) *out = std::strtod(s.substr(start, i - start).c_str(), nullptr);
    return true;
}

bool parseJsonBool(const std::string& s, size_t& i, bool* out) {
    skipWs(s, i);
    if (s.compare(i, 4, "true") == 0) {
        i += 4;
        if (out != nullptr) *out = true;
        return true;
    }
    if (s.compare(i, 5, "false") == 0) {
        i += 5;
        if (out != nullptr) *out = false;
        return true;
    }
    return false;
}

bool parseJsonStringArray(const std::string& s, size_t& i, ArrayList<std::string>* out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') return false;
    ++i;
    if (out != nullptr) out->clear();
    while (i < s.size()) {
        skipWs(s, i);
        if (i >= s.size()) return false;
        if (s[i] == ']') {
            ++i;
            return true;
        }
        std::string item;
        if (parseJsonString(s, i, &item)) {
            if (out != nullptr) pushUniqueStr(*out, item);
        } else {
            // 容错跳过非字符串元素
            while (i < s.size() && s[i] != ',' && s[i] != ']') ++i;
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    return false;
}

void skipJsonValue(const std::string& s, size_t& i) {
    skipWs(s, i);
    if (i >= s.size()) return;
    if (s[i] == '"') {
        std::string dummy;
        parseJsonString(s, i, &dummy);
        return;
    }
    if (s[i] == '[') {
        int depth = 1;
        ++i;
        while (i < s.size() && depth > 0) {
            if (s[i] == '"') {
                std::string dummy;
                parseJsonString(s, i, &dummy);
                continue;
            }
            if (s[i] == '[') ++depth;
            else if (s[i] == ']') --depth;
            ++i;
        }
        return;
    }
    if (s[i] == '{') {
        int depth = 1;
        ++i;
        while (i < s.size() && depth > 0) {
            if (s[i] == '"') {
                std::string dummy;
                parseJsonString(s, i, &dummy);
                continue;
            }
            if (s[i] == '{') ++depth;
            else if (s[i] == '}') --depth;
            ++i;
        }
        return;
    }
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']') ++i;
}

bool extractJsonBlock(const std::string& raw,
                      std::string* jsonOut,
                      std::string* cleanedOut) {
    const char* tags[] = {"```agent_plan", "```json", "```JSON"};
    for (size_t t = 0; t < 3; ++t) {
        const size_t openPos = findStr(raw, tags[t]);
        if (openPos == std::string::npos) continue;
        const size_t contentStart = openPos + std::strlen(tags[t]);
        const size_t closePos = findStr(raw, "```", contentStart);
        if (closePos == std::string::npos) continue;

        const std::string inner = trimStr(raw.substr(contentStart, closePos - contentStart));
        const size_t braceStart = findStr(inner, "{");
        const size_t braceEnd = inner.rfind('}');
        if (braceStart != std::string::npos && braceEnd != std::string::npos &&
            braceEnd > braceStart) {
            if (jsonOut != nullptr) {
                *jsonOut = inner.substr(braceStart, braceEnd - braceStart + 1);
            }
            if (cleanedOut != nullptr) {
                std::string cleaned = raw.substr(0, openPos) + raw.substr(closePos + 3);
                *cleanedOut = trimStr(cleaned);
            }
            return true;
        }
    }

    // 回退：检查内联 JSON 对象（要求含 site 或 budget_minutes 键以防误匹配）
    const size_t braceStart = findStr(raw, "{");
    const size_t braceEnd = raw.rfind('}');
    if (braceStart != std::string::npos && braceEnd != std::string::npos &&
        braceEnd > braceStart) {
        const std::string candidate = raw.substr(braceStart, braceEnd - braceStart + 1);
        if (containsStr(candidate, "\"site\"") || containsStr(candidate, "\"budget_minutes\"")) {
            if (jsonOut != nullptr) *jsonOut = candidate;
            if (cleanedOut != nullptr) {
                *cleanedOut = trimStr(raw.substr(0, braceStart) + raw.substr(braceEnd + 1));
            }
            return true;
        }
    }
    return false;
}

bool matchPoiByKeyword(const ArrayList<PoiInfo>& pois,
                       const std::string& kw,
                       int* outIdx) {
    if (kw.empty()) return false;
    // 精确匹配优先
    for (int i = 0; i < pois.size(); ++i) {
        if (pois[i].name == kw) {
            if (outIdx != nullptr) *outIdx = i;
            return true;
        }
    }
    // 双向子串匹配，选名称最短（最贴切）且评分最高者
    int best = -1;
    for (int i = 0; i < pois.size(); ++i) {
        if (containsStr(pois[i].name, kw) || containsStr(kw, pois[i].name)) {
            if (best < 0 || pois[i].rating > pois[best].rating) {
                best = i;
            }
        }
    }
    if (best >= 0) {
        if (outIdx != nullptr) *outIdx = best;
        return true;
    }
    return false;
}

}  // namespace

bool ItineraryAgent::looksLikeItineraryRequest(const std::string& prompt) {
    if (prompt.empty()) return false;
    const char* intentKeys[] = {
        "规划", "行程", "路线", "怎么逛", "怎么玩", "逛一逛", "逛逛",
        "出发", "小时", "分钟", "半天", "顺路", "安排", "避峰", "少走", "打卡"
    };
    int hits = 0;
    for (size_t i = 0; i < sizeof(intentKeys) / sizeof(intentKeys[0]); ++i) {
        if (containsStr(prompt, intentKeys[i])) ++hits;
    }
    if (hits >= 2) return true;
    if (hits >= 1 && resolveSiteIndex(prompt) >= 0) return true;
    return false;
}

int ItineraryAgent::resolveSiteIndex(const std::string& keyword) {
    if (keyword.empty()) return -1;

    // 1) 精确匹配站点全名
    for (int i = 0; i < Dataset::siteCount(); ++i) {
        const SiteInfo info = Dataset::siteInfo(i);
        if (info.name == keyword) return i;
    }

    // 2) 在文本中匹配最长站点全名（优先命中主表 0..29 景区与主校区）
    int bestIdx = -1;
    size_t bestLen = 0;
    for (int i = 0; i < Dataset::siteCount(); ++i) {
        const SiteInfo info = Dataset::siteInfo(i);
        if (info.name.empty()) continue;
        if (containsStr(keyword, info.name)) {
            if (info.name.size() > bestLen) {
                bestLen = info.name.size();
                bestIdx = i;
            }
        }
    }
    if (bestIdx >= 0) return bestIdx;

    // 3) 匹配常见简称映射（北邮/清华/北大/浙大/厦大...）
    for (size_t a = 0; a < sizeof(kSiteAliases) / sizeof(kSiteAliases[0]); ++a) {
        if (containsStr(keyword, kSiteAliases[a].alias)) {
            const std::string target = kSiteAliases[a].canonical;
            for (int i = 0; i < Dataset::siteCount(); ++i) {
                if (Dataset::siteInfo(i).name == target) return i;
            }
        }
    }

    // 4) 模糊包含（短关键词 -> 站点全名包含它）
    const std::string t = trimStr(keyword);
    if (t.size() >= 4 && t.size() <= 18) {
        for (int i = 0; i < Dataset::siteCount(); ++i) {
            if (containsStr(Dataset::siteInfo(i).name, t)) return i;
        }
    }
    return -1;
}

bool ItineraryAgent::parseConstraintsFromJson(const std::string& rawText,
                                              ItineraryConstraints* out,
                                              std::string* cleanedReply) {
    if (out == nullptr) return false;
    std::string jsonStr;
    if (!extractJsonBlock(rawText, &jsonStr, cleanedReply)) return false;

    ItineraryConstraints c;
    c.parseSource = "LLM-JSON";
    bool hasAnyField = false;

    size_t i = 0;
    skipWs(jsonStr, i);
    if (i >= jsonStr.size() || jsonStr[i] != '{') return false;
    ++i;

    while (i < jsonStr.size()) {
        skipWs(jsonStr, i);
        if (i >= jsonStr.size() || jsonStr[i] == '}') break;

        std::string key;
        if (!parseJsonString(jsonStr, i, &key)) break;
        skipWs(jsonStr, i);
        if (i >= jsonStr.size() || jsonStr[i] != ':') break;
        ++i;
        skipWs(jsonStr, i);

        if (key == "site") {
            std::string v;
            if (parseJsonString(jsonStr, i, &v)) {
                c.siteKeyword = v;
                c.siteIndex = resolveSiteIndex(v);
                hasAnyField = true;
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else if (key == "start") {
            std::string v;
            if (parseJsonString(jsonStr, i, &v)) {
                c.startKeyword = v;
                hasAnyField = true;
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else if (key == "depart_hour") {
            double v = 0.0;
            if (parseJsonNumber(jsonStr, i, &v)) {
                c.departHour = clampDouble(v, 5.0, 22.5);
                hasAnyField = true;
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else if (key == "budget_minutes") {
            double v = 0.0;
            if (parseJsonNumber(jsonStr, i, &v)) {
                c.budgetMinutes = clampDouble(v, 20.0, 600.0);
                hasAnyField = true;
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else if (key == "mode" || key == "metric") {
            std::string v;
            if (parseJsonString(jsonStr, i, &v)) {
                if (containsStr(v, "dist")) {
                    c.metric = Metric::Distance;
                } else if (containsStr(v, "walk") || v == "time") {
                    c.metric = Metric::Time;
                } else {
                    c.metric = Metric::MultimodalTime;
                }
                hasAnyField = true;
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else if (key == "avoid_peak") {
            bool b = true;
            if (parseJsonBool(jsonStr, i, &b)) {
                c.avoidPeak = b;
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else if (key == "return_to_start") {
            bool b = true;
            if (parseJsonBool(jsonStr, i, &b)) {
                c.returnToStart = b;
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else if (key == "include_meal") {
            bool b = false;
            if (parseJsonBool(jsonStr, i, &b)) {
                c.includeMeal = b;
                hasAnyField = true;
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else if (key == "max_stops") {
            double v = 6.0;
            if (parseJsonNumber(jsonStr, i, &v)) {
                c.maxStops = static_cast<int>(clampDouble(v, 1.0, 10.0));
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else if (key == "must_visit") {
            if (parseJsonStringArray(jsonStr, i, &c.mustVisitKeywords)) {
                hasAnyField = true;
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else if (key == "prefer_categories") {
            if (parseJsonStringArray(jsonStr, i, &c.preferCategories)) {
                hasAnyField = true;
            } else {
                skipJsonValue(jsonStr, i);
            }
        } else {
            skipJsonValue(jsonStr, i);
        }

        skipWs(jsonStr, i);
        if (i < jsonStr.size() && jsonStr[i] == ',') ++i;
    }

    if (!hasAnyField) return false;
    *out = c;
    return true;
}

ItineraryConstraints ItineraryAgent::parseConstraintsFromPrompt(const std::string& prompt) {
    ItineraryConstraints c;
    c.parseSource = "Local-NLP";

    // 1) 解析目标园区
    c.siteIndex = resolveSiteIndex(prompt);
    if (c.siteIndex >= 0) {
        c.siteKeyword = Dataset::siteInfo(c.siteIndex).name;
    }

    // 2) 解析出发时间
    double parsedHour = 9.0;
    if (parseDepartHour(prompt, &parsedHour)) {
        c.departHour = parsedHour;
    } else if (containsStr(prompt, "清晨") || containsStr(prompt, "早起")) {
        c.departHour = 7.5;
    } else if (containsStr(prompt, "上午") || containsStr(prompt, "早上")) {
        c.departHour = 9.0;
    } else if (containsStr(prompt, "中午")) {
        c.departHour = 11.5;
    } else if (containsStr(prompt, "下午")) {
        c.departHour = 14.0;
    } else if (containsStr(prompt, "傍晚") || containsStr(prompt, "晚上")) {
        c.departHour = 17.5;
    }

    // 3) 解析时间预算
    double hoursVal = 0.0;
    double minsVal = 0.0;
    if (parseNumberBeforeUnit(prompt, "小时", &hoursVal)) {
        c.budgetMinutes = clampDouble(hoursVal * 60.0, 20.0, 600.0);
    } else if (parseNumberBeforeUnit(prompt, "分钟", &minsVal)) {
        c.budgetMinutes = clampDouble(minsVal, 20.0, 600.0);
    } else if (containsStr(prompt, "半天")) {
        c.budgetMinutes = 240.0;
    } else if (containsStr(prompt, "一天") || containsStr(prompt, "全天") ||
               containsStr(prompt, "1日") || containsStr(prompt, "一日")) {
        c.budgetMinutes = 360.0;
    } else {
        c.budgetMinutes = 150.0;
    }

    // 4) 交通策略
    if (containsStr(prompt, "最短距离") || containsStr(prompt, "少走路") ||
        containsStr(prompt, "省体力")) {
        c.metric = Metric::Distance;
    } else if (containsStr(prompt, "纯步行") || containsStr(prompt, "步行最快") ||
               containsStr(prompt, "徒步") || containsStr(prompt, "散步")) {
        c.metric = Metric::Time;
    } else {
        c.metric = Metric::MultimodalTime;
    }

    // 5) 避峰与返程
    c.avoidPeak = !containsStr(prompt, "不避峰");
    if (containsStr(prompt, "不返回") || containsStr(prompt, "不回起点") ||
        containsStr(prompt, "单程")) {
        c.returnToStart = false;
    }

    // 6) 用餐约束
    if (containsStr(prompt, "午饭") || containsStr(prompt, "午餐") ||
        containsStr(prompt, "吃饭") || containsStr(prompt, "干饭") ||
        containsStr(prompt, "食堂") || containsStr(prompt, "饭店") ||
        containsStr(prompt, "餐厅") || containsStr(prompt, "晚饭") ||
        containsStr(prompt, "晚餐")) {
        c.includeMeal = true;
        if (containsStr(prompt, "晚饭") || containsStr(prompt, "晚餐")) {
            c.mealWindowStartHour = 17.5;
            c.mealWindowEndHour = 19.5;
        } else {
            c.mealWindowStartHour = 11.5;
            c.mealWindowEndHour = 13.5;
        }
    }

    // 7) 提取“从XX出发”的起点关键词
    const size_t fromPos = findStr(prompt, "从");
    if (fromPos != std::string::npos) {
        const size_t kwStart = fromPos + 3;  // "从" UTF-8 3 字节
        size_t kwEnd = findStr(prompt, "出发", kwStart);
        if (kwEnd != std::string::npos && kwEnd > kwStart && kwEnd - kwStart <= 24) {
            c.startKeyword = trimStr(prompt.substr(kwStart, kwEnd - kwStart));
        }
    }

    // 8) 根据预算动态决定目标停靠数上限
    if (c.budgetMinutes <= 60.0) c.maxStops = 3;
    else if (c.budgetMinutes <= 110.0) c.maxStops = 4;
    else if (c.budgetMinutes <= 180.0) c.maxStops = 6;
    else c.maxStops = 8;

    // 9) 偏好类别提取
    const char* cats[10] = {
        "商店", "饭店", "洗手间", "图书馆", "食堂",
        "超市", "咖啡馆", "医务室", "快递站", "停车场"
    };
    for (int i = 0; i < 10; ++i) {
        if (containsStr(prompt, cats[i])) {
            pushUniqueStr(c.preferCategories, cats[i]);
        }
    }
    if (containsStr(prompt, "咖啡")) pushUniqueStr(c.preferCategories, "咖啡馆");
    if (containsStr(prompt, "厕所") || containsStr(prompt, "卫生间")) {
        pushUniqueStr(c.preferCategories, "洗手间");
    }

    // 10) 若站点已确定，扫描该站点所有 POI 名称作为必访点候选
    if (c.siteIndex >= 0) {
        DirectedGraph g;
        ArrayList<PoiInfo> pois;
        if (Dataset::buildSite(c.siteIndex, &g, &pois)) {
            for (int i = 0; i < pois.size(); ++i) {
                const std::string& pName = pois[i].name;
                if (pName.size() >= 6 && containsStr(prompt, pName)) {
                    if (pName != c.startKeyword) {
                        pushUniqueStr(c.mustVisitKeywords, pName);
                    }
                }
            }
        }
    }
    return c;
}

AgentPlanResult ItineraryAgent::solve(const ItineraryConstraints& constraints) {
    ItineraryConstraints c = constraints;
    if (c.siteIndex < 0 && !c.siteKeyword.empty()) {
        c.siteIndex = resolveSiteIndex(c.siteKeyword);
    }
    if (c.siteIndex < 0) {
        AgentPlanResult bad;
        bad.ok = false;
        bad.error = "未能识别目标景区/校园，请指定系统内站点（例如：西湖、黄山、颐和园、北京邮电大学、清华大学）。";
        bad.constraints = c;
        return bad;
    }

    RouteService service;
    if (!service.selectSite(c.siteIndex)) {
        AgentPlanResult bad;
        bad.ok = false;
        bad.error = "目标站点路网构建失败。";
        bad.constraints = c;
        return bad;
    }
    return solveOnService(service, c);
}

AgentPlanResult ItineraryAgent::solveOnService(const RouteService& service,
                                               const ItineraryConstraints& constraints) {
    AgentPlanResult out;
    out.constraints = constraints;
    out.site = service.site();

    const DirectedGraph& graph = service.graph();
    const ArrayList<PoiInfo>& pois = service.pois();
    if (graph.nodeCount() <= 1 || pois.empty()) {
        out.ok = false;
        out.error = "当前站点路网或 POI 数据为空，无法求解行程。";
        return out;
    }

    // 1) 确定起点节点
    NodeId startNode = kInvalidNode;
    int startPoiIdx = -1;
    if (!constraints.startKeyword.empty() &&
        matchPoiByKeyword(pois, constraints.startKeyword, &startPoiIdx)) {
        startNode = pois[startPoiIdx].nodeId;
    }
    if (startNode == kInvalidNode) {
        // 默认优先景区“游客中心/主入口牌坊”或校园“主教学楼/行政楼”
        const char* defaults[] = {"游客中心", "主入口牌坊", "主教学楼", "行政楼", "第一教学楼"};
        for (size_t d = 0; d < sizeof(defaults) / sizeof(defaults[0]); ++d) {
            if (matchPoiByKeyword(pois, defaults[d], &startPoiIdx)) {
                startNode = pois[startPoiIdx].nodeId;
                break;
            }
        }
    }
    if (startNode == kInvalidNode) {
        startNode = pois[0].nodeId;
    }
    out.startNode = startNode;

    const double departSec = clampDouble(constraints.departHour, 5.0, 22.5) * 3600.0;
    const double budgetSec = clampDouble(constraints.budgetMinutes, 20.0, 600.0) * 60.0;
    const double baseStay = (constraints.budgetMinutes <= 90.0) ? 600.0 : 900.0;
    const double mustStay = (constraints.budgetMinutes <= 90.0) ? 720.0 : 1080.0;
    const double mealStay = (constraints.budgetMinutes <= 90.0) ? 900.0 : 1500.0;

    // 2) 构建候选池（最多 10 个，确保 BranchAndBound 毫秒级收敛）
    constexpr int kMaxPool = 10;
    ArrayList<ItineraryCandidate> pool;

    // 2.1 必访关键词匹配
    for (int i = 0; i < constraints.mustVisitKeywords.size() && pool.size() < kMaxPool; ++i) {
        int idx = -1;
        if (!matchPoiByKeyword(pois, constraints.mustVisitKeywords[i], &idx)) continue;
        const NodeId nid = pois[idx].nodeId;
        if (nid == startNode || containsNodeId(pool, nid)) continue;

        ItineraryCandidate cand;
        cand.nodeId = nid;
        cand.reward = 100.0 + pois[idx].rating * 5.0;
        cand.staySeconds = mustStay;
        cand.openClockSeconds = 0.0;
        cand.closeClockSeconds = 24.0 * 3600.0;
        cand.mandatory = true;
        cand.isMeal = false;
        pool.pushBack(cand);
    }

    // 2.2 用餐点候选（如需要）
    if (constraints.includeMeal && pool.size() < kMaxPool) {
        int bestMealIdx = -1;
        for (int i = 0; i < pois.size(); ++i) {
            if (pois[i].nodeId == startNode || containsNodeId(pool, pois[i].nodeId)) continue;
            if (pois[i].category == "饭店" || pois[i].category == "食堂") {
                if (bestMealIdx < 0 || pois[i].rating > pois[bestMealIdx].rating) {
                    bestMealIdx = i;
                }
            }
        }
        if (bestMealIdx >= 0) {
            ItineraryCandidate meal;
            meal.nodeId = pois[bestMealIdx].nodeId;
            meal.reward = 85.0 + pois[bestMealIdx].rating * 5.0;
            meal.staySeconds = mealStay;
            meal.mandatory = true;
            meal.isMeal = true;

            const double winStart = constraints.mealWindowStartHour * 3600.0;
            const double winEnd = constraints.mealWindowEndHour * 3600.0;
            if (winEnd >= departSec + 600.0 && winStart <= departSec + budgetSec - mealStay) {
                meal.openClockSeconds = (winStart > departSec) ? winStart : departSec;
                meal.closeClockSeconds = winEnd;
            } else {
                // 动态放在当前行程时间段的中部，避免因用户下午才出发导致午餐窗无解
                meal.openClockSeconds = departSec + budgetSec * 0.2;
                meal.closeClockSeconds = departSec + budgetSec * 0.85;
            }
            pool.pushBack(meal);
        }
    }

    // 2.3 偏好类别与高分/高热度 POI 填充（手写排序，不用 std::sort）
    ArrayList<int> scoredIndices;
    ArrayList<double> scoredValues;
    for (int i = 0; i < pois.size(); ++i) {
        if (pois[i].nodeId == startNode || containsNodeId(pool, pois[i].nodeId)) continue;
        double score = pois[i].rating * 10.0 + pois[i].heat * 0.002;
        if (pois[i].kind == NodeKind::Attraction || pois[i].kind == NodeKind::Library) {
            score += 8.0;
        }
        for (int c = 0; c < constraints.preferCategories.size(); ++c) {
            if (containsStr(pois[i].category, constraints.preferCategories[c]) ||
                containsStr(pois[i].name, constraints.preferCategories[c])) {
                score += 22.0;
                break;
            }
        }
        scoredIndices.pushBack(i);
        scoredValues.pushBack(score);
    }

    // 插入排序（降序）
    for (int i = 1; i < scoredIndices.size(); ++i) {
        const int idxKey = scoredIndices[i];
        const double valKey = scoredValues[i];
        int j = i - 1;
        while (j >= 0 && scoredValues[j] < valKey) {
            scoredIndices[j + 1] = scoredIndices[j];
            scoredValues[j + 1] = scoredValues[j];
            --j;
        }
        scoredIndices[j + 1] = idxKey;
        scoredValues[j + 1] = valKey;
    }

    for (int i = 0; i < scoredIndices.size() && pool.size() < kMaxPool; ++i) {
        const PoiInfo& p = pois[scoredIndices[i]];
        if (containsNodeId(pool, p.nodeId)) continue;
        ItineraryCandidate cand;
        cand.nodeId = p.nodeId;
        cand.reward = 15.0 + p.rating * 6.0;
        cand.staySeconds = baseStay;
        cand.openClockSeconds = 0.0;
        cand.closeClockSeconds = 24.0 * 3600.0;
        cand.mandatory = false;
        cand.isMeal = false;
        pool.pushBack(cand);
    }

    if (pool.empty()) {
        out.ok = false;
        out.error = "当前站点未找到可供规划的候选地点。";
        return out;
    }

    // 3) 构造求解器并运行双算法对比
    ItineraryPlanner planner(&graph);
    planner.setProfile(service.profile());
    planner.setMetric(constraints.metric);
    planner.setFastMode(service.fastMode());
    planner.setModeMask(constraints.metric == Metric::MultimodalTime
                            ? service.allowedModes()
                            : static_cast<uint8_t>(kModeWalk));
    planner.setDepartClock(departSec);
    planner.setBudgetSeconds(budgetSec);
    planner.setReturnToStart(constraints.returnToStart);
    planner.setMaxStops(constraints.maxStops > 0 ? constraints.maxStops : 6);
    planner.setNodeLimit(400000);

    if (!planner.prepare(startNode, pool)) {
        out.ok = false;
        out.error = "路网时间矩阵预计算失败。";
        return out;
    }

    out.bnbResult = planner.solve(ItineraryAlgorithm::BranchAndBound);
    out.greedyResult = planner.solve(ItineraryAlgorithm::GreedyInsert2Opt);

    // 优先选择覆盖必访最多、得分最高者
    bool useBnb = false;
    if (out.bnbResult.ok && !out.greedyResult.ok) {
        useBnb = true;
    } else if (out.bnbResult.ok && out.greedyResult.ok) {
        if (out.bnbResult.mandatoryCovered > out.greedyResult.mandatoryCovered) {
            useBnb = true;
        } else if (out.bnbResult.mandatoryCovered == out.greedyResult.mandatoryCovered &&
                   out.bnbResult.totalReward >= out.greedyResult.totalReward - 1e-6) {
            useBnb = true;
        }
    }

    if (useBnb) {
        out.primary = out.bnbResult;
        out.chosenAlgorithmName = itineraryAlgorithmName(ItineraryAlgorithm::BranchAndBound);
    } else if (out.greedyResult.ok) {
        out.primary = out.greedyResult;
        out.chosenAlgorithmName = itineraryAlgorithmName(ItineraryAlgorithm::GreedyInsert2Opt);
    } else {
        out.ok = false;
        out.error = "在当前时间预算内未能找到可达的可行行程，请尝试放宽时间预算或改用混合交通。";
        return out;
    }

    // 4) 回填节点名称、类别与纯途经点列表
    for (int i = 0; i < out.primary.stops.size(); ++i) {
        const NodeId nid = out.primary.stops[i].nodeId;
        std::string name = graph.node(nid).name;
        std::string cat = nodeKindName(graph.node(nid).kind);
        for (int p = 0; p < pois.size(); ++p) {
            if (pois[p].nodeId == nid) {
                name = pois[p].name;
                cat = pois[p].category;
                break;
            }
        }
        out.stopNames.pushBack(name);
        out.stopCategories.pushBack(cat);
        if (out.primary.stops[i].candidateIndex >= 0) {
            out.waypointNodes.pushBack(nid);
        }
    }

    out.ok = true;
    return out;
}

AgentPlanResult ItineraryAgent::planFromPrompt(const std::string& prompt) {
    const ItineraryConstraints c = parseConstraintsFromPrompt(prompt);
    return solve(c);
}

std::string ItineraryAgent::buildAgentSchemaPromptHint() {
    return std::string(
        "\n【可执行行程 Agent 协议】\n"
        "当用户提出包含时长、出发时间、必访点或交通偏好的行程规划请求时：\n"
        "1. 先用 2~4 句简洁中文给出游览风格建议（不要自行编造分钟级通勤耗时，精确时刻表会由本地 C++ 路网引擎自动计算并附加在回复下方）；\n"
        "2. 在回复末尾必须附加一个 ```agent_plan 代码块，格式严格如下（只输出合法 JSON，不要写注释）：\n"
        "```agent_plan\n"
        "{\n"
        "  \"site\": \"系统内站点名，如 西湖 / 黄山 / 颐和园 / 北京邮电大学 / 清华大学\",\n"
        "  \"start\": \"出发点关键词，不确定可留空字符串\",\n"
        "  \"depart_hour\": 9.0,\n"
        "  \"budget_minutes\": 150,\n"
        "  \"mode\": \"multimodal\",\n"
        "  \"avoid_peak\": true,\n"
        "  \"return_to_start\": true,\n"
        "  \"include_meal\": false,\n"
        "  \"max_stops\": 6,\n"
        "  \"must_visit\": [],\n"
        "  \"prefer_categories\": []\n"
        "}\n"
        "```\n"
        "其中 mode 仅限 \"multimodal\"（混合交通最快）/ \"walk\"（纯步行）/ \"distance\"（最短距离）。\n");
}

std::string ItineraryAgent::buildSiteLandmarkPromptHint(int siteIndex, int maxItems) {
    if (siteIndex < 0 || siteIndex >= Dataset::siteCount() || maxItems <= 0) return std::string();
    DirectedGraph g;
    ArrayList<PoiInfo> pois;
    if (!Dataset::buildSite(siteIndex, &g, &pois)) return std::string();

    const SiteInfo info = Dataset::siteInfo(siteIndex);
    std::string hint = "目标站点「" + info.name + "（" + info.region + "）」内置真实可调度节点：";
    const int n = (pois.size() < maxItems) ? pois.size() : maxItems;
    for (int i = 0; i < n; ++i) {
        if (i > 0) hint += "、";
        hint += pois[i].name;
    }
    hint += "\n";
    return hint;
}

std::string ItineraryAgent::formatMarkdownReport(const AgentPlanResult& plan) {
    if (!plan.ok) {
        return std::string("### 行程 Agent 求解失败\n") + plan.error;
    }

    std::string md;
    char line[512];

    md += "### 可执行行程单 · " + plan.site.name + "（" + plan.site.region + "）\n";
    std::snprintf(line, sizeof(line),
                  "- **约束来源**：`%s` ｜ **策略**：%s ｜ **预算**：%.0f 分钟 ｜ **采用引擎**：%s\n",
                  plan.constraints.parseSource.c_str(),
                  metricFriendlyLabel(plan.constraints.metric, plan.site.kind).c_str(),
                  plan.constraints.budgetMinutes,
                  plan.chosenAlgorithmName.c_str());
    md += line;

    std::snprintf(line, sizeof(line),
                  "- **路网总览**：共停靠 **%d 个地点** ｜ 总距离 **%s** ｜ 路程 **%s** ｜ 停留 **%s** ｜ 总耗时 **%s**（预算利用率 %.0f%%）\n\n",
                  plan.waypointNodes.size(),
                  formatDistance(plan.primary.totalDistance).c_str(),
                  formatDurationMin(plan.primary.totalTravelSeconds).c_str(),
                  formatDurationMin(plan.primary.totalStaySeconds).c_str(),
                  formatDurationMin(plan.primary.totalElapsedSeconds).c_str(),
                  (plan.constraints.budgetMinutes > 0.0)
                      ? (plan.primary.totalElapsedSeconds / (plan.constraints.budgetMinutes * 60.0) * 100.0)
                      : 0.0);
    md += line;

    md += "### 逐站精确时刻表（本地有向图实算 · 零幻觉）\n";
    for (int i = 0; i < plan.primary.stops.size(); ++i) {
        const ItineraryStopSchedule& st = plan.primary.stops[i];
        const std::string& name = (i < plan.stopNames.size()) ? plan.stopNames[i] : std::string("站点");
        const std::string& cat = (i < plan.stopCategories.size()) ? plan.stopCategories[i] : std::string("");

        if (i == 0) {
            std::snprintf(line, sizeof(line), "- **`%s` 出发** · **%s**（起点 · %s）\n",
                          formatClock(st.departClockSeconds).c_str(),
                          name.c_str(), cat.c_str());
        } else if (st.candidateIndex < 0) {
            std::snprintf(line, sizeof(line),
                          "- **`%s` 返回** · **%s**（终点闭环 · 本段 %s / %s / %s）\n",
                          formatClock(st.arriveClockSeconds).c_str(),
                          name.c_str(),
                          modeName(st.primaryMode),
                          formatDistance(st.legDistance).c_str(),
                          formatDurationMin(st.legTravelSeconds).c_str());
        } else {
            const char* tag = st.isMeal ? " · 用餐" : (st.mandatory ? " · 必访" : "");
            std::string waitHint;
            if (st.waitSeconds >= 60.0) {
                waitHint = "，等窗 " + formatDurationMin(st.waitSeconds);
            }
            std::snprintf(line, sizeof(line),
                          "- **`%s – %s`** · **%s**（%s%s · 上段 %s / %s / %s · 停留 %s%s）\n",
                          formatClock(st.arriveClockSeconds).c_str(),
                          formatClock(st.departClockSeconds).c_str(),
                          name.c_str(), cat.c_str(), tag,
                          modeName(st.primaryMode),
                          formatDistance(st.legDistance).c_str(),
                          formatDurationMin(st.legTravelSeconds).c_str(),
                          formatDurationMin(st.staySeconds).c_str(),
                          waitHint.c_str());
        }
        md += line;
    }

    md += "\n### 算法核验与性能对比\n";
    if (plan.bnbResult.ok) {
        std::snprintf(line, sizeof(line),
                      "- **分支限界（OPTW 精确解）**：得分 `%.1f` ｜ 必访 `%d/%d` ｜ 探索 `%lld` 节点（剪枝 `%lld`）｜ 耗时 **`%.1f μs`**%s\n",
                      plan.bnbResult.totalReward,
                      plan.bnbResult.mandatoryCovered, plan.bnbResult.mandatoryTotal,
                      plan.bnbResult.explored, plan.bnbResult.pruned,
                      plan.bnbResult.micros,
                      plan.bnbResult.optimal ? "（已确认全局最优）" : "（达搜索上限）");
        md += line;
    }
    if (plan.greedyResult.ok) {
        std::snprintf(line, sizeof(line),
                      "- **贪心插入 + 非对称 2-opt**：得分 `%.1f` ｜ 必访 `%d/%d` ｜ 评估 `%lld` 次 ｜ 耗时 **`%.1f μs`**\n",
                      plan.greedyResult.totalReward,
                      plan.greedyResult.mandatoryCovered, plan.greedyResult.mandatoryTotal,
                      plan.greedyResult.explored,
                      plan.greedyResult.micros);
        md += line;
    }
    return md;
}

}  // namespace ts
