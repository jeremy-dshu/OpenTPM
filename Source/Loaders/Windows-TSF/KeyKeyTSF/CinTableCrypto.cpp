#include "CinTableCrypto.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <array>
#include <windows.h>
#include <bcrypt.h>
#include <cstdint>
#include <dpapi.h>
#include <limits>
#include <new>

namespace
{
    const std::array<unsigned char, 8> kContainerMagic = {
        'O', 'P', 'T', 'C', 'I', 'N', '0', '1'
    };
    const std::array<unsigned char, 8> kKeyMagic = {
        'O', 'P', 'T', 'K', 'E', 'Y', '0', '1'
    };
    const unsigned int kFormatVersion = 1;
    const unsigned int kAes256GcmAlgorithm = 1;
    const size_t kDataKeyBytes = 32;
    const size_t kKeyIdentifierBytes = 16;
    const size_t kNonceBytes = 12;
    const size_t kAuthenticationTagBytes = 16;
    const size_t kContainerAadBytes = 8 + 4 + 4 + kKeyIdentifierBytes + kNonceBytes + 8;
    const size_t kContainerHeaderBytes = kContainerAadBytes + kAuthenticationTagBytes;
    const size_t kKeyHeaderBytes = 8 + 4 + kKeyIdentifierBytes + 4;
    const unsigned char kDpapiEntropy[] =
        "OpenTPM.KeyKeyTSF.CinTable.DataKey.v1";

    bool IsSuccessful(NTSTATUS status)
    {
        return status >= 0;
    }

    void AppendUint32(std::vector<unsigned char>* output, unsigned int value)
    {
        output->push_back(static_cast<unsigned char>(value));
        output->push_back(static_cast<unsigned char>(value >> 8));
        output->push_back(static_cast<unsigned char>(value >> 16));
        output->push_back(static_cast<unsigned char>(value >> 24));
    }

    void AppendUint64(std::vector<unsigned char>* output, unsigned long long value)
    {
        for (unsigned int shift = 0; shift < 64; shift += 8)
            output->push_back(static_cast<unsigned char>(value >> shift));
    }

    bool ReadUint32(const std::vector<unsigned char>& input, size_t* offset,
        unsigned int* value)
    {
        if (!offset || !value || *offset > input.size() || input.size() - *offset < 4)
            return false;
        const size_t start = *offset;
        *value = static_cast<unsigned int>(input[start]) |
            (static_cast<unsigned int>(input[start + 1]) << 8) |
            (static_cast<unsigned int>(input[start + 2]) << 16) |
            (static_cast<unsigned int>(input[start + 3]) << 24);
        *offset += 4;
        return true;
    }

    bool ReadUint64(const std::vector<unsigned char>& input, size_t* offset,
        unsigned long long* value)
    {
        if (!offset || !value || *offset > input.size() || input.size() - *offset < 8)
            return false;
        unsigned long long result = 0;
        for (unsigned int shift = 0; shift < 64; shift += 8)
            result |= static_cast<unsigned long long>(input[*offset + shift / 8]) << shift;
        *offset += 8;
        *value = result;
        return true;
    }

    bool HasMagic(const std::vector<unsigned char>& input,
        const std::array<unsigned char, 8>& magic)
    {
        return input.size() >= magic.size() &&
            std::equal(magic.begin(), magic.end(), input.begin());
    }

    void SecureClearArray(unsigned char* bytes, size_t size)
    {
        if (bytes && size)
            SecureZeroMemory(bytes, size);
    }

    struct ScopedArrayWipe final
    {
        ScopedArrayWipe(unsigned char* data, size_t length) : bytes(data), size(length) {}
        ~ScopedArrayWipe() { SecureClearArray(bytes, size); }
        unsigned char* const bytes;
        const size_t size;
    };

    struct ScopedVectorWipe final
    {
        explicit ScopedVectorWipe(std::vector<unsigned char>* value) : bytes(value) {}
        ~ScopedVectorWipe() { KeyKeyTSF::CinTableCrypto::SecureClear(bytes); }
        std::vector<unsigned char>* const bytes;
    };

