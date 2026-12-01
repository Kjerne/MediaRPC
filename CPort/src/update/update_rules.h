#pragma once
// The pure rules of the GitHub Releases updater (port of F1DockTimers' core/update_rules):
// version compare, which release and file to trust, signature policy. No network, no Windows
// calls, so they can be tested on their own.

#include "version.h"

#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <optional>

namespace mrpc::update {

// Derived from mrpc::REPO (version.h).
// The release list, not /releases/latest: 2.0 is first published without GitHub's
// "Latest" mark (1.0.1 / 1.0.2 only read Latest and must step through 1.0.3), and 2.x
// must still find its own updates while that mark sits on a 1.x release.
QString apiReleases();    // https://api.github.com/repos/<REPO>/releases?per_page=30
QString releasesPage();   // https://github.com/<REPO>/releases

inline constexpr qint64 CHECK_EVERY_S = 24 * 3600;
inline constexpr int FIRST_CHECK_MS = 30'000;
inline constexpr qint64 MAX_DOWNLOAD = 300LL * 1024 * 1024;
// Release files may only come from GitHub's own hosts.
inline const QStringList DOWNLOAD_HOSTS{QStringLiteral("github.com"), QStringLiteral("objects.githubusercontent.com"),
                                        QStringLiteral("release-assets.githubusercontent.com")};

struct Version {
    int major = 0, minor = 0, patch = 0;
    auto operator<=>(const Version&) const = default;
    QString text() const;
};
// "v1.0.3" / "1.0.3" -> 1.0.3; nullopt for anything else (e.g. pre-release tags).
std::optional<Version> parseVersion(const QString& text);
bool isNewer(const QString& remote, const QString& local);

// installed | other. "installed" = the Inno Setup copy (unins000.exe beside the exe, or under
// %LOCALAPPDATA%\Programs\MediaRPC). Any other copy opens the release page instead.
QString installKind(const QString& exePath, const QString& localAppData);

struct Asset {
    QString name, url, sha256;
    qint64 size = 0;
};

// The checksum list CI publishes with each release, and the maintainer's signature of it.
inline constexpr auto SUMS_NAME = "SHA256SUMS.txt";
inline constexpr auto SIG_NAME = "SHA256SUMS.txt.sig";
inline constexpr qint64 MAX_SUMS = 64 * 1024;

// "<sha256> <space or *><file name>" lines -> {file name: sha256 in lower case}. A name listed
// more than once is left out, so it can never be installed.
QHash<QString, QString> parseSums(const QByteArray& text);

// A release file by its exact name, downloaded from github.com (no digest required).
std::optional<Asset> namedAsset(const QJsonObject& release, const QString& name);
// The setup of a release ("installed" only): MediaRPC-<release version>-setup.exe with a sha256
// digest published by GitHub, downloaded from github.com.
std::optional<Asset> pickAsset(const QJsonObject& release, const QString& kind);

struct Release {
    QString version, tag, name, notes, url;
    QJsonObject raw;
    // Filled once SHA256SUMS.txt and its signature were fetched and checked: the signed list
    // (empty when the signature is missing or not by a release key).
    bool signatureChecked = false;
    QHash<QString, QString> signedSums;
};
// A published, non-draft, non-prerelease release with a plain version tag.
std::optional<Release> parseRelease(const QJsonValue& data);
// The newest such release from a /releases list that is newer than `local`.
std::optional<Release> newestRelease(const QJsonValue& list, const QString& local);

// Signed app -> the update must be validly signed by the same publisher. Unsigned app -> accept
// unsigned (the checksum is still required) or validly signed. Returns the reason when refused.
struct Signature {
    QString status, subject;   // Valid | NotSigned | HashMismatch | NotTrusted | UnknownError; signer subject
};
std::optional<QString> signatureProblem(const Signature& current, const Signature& update);

bool hostAllowed(const QString& host, const QStringList& hosts = DOWNLOAD_HOSTS);

// Remote text clamped to printable characters, at most `limit` code points.
QString safeText(const QString& value, int limit);

}  // namespace mrpc::update
