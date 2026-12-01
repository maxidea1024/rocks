#include <Core/Build/BuildFingerprint.h>

#include "../Hash/HexDigest.h"

namespace rocks {

void BuildFingerprint::ToHex(char (&out)[HexBytes + 1]) const noexcept {
    detail::WriteHexDigest(bytes, Bytes, out);
}

Result<BuildFingerprint> BuildFingerprint::ParseHex(StringView text) noexcept {
    BuildFingerprint fingerprint;
    if (!detail::ReadHexDigest(text, fingerprint.bytes, Bytes)) {
        return Result<BuildFingerprint>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<BuildFingerprint>::Success(fingerprint);
}

} // namespace rocks