    struct DpapiOutput final
    {
        DATA_BLOB value = {};
        ~DpapiOutput()
        {
            if (value.pbData) {
                SecureClearArray(value.pbData, value.cbData);
                LocalFree(value.pbData);
            }
        }
    };

    struct ScopedCngHandles final
    {
        ScopedCngHandles(BCRYPT_ALG_HANDLE* provider, BCRYPT_KEY_HANDLE* secret)
            : algorithm(provider), key(secret) {}
        ~ScopedCngHandles()
        {
            if (*key) BCryptDestroyKey(*key);
            if (*algorithm) BCryptCloseAlgorithmProvider(*algorithm, 0);
        }
        BCRYPT_ALG_HANDLE* const algorithm;
        BCRYPT_KEY_HANDLE* const key;
    };

    bool ProtectDataKey(const unsigned char* dataKey,
        std::vector<unsigned char>* protectedKey)
    {
        if (!dataKey || !protectedKey)
            return false;
        DATA_BLOB input = {
            static_cast<DWORD>(kDataKeyBytes),
            const_cast<unsigned char*>(dataKey)
        };
        DATA_BLOB entropy = {
            static_cast<DWORD>(sizeof(kDpapiEntropy) - 1),
            const_cast<unsigned char*>(kDpapiEntropy)
        };
        DpapiOutput output;
        if (!CryptProtectData(&input, L"OpenTPM CIN data key", &entropy, nullptr,
            nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output.value)) {
            return false;
        }
        protectedKey->assign(output.value.pbData, output.value.pbData + output.value.cbData);
        return !protectedKey->empty();
    }

    bool UnprotectDataKey(const std::vector<unsigned char>& protectedKey,
        unsigned char* dataKey)
    {
        if (protectedKey.empty() ||
            protectedKey.size() > std::numeric_limits<DWORD>::max() || !dataKey) {
            return false;
        }
        DATA_BLOB input = {
            static_cast<DWORD>(protectedKey.size()),
            const_cast<unsigned char*>(protectedKey.data())
        };
        DATA_BLOB entropy = {
            static_cast<DWORD>(sizeof(kDpapiEntropy) - 1),
            const_cast<unsigned char*>(kDpapiEntropy)
        };
        DpapiOutput output;
        LPWSTR description = nullptr;
        if (!CryptUnprotectData(&input, &description, &entropy, nullptr, nullptr,
            CRYPTPROTECT_UI_FORBIDDEN, &output.value)) {
            return false;
        }
        if (description)
            LocalFree(description);
        const bool valid = output.value.cbData == kDataKeyBytes;
        if (valid)
            std::copy(output.value.pbData, output.value.pbData + output.value.cbData, dataKey);
        return valid;
    }

