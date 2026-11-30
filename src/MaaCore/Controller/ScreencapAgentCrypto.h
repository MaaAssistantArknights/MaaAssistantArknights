#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include <CommonCrypto/CommonDigest.h>
#include <CommonCrypto/CommonHMAC.h>

// ScreencapAgent 协议 v3 专用：为独立 TCP 连接提供双向认证、会话密钥派生和记录加密认证。
// 字节布局须与设备端 Agent.java 保持一致；这里仅提供密码操作，连接状态与长度校验由调用方管理。
namespace asst::screencap_agent_crypto
{
using Digest = std::array<uint8_t, CC_SHA256_DIGEST_LENGTH>;

// 宿主模块仅在 macOS 编译，直接使用系统密码库，避免维护 SHA-256 / HMAC 实现。
// CommonCrypto 的单次更新长度参数是 CC_LONG；分块以支持大于该上限的输入。
inline Digest sha256(std::span<const uint8_t> input)
{
    CC_SHA256_CTX context;
    CC_SHA256_Init(&context);
    while (!input.empty()) {
        const auto chunk =
            static_cast<CC_LONG>((std::min)(input.size(), size_t { std::numeric_limits<CC_LONG>::max() }));
        CC_SHA256_Update(&context, input.data(), chunk);
        input = input.subspan(chunk);
    }
    Digest result {};
    CC_SHA256_Final(result.data(), &context);
    return result;
}

// 通用 HMAC-SHA256，主要用于测试标准向量。
inline Digest hmac_sha256(std::span<const uint8_t> key, std::span<const uint8_t> message)
{
    Digest result {};
    CCHmac(kCCHmacAlgSHA256, key.data(), key.size(), message.data(), message.size(), result.data());
    return result;
}

// 计算 HMAC(key, label || host_nonce || agent_nonce)。不同 label 用于隔离认证用途与会话密钥；
// label 必须与设备端一致，nonce 的长度由协议握手固定。
inline Digest labeled_hmac(
    std::span<const uint8_t> key,
    std::string_view label,
    std::span<const uint8_t> host_nonce,
    std::span<const uint8_t> agent_nonce)
{
    CCHmacContext context;
    CCHmacInit(&context, kCCHmacAlgSHA256, key.data(), key.size());
    CCHmacUpdate(&context, label.data(), label.size());
    CCHmacUpdate(&context, host_nonce.data(), host_nonce.size());
    CCHmacUpdate(&context, agent_nonce.data(), agent_nonce.size());
    Digest result {};
    CCHmacFinal(&context, result.data());
    return result;
}

// 协议记录长度使用 4 字节大端序；ChaCha20 内部状态字则按小端序读取。
inline void append_be32(std::vector<uint8_t>& output, uint32_t value)
{
    output.push_back(static_cast<uint8_t>(value >> 24));
    output.push_back(static_cast<uint8_t>(value >> 16));
    output.push_back(static_cast<uint8_t>(value >> 8));
    output.push_back(static_cast<uint8_t>(value));
}

// 读取 ChaCha20 状态中的 32 位小端序字。
inline uint32_t read_le32(const uint8_t* data)
{
    return static_cast<uint32_t>(data[0]) | static_cast<uint32_t>(data[1]) << 8 | static_cast<uint32_t>(data[2]) << 16 |
           static_cast<uint32_t>(data[3]) << 24;
}

inline uint32_t rotate_left(uint32_t value, unsigned count)
{
    return (value << count) | (value >> (32 - count));
}

inline void quarter_round(uint32_t& a, uint32_t& b, uint32_t& c, uint32_t& d)
{
    a += b;
    d = rotate_left(d ^ a, 16);
    c += d;
    b = rotate_left(b ^ c, 12);
    a += b;
    d = rotate_left(d ^ a, 8);
    c += d;
    b = rotate_left(b ^ c, 7);
}

// ChaCha20 block 函数：counter 位于状态字 12，sequence 的低/高 32 位位于 13/14，字 15 固定为 0。
// 这是协议 v3 的 nonce/counter 布局；CommonCrypto 没有公开的 ChaCha20 接口，不要单独改动此布局。
inline std::array<uint8_t, 64> chacha20_block(const Digest& key, uint64_t sequence, uint32_t counter)
{
    const std::array<uint32_t, 16> initial = {
        0x61707865,
        0x3320646e,
        0x79622d32,
        0x6b206574,
        read_le32(key.data()),
        read_le32(key.data() + 4),
        read_le32(key.data() + 8),
        read_le32(key.data() + 12),
        read_le32(key.data() + 16),
        read_le32(key.data() + 20),
        read_le32(key.data() + 24),
        read_le32(key.data() + 28),
        counter,
        static_cast<uint32_t>(sequence),
        static_cast<uint32_t>(sequence >> 32),
        0,
    };
    auto state = initial;
    for (int round = 0; round < 10; ++round) {
        quarter_round(state[0], state[4], state[8], state[12]);
        quarter_round(state[1], state[5], state[9], state[13]);
        quarter_round(state[2], state[6], state[10], state[14]);
        quarter_round(state[3], state[7], state[11], state[15]);
        quarter_round(state[0], state[5], state[10], state[15]);
        quarter_round(state[1], state[6], state[11], state[12]);
        quarter_round(state[2], state[7], state[8], state[13]);
        quarter_round(state[3], state[4], state[9], state[14]);
    }
    std::array<uint8_t, 64> output {};
    for (size_t i = 0; i < state.size(); ++i) {
        const uint32_t word = state[i] + initial[i];
        for (size_t byte = 0; byte < 4; ++byte) {
            output[i * 4 + byte] = static_cast<uint8_t>(word >> (byte * 8));
        }
    }
    return output;
}

// 将 ChaCha20 密钥流与数据异或；同一操作用于加密和解密。
// 调用方须对同一密钥确保 sequence 不重复，并按连接方向使用独立密钥。
inline void crypt(std::span<uint8_t> data, const Digest& key, uint64_t sequence)
{
    size_t offset = 0;
    for (uint32_t counter = 0; offset < data.size(); ++counter) {
        const auto block = chacha20_block(key, sequence, counter);
        const size_t count = (std::min)(block.size(), data.size() - offset);
        for (size_t i = 0; i < count; ++i) {
            data[offset + i] ^= block[i];
        }
        offset += count;
    }
}

// 认证 "record" || direction || sequence(be64) || ciphertext_length(be32) || ciphertext。
// 发送方只写入结果前 16 字节；接收方须先验证标签，再解密。调用方须保证密文长度不超过 uint32_t。
inline Digest record_tag(const Digest& key, uint8_t direction, uint64_t sequence, std::span<const uint8_t> ciphertext)
{
    std::array<uint8_t, 19> header { 'r', 'e', 'c', 'o', 'r', 'd', direction };
    for (size_t i = 0; i < 8; ++i) {
        header[7 + i] = static_cast<uint8_t>(sequence >> (56 - i * 8));
    }
    for (size_t i = 0; i < 4; ++i) {
        header[15 + i] = static_cast<uint8_t>(static_cast<uint32_t>(ciphertext.size()) >> (24 - i * 8));
    }
    // 分段认证记录头与密文，无需为大帧分配并复制整条 HMAC 输入。
    CCHmacContext context;
    CCHmacInit(&context, kCCHmacAlgSHA256, key.data(), key.size());
    CCHmacUpdate(&context, header.data(), header.size());
    CCHmacUpdate(&context, ciphertext.data(), ciphertext.size());
    Digest result {};
    CCHmacFinal(&context, result.data());
    return result;
}

// 等长时遍历所有字节再给出结果，避免因首个不匹配字节的位置泄露认证值信息。
inline bool secure_equal(std::span<const uint8_t> left, std::span<const uint8_t> right)
{
    if (left.size() != right.size()) {
        return false;
    }
    uint8_t difference = 0;
    for (size_t i = 0; i < left.size(); ++i) {
        difference |= left[i] ^ right[i];
    }
    return difference == 0;
}
} // namespace asst::screencap_agent_crypto
