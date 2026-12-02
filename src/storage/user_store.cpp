// src/storage/user_store.cpp
// 成员 B：多用户 CSV 持久化实现
#include "storage/user_store.h"

#include <string>

#include "ds/array_list.h"
#include "storage/csv_reader.h"

namespace ts {
namespace {

// 出错时统一填充诊断信息；调用方可能不关心，允许传 nullptr
void setError(std::string* error, const std::string& message) {
    if (error != nullptr) *error = message;
}

}  // namespace

bool saveUsers(const UserService& service, const std::string& path, std::string* error) {
    const ArrayList<std::string> lines = service.toCsvLines();
    std::string text;
    // 预留：每行平均 90 字节，避免反复扩容
    text.reserve(static_cast<std::size_t>(lines.size()) * 90 + 64);
    for (int i = 0; i < lines.size(); ++i) {
        text += lines[i];
        text.push_back('\n');
    }
    if (!writeTextFile(path, text)) {
        setError(error, "无法写入文件：" + path);
        return false;
    }
    return true;
}

int loadUsers(UserService* service, const std::string& path, std::string* error) {
    if (service == nullptr) {
        setError(error, "UserService 为空");
        return 0;
    }
    std::string text;
    if (!readTextFile(path, &text) || text.empty()) {
        setError(error, "文件不存在或为空：" + path);
        return 0;  // 保持 service 原状，避免「读失败就把用户清了」
    }

    ArrayList<std::string> lines;
    std::string current;
    current.reserve(128);
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\n') {
            lines.pushBack(current);
            current.clear();
            continue;
        }
        if (c == '\r') continue;  // 兼容 CRLF 文件
        current.push_back(c);
    }
    if (!current.empty()) lines.pushBack(current);
    if (lines.empty()) {
        setError(error, "文件中没有有效行：" + path);
        return 0;
    }

    const int loaded = service->loadCsvLines(lines);
    if (loaded == 0) setError(error, "没有解析出任何用户：" + path);
    return loaded;
}

bool usersFileExists(const std::string& path) {
    std::string probe;
    if (!readTextFile(path, &probe) || probe.empty()) return false;
    // 至少要有一行非注释、非空行
    int lineStart = 0;
    for (int i = 0; i <= static_cast<int>(probe.size()); ++i) {
        const bool atEnd = (i == static_cast<int>(probe.size()));
        if (!atEnd && probe[static_cast<std::size_t>(i)] != '\n') continue;
        int begin = lineStart;
        while (begin < i && (probe[static_cast<std::size_t>(begin)] == ' ' ||
                             probe[static_cast<std::size_t>(begin)] == '\t' ||
                             probe[static_cast<std::size_t>(begin)] == '\r')) {
            ++begin;
        }
        if (begin < i && probe[static_cast<std::size_t>(begin)] != '#') return true;
        lineStart = i + 1;
    }
    return false;
}

}  // namespace ts
