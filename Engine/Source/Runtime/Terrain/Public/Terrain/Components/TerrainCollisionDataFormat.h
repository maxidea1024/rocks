#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/Components/TerrainCollisionData.h>

namespace rocks {

// 지형 충돌 데이터의 byte 형식이다(Docs/Design/Terrain 4.6절 1 — UE 에디터 bulk
// CollisionHeightData·DominantLayerData와 충돌 UPROPERTY에 해당). TerrainCollisionComponent의 편집
// 원천 hook 짝(Undo 스냅샷·Tryout·Duplicate·레벨 저장 행)이 이 byte를 싣는다. 모두
// little-endian이고 표지 "TNCD"·판 번호로 시작한다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto written = TerrainCollisionDataFormat::TryWrite(data, bytes); !written) { ... }
//   auto read = TerrainCollisionDataFormat::TryRead(bytes.View(), allocator);
//   // read.Value().SameAs(data)는 참이다.
struct ROCKS_TERRAIN_API TerrainCollisionDataFormat {
    // 이 코드가 쓰는 판이다. 읽기는 이 판까지다. 판 1에는 머티리얼 출력의 번호와 mapHash가 없다.
    static constexpr uint16 Version = 2;

    // data를 output 끝에 덧붙인다(output을 비우지 않는다). 실패: data.Validate()의 오류
    // (InvalidArgument)는 쓰기 전에 내므로 output이 그대로다. 쓰는 중 할당 실패는 OutOfMemory이고
    // output은 실패 전까지 쓴 byte를 가질 수 있다.
    static Result<void> TryWrite(const TerrainCollisionData& data, Array<uint8>& output) noexcept;

    // bytes 전체를 충돌 데이터 하나로 읽는다(배열은 allocator로 잡는다). 실패: 표지 다름·잘림·남는
    // byte·0이 아닌 예약 값·알 수 없는 표지 bit·Validate를 못 넘는 값은 CorruptData, 이 코드보다 새
    // 판은 Unsupported, 할당 실패는 OutOfMemory.
    static Result<TerrainCollisionData> TryRead(Span<const uint8> bytes,
                                                Allocator& allocator) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