    bool TransformAesGcm(bool encrypt, const unsigned char* dataKey,
        const std::vector<unsigned char>& aad, const unsigned char* nonce,
        const unsigned char* input, size_t inputSize, unsigned char* tag,
        std::vector<unsigned char>* output) try
    {
        if (!dataKey || aad.empty() || !nonce || !input || !inputSize || !tag ||
            !output || inputSize > std::numeric_limits<ULONG>::max() ||
            aad.size() > std::numeric_limits<ULONG>::max()) {
            return false;
        }

        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_KEY_HANDLE key = nullptr;
        DWORD objectBytes = 0;
        DWORD propertyBytes = 0;
        std::vector<unsigned char> keyObject;
        ScopedVectorWipe wipeKeyObject(&keyObject);
        ScopedCngHandles closeHandles(&algorithm, &key);
        bool succeeded = false;

        do {
            if (!IsSuccessful(BCryptOpenAlgorithmProvider(&algorithm,
                BCRYPT_AES_ALGORITHM, nullptr, 0))) {
                break;
            }
            if (!IsSuccessful(BCryptSetProperty(algorithm, BCRYPT_CHAINING_MODE,
                reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                sizeof(BCRYPT_CHAIN_MODE_GCM), 0))) {
                break;
            }
            if (!IsSuccessful(BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
                reinterpret_cast<PUCHAR>(&objectBytes), sizeof(objectBytes),
                &propertyBytes, 0)) || !objectBytes) {
                break;
            }
            keyObject.assign(objectBytes, 0);
            if (!IsSuccessful(BCryptGenerateSymmetricKey(algorithm, &key,
                keyObject.data(), objectBytes, const_cast<PUCHAR>(dataKey),
                static_cast<ULONG>(kDataKeyBytes), 0))) {
                break;
            }

            BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authentication = {};
            BCRYPT_INIT_AUTH_MODE_INFO(authentication);
            authentication.pbNonce = const_cast<PUCHAR>(nonce);
            authentication.cbNonce = static_cast<ULONG>(kNonceBytes);
            authentication.pbAuthData = const_cast<PUCHAR>(aad.data());
            authentication.cbAuthData = static_cast<ULONG>(aad.size());
            authentication.pbTag = tag;
            authentication.cbTag = static_cast<ULONG>(kAuthenticationTagBytes);

            output->assign(inputSize, 0);
            ULONG resultBytes = 0;
            const NTSTATUS status = encrypt
                ? BCryptEncrypt(key, const_cast<PUCHAR>(input),
                    static_cast<ULONG>(inputSize), &authentication, nullptr, 0,
                    output->data(), static_cast<ULONG>(output->size()), &resultBytes, 0)
                : BCryptDecrypt(key, const_cast<PUCHAR>(input),
                    static_cast<ULONG>(inputSize), &authentication, nullptr, 0,
                    output->data(), static_cast<ULONG>(output->size()), &resultBytes, 0);
            if (!IsSuccessful(status) || resultBytes != inputSize)
                break;
            succeeded = true;
        } while (false);

        if (!succeeded)
            KeyKeyTSF::CinTableCrypto::SecureClear(output);
        return succeeded;
    }
    catch (const std::bad_alloc&) {
        KeyKeyTSF::CinTableCrypto::SecureClear(output);
        return false;
    }
}

namespace KeyKeyTSF
{
    void CinTableCrypto::SecureClear(std::vector<unsigned char>* bytes)
    {
        if (!bytes)
            return;
        if (!bytes->empty())
            SecureZeroMemory(bytes->data(), bytes->size());
        bytes->clear();
    }

