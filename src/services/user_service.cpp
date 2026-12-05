// src/services/user_service.cpp
// 成员 B：多用户模块实现（不存明文密码）
#include "services/user_service.h"

#include <cstdint>
#include <string>

namespace ts {
namespace {

// FNV-1a 64 位，用于密码摘要与盐生成；不使用 std::hash（课程要求自研）
uint64_t fnv1a(const std::string& text) {
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : text) {
        hash ^= static_cast<uint64_t>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::string toHex(uint64_t value) {
    static const char* kDigits = "0123456789abcdef";
    std::string out;
    out.resize(16);
    for (int i = 15; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kDigits[value & 0xF];
        value >>= 4;
    }
    return out;
}

std::string trim(const std::string& text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end &&
           (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' || text[begin] == '\n')) {
        ++begin;
    }
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' ||
                           text[end - 1] == '\r' || text[end - 1] == '\n')) {
        --end;
    }
    return text.substr(begin, end - begin);
}

bool parseInt(const std::string& text, int* out) {
    const std::string s = trim(text);
    if (s.empty()) return false;
    bool negative = false;
    std::size_t i = 0;
    if (s[0] == '+' || s[0] == '-') {
        negative = s[0] == '-';
        i = 1;
    }
    if (i >= s.size()) return false;
    long long value = 0;
    for (; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        value = value * 10 + (s[i] - '0');
        if (value > 1000000000LL) return false;
    }
    *out = static_cast<int>(negative ? -value : value);
    return true;
}

// 按未转义的分隔符切分；转义序列原样保留（后续交给 unescapeField 处理）
void splitEscaped(const std::string& text, char separator, ArrayList<std::string>* out) {
    out->clear();
    std::string current;
    bool escaped = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (escaped) {
            current.push_back('\\');
            current.push_back(c);
            escaped = false;
            continue;
        }
        if (c == '\\') {
            escaped = true;
            continue;
        }
        if (c == separator) {
            out->pushBack(current);
            current.clear();
            continue;
        }
        current.push_back(c);
    }
    out->pushBack(current);
}

UserRecord* writableUser(ArrayList<UserRecord>& users,
                         const travel::ds::HashTable<int, int>& index, int uid) {
    const int* slot = index.find(uid);
    if (slot == nullptr) return nullptr;
    return &users[*slot];
}

// 改密时换用与口令相关的新盐：同一个用户先后两次改成同一口令也不会得到同一个摘要
std::string deriveSalt(const std::string& baseSalt, const std::string& password) {
    return toHex(fnv1a(baseSalt + password));
}

}  // namespace

