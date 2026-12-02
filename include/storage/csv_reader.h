// include/storage/csv_reader.h
// 成员 B：带引号的 CSV 读取/写入（RFC 4180 子集）
//
// 为什么不用 Dataset::splitCsv：成员 A 的那个只按 , ; \t 硬切，用于内部生成的
// 规整数据；而真实采集的景点简介里含中英文逗号、引号、换行，必须按引号规则解析。
//
// 规则：
//   * 双引号包裹的字段内允许出现逗号、换行；
//   * 字段内连续两个双引号 "" 表示一个字面双引号；
//   * 支持 CRLF 与 LF；
//   * 首行（表头）默认跳过，可通过 keepHeader 保留。
//
// 边界：空文件返回空；列数不足的行补空串；列数多余的行忽略多余列（便于将来加列）。
#pragma once

#include <string>

#include "ds/array_list.h"

namespace ts {

class CsvTable {
public:
    // 从文本解析（便于单元测试，不依赖文件系统）
    bool parse(const std::string& text, bool skipHeader = true);

    // 从文件解析
    bool load(const std::string& path, bool skipHeader = true);

    int rowCount() const { return rows_.size(); }
    int columnCount() const { return header_.size(); }
    const ArrayList<std::string>& header() const { return header_; }
    const ArrayList<ArrayList<std::string>>& rows() const { return rows_; }
    const ArrayList<std::string>& row(int i) const { return rows_[i]; }

    // 按表头名取值；不存在返回空串
    std::string get(int row, const std::string& column) const;
    int indexOf(const std::string& column) const;

    // 诊断信息
    int skippedRows() const { return skipped_; }
    int shortRows() const { return short_; }

    static std::string escape(const std::string& field);
    static std::string joinRow(const ArrayList<std::string>& fields);

private:
    ArrayList<std::string> header_;
    ArrayList<ArrayList<std::string>> rows_;
    int skipped_ = 0;
    int short_ = 0;
};

// 读取整个文本文件（UTF-8，按字节读，不做换行转换）
bool readTextFile(const std::string& path, std::string* out);
// 写文本文件（UTF-8，LF 换行）
bool writeTextFile(const std::string& path, const std::string& text);

}  // namespace ts
