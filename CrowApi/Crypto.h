#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Password hashing, tokens, and TOTP. Passwords use Argon2id through libsodium.
// Session secrets are random and stored only as SHA-256 hashes.
namespace crypto
{
    void init();

    std::string hashPassword(const std::string& password);
    bool verifyPassword(const std::string& password, const std::string& hash);

    // 32 random bytes, encoded so they can travel in a header or a JSON body.
    std::string randomToken();
    std::string sha256Hex(std::string_view value);
    bool equal(std::string_view left, std::string_view right);

    std::string randomBase32Secret();
    std::string totpCode(const std::string& base32Secret, std::int64_t unixSeconds);
    bool verifyTotp(const std::string& base32Secret, const std::string& code, std::int64_t unixSeconds);

    std::string seal(const std::string& plaintext, const std::vector<unsigned char>& key);
    std::string open(const std::string& sealed, const std::vector<unsigned char>& key);
    std::vector<unsigned char> loadOrCreateKey(const std::string& path);
}
