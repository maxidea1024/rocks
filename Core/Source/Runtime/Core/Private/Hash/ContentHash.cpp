#include <Core/Hash/ContentHash.h>

#include "HexDigest.h"

namespace rocks {

void ContentHash::ToHex(char (&out)[HexBytes + 1]) const noexcept {
    detail::WriteHexDigest(bytes, Bytes, out);
}

Result<ContentHash> ContentHash::ParseHex(StringView text) noexcept {
    ContentHash hash;
    if (!detail::ReadHexDigest(text, hash.bytes, Bytes)) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<ContentHash>::Success(hash);
}

} // namespace rocks
