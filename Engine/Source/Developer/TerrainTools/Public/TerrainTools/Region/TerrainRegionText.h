#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <TerrainTools/Region/TerrainRegionClip.h>

namespace rocks {

// 복사본을 클립보드에 넣는 글자다(Docs/Design/Terrain 8.9.7절 — UE ExportToClipboard와
// ImportFromClipboard). 첫 줄이 "RocksTerrainRegion 1 <id>"이고, 다음 줄이 압축한 자료(Zstd,
// Base64)다.
//
// 사용 예(다른 창의 복사 받기):
//   if (const Optional<Guid> id = TerrainRegionText::FindId(text); id && *id != held->id) {
//       auto clip = TerrainRegionText::Read(text);
//   }
struct ROCKS_TERRAINTOOLS_API TerrainRegionText {
    // 압축하기 전 자료의 상한이다. 샘플마다 높이가 4 byte라 높이만이면 한 변 8192까지다.
    static constexpr usize MaxBytes = usize{256} << 20;

    // 오류: 유효하지 않은 복사본 InvalidArgument, MaxBytes를 넘는 복사본 CapacityExceeded, 할당
    // 실패 OutOfMemory.
    static Result<String> Write(const TerrainRegionClip& clip) noexcept;

    // 첫 줄만 보고 복사본의 id를 읽는다. 지형의 복사본이 아니면 빈 값이다. 아주 긴 글자에도 바로
    // 답한다.
    static Optional<Guid> FindId(StringView text) noexcept;

    // 오류: 지형의 복사본이 아니거나, 잘리거나 바뀌었거나, 모르는 판이면 CorruptData, 할당 실패
    // OutOfMemory.
    static Result<SharedPtr<const TerrainRegionClip>> Read(StringView text) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
