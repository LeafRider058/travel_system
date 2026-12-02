// include/storage/user_store.h
// 成员 B：多用户数据的文件持久化
//
// 为什么单独一层：UserService 只负责业务规则与内存索引，不应该反过来依赖
// 文件系统与 CSV 解析；UI 与测试通过这一层读写 data/users/users.csv。
//
// 文件格式（一行一用户，'#' 开头为注释行，可安全忽略）：
//   uid,name,password_hash,salt,interest_tags,favorites,history
// 其中 interest_tags / favorites / history 内部用 '|' 分隔，字段内的
// ',' '|' '\' '"' 由 UserService 的转义规则处理，保证 load -> save -> load 无损。
//
// 复杂度：保存 O(U)；载入 O(U)。空间 O(U)。
// 边界：文件不存在时 loadUsers 返回 0 且不修改 service；
//       写文件失败（无权限/目录不存在）返回 false，调用方负责提示。
#pragma once

#include <string>

#include "services/user_service.h"

namespace ts {

// 把 UserService 中的全部用户写入 CSV（UTF-8、LF 换行）
bool saveUsers(const UserService& service, const std::string& path, std::string* error = nullptr);

// 从 CSV 载入用户到 service（**先清空**已有用户，语义为「整体替换」）；
// 返回成功载入的条数。文件不存在时返回 0 并保持 service 不变（不清空）。
int loadUsers(UserService* service, const std::string& path, std::string* error = nullptr);

// 只读探测：文件存在且至少有一条有效用户
bool usersFileExists(const std::string& path);

}  // namespace ts
