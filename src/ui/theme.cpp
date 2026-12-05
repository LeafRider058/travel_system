// src/ui/theme.cpp
#include "theme.h"

#include "map_style.h"

#include <QApplication>
#include <QEvent>
#include <QRegularExpression>
#include <QSet>
#include <QStyleHints>

namespace travel::ui {

namespace {

// 挂到 GradientPanel 上的登记钩子（见 app_theme.h 里的 theme_hook）
void markDarkScopeHook(QWidget* w) { ThemeManager::instance().markDarkScope(w); }

// ---------------------------------------------------------------------------
// 颜色角色
//
// 换算的第一原则：**看属性名，不看色值**。
// 同一个 #FFFFFF 出现在 color 上是「深底白字」，出现在 background 上是「白卡片」，
// 两者在深色模式下的正确结果完全相反，所以必须先判定角色再决定换成什么。
// ---------------------------------------------------------------------------
enum class Role {
    kText,     // 前景文字
    kSurface,  // 背景 / 卡片 / 面板
    kBorder,   // 描边 / 分隔线
    kStop,     // 渐变色标：很浅的是「淡底渐变」要压暗，饱和的是品牌渐变要保留
    kKeep,     // 不动（品牌实底、未知属性）
};

Role roleForProperty(const QString& prop) {
    if (prop == QLatin1String("color") || prop == QLatin1String("selection-color")) {
        return Role::kText;
    }
    if (prop == QLatin1String("background") || prop == QLatin1String("background-color") ||
        prop == QLatin1String("alternate-background-color") ||
        prop == QLatin1String("selection-background-color") ||
        prop == QLatin1String("gridline-color") ||
        // HTML 的老式背景属性（QTextBrowser 富文本里很常见）
        prop == QLatin1String("bgcolor")) {
        return Role::kSurface;
    }
    if (prop.startsWith(QLatin1String("border")) || prop.startsWith(QLatin1String("outline"))) {
        return Role::kBorder;
    }
    // 渐变色标写作 stop:0 #2A5BF7。必须单独给一个角色：
    // 品牌渐变（按钮 / 进度条）要原样保留，而「淡底渐变」
    // （如 #eff6ff → #f0fdf4 的浅色卡片）必须跟着背景一起压暗。
    if (prop == QLatin1String("stop")) {
        return Role::kStop;
    }
    return Role::kKeep;
}

// 从 pos 往前找最近一个「属性:」的名称。
// QSS 一条声明的形态是 `prop: value;`，所以先回退到最近的分隔符
// （; { }），再在这一段里找最后一个冒号，冒号前面那段就是属性名。
//
// 注意必须跨越 ';' '{' '}' 回退：渐变里的色标写作 `stop:0 #2A5BF7`，
// 若按「最近一个冒号」取属性名会得到 stop（正确），但若不跨分隔符回退，
// 就会把上一条声明的冒号也拖进来，取到错误的名字。
QString propertyBefore(const QString& qss, int pos) {
    int segStart = 0;
    for (int i = pos - 1; i >= 0; --i) {
        const QChar c = qss.at(i);
        // 只认 QSS 的 ; { }。HTML 内联样式（style='color:#334155'）不需要额外规则：
        // 冒号本身就能定位属性名。反而不能把引号当分隔符——
        // <td bgcolor='#f8fafc'> 的等号在引号之前，按引号截断就只剩空串，
        // 属性名丢了，颜色会被当成「不换算」。
        if (c == QLatin1Char(';') || c == QLatin1Char('{') || c == QLatin1Char('}')) {
            segStart = i + 1;
            break;
        }
    }
    const QString seg = qss.mid(segStart, pos - segStart);
    // 属性与值之间：QSS 用冒号，HTML 老属性用等号（<td bgcolor="#ffffff">）
    int colon = seg.lastIndexOf(QLatin1Char(':'));
    const int eq = seg.lastIndexOf(QLatin1Char('='));
    if (eq > colon) colon = eq;
    if (colon < 0) return QString();
    int begin = colon;
    while (begin > 0) {
        const QChar c = seg.at(begin - 1);
        if (c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_')) {
            --begin;
        } else {
            break;
        }
    }
    return seg.mid(begin, colon - begin).toLower();
}

// ---------------------------------------------------------------------------
// 深色调色板
//
// 不是简单地「亮度取反」，而是按角色给不同的目标色域：
//   文字  → 浅色但不能刺眼（最高到 #E6EDF9，不是纯白）
//   表面  → 深蓝灰底（不是纯黑，保留一点「深海」的色相）
//   描边  → 比表面亮一档，卡片才有轮廓
// ---------------------------------------------------------------------------
namespace pal {
constexpr const char* kCanvas = "#0D1420";   // 画布（最深的底）
constexpr const char* kSurface = "#151D2C";  // 卡片
constexpr const char* kSunken = "#1B2537";   // 表头 / 内嵌块
constexpr const char* kHair = "#263145";     // 描边
constexpr const char* kHairStrong = "#303D54";
}  // namespace pal

// ---------------------------------------------------------------------------
// 映射表
//
// 表里显式列出的颜色是「人工校准过、结果必须精确」的那些：
//   · 页面主色（品牌蓝 / 青 / 薄荷 / 砂金 / 紫 / 玫红）
//   · 文字灰阶四级
//   · 卡片、表头、描边、表头渐变
// 表里没有的，走下面的 HSL 兜底规则自动推导——这样以后新增颜色不用回头改表。
//
// role：t = 文字，s = 表面（背景），b = 描边
// ---------------------------------------------------------------------------
struct MapEntry {
    const char* role;
    const char* from;
    const char* to;
};

// 浅色模式：把刺眼的纯白压成近白、把画布压成灰蓝、把纯黑文字压成深蓝灰。
// 目标很克制——只是「不那么刺眼」，不是重新配色。
const MapEntry kLightMap[] = {
    // ---- 文字：从纯黑往「深蓝灰」挪一点，减少黑白对撞 ----
    {"t", "#0F172A", "#152238"},
    {"t", "#0B1729", "#152238"},
    {"t", "#1E293B", "#233149"},
    {"t", "#334155", "#3B4D69"},
    {"t", "#475569", "#4E6180"},
    {"t", "#64748B", "#687A9A"},
    {"t", "#94A3B8", "#96A6BC"},
    {"t", "#7E93AE", "#8497B0"},
    // ---- 表面：纯白 → 近白；浅灰 → 更明确的灰蓝 ----
    {"s", "#FFFFFF", "#F6F9FD"},
    {"s", "#F8FAFC", "#F2F6FC"},
    {"s", "#F1F5F9", "#EFF3FA"},
    {"s", "#F4F7FB", "#EBF0F8"},
    {"s", "#F5F8FD", "#EBF0F8"},
    {"s", "#F7F9FE", "#F2F6FC"},
    {"s", "#FBFCFE", "#F6F9FD"},
    {"s", "#FBFDFF", "#F6F9FD"},
    {"s", "#F8FBFF", "#F4F8FD"},
    {"s", "#F6F8FC", "#F0F4FB"},
    {"s", "#E8EEF8", "#E3EAF6"},
    {"s", "#EDF2FB", "#E8EEF9"},
    {"s", "#E0E9FA", "#DCE6F7"},
    {"s", "#E2E9F4", "#DDE5F2"},
    {"s", "#E2EAFF", "#DEE6FB"},
    {"s", "#CFDAEB", "#CBD6E7"},
    {"s", "#A9BBD6", "#A4B6D1"},
    {"s", "#E4EAF4", "#E0E7F1"},
    // ---- 描边：略微提亮，与新的近白卡片配套 ----
    {"b", "#E2E8F0", "#E1E8F2"},
    {"b", "#CBD5E1", "#D3DCE9"},
    {"b", "#B9C8DE", "#BCC9DC"},
};

// 深色模式：表里的「from」既包含源码里写死的老色值，也包含换过之后的浅色 token，
// 因为控件可能在浅色 token 下构造、也可能在深色下重新构造，两种都要覆盖到。
const MapEntry kDarkMap[] = {
    // ---- 文字 ----
    {"t", "#FFFFFF", "#FFFFFF"},  // 深底上的白字保持白（按钮、玻璃卡片上的文字）
    {"t", "#0F172A", "#E6EDF9"},
    {"t", "#0B1729", "#E6EDF9"},
    {"t", "#152238", "#E6EDF9"},
    {"t", "#1E293B", "#D8E1EF"},
    {"t", "#233149", "#D8E1EF"},
    {"t", "#334155", "#C2CFDF"},
    {"t", "#3B4D69", "#C2CFDF"},
    {"t", "#475569", "#A6B4C9"},
    {"t", "#4E6180", "#A6B4C9"},
    {"t", "#64748B", "#8B9CB4"},
    {"t", "#687A9A", "#8B9CB4"},
    {"t", "#94A3B8", "#74869E"},
    {"t", "#96A6BC", "#74869E"},
    {"t", "#7E93AE", "#7D90AA"},
    {"t", "#8497B0", "#7D90AA"},
    {"t", "#1D4ED8", "#7C9EFF"},
    {"t", "#2563EB", "#7C9EFF"},
    {"t", "#2A5BF7", "#7C9EFF"},
    {"t", "#1E3A8A", "#9AB3FF"},
    {"t", "#1B41D6", "#9AB3FF"},
    {"t", "#4B78FF", "#93B0FF"},
    {"t", "#059669", "#34D399"},
    {"t", "#047857", "#34D399"},
    {"t", "#10B981", "#34D399"},
    {"t", "#0E9F6E", "#2EC48C"},
    {"t", "#DC2626", "#F87171"},
    {"t", "#B91C1C", "#F87171"},
    {"t", "#EF4444", "#F87171"},
    {"t", "#D97706", "#F0A83A"},
    {"t", "#B45309", "#F0A83A"},
    {"t", "#F59E0B", "#F0A83A"},
    {"t", "#E08A0B", "#F0A83A"},
    {"t", "#9A3412", "#FB923C"},
    {"t", "#7C3AED", "#A78BFA"},
    {"t", "#0369A1", "#56B6E6"},
    {"t", "#0284C7", "#56B6E6"},
    {"t", "#0EA5E9", "#56B6E6"},
    {"t", "#0BA5C7", "#45C6E0"},
    {"t", "#166534", "#4ADE80"},
    // ---- 表面 ----
    {"s", "#FFFFFF", "#151D2C"},
    {"s", "#F9FBFE", "#151D2C"},
    {"s", "#F6F9FD", "#151D2C"},
    {"s", "#F8FAFC", "#1B2537"},
    {"s", "#F2F6FC", "#1B2537"},
    {"s", "#F1F5F9", "#18212F"},
    {"s", "#EFF3FA", "#18212F"},
    {"s", "#F4F7FB", "#0D1420"},
    {"s", "#F5F8FD", "#0D1420"},
    {"s", "#EBF0F8", "#0D1420"},
    {"s", "#F7F9FE", "#1B2537"},
    {"s", "#FBFCFE", "#1B2537"},
    {"s", "#F6F9FD", "#1B2537"},
    {"s", "#FBFDFF", "#1B2537"},
    {"s", "#F8FBFF", "#151D2C"},
    {"s", "#EFF6FF", "#16233F"},
    {"s", "#DBEAFE", "#16294A"},
    {"s", "#ECFDF5", "#0F2A21"},
    {"s", "#D1FAE5", "#123328"},
    {"s", "#E0F2FE", "#0D2734"},
    {"s", "#DCFCE7", "#113123"},
    {"s", "#F5F3FF", "#221C3A"},
    {"s", "#EDF2FF", "#16233F"},
    {"s", "#E9F8F2", "#0F2A21"},
    {"s", "#FEF6E6", "#33280F"},
    {"s", "#F5EEFE", "#221C3A"},
    {"s", "#FDEDED", "#341A1A"},
    {"s", "#E8EEF8", "#1B2537"},
    {"s", "#E3EAF6", "#1B2537"},
    {"s", "#EDF2FB", "#1E2941"},
    {"s", "#E8EEF9", "#1E2941"},
    {"s", "#E0E9FA", "#26324F"},
    {"s", "#DCE6F7", "#26324F"},
    {"s", "#E2E9F4", "#1B2537"},
    {"s", "#DDE5F2", "#1B2537"},
    {"s", "#E2EAFF", "#26324F"},
    {"s", "#DEE6FB", "#26324F"},
    {"s", "#CFDAEB", "#3B4763"},
    {"s", "#CBD6E7", "#3B4763"},
    {"s", "#A9BBD6", "#4B597A"},
    {"s", "#A4B6D1", "#4B597A"},
    {"s", "#E4EAF4", "#1F2839"},
    {"s", "#E0E7F1", "#1F2839"},
    {"s", "#050810", "#0A0F1A"},
    {"s", "#0F172A", "#131A28"},
    {"s", "#C7D8FF", "#2B3E68"},
    // ---- 描边 ----
    {"b", "#E2E8F0", "#263145"},
    {"b", "#E1E8F2", "#263145"},
    {"b", "#D0DBEA", "#303D54"},
    {"b", "#CBD5E1", "#2F3B52"},
    {"b", "#D3DCE9", "#2F3B52"},
    {"b", "#BFDBFE", "#2B3E68"},
    {"b", "#93C5FD", "#35507F"},
    {"b", "#C4D5F4", "#2E3E68"},
    {"b", "#C9D8F3", "#2E3E68"},
    {"b", "#B9C8DE", "#34415B"},
    {"b", "#BCC9DC", "#34415B"},
    {"b", "#A9BCDA", "#3A4A66"},
    {"b", "#C2D2F6", "#2E3E68"},
    {"b", "#6EE7B7", "#1F5540"},
    {"b", "#A7F3D0", "#1F5540"},
    {"b", "#7DD3FC", "#1E4A63"},
    {"b", "#DBEAFE", "#2B3E68"},
    {"b", "#D1FAE5", "#1F5540"},
};

// 查表用的哈希：key = 角色 + '|' + 大写 hex
QHash<QString, QString> buildLookup(const MapEntry* entries, int count) {
    QHash<QString, QString> table;
    table.reserve(count * 2);
    for (int i = 0; i < count; ++i) {
        const QString from = QString::fromUtf8(entries[i].from).toUpper();
        const QString to = QString::fromUtf8(entries[i].to).toUpper();
        table.insert(QString::fromLatin1(entries[i].role) + QLatin1Char('|') + from, to);
    }
    return table;
}

const QHash<QString, QString>& lightLookup() {
    static const QHash<QString, QString> table =
        buildLookup(kLightMap, static_cast<int>(sizeof(kLightMap) / sizeof(kLightMap[0])));
    return table;
}

const QHash<QString, QString>& darkLookup() {
    static const QHash<QString, QString> table =
        buildLookup(kDarkMap, static_cast<int>(sizeof(kDarkMap) / sizeof(kDarkMap[0])));
    return table;
}

// ---------------------------------------------------------------------------
// 幂等守卫
//
// 换算必须是幂等的：换过一次的样式再换一次，结果不能变。
// 否则只要某处样式被换算两遍，颜色就会一路漂走。
//
// 表里的映射只保证「浅色输入 → 深色输出」，并不保证输出值再被送进来时
// 会被认出来——例如 #0F172A 换算成 #E6EDF9，#E6EDF9 不在表里，
// 第二次就会掉进 HSL 兜底，被当成品牌色再提亮一次。
//
// 所以这里把所有「输出值」收成一个守卫集合：只要颜色已经是本模式的产物，
// 就原样保留，不管它出现在什么属性上。
//
// 必须减去「同时也是某个输入」的值：#FFFFFF 既是深底白字的输出，
// 又是白卡片的输入，守卫若把它算进去，深色模式下白卡片就不会被压暗了。
// ---------------------------------------------------------------------------
QSet<QString> buildGuard(const MapEntry* entries, int count) {
    QSet<QString> froms;
    QSet<QString> tos;
    for (int i = 0; i < count; ++i) {
        froms.insert(QString::fromUtf8(entries[i].from).toUpper());
        tos.insert(QString::fromUtf8(entries[i].to).toUpper());
    }
    return tos - froms;
}

const QSet<QString>& lightGuard() {
    static const QSet<QString> set =
        buildGuard(kLightMap, static_cast<int>(sizeof(kLightMap) / sizeof(kLightMap[0])));
    return set;
}

const QSet<QString>& darkGuard() {
    static const QSet<QString> set =
        buildGuard(kDarkMap, static_cast<int>(sizeof(kDarkMap) / sizeof(kDarkMap[0])));
    return set;
}

QString rolePrefix(Role role) {
    switch (role) {
        case Role::kText: return QStringLiteral("t|");
        case Role::kSurface: return QStringLiteral("s|");
        case Role::kBorder: return QStringLiteral("b|");
        case Role::kStop: return QStringLiteral("p|");
        case Role::kKeep: return QStringLiteral("k|");
    }
    return QStringLiteral("k|");
}

// ---------------------------------------------------------------------------
// HSL 兜底：表里没列出的颜色，按角色自动推导。
//
// 兜底规则刻意做成「幂等」——同样的输入永远得到同样的输出，
// 这样即使某个控件的样式被反复换算，也不会越换越偏。
//
// 注意饱和度必须自己算：QColor::saturationF() 给的是 **HSV** 饱和度，
// 而 QColor::lightnessF() 给的是 **HSL** 明度，两者混用会出大问题——
// #151D2C 这种深色中性色的 HSV 饱和度有 0.52，会被误判成「品牌色」，
// 换算两次就会漂成另一种蓝。下面的 hslSaturation() 才是 HSL 的那个。
// ---------------------------------------------------------------------------
qreal hslSaturation(const QColor& c) {
    const qreal r = c.redF();
    const qreal g = c.greenF();
    const qreal b = c.blueF();
    const qreal mx = qMax(r, qMax(g, b));
    const qreal mn = qMin(r, qMin(g, b));
    if (mx <= mn) return 0.0;
    const qreal l = (mx + mn) / 2.0;
    return l > 0.5 ? (mx - mn) / (2.0 - mx - mn) : (mx - mn) / (mx + mn);
}

QColor fallbackText(const QColor& c) {
    const qreal h = c.hueF();
    const qreal s = hslSaturation(c);
    const qreal l = c.lightnessF();
    if (s >= 0.42) {
        // 品牌色：提亮到固定档位（幂等），保住品牌识别度
        return QColor::fromHslF(h, qMin(s, 0.80), 0.76);
    }
    if (l >= 0.80) return c;  // 本来就浅，深底上直接可用
    if (l >= 0.62) return QColor::fromHslF(h, qMin(s, 0.30), 0.74);
    if (l >= 0.45) return QColor::fromHslF(h, qMin(s, 0.30), 0.80);
    if (l >= 0.30) return QColor::fromHslF(h, qMin(s, 0.30), 0.85);
    return QColor::fromHslF(h, qMin(s, 0.30), 0.90);
}

QColor fallbackSurface(const QColor& c) {
    const qreal h = c.hueF();
    const qreal s = hslSaturation(c);
    const qreal l = c.lightnessF();
    if (s >= 0.42) {
        // 品牌淡底：转成同色相的深色调
        return QColor::fromHslF(h, qMin(s * 0.55, 0.42), 0.16);
    }
    if (l >= 0.90) return QColor(QString::fromUtf8(pal::kSurface));
    if (l >= 0.78) return QColor(QString::fromUtf8(pal::kSunken));
    if (l >= 0.62) return QColor(QString::fromUtf8(pal::kSurface));
    return c;  // 本来就是深色（深色卡片上的底），保持
}

QColor fallbackBorder(const QColor& c) {
    const qreal h = c.hueF();
    const qreal s = hslSaturation(c);
    const qreal l = c.lightnessF();
    if (s >= 0.42) return c;  // 品牌描边保持
    if (l >= 0.86) return QColor(QString::fromUtf8(pal::kHair));
    if (l >= 0.62) return QColor(QString::fromUtf8(pal::kHairStrong));
    return c;
}

// 浅色模式的兜底：只压纯白，其它一律不动
QColor fallbackLightSurface(const QColor& c) {
    if (hslSaturation(c) < 0.10 && c.lightnessF() >= 0.99) {
        return QColor(QString::fromUtf8(bg::kSurface));
    }
    return c;
}

QString toHex(const QColor& c) {
    return c.name(QColor::HexRgb).toUpper();
}

}  // namespace

// ---------------------------------------------------------------------------
// 换算
// ---------------------------------------------------------------------------
QString ThemeManager::rewriteColors(const QString& qss, bool dark) {
    if (qss.isEmpty()) return qss;

    static const QRegularExpression hexRe(QStringLiteral("#([0-9A-Fa-f]{6})\\b"));

    QString out;
    out.reserve(qss.size());
    int last = 0;
    auto it = hexRe.globalMatch(qss);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const int start = m.capturedStart();
        const QString hex = m.captured(0);
        const QColor src(hex);
        if (!src.isValid()) {
            last = m.capturedEnd();
            continue;
        }

        const Role role = roleForProperty(propertyBefore(qss, start));
        const QString upper = hex.toUpper();
        const QString key = rolePrefix(role) + upper;
        QString replacement = upper;

        // 已经是本模式的产物 → 原样保留（幂等守卫优先于一切规则）
        const bool guarded = (dark ? darkGuard() : lightGuard()).contains(upper);
        if (!guarded) {
            switch (role) {
                case Role::kText:
                    if (dark) {
                        replacement = darkLookup().value(key, toHex(fallbackText(src)));
                    } else {
                        replacement = lightLookup().value(key, upper);
                    }
                    break;
                case Role::kSurface:
                    if (dark) {
                        replacement = darkLookup().value(key, toHex(fallbackSurface(src)));
                    } else {
                        replacement = lightLookup().value(key, toHex(fallbackLightSurface(src)));
                    }
                    break;
                case Role::kBorder:
                    if (dark) {
                        replacement = darkLookup().value(key, toHex(fallbackBorder(src)));
                    } else {
                        replacement = lightLookup().value(key, upper);
                    }
                    break;
                case Role::kStop:
                    // 色标按「像不像背景」决定：亮度很高说明是淡底渐变，
                    // 跟着 surface 一起压暗；否则是品牌渐变，原样保留。
                    if (dark && src.lightnessF() >= 0.85) {
                        replacement = darkLookup().value(QStringLiteral("s|") + upper,
                                                         toHex(fallbackSurface(src)));
                    }
                    break;
                case Role::kKeep:
                    break;
            }
        }

        out += qss.mid(last, start - last);
        out += replacement;
        last = m.capturedEnd();
    }
    out += qss.mid(last);
    return out;
}

