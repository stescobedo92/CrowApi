#include "Crypto.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

#include <sodium.h>

namespace
{
    constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

    std::string base64Url(const unsigned char* data, std::size_t size)
    {
        std::string out(sodium_base64_ENCODED_LEN(size, sodium_base64_VARIANT_URLSAFE_NO_PADDING), '\0');
        sodium_bin2base64(out.data(), out.size(), data, size, sodium_base64_VARIANT_URLSAFE_NO_PADDING);
        out.resize(std::strlen(out.c_str()));
        return out;
    }

    std::vector<unsigned char> base32Decode(const std::string& text)
    {
        std::vector<unsigned char> out;
        int buffer = 0;
        int bits = 0;
        for (unsigned char ch : text)
        {
            if (ch == '=' || ch == ' ') continue;
            const char* found = std::strchr(kAlphabet, static_cast<char>(std::toupper(ch)));
            if (found == nullptr) throw std::invalid_argument("invalid base32");
            buffer = (buffer << 5) | static_cast<int>(found - kAlphabet);
            bits += 5;
            if (bits >= 8)
            {
                bits -= 8;
                out.push_back(static_cast<unsigned char>((buffer >> bits) & 0xFF));
            }
        }
        return out;
    }

    std::string base32Encode(const unsigned char* data, std::size_t size)
    {
        std::string out;
        int buffer = 0;
        int bits = 0;
        for (std::size_t i = 0; i < size; ++i)
        {
            buffer = (buffer << 8) | data[i];
            bits += 8;
            while (bits >= 5)
            {
                bits -= 5;
                out.push_back(kAlphabet[(buffer >> bits) & 31]);
            }
        }
        if (bits > 0) out.push_back(kAlphabet[(buffer << (5 - bits)) & 31]);
        return out;
    }

    // SHA-1 is required by RFC 6238 authenticator apps. It is not used for passwords.
    std::array<unsigned char, 20> sha1(const unsigned char* data, std::size_t size)
    {
        std::uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
        std::vector<unsigned char> message(data, data + size);
        const std::uint64_t bitLength = static_cast<std::uint64_t>(size) * 8;
        message.push_back(0x80);
        while (message.size() % 64 != 56) message.push_back(0);
        for (int i = 7; i >= 0; --i) message.push_back(static_cast<unsigned char>((bitLength >> (i * 8)) & 0xFF));

        for (std::size_t offset = 0; offset < message.size(); offset += 64)
        {
            std::uint32_t w[80];
            for (int i = 0; i < 16; ++i)
            {
                w[i] = (message[offset + i * 4] << 24) | (message[offset + i * 4 + 1] << 16)
                     | (message[offset + i * 4 + 2] << 8) | message[offset + i * 4 + 3];
            }
            for (int i = 16; i < 80; ++i)
            {
                const std::uint32_t value = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
                w[i] = (value << 1) | (value >> 31);
            }
            std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
            for (int i = 0; i < 80; ++i)
            {
                std::uint32_t f, k;
                if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999; }
                else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
                else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
                else { f = b ^ c ^ d; k = 0xCA62C1D6; }
                const std::uint32_t next = ((a << 5) | (a >> 27)) + f + e + k + w[i];
                e = d; d = c; c = (b << 30) | (b >> 2); b = a; a = next;
            }
            h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
        }

        std::array<unsigned char, 20> digest{};
        for (int i = 0; i < 5; ++i)
        {
            digest[i * 4] = static_cast<unsigned char>(h[i] >> 24);
            digest[i * 4 + 1] = static_cast<unsigned char>(h[i] >> 16);
            digest[i * 4 + 2] = static_cast<unsigned char>(h[i] >> 8);
            digest[i * 4 + 3] = static_cast<unsigned char>(h[i]);
        }
        return digest;
    }

    std::array<unsigned char, 20> hmacSha1(const std::vector<unsigned char>& key, const unsigned char* data, std::size_t size)
    {
        std::array<unsigned char, 64> block{};
        if (key.size() > block.size())
        {
            const auto digest = sha1(key.data(), key.size());
            std::copy(digest.begin(), digest.end(), block.begin());
        }
        else
        {
            std::copy(key.begin(), key.end(), block.begin());
        }
        std::array<unsigned char, 64> innerPad{}, outerPad{};
        for (std::size_t i = 0; i < block.size(); ++i)
        {
            innerPad[i] = static_cast<unsigned char>(block[i] ^ 0x36);
            outerPad[i] = static_cast<unsigned char>(block[i] ^ 0x5C);
        }
        std::vector<unsigned char> inner(innerPad.begin(), innerPad.end());
        inner.insert(inner.end(), data, data + size);
        const auto innerDigest = sha1(inner.data(), inner.size());
        std::vector<unsigned char> outer(outerPad.begin(), outerPad.end());
        outer.insert(outer.end(), innerDigest.begin(), innerDigest.end());
        return sha1(outer.data(), outer.size());
    }
}

namespace crypto
{
    void init()
    {
        if (sodium_init() < 0) throw std::runtime_error("libsodium could not be initialized");
    }

