#include "core/compression.h"

#include <chrono>
#include <cstring>
#include <stdexcept>

#include "ds/min_heap.h"

namespace travel::core {

namespace {

void writeUint32LE(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

uint32_t readUint32LE(const std::vector<uint8_t>& in, size_t offset) {
    return static_cast<uint32_t>(in[offset]) |
           (static_cast<uint32_t>(in[offset + 1]) << 8) |
           (static_cast<uint32_t>(in[offset + 2]) << 16) |
           (static_cast<uint32_t>(in[offset + 3]) << 24);
}

void writeUint16LE(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

uint16_t readUint16LE(const std::vector<uint8_t>& in, size_t offset) {
    return static_cast<uint16_t>(in[offset]) |
           (static_cast<uint16_t>(in[offset + 1]) << 8);
}

struct HuffNode {
    uint32_t freq = 0;
    int symbol = -1;  // 0..255 for leaf, -1 for internal
    int left = -1;
    int right = -1;
};

void buildCodesDfs(const std::vector<HuffNode>& nodes,
                   int idx,
                   std::string& path,
                   std::string codes[256]) {
    if (idx < 0) return;
    if (nodes[idx].symbol >= 0) {
        codes[nodes[idx].symbol] = path.empty() ? "0" : path;
        return;
    }
    path.push_back('0');
    buildCodesDfs(nodes, nodes[idx].left, path, codes);
    path.pop_back();

    path.push_back('1');
    buildCodesDfs(nodes, nodes[idx].right, path, codes);
    path.pop_back();
}

int buildHuffmanTree(const uint32_t freq[256], std::vector<HuffNode>& nodes) {
    nodes.clear();
    nodes.reserve(512);

    auto comp = [&nodes](int a, int b) {
        if (nodes[a].freq != nodes[b].freq) {
            return nodes[a].freq < nodes[b].freq;
        }
        return a < b;
    };
    ds::BinaryHeap<int, decltype(comp)> heap(comp);

    for (int sym = 0; sym < 256; ++sym) {
        if (freq[sym] > 0) {
            int id = static_cast<int>(nodes.size());
            nodes.push_back(HuffNode{freq[sym], sym, -1, -1});
            heap.push(id);
        }
    }

    if (heap.empty()) {
        return -1;
    }
    while (heap.size() > 1) {
        int a = heap.pop();
        int b = heap.pop();
        int parent = static_cast<int>(nodes.size());
        nodes.push_back(HuffNode{nodes[a].freq + nodes[b].freq, -1, a, b});
        heap.push(parent);
    }
    return heap.pop();
}

}  // namespace

std::vector<uint8_t> huffmanCompress(const std::string& input) {
    std::vector<uint8_t> out;
    // Header: Magic "HF" (2B) + originalSize (4B) + uniqueSymbolCount (2B) + [sym(1B)+freq(4B)]*K + bitStream
    out.push_back('H');
    out.push_back('F');
    writeUint32LE(out, static_cast<uint32_t>(input.size()));
    if (input.empty()) {
        writeUint16LE(out, 0);
        return out;
    }

    uint32_t freq[256] = {0};
    for (unsigned char c : input) {
        ++freq[c];
    }

    uint16_t uniqueCount = 0;
    for (int i = 0; i < 256; ++i) {
        if (freq[i] > 0) ++uniqueCount;
    }
    writeUint16LE(out, uniqueCount);
    for (int i = 0; i < 256; ++i) {
        if (freq[i] > 0) {
            out.push_back(static_cast<uint8_t>(i));
            writeUint32LE(out, freq[i]);
        }
    }

    std::vector<HuffNode> nodes;
    int root = buildHuffmanTree(freq, nodes);
    std::string codes[256];
    std::string path;
    buildCodesDfs(nodes, root, path, codes);

    uint8_t currentByte = 0;
    int bitCount = 0;
    for (unsigned char c : input) {
        const std::string& code = codes[c];
        for (char b : code) {
            currentByte = static_cast<uint8_t>((currentByte << 1) | (b == '1' ? 1 : 0));
            ++bitCount;
            if (bitCount == 8) {
                out.push_back(currentByte);
                currentByte = 0;
                bitCount = 0;
            }
        }
    }
    if (bitCount > 0) {
        currentByte = static_cast<uint8_t>(currentByte << (8 - bitCount));
        out.push_back(currentByte);
    }
    return out;
}

std::string huffmanDecompress(const std::vector<uint8_t>& compressed) {
    if (compressed.size() < 8 || compressed[0] != 'H' || compressed[1] != 'F') {
        throw std::runtime_error("Invalid Huffman header");
    }
    uint32_t originalSize = readUint32LE(compressed, 2);
    uint16_t uniqueCount = readUint16LE(compressed, 6);
    if (originalSize == 0) {
        return "";
    }

    size_t pos = 8;
    if (compressed.size() < pos + static_cast<size_t>(uniqueCount) * 5) {
        throw std::runtime_error("Truncated Huffman frequency table");
    }

    uint32_t freq[256] = {0};
    for (uint16_t i = 0; i < uniqueCount; ++i) {
        uint8_t sym = compressed[pos++];
        uint32_t f = readUint32LE(compressed, pos);
        pos += 4;
        freq[sym] = f;
    }

    std::vector<HuffNode> nodes;
    int root = buildHuffmanTree(freq, nodes);
    if (root < 0) {
        return "";
    }

    std::string output;
    output.reserve(originalSize);

    // 单字符特判
    if (nodes[root].symbol >= 0) {
        output.assign(originalSize, static_cast<char>(nodes[root].symbol));
        return output;
    }

    int curr = root;
    while (pos < compressed.size() && output.size() < originalSize) {
        uint8_t byte = compressed[pos++];
        for (int bit = 7; bit >= 0 && output.size() < originalSize; --bit) {
            int dir = (byte >> bit) & 1;
            curr = (dir == 0) ? nodes[curr].left : nodes[curr].right;
            if (nodes[curr].symbol >= 0) {
                output.push_back(static_cast<char>(nodes[curr].symbol));
                curr = root;
            }
        }
    }
    return output;
}

std::vector<uint8_t> lz77Compress(const std::string& input) {
    // Format: Magic "L7" (2B) + originalSize (4B) + tokens:
    //   flag == 0: literal byte [0x00, byte]
    //   flag == 1: match [0x01, dist_lo, dist_hi, len] (dist: 1..4095, len: 3..255)
    std::vector<uint8_t> out;
    out.push_back('L');
    out.push_back('7');
    writeUint32LE(out, static_cast<uint32_t>(input.size()));
    if (input.empty()) {
        return out;
    }

    constexpr size_t kWindowSize = 4095;
    constexpr size_t kMaxMatchLen = 255;
    constexpr size_t kMinMatchLen = 4;  // match token占4字节，>=4才省空间

    size_t n = input.size();
    size_t pos = 0;
    while (pos < n) {
        size_t bestLen = 0;
        size_t bestDist = 0;

        size_t windowStart = (pos > kWindowSize) ? (pos - kWindowSize) : 0;
        size_t maxLen = (n - pos < kMaxMatchLen) ? (n - pos) : kMaxMatchLen;

        if (maxLen >= kMinMatchLen) {
            for (size_t cand = pos; cand > windowStart;) {
                --cand;
                if (input[cand] != input[pos]) {
                    continue;
                }
                size_t len = 1;
                while (len < maxLen && input[cand + len] == input[pos + len]) {
                    ++len;
                }
                if (len > bestLen) {
                    bestLen = len;
                    bestDist = pos - cand;
                    if (bestLen == maxLen) {
                        break;
                    }
                }
            }
        }

        if (bestLen >= kMinMatchLen) {
            out.push_back(1);
            writeUint16LE(out, static_cast<uint16_t>(bestDist));
            out.push_back(static_cast<uint8_t>(bestLen));
            pos += bestLen;
        } else {
            out.push_back(0);
            out.push_back(static_cast<uint8_t>(input[pos]));
            ++pos;
        }
    }
    return out;
}

std::string lz77Decompress(const std::vector<uint8_t>& compressed) {
    if (compressed.size() < 6 || compressed[0] != 'L' || compressed[1] != '7') {
        throw std::runtime_error("Invalid LZ77 header");
    }
    uint32_t originalSize = readUint32LE(compressed, 2);
    std::string output;
    output.reserve(originalSize);

    size_t pos = 6;
    while (pos < compressed.size() && output.size() < originalSize) {
        uint8_t flag = compressed[pos++];
        if (flag == 0) {
            if (pos >= compressed.size()) {
                throw std::runtime_error("Truncated LZ77 literal");
            }
            output.push_back(static_cast<char>(compressed[pos++]));
        } else if (flag == 1) {
            if (pos + 3 > compressed.size()) {
                throw std::runtime_error("Truncated LZ77 match token");
            }
            uint16_t dist = readUint16LE(compressed, pos);
            pos += 2;
            uint8_t len = compressed[pos++];
            if (dist == 0 || dist > output.size()) {
                throw std::runtime_error("Invalid LZ77 back-reference distance");
            }
            size_t start = output.size() - dist;
            for (uint8_t k = 0; k < len; ++k) {
                output.push_back(output[start + k]);
            }
        } else {
            throw std::runtime_error("Unknown LZ77 token flag");
        }
    }
    return output;
}

std::vector<uint8_t> compressData(const std::string& input, CompressionAlgo algo) {
    switch (algo) {
        case CompressionAlgo::Huffman:
            return huffmanCompress(input);
        case CompressionAlgo::LZ77:
            return lz77Compress(input);
        case CompressionAlgo::None:
        default:
            return std::vector<uint8_t>(input.begin(), input.end());
    }
}

std::string decompressData(const std::vector<uint8_t>& data, CompressionAlgo algo) {
    switch (algo) {
        case CompressionAlgo::Huffman:
            return huffmanDecompress(data);
        case CompressionAlgo::LZ77:
            return lz77Decompress(data);
        case CompressionAlgo::None:
        default:
            return std::string(data.begin(), data.end());
    }
}

CompressionMetrics benchmarkCompression(const std::string& input, CompressionAlgo algo) {
    CompressionMetrics m;
    m.algo = algo;
    m.originalBytes = input.size();

    auto t0 = std::chrono::steady_clock::now();
    std::vector<uint8_t> encoded = compressData(input, algo);
    auto t1 = std::chrono::steady_clock::now();
    std::string decoded = decompressData(encoded, algo);
    auto t2 = std::chrono::steady_clock::now();

    m.compressedBytes = encoded.size();
    m.encodeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    m.decodeMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
    m.losslessVerified = (decoded == input);
    return m;
}

}  // namespace travel::core