// ---------------------------------------------------------------------------
// 序列化辅助
// ---------------------------------------------------------------------------
std::string UserService::escapeField(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == ',' || c == '|' || c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

std::string UserService::unescapeField(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            ++i;
            out.push_back(text[i]);
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

void UserService::splitTags(const std::string& text, ArrayList<std::string>* out) {
    out->clear();
    ArrayList<std::string> pieces;
    splitEscaped(text, '|', &pieces);
    for (int i = 0; i < pieces.size(); ++i) {
        const std::string value = unescapeField(trim(pieces[i]));
        if (!value.empty()) out->pushBack(value);
    }
}

void UserService::splitInts(const std::string& text, ArrayList<int>* out) {
    out->clear();
    ArrayList<std::string> pieces;
    splitEscaped(text, '|', &pieces);
    for (int i = 0; i < pieces.size(); ++i) {
        int value = 0;
        if (!parseInt(pieces[i], &value)) continue;
        bool seen = false;
        for (int j = 0; j < out->size(); ++j) {
            if ((*out)[j] == value) {
                seen = true;
                break;
            }
        }
        if (!seen) out->pushBack(value);
    }
}

std::string UserService::joinTags(const ArrayList<std::string>& tags) {
    std::string out;
    for (int i = 0; i < tags.size(); ++i) {
        if (i > 0) out.push_back('|');
        out += escapeField(tags[i]);
    }
    return out;
}

std::string UserService::joinInts(const ArrayList<int>& values) {
    std::string out;
    for (int i = 0; i < values.size(); ++i) {
        if (i > 0) out.push_back('|');
        out += std::to_string(values[i]);
    }
    return out;
}

bool UserService::containsInt(const ArrayList<int>& values, int v) {
    for (int i = 0; i < values.size(); ++i) {
        if (values[i] == v) return true;
    }
    return false;
}

bool UserService::containsTag(const ArrayList<std::string>& tags, const std::string& t) {
    for (int i = 0; i < tags.size(); ++i) {
        if (tags[i] == t) return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// 密码摘要
// ---------------------------------------------------------------------------
std::string UserService::makeSalt(const std::string& name, int uid) {
    const uint64_t mixed = fnv1a(name) ^ (static_cast<uint64_t>(uid) * 0x9E3779B97F4A7C15ULL);
    return toHex(mixed);
}

std::string UserService::hashPassword(const std::string& password, const std::string& salt) {
    // 迭代 1024 轮（约 0.1ms/次），避免单轮 FNV 被彩虹表直接反查；
    // 轮数是可调常量，若将来需要更强保护只需改这里并重建种子账号。
    uint64_t digest = fnv1a(salt + password);
    for (int i = 0; i < 1024; ++i) digest = fnv1a(toHex(digest) + salt);
    return toHex(digest) + toHex(fnv1a(salt + toHex(digest)));
}

// ---------------------------------------------------------------------------
// 注册 / 登录
// ---------------------------------------------------------------------------
UserResult UserService::registerUser(const std::string& name, const std::string& password,
                                     int* outUid) {
    const std::string trimmed = trim(name);
    if (trimmed.empty() || password.empty()) return UserResult::kInvalidInput;
    if (trimmed.size() > 32 || password.size() < static_cast<std::size_t>(kMinPasswordLength)) {
        return UserResult::kInvalidInput;
    }
    if (nameToIndex_.contains(trimmed)) return UserResult::kDuplicateUser;

    UserRecord record;
    record.uid = nextUid_++;
    record.name = trimmed;
    record.salt = makeSalt(trimmed, record.uid);
    record.passwordHash = hashPassword(password, record.salt);

    users_.pushBack(record);
    nameToIndex_.insertOrAssign(record.name, users_.size() - 1);
    uidToIndex_.insertOrAssign(record.uid, users_.size() - 1);
    // 首个注册的用户自动成为管理员（系统总得有人能管理系统）
    if (adminCount() == 0) users_[users_.size() - 1].role = UserRole::kAdmin;
    if (outUid != nullptr) *outUid = record.uid;
    return UserResult::Ok;
}

UserResult UserService::login(const std::string& name, const std::string& password,
                              int* outUid) const {
    const std::string trimmed = trim(name);
    if (trimmed.empty() || password.empty()) return UserResult::kInvalidInput;
    const int* slot = nameToIndex_.find(trimmed);
    if (slot == nullptr) return UserResult::kBadCredentials;
    const UserRecord& record = users_[*slot];
    if (hashPassword(password, record.salt) != record.passwordHash) {
        return UserResult::kBadCredentials;
    }
    if (outUid != nullptr) *outUid = record.uid;
    return UserResult::Ok;
}

const UserRecord* UserService::findByName(const std::string& name) const {
    const int* slot = nameToIndex_.find(trim(name));
    if (slot == nullptr) return nullptr;
    return &users_[*slot];
}

const UserRecord* UserService::findByUid(int uid) const {
    const int* slot = uidToIndex_.find(uid);
    if (slot == nullptr) return nullptr;
    return &users_[*slot];
}

// ---------------------------------------------------------------------------
// 兴趣画像
// ---------------------------------------------------------------------------
bool UserService::setInterests(int uid, const ArrayList<std::string>& tags) {
    UserRecord* record = writableUser(users_, uidToIndex_, uid);
    if (record == nullptr) return false;
    record->interestTags.clear();
    for (int i = 0; i < tags.size(); ++i) {
        const std::string value = trim(tags[i]);
        if (value.empty()) continue;
        if (!containsTag(record->interestTags, value)) record->interestTags.pushBack(value);
    }
    return true;
}

bool UserService::addInterest(int uid, const std::string& tag) {
    UserRecord* record = writableUser(users_, uidToIndex_, uid);
    if (record == nullptr) return false;
    const std::string value = trim(tag);
    if (value.empty()) return false;
    if (containsTag(record->interestTags, value)) return true;
    if (record->interestTags.size() >= 12) return false;  // 画像上限，避免无意义膨胀
    record->interestTags.pushBack(value);
    return true;
}

bool UserService::removeInterest(int uid, const std::string& tag) {
    UserRecord* record = writableUser(users_, uidToIndex_, uid);
    if (record == nullptr) return false;
    const std::string value = trim(tag);
    for (int i = 0; i < record->interestTags.size(); ++i) {
        if (record->interestTags[i] == value) {
            for (int j = i; j + 1 < record->interestTags.size(); ++j) {
                record->interestTags[j] = record->interestTags[j + 1];
            }
            record->interestTags.popBack();
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// 收藏与历史
// ---------------------------------------------------------------------------
bool UserService::isAdmin(int uid) const {
    const UserRecord* u = findByUid(uid);
    return u != nullptr && u->role == UserRole::kAdmin;
}

int UserService::adminCount() const {
    int count = 0;
    for (int i = 0; i < users_.size(); ++i) {
        if (users_[i].role == UserRole::kAdmin) ++count;
    }
    return count;
}

bool UserService::setRole(int uid, UserRole role) {
    UserRecord* u = writableUser(users_, uidToIndex_, uid);
    if (u == nullptr) return false;
    // 不允许把最后一个管理员降级，否则没人能管理系统
    if (u->role == UserRole::kAdmin && role != UserRole::kAdmin && adminCount() <= 1) {
        return false;
    }
    u->role = role;
    return true;
}

// ---------------------------------------------------------------------------
// 口令管理 / 删除账号（个人中心）
// ---------------------------------------------------------------------------
UserResult UserService::changePassword(int uid, const std::string& oldPassword,
                                       const std::string& newPassword) {
    UserRecord* u = writableUser(users_, uidToIndex_, uid);
    if (u == nullptr) return UserResult::kNotFound;
    if (oldPassword.empty() ||
        newPassword.size() < static_cast<std::size_t>(kMinPasswordLength)) {
        return UserResult::kInvalidInput;
    }
    if (hashPassword(oldPassword, u->salt) != u->passwordHash) {
        return UserResult::kBadCredentials;
    }
    // 旧盐只由用户名与 uid 决定，改密时必须换一个与口令相关的新盐
    u->salt = deriveSalt(u->salt, newPassword);
    u->passwordHash = hashPassword(newPassword, u->salt);
    return UserResult::Ok;
}

UserResult UserService::resetPassword(int uid, const std::string& newPassword) {
    UserRecord* u = writableUser(users_, uidToIndex_, uid);
    if (u == nullptr) return UserResult::kNotFound;
    if (newPassword.size() < static_cast<std::size_t>(kMinPasswordLength)) {
        return UserResult::kInvalidInput;
    }
    u->salt = deriveSalt(u->salt, newPassword);
    u->passwordHash = hashPassword(newPassword, u->salt);
    return UserResult::Ok;
}

bool UserService::removeUser(int uid) {
    const int* slot = uidToIndex_.find(uid);
    if (slot == nullptr) return false;
    const int index = *slot;
    // 最后一个管理员不能被删，否则系统再没人能管理用户
    if (users_[index].role == UserRole::kAdmin && adminCount() <= 1) return false;

    for (int i = index; i + 1 < users_.size(); ++i) {
        users_[i] = users_[i + 1];
    }
    users_.popBack();

    // 整表搬移后原索引全部失效，重建（O(n)）
    nameToIndex_.clear();
    uidToIndex_.clear();
    for (int i = 0; i < users_.size(); ++i) {
        nameToIndex_.insertOrAssign(users_[i].name, i);
        uidToIndex_.insertOrAssign(users_[i].uid, i);
    }
    return true;
}

bool UserService::ensureDefaultAdmin() {
    if (users_.empty()) return false;
    if (adminCount() > 0) return false;
    // 取 uid 最小的用户作为默认管理员
    int best = 0;
    for (int i = 1; i < users_.size(); ++i) {
        if (users_[i].uid < users_[best].uid) best = i;
    }
    users_[best].role = UserRole::kAdmin;
    return true;
}

bool UserService::addFavorite(int uid, int poiUid) {
    UserRecord* record = writableUser(users_, uidToIndex_, uid);
    if (record == nullptr || poiUid < 0) return false;
    if (containsInt(record->favorites, poiUid)) return true;
    record->favorites.pushBack(poiUid);
    return true;
}

bool UserService::removeFavorite(int uid, int poiUid) {
    UserRecord* record = writableUser(users_, uidToIndex_, uid);
    if (record == nullptr) return false;
    for (int i = 0; i < record->favorites.size(); ++i) {
        if (record->favorites[i] == poiUid) {
            for (int j = i; j + 1 < record->favorites.size(); ++j) {
                record->favorites[j] = record->favorites[j + 1];
            }
            record->favorites.popBack();
            return true;
        }
    }
    return false;
}

bool UserService::isFavorite(int uid, int poiUid) const {
    const UserRecord* record = findByUid(uid);
    if (record == nullptr) return false;
    return containsInt(record->favorites, poiUid);
}

bool UserService::recordVisit(int uid, int poiUid) {
    UserRecord* record = writableUser(users_, uidToIndex_, uid);
    if (record == nullptr || poiUid < 0) return false;

    // 已有：先摘除，再插到表头（最近浏览在最前）
    int existing = -1;
    for (int i = 0; i < record->history.size(); ++i) {
        if (record->history[i] == poiUid) {
            existing = i;
            break;
        }
    }
    if (existing >= 0) {
        for (int j = existing; j + 1 < record->history.size(); ++j) {
            record->history[j] = record->history[j + 1];
        }
        record->history.popBack();
    }
    record->history.pushBack(poiUid);
    for (int j = record->history.size() - 1; j > 0; --j) {
        record->history[j] = record->history[j - 1];
    }
    record->history[0] = poiUid;
    while (record->history.size() > kHistoryLimit) record->history.popBack();
    return true;
}

bool UserService::upsertProfile(int uid, const std::string& name,
                                const ArrayList<std::string>& interestTags,
                                const ArrayList<int>& favorites,
                                const ArrayList<int>& history,
                                UserRole role) {
    if (uid <= 0 || name.empty()) return false;

    const int* slot = uidToIndex_.find(uid);
    if (slot == nullptr) {
        // 首次从服务器同步下来：本地没有口令摘要，留空即可。
        // 服务端模式下的 login() 不会被调用（口令校验在服务器），所以空摘要不会造成越权。
        UserRecord record;
        record.uid = uid;
        record.name = name;
        record.role = role;
        record.interestTags = interestTags;
        record.favorites = favorites;
        record.history = history;
        users_.pushBack(record);
        uidToIndex_.insertOrAssign(uid, users_.size() - 1);
        nameToIndex_.insertOrAssign(name, users_.size() - 1);
        if (uid >= nextUid_) nextUid_ = uid + 1;
        return true;
    }

    UserRecord* record = &users_[*slot];
    if (record->name != name) {
        // 名字变了要把旧的反查索引摘掉，否则 findByName 会指向脏位置
        const int* nameSlot = nameToIndex_.find(record->name);
        if (nameSlot != nullptr && *nameSlot == *slot) nameToIndex_.erase(record->name);
        record->name = name;
        nameToIndex_.insertOrAssign(name, *slot);
    }
    record->role = role;
    record->interestTags = interestTags;
    record->favorites = favorites;
    record->history = history;
    while (record->history.size() > kHistoryLimit) record->history.popBack();
    if (uid >= nextUid_) nextUid_ = uid + 1;
    return true;
}

// ---------------------------------------------------------------------------
// 序列化：一行一个用户
// 格式：uid,name,password_hash,salt,interest_tags,favorites,history
// ---------------------------------------------------------------------------
ArrayList<std::string> UserService::toCsvLines() const {
    ArrayList<std::string> lines;
    lines.reserve(users_.size() + 1);
    lines.pushBack("# uid,name,password_hash,salt,interest_tags,favorites,history,role");
    for (int i = 0; i < users_.size(); ++i) {
        const UserRecord& record = users_[i];
        std::string line;
        line += std::to_string(record.uid);
        line.push_back(',');
        line += escapeField(record.name);
        line.push_back(',');
        line += record.passwordHash;
        line.push_back(',');
        line += record.salt;
        line.push_back(',');
        line += joinTags(record.interestTags);
        line.push_back(',');
        line += joinInts(record.favorites);
        line.push_back(',');
        line += joinInts(record.history);
        line.push_back(',');
        line += userRoleTag(record.role);
        lines.pushBack(line);
    }
    return lines;
}

int UserService::loadCsvLines(const ArrayList<std::string>& lines) {
    clear();
    int loaded = 0;
    for (int i = 0; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;

        ArrayList<std::string> fields;
        splitEscaped(line, ',', &fields);
        if (fields.size() < 7) continue;

        UserRecord record;
        if (!parseInt(fields[0], &record.uid) || record.uid <= 0) continue;
        record.name = unescapeField(trim(fields[1]));
        record.passwordHash = trim(fields[2]);
        record.salt = trim(fields[3]);
        if (record.name.empty() || record.passwordHash.empty()) continue;

        splitTags(fields[4], &record.interestTags);
        splitInts(fields[5], &record.favorites);
        splitInts(fields[6], &record.history);
        // role 是后加的列：旧文件没有这一列时按普通用户处理
        if (fields.size() >= 8) record.role = parseUserRole(trim(fields[7]));
        while (record.history.size() > kHistoryLimit) record.history.popBack();

        users_.pushBack(record);
        nameToIndex_.insertOrAssign(record.name, users_.size() - 1);
        uidToIndex_.insertOrAssign(record.uid, users_.size() - 1);
        if (record.uid >= nextUid_) nextUid_ = record.uid + 1;
        ++loaded;
    }
    // 旧数据（没有 role 列）载入后若无人是管理员，把 uid 最小的用户提升为管理员，
    // 保证权限模型总能正常工作，而不是所有人都是普通用户。
    ensureDefaultAdmin();
    return loaded;
}

void UserService::clear() {
    users_.clear();
    nameToIndex_.clear();
    uidToIndex_.clear();
    nextUid_ = 1;
}

}  // namespace ts
