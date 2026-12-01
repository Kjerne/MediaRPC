#include "release_sig.h"

#include "release_key.h"

#include <QCryptographicHash>
#include <QDir>
#include <QRegularExpression>
#include <cstring>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// windows.h first; these need its types.
#include <bcrypt.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>

namespace mrpc::releasesig {

bool verify(const QByteArray& data, const QByteArray& signature, const QByteArray& publicKey) {
    if (signature.size() != 64 || publicKey.size() != 64) return false;
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) != 0) return false;
    // BCRYPT_ECCPUBLIC_BLOB: the header, then X and Y.
    std::vector<unsigned char> blob(sizeof(BCRYPT_ECCKEY_BLOB) + 64);
    auto* header = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob.data());
    header->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    header->cbKey = 32;
    std::memcpy(blob.data() + sizeof(BCRYPT_ECCKEY_BLOB), publicKey.constData(), 64);
    BCRYPT_KEY_HANDLE key = nullptr;
    bool ok = false;
    if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, blob.data(), static_cast<ULONG>(blob.size()), 0) == 0) {
        QByteArray digest = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
        QByteArray sig = signature;
        ok = BCryptVerifySignature(key, nullptr, reinterpret_cast<PUCHAR>(digest.data()), static_cast<ULONG>(digest.size()),
                                   reinterpret_cast<PUCHAR>(sig.data()), static_cast<ULONG>(sig.size()), 0) == 0;
        BCryptDestroyKey(key);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

QList<QByteArray> builtInKeys() {
    static const QRegularExpression hex128(QStringLiteral("^[0-9a-fA-F]{128}$"));
    QList<QByteArray> keys;
    for (const char* const* k = update::RELEASE_PUBLIC_KEYS; *k; ++k)
        if (hex128.match(QLatin1StringView(*k)).hasMatch()) keys << QByteArray::fromHex(*k);
    return keys;
}

bool verifyAny(const QByteArray& data, const QByteArray& signature, const QList<QByteArray>& keys) {
    for (const QByteArray& k : keys)
        if (verify(data, signature, k)) return true;
    return false;
}

update::Signature authenticode(const QString& path) {
    const std::wstring file = QDir::toNativeSeparators(path).toStdWString();
    WINTRUST_FILE_INFO fi{};
    fi.cbStruct = sizeof(fi);
    fi.pcwszFilePath = file.c_str();
    WINTRUST_DATA wd{};
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE;   // as Get-AuthenticodeSignature: no network lookups
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG rc = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);

    update::Signature out;
    switch (static_cast<DWORD>(rc)) {
    case ERROR_SUCCESS: out.status = QStringLiteral("Valid"); break;
    case static_cast<DWORD>(TRUST_E_NOSIGNATURE):
    case static_cast<DWORD>(TRUST_E_SUBJECT_FORM_UNKNOWN):
    case static_cast<DWORD>(TRUST_E_PROVIDER_UNKNOWN): out.status = QStringLiteral("NotSigned"); break;
    case static_cast<DWORD>(TRUST_E_BAD_DIGEST): out.status = QStringLiteral("HashMismatch"); break;
    case static_cast<DWORD>(CERT_E_UNTRUSTEDROOT):
    case static_cast<DWORD>(CERT_E_CHAINING):
    case static_cast<DWORD>(TRUST_E_EXPLICIT_DISTRUST):
    case static_cast<DWORD>(CERT_E_EXPIRED): out.status = QStringLiteral("NotTrusted"); break;
    default: out.status = QStringLiteral("UnknownError"); break;
    }
    if (out.status == u"Valid") {
        // The signer's subject in .NET's X509Certificate.Subject form ("CN=..., O=..., C=...").
        if (CRYPT_PROVIDER_DATA* pd = WTHelperProvDataFromStateData(wd.hWVTStateData))
            if (CRYPT_PROVIDER_SGNR* sg = WTHelperGetProvSignerFromChain(pd, 0, FALSE, 0))
                if (sg->csCertChain > 0 && sg->pasCertChain && sg->pasCertChain[0].pCert) {
                    const PCERT_INFO ci = sg->pasCertChain[0].pCert->pCertInfo;
                    const DWORD flags = CERT_X500_NAME_STR | CERT_NAME_STR_REVERSE_FLAG;
                    const DWORD n = CertNameToStrW(X509_ASN_ENCODING, &ci->Subject, flags, nullptr, 0);
                    if (n > 1) {
                        std::wstring buf(n, L'\0');
                        CertNameToStrW(X509_ASN_ENCODING, &ci->Subject, flags, buf.data(), n);
                        out.subject = QString::fromWCharArray(buf.c_str());
                    }
                }
    }
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);
    return out;
}

}  // namespace mrpc::releasesig