    bool CinTableCrypto::Encrypt(const std::string& plaintext,
        std::vector<unsigned char>* protectedKeyFile,
        std::vector<unsigned char>* encryptedContainer) try
    {
        if (plaintext.empty() ||
            plaintext.size() > std::numeric_limits<ULONG>::max() ||
            !protectedKeyFile || !encryptedContainer) {
            return false;
        }
        protectedKeyFile->clear();
        encryptedContainer->clear();

        std::array<unsigned char, kDataKeyBytes> dataKey = {};
        ScopedArrayWipe wipeDataKey(dataKey.data(), dataKey.size());
        std::array<unsigned char, kKeyIdentifierBytes> keyIdentifier = {};
        std::array<unsigned char, kNonceBytes> nonce = {};
        std::array<unsigned char, kAuthenticationTagBytes> tag = {};
        std::vector<unsigned char> wrappedKey;
        ScopedVectorWipe wipeWrappedKey(&wrappedKey);
        std::vector<unsigned char> aad;
        std::vector<unsigned char> ciphertext;
        ScopedVectorWipe wipeCiphertext(&ciphertext);
        bool succeeded = false;

        do {
            if (!IsSuccessful(BCryptGenRandom(nullptr, dataKey.data(),
                static_cast<ULONG>(dataKey.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG)) ||
                !IsSuccessful(BCryptGenRandom(nullptr, keyIdentifier.data(),
                    static_cast<ULONG>(keyIdentifier.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG)) ||
                !IsSuccessful(BCryptGenRandom(nullptr, nonce.data(),
                    static_cast<ULONG>(nonce.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG))) {
                break;
            }
            if (!ProtectDataKey(dataKey.data(), &wrappedKey) ||
                wrappedKey.size() > std::numeric_limits<unsigned int>::max()) {
                break;
            }

            aad.insert(aad.end(), kContainerMagic.begin(), kContainerMagic.end());
            AppendUint32(&aad, kFormatVersion);
            AppendUint32(&aad, kAes256GcmAlgorithm);
            aad.insert(aad.end(), keyIdentifier.begin(), keyIdentifier.end());
            aad.insert(aad.end(), nonce.begin(), nonce.end());
            AppendUint64(&aad, static_cast<unsigned long long>(plaintext.size()));
            if (aad.size() != kContainerAadBytes ||
                !TransformAesGcm(true, dataKey.data(), aad, nonce.data(),
                    reinterpret_cast<const unsigned char*>(plaintext.data()),
                    plaintext.size(), tag.data(), &ciphertext)) {
                break;
            }

            protectedKeyFile->insert(protectedKeyFile->end(),
                kKeyMagic.begin(), kKeyMagic.end());
            AppendUint32(protectedKeyFile, kFormatVersion);
            protectedKeyFile->insert(protectedKeyFile->end(),
                keyIdentifier.begin(), keyIdentifier.end());
            AppendUint32(protectedKeyFile,
                static_cast<unsigned int>(wrappedKey.size()));
            protectedKeyFile->insert(protectedKeyFile->end(),
                wrappedKey.begin(), wrappedKey.end());

            encryptedContainer->insert(encryptedContainer->end(), aad.begin(), aad.end());
            encryptedContainer->insert(encryptedContainer->end(), tag.begin(), tag.end());
            encryptedContainer->insert(encryptedContainer->end(),
                ciphertext.begin(), ciphertext.end());
            succeeded = true;
        } while (false);

        SecureClearArray(dataKey.data(), dataKey.size());
        SecureClearArray(keyIdentifier.data(), keyIdentifier.size());
        SecureClearArray(nonce.data(), nonce.size());
        SecureClearArray(tag.data(), tag.size());
        SecureClear(&wrappedKey);
        SecureClear(&ciphertext);
        if (!succeeded) {
            SecureClear(protectedKeyFile);
            SecureClear(encryptedContainer);
        }
        return succeeded;
    }
    catch (const std::bad_alloc&) {
        SecureClear(protectedKeyFile);
        SecureClear(encryptedContainer);
        return false;
    }

    bool CinTableCrypto::Decrypt(const std::vector<unsigned char>& protectedKeyFile,
        const std::vector<unsigned char>& encryptedContainer,
        std::string* plaintext) try
    {
        if (!plaintext)
            return false;
        if (!plaintext->empty())
            SecureZeroMemory(plaintext->data(), plaintext->size());
        plaintext->clear();
        if (protectedKeyFile.size() < kKeyHeaderBytes ||
            encryptedContainer.size() <= kContainerHeaderBytes ||
            !HasMagic(protectedKeyFile, kKeyMagic) ||
            !HasMagic(encryptedContainer, kContainerMagic)) {
            return false;
        }

        size_t keyOffset = kKeyMagic.size();
        unsigned int keyVersion = 0;
        if (!ReadUint32(protectedKeyFile, &keyOffset, &keyVersion) ||
            keyVersion != kFormatVersion ||
            protectedKeyFile.size() - keyOffset < kKeyIdentifierBytes + 4) {
            return false;
        }
        std::array<unsigned char, kKeyIdentifierBytes> keyIdentifier = {};
        std::copy_n(protectedKeyFile.begin() + keyOffset, keyIdentifier.size(),
            keyIdentifier.begin());
        keyOffset += keyIdentifier.size();
        unsigned int wrappedBytes = 0;
        if (!ReadUint32(protectedKeyFile, &keyOffset, &wrappedBytes) || !wrappedBytes ||
            wrappedBytes != protectedKeyFile.size() - keyOffset) {
            SecureClearArray(keyIdentifier.data(), keyIdentifier.size());
            return false;
        }
        std::vector<unsigned char> wrappedKey(
            protectedKeyFile.begin() + keyOffset, protectedKeyFile.end());
        ScopedVectorWipe wipeWrappedKey(&wrappedKey);

        size_t containerOffset = kContainerMagic.size();
        unsigned int containerVersion = 0;
        unsigned int algorithm = 0;
        if (!ReadUint32(encryptedContainer, &containerOffset, &containerVersion) ||
            !ReadUint32(encryptedContainer, &containerOffset, &algorithm) ||
            containerVersion != kFormatVersion || algorithm != kAes256GcmAlgorithm ||
            encryptedContainer.size() - containerOffset <
                kKeyIdentifierBytes + kNonceBytes + 8 + kAuthenticationTagBytes) {
            SecureClearArray(keyIdentifier.data(), keyIdentifier.size());
            SecureClear(&wrappedKey);
            return false;
        }
        if (!std::equal(keyIdentifier.begin(), keyIdentifier.end(),
            encryptedContainer.begin() + containerOffset)) {
            SecureClearArray(keyIdentifier.data(), keyIdentifier.size());
            SecureClear(&wrappedKey);
            return false;
        }
        containerOffset += keyIdentifier.size();
        std::array<unsigned char, kNonceBytes> nonce = {};
        std::copy_n(encryptedContainer.begin() + containerOffset, nonce.size(), nonce.begin());
        containerOffset += nonce.size();
        unsigned long long plaintextBytes = 0;
        if (!ReadUint64(encryptedContainer, &containerOffset, &plaintextBytes) ||
            plaintextBytes == 0 || plaintextBytes > std::numeric_limits<ULONG>::max() ||
            encryptedContainer.size() - containerOffset < kAuthenticationTagBytes ||
            plaintextBytes != encryptedContainer.size() - containerOffset -
                kAuthenticationTagBytes) {
            SecureClearArray(keyIdentifier.data(), keyIdentifier.size());
            SecureClearArray(nonce.data(), nonce.size());
            SecureClear(&wrappedKey);
            return false;
        }
        std::array<unsigned char, kAuthenticationTagBytes> tag = {};
        std::copy_n(encryptedContainer.begin() + containerOffset, tag.size(), tag.begin());
        containerOffset += tag.size();

        std::array<unsigned char, kDataKeyBytes> dataKey = {};
        ScopedArrayWipe wipeDataKey(dataKey.data(), dataKey.size());
        std::vector<unsigned char> decrypted;
        ScopedVectorWipe wipeDecrypted(&decrypted);
        const std::vector<unsigned char> aad(encryptedContainer.begin(),
            encryptedContainer.begin() + kContainerAadBytes);
        const bool succeeded = UnprotectDataKey(wrappedKey, dataKey.data()) &&
            TransformAesGcm(false, dataKey.data(), aad, nonce.data(),
                encryptedContainer.data() + containerOffset,
                static_cast<size_t>(plaintextBytes), tag.data(), &decrypted);
        if (succeeded)
            plaintext->assign(reinterpret_cast<const char*>(decrypted.data()), decrypted.size());

        SecureClearArray(dataKey.data(), dataKey.size());
        SecureClearArray(keyIdentifier.data(), keyIdentifier.size());
        SecureClearArray(nonce.data(), nonce.size());
        SecureClearArray(tag.data(), tag.size());
        SecureClear(&wrappedKey);
        SecureClear(&decrypted);
        return succeeded;
    }
    catch (const std::bad_alloc&) {
        if (plaintext) {
            if (!plaintext->empty())
                SecureZeroMemory(plaintext->data(), plaintext->size());
            plaintext->clear();
        }
        return false;
    }
}
