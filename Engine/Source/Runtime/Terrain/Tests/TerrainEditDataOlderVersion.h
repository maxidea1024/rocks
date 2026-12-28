#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>

// 앞선 판의 편집 소스 byte를 만드는 시험 도구다. 판마다 뒤에 더한 부분은 시험이 스스로 잘라 낸다.
namespace rocks::test {

// 판 7에서 앞에 더한 주인(지형 GUID 16 + sectionBase 8)이다.
inline constexpr usize TerrainEditOwnerBytes = 24;
inline constexpr usize TerrainEditVersionOffset = 4;

// 지금 판의 bytes에서 주인을 빼고 판 번호를 version으로 바꿔 out에 담는다.
inline bool MakeOlderTerrainEditData(Span<const uint8> bytes, uint8 version,
                                     Array<uint8>& out) noexcept {
    constexpr usize Kept = TerrainEditDataFormat::HeaderBytes - TerrainEditOwnerBytes;
    if (bytes.Size() < TerrainEditDataFormat::HeaderBytes) {
        return false;
    }

    out.Clear();
    if (!out.TryAppend(Span<const uint8>(bytes.Data(), Kept)) ||
        !out.TryAppend(Span<const uint8>(bytes.Data() + TerrainEditDataFormat::HeaderBytes,
                                         bytes.Size() - TerrainEditDataFormat::HeaderBytes))) {
        return false;
    }

    out[TerrainEditVersionOffset] = version;
    return true;
}

} // namespace rocks::test

#endif // ROCKS_WITH_EDITOR_DATA
