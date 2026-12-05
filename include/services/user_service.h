// include/services/user_service.h
// 成员 B：多用户模块（≥10 用户、注册/登录、兴趣画像、收藏与浏览历史）
//
// 课程要求「支持多用户；用户 ≥ 10 人」。本模块不追求真实安全（课程不考核密码学），
// 但**不存明文密码**：用「每用户独立盐 + 自研 FNV-1a 迭代哈希」保存摘要，
// 登录时比对摘要，避免把明文密码写进 CSV。
//
// 存储：data/users/users.csv（uid,name,password_hash,salt,interest_tags,favorites,history,role）
//       role 列是后加的，旧文件缺这一列时按普通用户处理（向后兼容）。
//      兴趣/收藏/历史用 '|' 分隔，配合成员 B 的 CSV 读写层可无损往返。
//
// 复杂度：注册/登录 均摊 O(1)（哈希表按用户名索引）；
//        兴趣匹配 O(|tags|)；推荐与查询引擎直接消费画像，不需要全表扫描。
//
// 边界条件：用户名重复注册返回 kDuplicateUser；用户名/密码为空返回 kInvalidInput；
//          登录失败统一返回 kBadCredentials（不区分「用户不存在」与「密码错」，避免枚举）；
//          不存在的 uid 操作返回 false；标签/收藏自动去重。
#pragma once

#include <string>

#include "ds/array_list.h"
#include "ds/hash_table.h"

namespace ts {

// 业务结果码（UI 直接据此提示）
enum class UserResult {
    Ok = 0,
    kInvalidInput = 1,
    kDuplicateUser = 2,
    kBadCredentials = 3,
    kNotFound = 4,
};

inline const char* userResultMessage(UserResult r) {
    switch (r) {
        case UserResult::Ok: return "成功";
        case UserResult::kInvalidInput: return "用户名或密码为空，或密码少于 6 位";
        case UserResult::kDuplicateUser: return "用户名已被占用";
        case UserResult::kBadCredentials: return "用户名或密码错误";
        case UserResult::kNotFound: return "用户不存在";
    }
    return "未知结果";
}

// 用户角色（课程要求「支持多用户；注册、登录、权限与兴趣标签持久化」）
enum class UserRole {
    kUser = 0,   // 普通用户：浏览、推荐、收藏、写日记
    kAdmin = 1,  // 管理员：额外可管理用户表 / 删除他人内容
};

inline const char* userRoleName(UserRole r) {
    return r == UserRole::kAdmin ? "管理员" : "普通用户";
}

// CSV 中的角色字段编码：admin / user（兼容旧文件：缺该列时一律按普通用户处理）
inline const char* userRoleTag(UserRole r) { return r == UserRole::kAdmin ? "admin" : "user"; }

inline UserRole parseUserRole(const std::string& tag) {
    return tag == "admin" || tag == "Admin" || tag == "1" ? UserRole::kAdmin : UserRole::kUser;
}

struct UserRecord {
    int uid = -1;
    std::string name;
    std::string passwordHash;
    std::string salt;
    UserRole role = UserRole::kUser;       // 权限
    ArrayList<std::string> interestTags;  // 兴趣画像
    ArrayList<int> favorites;             // 收藏的 POI uid
    ArrayList<int> history;               // 浏览历史（POI uid，最近的在前）
};

class UserService {
public:
    UserService() = default;

    // 注册：成功时 outUid 返回新 uid（从 1 开始自增）
    UserResult registerUser(const std::string& name, const std::string& password, int* outUid);

    // 登录：成功时 outUid 返回 uid
    UserResult login(const std::string& name, const std::string& password, int* outUid) const;

    // 查询
    const UserRecord* findByName(const std::string& name) const;
    const UserRecord* findByUid(int uid) const;
    int userCount() const { return users_.size(); }
    const ArrayList<UserRecord>& users() const { return users_; }

    // 兴趣画像
    bool setInterests(int uid, const ArrayList<std::string>& tags);
    bool addInterest(int uid, const std::string& tag);
    bool removeInterest(int uid, const std::string& tag);

    // 口令管理（个人中心用）
    // 改密：校验旧口令，成功后换盐重算摘要；旧口令错误返回 kBadCredentials
    UserResult changePassword(int uid, const std::string& oldPassword, const std::string& newPassword);
    // 管理员强制重置：不校验旧口令，权限判断由调用方（UI 层）负责
    UserResult resetPassword(int uid, const std::string& newPassword);

    // 删除账号：拒绝删除最后一个管理员，成功时重建用户名/uid 索引
    bool removeUser(int uid);

    // 权限
    bool isAdmin(int uid) const;
    int adminCount() const;
    // 设置角色；保证最后一个管理员不会被降级（返回 false）
    bool setRole(int uid, UserRole role);
    // 若系统里没有任何管理员，把 uid 最小的用户提升为管理员（首次启动/旧数据升级用）
    bool ensureDefaultAdmin();

    // 收藏
    bool addFavorite(int uid, int poiUid);
    bool removeFavorite(int uid, int poiUid);
    bool isFavorite(int uid, int poiUid) const;

    // 浏览历史（保留最近 kHistoryLimit 条，重复浏览去重后置顶）
    bool recordVisit(int uid, int poiUid);

    // 服务器模式用：只同步资料，不携带口令摘要。
    // 口令校验交给服务端，本地不再需要 hash/salt；uid 由服务端分配。
    // 若该 uid 已存在则原地更新（保留原 passwordHash/salt，避免把本地缓存覆盖坏）。
    bool upsertProfile(int uid, const std::string& name,
                       const ArrayList<std::string>& interestTags,
                       const ArrayList<int>& favorites,
                       const ArrayList<int>& history,
                       UserRole role = UserRole::kUser);

    // 序列化（CSV 一行一用户，逗号分隔；字段内 '|' 分隔列表）
    // 为了不让 CSV 读写层变成公共依赖，这里用 std::string 的行数组交换
    ArrayList<std::string> toCsvLines() const;
    // 载入：返回成功载入的用户数
    int loadCsvLines(const ArrayList<std::string>& lines);
    void clear();

    static constexpr int kHistoryLimit = 20;
    // 口令最短长度（注册与改密共用；课程演示账号 demo1234 满足）
    static constexpr int kMinPasswordLength = 6;

private:
    static std::string makeSalt(const std::string& name, int uid);
    static std::string hashPassword(const std::string& password, const std::string& salt);
    static void splitTags(const std::string& text, ArrayList<std::string>* out);
    static void splitInts(const std::string& text, ArrayList<int>* out);
    static std::string joinTags(const ArrayList<std::string>& tags);
    static std::string joinInts(const ArrayList<int>& values);
    static bool containsInt(const ArrayList<int>& values, int v);
    static bool containsTag(const ArrayList<std::string>& tags, const std::string& t);
    // 转义：字段内的 ',' '|' '"' 用 \\ 前缀转义，保证往返无损
    static std::string escapeField(const std::string& text);
    static std::string unescapeField(const std::string& text);

    ArrayList<UserRecord> users_;
    travel::ds::HashTable<std::string, int> nameToIndex_;
    travel::ds::HashTable<int, int> uidToIndex_;
    int nextUid_ = 1;
};

}  // namespace ts
