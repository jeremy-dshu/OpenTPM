#pragma once

#include <string>
#include <vector>

namespace KeyKeyTSF
{
    class CinTableCrypto final
    {
    public:
        static bool Encrypt(const std::string& plaintext,
            std::vector<unsigned char>* protectedKeyFile,
            std::vector<unsigned char>* encryptedContainer);
        static bool Decrypt(const std::vector<unsigned char>& protectedKeyFile,
            const std::vector<unsigned char>& encryptedContainer,
            std::string* plaintext);
        static void SecureClear(std::vector<unsigned char>* bytes);
    };
}
