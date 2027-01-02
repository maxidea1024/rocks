#pragma once

#include <Base/Types.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Span.h>

namespace rocks::plant {

// bytes를 지문에 넣는다. 길이를 먼저 넣어 이어 붙인 두 값이 섞이지 않게 한다.
inline void HashPlantPart(ContentHasher& hasher, Span<const uint8> bytes) noexcept {
    const auto size = static_cast<uint64>(bytes.Size());
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&size), sizeof(size)));
    hasher.Update(bytes);
}

} // namespace rocks::plant
