// 스크립트 brush의 상태 해시에 값 넣기(Docs/Design/Terrain 18.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushHashing.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Span.h>
#include <Platform/Memory.h>

namespace rocks {

void AddTerrainBrushHash(ContentHasher& hasher, uint64 value) noexcept {
    uint8 bytes[sizeof(uint64)];
    for (usize index = 0; index < sizeof(uint64); ++index) {
        bytes[index] = static_cast<uint8>(value >> (index * 8));
    }

    hasher.Update(Span<const uint8>(bytes, sizeof(bytes)));
}

void AddTerrainBrushHash(ContentHasher& hasher, double value) noexcept {
    // 0과 -0은 같은 자리다.
    const double plain = value == 0.0 ? 0.0 : value;
    uint64 bits = 0;
    platform::MemoryCopy(&bits, &plain, sizeof(bits));
    AddTerrainBrushHash(hasher, bits);
}

void AddTerrainBrushHash(ContentHasher& hasher, const Guid& value) noexcept {
    AddTerrainBrushHash(hasher, value.high);
    AddTerrainBrushHash(hasher, value.low);
}

void AddTerrainBrushHash(ContentHasher& hasher, StringView value) noexcept {
    AddTerrainBrushHash(hasher, static_cast<uint64>(value.ByteCount()));
    hasher.Update(
        Span<const uint8>(reinterpret_cast<const uint8*>(value.Data()), value.ByteCount()));
}

void AddTerrainBrushHash(ContentHasher& hasher, const ContentHash& value) noexcept {
    hasher.Update(Span<const uint8>(value.bytes, sizeof(value.bytes)));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
