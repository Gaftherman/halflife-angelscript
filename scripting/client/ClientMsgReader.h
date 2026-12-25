#pragma once

#include <cstdint>
#include <cstring>
#include <string>

namespace hl::scripting::client {

class ClientMsgReader {
public:
    void BeginRead(const void* buf, int size) noexcept {
        m_data = static_cast<const std::uint8_t*>(buf);
        m_size = (buf != nullptr && size > 0) ? size : 0;
        m_readCount = 0;
        m_badRead = (buf == nullptr && size > 0) || size < 0;
    }

    void Clear() noexcept {
        m_data = nullptr;
        m_size = 0;
        m_readCount = 0;
        m_badRead = false;
    }

    int ReadOk() const noexcept {
        return !m_badRead ? 1 : 0;
    }

    int ReadChar() noexcept {
        if (!HasBytes(1)) {
            m_badRead = true;
            return -1;
        }
        const int c = static_cast<std::int8_t>(m_data[m_readCount]);
        ++m_readCount;
        return c;
    }

    int ReadByte() noexcept {
        if (!HasBytes(1)) {
            m_badRead = true;
            return -1;
        }
        const int c = m_data[m_readCount];
        ++m_readCount;
        return c;
    }

    int ReadShort() noexcept {
        if (!HasBytes(2)) {
            m_badRead = true;
            return -1;
        }
        const std::uint16_t raw = static_cast<std::uint16_t>(m_data[m_readCount]) |
                                  static_cast<std::uint16_t>(static_cast<std::uint16_t>(m_data[m_readCount + 1]) << 8);
        m_readCount += 2;
        return static_cast<std::int16_t>(raw);
    }

    int ReadWord() noexcept {
        return ReadShort();
    }

    int ReadLong() noexcept {
        if (!HasBytes(4)) {
            m_badRead = true;
            return -1;
        }
        const std::uint32_t raw = static_cast<std::uint32_t>(m_data[m_readCount]) |
                                  (static_cast<std::uint32_t>(m_data[m_readCount + 1]) << 8) |
                                  (static_cast<std::uint32_t>(m_data[m_readCount + 2]) << 16) |
                                  (static_cast<std::uint32_t>(m_data[m_readCount + 3]) << 24);
        m_readCount += 4;
        return static_cast<std::int32_t>(raw);
    }

    float ReadFloat() noexcept {
        if (!HasBytes(4)) {
            m_badRead = true;
            return -1.0f;
        }
        float out = 0.0f;
        std::memcpy(&out, m_data + m_readCount, sizeof(float));
        m_readCount += 4;
        return out;
    }

    float ReadCoord() noexcept {
        return static_cast<float>(ReadShort()) * (1.0f / 8.0f);
    }

    float ReadAngle() noexcept {
        return static_cast<float>(ReadChar()) * (360.0f / 256.0f);
    }

    float ReadHiResAngle() noexcept {
        return static_cast<float>(ReadShort()) * (360.0f / 65536.0f);
    }

    std::string ReadString() {
        std::string out;
        while (true) {
            if (!HasBytes(1)) {
                m_badRead = true;
                break;
            }
            const int c = ReadChar();
            if (c == 0 || c == -1) {
                break;
            }
            if (out.size() < 2047) {
                out.push_back(static_cast<char>(c));
            }
        }
        return out;
    }

private:
    bool HasBytes(int n) const noexcept {
        return n >= 0 && m_data != nullptr && m_readCount >= 0 && m_size >= m_readCount && (m_size - m_readCount) >= n;
    }

    const std::uint8_t* m_data = nullptr;
    int m_size = 0;
    int m_readCount = 0;
    bool m_badRead = false;
};

} // namespace hl::scripting::client