// ---------------------------------------------------------------------------
// 主题感知的 QApplication
// ---------------------------------------------------------------------------
namespace {

class ThemedApplication : public QApplication {
public:
    ThemedApplication(int& argc, char** argv) : QApplication(argc, argv) {}

    bool notify(QObject* obj, QEvent* event) override {
        if (event != nullptr && !QCoreApplication::closingDown()) {
            switch (event->type()) {
                case QEvent::StyleChange:
                    ThemeManager::instance().onStyleChange(obj);
                    break;
                // StyleChange 拦不全：QApplication 铺了全局样式表之后，
                // 控件级 setStyleSheet 会走 repolish 路径，不一定发 StyleChange
                // （实测 ChatStage / ChatTopBar 就一个事件都没有）。
                // Polish（首次上样式）和 Show（真正上屏）每个控件必经，
                // 在这里补登记，才能覆盖窗口构造期和懒加载的页面。
                case QEvent::Polish:
                case QEvent::Show:
                    ThemeManager::instance().onWidgetAppear(obj);
                    break;
                case QEvent::ThemeChange:
                    ThemeManager::instance().onThemeChange();
                    break;
                default:
                    break;
            }
        }
        return QApplication::notify(obj, event);
    }
};

}  // namespace

QApplication* createThemedApplication(int& argc, char** argv) {
    return new ThemedApplication(argc, argv);
}

