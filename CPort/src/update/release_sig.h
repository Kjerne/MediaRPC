#pragma once
// Windows' own crypto for the updater: ECDSA P-256 signature check of the release checksum
// list (BCrypt) and the Authenticode signature of an exe (WinVerifyTrust).

#include "update_rules.h"

#include <QByteArray>
#include <QList>

namespace mrpc::releasesig {

// True if `signature` (64 bytes, IEEE P1363 r||s) is a valid ECDSA P-256 / SHA-256 signature of
// `data` by `publicKey` (64 bytes, X||Y).
bool verify(const QByteArray& data, const QByteArray& signature, const QByteArray& publicKey);

// The keys built into this app (release_key.h), decoded; malformed entries are skipped.
QList<QByteArray> builtInKeys();

// True if any of `keys` signed `data`.
bool verifyAny(const QByteArray& data, const QByteArray& signature, const QList<QByteArray>& keys);

// Status names as PowerShell reports them: Valid, NotSigned, HashMismatch, NotTrusted,
// UnknownError. The subject is the signer certificate's subject, only for a valid signature.
update::Signature authenticode(const QString& path);

}  // namespace mrpc::releasesig
