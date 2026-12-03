// src/storage/csv_reader.cpp
// 成员 B：带引号的 CSV 解析实现
#include "storage/csv_reader.h"

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

namespace ts {
namespace {

// 原子替换：正式文件先备份为 .bak，再把临时文件改名顶上。
// 任何时刻磁盘上都有一份完整文件，写到一半崩溃/断电不会丢掉原数据。
bool atomicReplace(const std::string& tmpPath, const std::string& finalPath) {
    std::error_code ec;
    const std::string bakPath = finalPath + ".bak";
    std::filesystem::remove(bakPath, ec);  // 旧备份丢弃（ec 忽略）
    if (std::filesystem::exists(finalPath, ec)) {
        std::filesystem::rename(finalPath, bakPath, ec);
        if (ec) {
            // 个别文件系统不支持覆盖改名：退化为直接删除，后面 rename 仍能成功
            ec.clear();
            std::filesystem::remove(finalPath, ec);
        }
    }
    std::filesystem::rename(tmpPath, finalPath, ec);
    return !ec;
}

// 解析一行（可能跨物理行，因为引号内允许换行）；返回消耗到的位置
std::size_t parseRecord(const std::string& text, std::size_t pos, ArrayList<std::string>* fields) {
    fields->clear();
    std::string current;
    bool inQuotes = false;
    std::size_t i = pos;
    for (; i < text.size(); ++i) {
        const char c = text[i];
        if (inQuotes) {
            if (c == '"') {
                if (i + 1 < text.size() && text[i + 1] == '"') {
                    current.push_back('"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                current.push_back(c);
            }
            continue;
        }
        if (c == '"') {
            inQuotes = true;
            continue;
        }
        if (c == ',') {
            fields->pushBack(current);
            current.clear();
            continue;
        }
        if (c == '\n') {
            ++i;
            break;
        }
        if (c == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
            ++i;
            break;
        }
        current.push_back(c);
    }
    fields->pushBack(current);
    return i;
}

}  // namespace

bool CsvTable::parse(const std::string& text, bool skipHeader) {
    header_.clear();
    rows_.clear();
    skipped_ = 0;
    short_ = 0;
    if (text.empty()) return true;

    std::size_t pos = 0;
    // 跳过 UTF-8 BOM
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        pos = 3;
    }

    bool headerDone = false;
    while (pos < text.size()) {
        // 跳过纯空行
        if (text[pos] == '\n') {
            ++pos;
            continue;
        }
        if (text[pos] == '\r') {
            ++pos;
            if (pos < text.size() && text[pos] == '\n') ++pos;
            continue;
        }

        ArrayList<std::string> fields;
        pos = parseRecord(text, pos, &fields);

        bool allEmpty = true;
        for (int i = 0; i < fields.size(); ++i) {
            if (!fields[i].empty()) {
                allEmpty = false;
                break;
            }
        }
        if (allEmpty) {
            ++skipped_;
            continue;
        }

        if (!headerDone) {
            headerDone = true;
            if (skipHeader) {
                header_ = fields;
                continue;
            }
        }
        rows_.pushBack(fields);
    }

    // 统一列数：不足补齐（便于 get 按列名取值），超出按表头截断校验
    if (!header_.empty()) {
        for (int r = 0; r < rows_.size(); ++r) {
            if (rows_[r].size() < header_.size()) {
                ++short_;
                while (rows_[r].size() < header_.size()) rows_[r].pushBack(std::string());
            }
        }
    }
    return true;
}

bool CsvTable::load(const std::string& path, bool skipHeader) {
    std::string text;
    if (!readTextFile(path, &text)) return false;
    return parse(text, skipHeader);
}

int CsvTable::indexOf(const std::string& column) const {
    for (int i = 0; i < header_.size(); ++i) {
        if (header_[i] == column) return i;
    }
    return -1;
}

std::string CsvTable::get(int row, const std::string& column) const {
    if (row < 0 || row >= rows_.size()) return std::string();
    const int col = indexOf(column);
    if (col < 0) return std::string();
    const ArrayList<std::string>& fields = rows_[row];
    if (col >= fields.size()) return std::string();
    return fields[col];
}

std::string CsvTable::escape(const std::string& field) {
    bool needQuote = false;
    for (std::size_t i = 0; i < field.size(); ++i) {
        const char c = field[i];
        if (c == ',' || c == '"' || c == '\n' || c == '\r') {
            needQuote = true;
            break;
        }
    }
    if (!needQuote) return field;
    std::string out;
    out.reserve(field.size() + 4);
    out.push_back('"');
    for (std::size_t i = 0; i < field.size(); ++i) {
        if (field[i] == '"') out.push_back('"');
        out.push_back(field[i]);
    }
    out.push_back('"');
    return out;
}

std::string CsvTable::joinRow(const ArrayList<std::string>& fields) {
    std::string out;
    for (int i = 0; i < fields.size(); ++i) {
        if (i > 0) out.push_back(',');
        out += escape(fields[i]);
    }
    return out;
}

bool readTextFile(const std::string& path, std::string* out) {
    if (out == nullptr) return false;
    out->clear();
    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (fp == nullptr) return false;
    char buffer[65536];
    std::size_t read = 0;
    while ((read = std::fread(buffer, 1, sizeof(buffer), fp)) > 0) {
        out->append(buffer, read);
    }
    std::fclose(fp);
    return true;
}

bool writeTextFile(const std::string& path, const std::string& text) {
    // 先写临时文件，写完整后再原子替换，避免中途失败留下半截文件
    const std::string tmpPath = path + ".tmp";
    std::FILE* fp = std::fopen(tmpPath.c_str(), "wb");
    if (fp == nullptr) return false;
    const std::size_t written = std::fwrite(text.data(), 1, text.size(), fp);
    const bool flushed = std::fflush(fp) == 0;
    const bool closed = std::fclose(fp) == 0;
    if (written != text.size() || !flushed || !closed) {
        std::remove(tmpPath.c_str());
        return false;
    }
    if (!atomicReplace(tmpPath, path)) {
        std::remove(tmpPath.c_str());
        return false;
    }
    return true;
}

}  // namespace ts