// ---------------------------------------------------------------------------
// ThemeManager
// ---------------------------------------------------------------------------
ThemeManager& ThemeManager::instance() {
    static ThemeManager mgr;
    return mgr;
}

ThemeManager::ThemeManager() {
    // 让 GradientPanel 之类的自绘深底控件能自动登记自己
    theme_hook::markDarkScope = &markDarkScopeHook;
}

void ThemeManager::onStyleChange(QObject* obj) {
    // 换算过程中自己触发的 StyleChange 必须放过，否则会无限递归，
    // 也会把「已经换算过的值」错当成开发者写的原始样式记下来。
    if (applying_) return;
    auto* w = qobject_cast<QWidget*>(obj);
    if (w == nullptr || inDarkScope(w)) return;
    const QString current = w->styleSheet();
    if (current.isEmpty()) return;
    // 记录开发者写的原始样式，换算后应用。
    // 这样来回切主题时，永远从原始值出发，不会越换越偏。
    rememberSheet(w, current);
    applySheet(w, current);
}

void ThemeManager::onWidgetAppear(QObject* obj) {
    if (applying_) return;
    auto* w = qobject_cast<QWidget*>(obj);
    if (w == nullptr || inDarkScope(w)) return;
    // 已经登记过就别再覆盖——登记的是「开发者写的原始样式」，
    // 拿换算后的值覆盖它，切回另一主题时就回不去了。
    if (hasSheet(w)) return;
    const QString current = w->styleSheet();
    if (current.isEmpty()) return;
    rememberSheet(w, current);
    applySheet(w, current);
}

