#include "CinTableCrypto.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#include <windows.h>

namespace
{
    bool Contains(const std::vector<unsigned char>& bytes, const std::string& value)
    {
        return !value.empty() &&
            std::search(bytes.begin(), bytes.end(), value.begin(), value.end()) != bytes.end();
    }

    bool Require(bool condition, const char* message)
    {
        if (condition)
            return true;
        std::fprintf(stderr, "FAILED: %s\n", message);
        return false;
    }
}

int main()
{
    const std::string plaintext =
        "%selkey 1234567890\n"
        "%chardef begin\n"
        "ab \xe6\xb8\xac\xe8\xa9\xa6\n"
        "%chardef end\n";

    std::vector<unsigned char> key1;
    std::vector<unsigned char> container1;
    std::vector<unsigned char> key2;
    std::vector<unsigned char> container2;
    std::string decrypted;
    bool passed = true;

    passed = Require(KeyKeyTSF::CinTableCrypto::Encrypt(
        plaintext, &key1, &container1), "first encryption") && passed;
    passed = Require(KeyKeyTSF::CinTableCrypto::Encrypt(
        plaintext, &key2, &container2), "second encryption") && passed;
    passed = Require(key1 != key2 && container1 != container2,
        "fresh key identifier, key, and nonce") && passed;
    passed = Require(!Contains(key1, plaintext) && !Contains(container1, plaintext),
        "plaintext not embedded in managed files") && passed;
    passed = Require(KeyKeyTSF::CinTableCrypto::Decrypt(
        key1, container1, &decrypted) && decrypted == plaintext,
        "same-user DPAPI and AES-GCM round trip") && passed;

    std::vector<unsigned char> tamperedContainer = container1;
    tamperedContainer.back() ^= 0x01;
    passed = Require(!KeyKeyTSF::CinTableCrypto::Decrypt(
        key1, tamperedContainer, &decrypted), "ciphertext tampering rejected") && passed;

    tamperedContainer = container1;
    tamperedContainer[52] ^= 0x01;
    passed = Require(!KeyKeyTSF::CinTableCrypto::Decrypt(
        key1, tamperedContainer, &decrypted), "authentication tag tampering rejected") && passed;

    passed = Require(!KeyKeyTSF::CinTableCrypto::Decrypt(
        key2, container1, &decrypted), "mismatched protected key rejected") && passed;

    std::vector<unsigned char> tamperedKey = key1;
    tamperedKey.back() ^= 0x01;
    passed = Require(!KeyKeyTSF::CinTableCrypto::Decrypt(
        tamperedKey, container1, &decrypted), "DPAPI key blob tampering rejected") && passed;

    if (!decrypted.empty())
        SecureZeroMemory(decrypted.data(), decrypted.size());
    decrypted.clear();
    KeyKeyTSF::CinTableCrypto::SecureClear(&key1);
    KeyKeyTSF::CinTableCrypto::SecureClear(&key2);
    KeyKeyTSF::CinTableCrypto::SecureClear(&container1);
    KeyKeyTSF::CinTableCrypto::SecureClear(&container2);
    KeyKeyTSF::CinTableCrypto::SecureClear(&tamperedContainer);
    KeyKeyTSF::CinTableCrypto::SecureClear(&tamperedKey);

    if (!passed)
        return 1;
    std::puts("CinTableCrypto tests passed");
    return 0;
}