    std::string hashPassword(const std::string& password)
    {
        std::string hash(crypto_pwhash_STRBYTES, '\0');
        if (crypto_pwhash_str(hash.data(), password.c_str(), password.size(),
                              crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE) != 0)
        {
            throw std::runtime_error("password hashing failed");
        }
        hash.resize(std::strlen(hash.c_str()));
        return hash;
    }

    bool verifyPassword(const std::string& password, const std::string& hash)
    {
        return crypto_pwhash_str_verify(hash.c_str(), password.c_str(), password.size()) == 0;
    }

    std::string randomToken()
    {
        unsigned char bytes[32];
        randombytes_buf(bytes, sizeof bytes);
        return base64Url(bytes, sizeof bytes);
    }

    std::string sha256Hex(std::string_view value)
    {
        unsigned char digest[crypto_hash_sha256_BYTES];
        crypto_hash_sha256(digest, reinterpret_cast<const unsigned char*>(value.data()), value.size());
        std::string hex(sizeof digest * 2 + 1, '\0');
        sodium_bin2hex(hex.data(), hex.size(), digest, sizeof digest);
        hex.resize(sizeof digest * 2);
        return hex;
    }

    bool equal(std::string_view left, std::string_view right)
    {
        if (left.size() != right.size()) return false;
        return sodium_memcmp(left.data(), right.data(), left.size()) == 0;
    }

    std::string randomBase32Secret()
    {
        unsigned char bytes[20];
        randombytes_buf(bytes, sizeof bytes);
        return base32Encode(bytes, sizeof bytes);
    }

    std::string totpCode(const std::string& base32Secret, std::int64_t unixSeconds)
    {
        const auto key = base32Decode(base32Secret);
        const std::uint64_t counter = static_cast<std::uint64_t>(unixSeconds / 30);
        unsigned char message[8];
        for (int i = 7; i >= 0; --i) message[i] = static_cast<unsigned char>((counter >> ((7 - i) * 8)) & 0xFF);
        const auto digest = hmacSha1(key, message, sizeof message);
        const int offset = digest[19] & 0x0F;
        const int binary = ((digest[offset] & 0x7F) << 24) | (digest[offset + 1] << 16)
                         | (digest[offset + 2] << 8) | digest[offset + 3];
        char code[7];
        std::snprintf(code, sizeof code, "%06d", binary % 1000000);
        return code;
    }

    bool verifyTotp(const std::string& base32Secret, const std::string& code, std::int64_t unixSeconds)
    {
        if (code.size() != 6) return false;
        for (int step = -1; step <= 1; ++step)
        {
            if (equal(totpCode(base32Secret, unixSeconds + step * 30), code)) return true;
        }
        return false;
    }

    std::string seal(const std::string& plaintext, const std::vector<unsigned char>& key)
    {
        if (key.size() != crypto_secretbox_KEYBYTES) throw std::invalid_argument("invalid data key");
        unsigned char nonce[crypto_secretbox_NONCEBYTES];
        randombytes_buf(nonce, sizeof nonce);
        std::vector<unsigned char> boxed(crypto_secretbox_MACBYTES + plaintext.size());
        crypto_secretbox_easy(boxed.data(), reinterpret_cast<const unsigned char*>(plaintext.data()),
                              plaintext.size(), nonce, key.data());
        std::vector<unsigned char> packed(sizeof nonce + boxed.size());
        std::copy(nonce, nonce + sizeof nonce, packed.begin());
        std::copy(boxed.begin(), boxed.end(), packed.begin() + sizeof nonce);
        return base64Url(packed.data(), packed.size());
    }

    std::string open(const std::string& sealed, const std::vector<unsigned char>& key)
    {
        std::vector<unsigned char> packed(sealed.size());
        std::size_t written = 0;
        if (sodium_base642bin(packed.data(), packed.size(), sealed.c_str(), sealed.size(), nullptr, &written, nullptr,
                              sodium_base64_VARIANT_URLSAFE_NO_PADDING) != 0
            || written < crypto_secretbox_NONCEBYTES + crypto_secretbox_MACBYTES)
        {
            throw std::runtime_error("stored secret could not be read");
        }
        packed.resize(written);
        std::string plain(packed.size() - crypto_secretbox_NONCEBYTES - crypto_secretbox_MACBYTES, '\0');
        if (crypto_secretbox_open_easy(reinterpret_cast<unsigned char*>(plain.data()),
                                       packed.data() + crypto_secretbox_NONCEBYTES,
                                       packed.size() - crypto_secretbox_NONCEBYTES,
                                       packed.data(), key.data()) != 0)
        {
            throw std::runtime_error("stored secret could not be read");
        }
        return plain;
    }

    std::vector<unsigned char> loadOrCreateKey(const std::string& path)
    {
        std::vector<unsigned char> key(crypto_secretbox_KEYBYTES);
        std::ifstream in(path, std::ios::binary);
        if (in)
        {
            in.read(reinterpret_cast<char*>(key.data()), static_cast<std::streamsize>(key.size()));
            if (in.gcount() != static_cast<std::streamsize>(key.size())) throw std::runtime_error("data key file is truncated");
            return key;
        }
        randombytes_buf(key.data(), key.size());
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("could not write the data key file");
        out.write(reinterpret_cast<const char*>(key.data()), static_cast<std::streamsize>(key.size()));
        return key;
    }
}