void ThemeManager::onThemeChange() {
    if (applying_ || mode_ != ThemeMode::kSystem) return;
    // 系统深浅色变了：「跟随系统」要立刻跟着变
    resolveEffective();
    applyMapSkin();
    refreshGlobal();
    refreshAll();
    emit themeChanged();
}

bool ThemeManager::eventFilter(QObject* obj, QEvent* event) {
    if (event != nullptr && event->type() == QEvent::ThemeChange) {
        onThemeChange();
    }
    return QObject::eventFilter(obj, event);
}

bool ThemeManager::inDarkScope(const QWidget* w) {
    const ThemeManager* mgr = &instance();
    for (const QWidget* p = w; p != nullptr; p = p->parentWidget()) {
        for (const QPointer<QWidget>& scope : mgr->darkScopes_) {
            if (scope.data() == p) return true;
        }
    }
    return false;
}

void ThemeManager::markDarkScope(QWidget* w) {
    if (w == nullptr) return;
    ThemeManager& mgr = instance();
    for (const QPointer<QWidget>& scope : mgr.darkScopes_) {
        if (scope.data() == w) return;
    }
    mgr.darkScopes_.append(QPointer<QWidget>(w));
}

void ThemeManager::rememberSheet(QWidget* w, const QString& original) {
    if (w == nullptr) return;
    sheets_.insert(w, original);
    alive_.insert(w, QPointer<QWidget>(w));
}

