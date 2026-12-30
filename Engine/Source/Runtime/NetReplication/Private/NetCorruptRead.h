#pragma once

#include <Core/Result.h>
#include <NetBase/NetBitReader.h>

namespace rocks::net {

// 상대가 규칙에 어긋난 글을 보냈다. reader를 실패로 두어 나머지도 읽지 않게 한다.
inline Result<void> Corrupt(NetBitReader& reader) noexcept {
    reader.MarkFailed();
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace rocks::net
