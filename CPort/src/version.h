#pragma once
// Single source of truth for the version (CMakeLists.txt parses MRPC_VERSION_STR).
// The port starts at 2.0.0 so the updater never offers the Python 1.x builds to it.

#define MRPC_VERSION_STR "2.0.0"

namespace mrpc {
inline constexpr auto APP_TITLE = "MediaRPC";
inline constexpr auto VERSION = MRPC_VERSION_STR;
inline constexpr auto REPO = "Kjerne/MediaRPC";
inline constexpr auto USER_AGENT = "MediaRPC/" MRPC_VERSION_STR " (+https://github.com/Kjerne/MediaRPC)";
}  // namespace mrpc