QString ThemeManager::sheetOf(QWidget* w) const {
    return sheets_.value(w);
}

bool ThemeManager::hasSheet(QWidget* w) const {
    return sheets_.contains(w) && alive_.value(w).isNull() == false;
}

void ThemeManager::setSheet(QWidget* w, const QString& qss) {
    if (w == nullptr) return;
    ThemeManager& mgr = instance();
    mgr.rememberSheet(w, qss);
    mgr.applySheet(w, qss);
}

void ThemeManager::applySheet(QWidget* w, const QString& original) {
    if (w == nullptr) return;
    // 深色作用域里的控件（侧栏 / Hero / 登录左栏）本来就按深底设计，原样保留。
    const bool dark = isDark() && !inDarkScope(w);
    const bool prev = applying_;
    applying_ = true;
    w->setStyleSheet(rewriteColors(original, dark));
    applying_ = prev;
}

void ThemeManager::resolveEffective() {
    effectiveMode_ = mode_;
    if (mode_ == ThemeMode::kSystem) {
        // 跟随系统：Qt 6.5+ 提供 colorScheme()
        const auto hints = QApplication::styleHints();
        if (hints != nullptr && hints->colorScheme() == Qt::ColorScheme::Dark) {
            effectiveMode_ = ThemeMode::kDark;
        }
    }
}

