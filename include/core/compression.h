#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "common/diary_types.h"

namespace travel::core {

// 1. 自研 Huffman 无损压缩/解压（基于自研 BinaryHeap 构建最优前缀码树）
std::vector<uint8_t> huffmanCompress(const std::string& input);
std::string huffmanDecompress(const std::vector<uint8_t>& compressed);

// 2. 自研 LZ77 滑动窗口无损压缩/解压
std::vector<uint8_t> lz77Compress(const std::string& input);
std::string lz77Decompress(const std::vector<uint8_t>& compressed);

// 统一调度与性能指标评测接口
std::vector<uint8_t> compressData(const std::string& input, CompressionAlgo algo);
std::string decompressData(const std::vector<uint8_t>& data, CompressionAlgo algo);
CompressionMetrics benchmarkCompression(const std::string& input, CompressionAlgo algo);

}  // namespace travel::core
