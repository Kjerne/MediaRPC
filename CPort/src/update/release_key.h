#pragma once
// Public half of the MediaRPC release key (ECDSA P-256), written by tools/new-release-key.ps1.
// The updater installs a release only if its SHA256SUMS.txt carries a valid signature by one of
// these keys; the private key never leaves the maintainer's PC. Each entry is 128 hex digits: the
// curve point's X then Y. More than one key is allowed while changing keys.

namespace mrpc::update {

inline constexpr const char* RELEASE_PUBLIC_KEYS[] = {
    // keys:begin
    "c14c0148ae0fa94cd477fe72bf6511425886bfadb45d9021e66566e3b5bd6fe1b45d748005854cdf166a80eb47c0f278a106553b62220a276d5f6fc2b6a9938c",  // created 2026-12-01
    // keys:end
    nullptr,
};

}  // namespace mrpc::update