void ThemeManager::setMode(ThemeMode mode, bool persist) {
    if (mode_ == mode) return;
    mode_ = mode;
    if (persist) AppSettings::setThemeMode(mode);
    resolveEffective();
    applyMapSkin();

    refreshGlobal();
    refreshAll();
    emit themeChanged();
}

void ThemeManager::applyMapSkin() {
    // 地图自绘，不走 QSS，只能靠这个标志把当前主题告诉它
    MapStyle::darkSkin = isDark();
}

void ThemeManager::bootstrap() {
    mode_ = AppSettings::themeMode();
    resolveEffective();
    applyMapSkin();
    refreshGlobal();
    refreshAll();
    emit themeChanged();
}

void ThemeManager::refreshGlobal() {
    if (qApp == nullptr) return;
    // 全局样式表里的 token 永远是浅色值，深色靠换算表对齐——
    // 这样控件在两种模式下构造，烘进 QSS 的都是同一批浅色值，
    // 换算器才认得出来（见 theme.h 里的第 4 条约束）。
    //
    // applying_ 必须在这里全程为真：setStyleSheet 会给所有控件发 StyleChange，
    // 事件过滤器若照单全收，就会把「已经换算过的深色值」当成新的原始样式记下来，
    // 下次切回浅色时就再也回不去了。
    const bool prev = applying_;
    applying_ = true;
    qApp->setStyleSheet(rewriteColors(globalStyleSheet(), isDark()));
    applying_ = prev;
}

void ThemeManager::refreshAll() {
    const bool prev = applying_;
    applying_ = true;

    // 先把已登记的控件按原始样式重放一遍。
    // 控件可能已经销毁（关过窗口、切过页面），靠 alive_ 里的 QPointer 跳过，
    // 不能对野指针调 setStyleSheet；顺手把已死的登记清掉，容器不会无限增长。
    const auto entries = sheets_;
    for (auto it = entries.constBegin(); it != entries.constEnd(); ++it) {
        QWidget* w = it.key();
        if (w == nullptr || alive_.value(w).isNull()) {
            sheets_.remove(w);
            alive_.remove(w);
            continue;
        }
        applySheet(w, it.value());
    }

    // 再兜底扫一遍没有登记过的控件（主题管理器安装前创建的）
    if (qApp != nullptr) {
        const auto widgets = qApp->allWidgets();
        for (QWidget* w : widgets) {
            if (w == nullptr || hasSheet(w)) continue;
            if (inDarkScope(w)) continue;
            const QString current = w->styleSheet();
            if (current.isEmpty()) continue;
            rememberSheet(w, current);
            applySheet(w, current);
        }
    }

    applying_ = prev;
}

}  // namespace travel::ui
