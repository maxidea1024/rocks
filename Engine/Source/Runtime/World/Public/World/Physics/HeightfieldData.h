#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// heightfield 한 변의 최소 표본 수다.
inline constexpr uint32 HeightfieldMinSampleCount = 2;
// heightfield 한 변의 최대 표본 수다(Docs/Design/PhysicsModule 12.2절 — 물리 라이브러리 블록 수
// 2^14와 하위 형상 ID bit가 정한다. 지형 component는 256 이하다).
inline constexpr uint32 HeightfieldMaxSampleCount = 4096;
// 칸 하나의 삼각형 수다.
inline constexpr uint32 HeightfieldTrianglesPerCell = 2;
// 구멍 칸의 재질 번호다(UE Chaos heightfield와 같은 값 — 그 칸의 두 삼각형이 모든 질의에서 빠진다).
inline constexpr uint8 HeightfieldHoleMaterial = 255;
// 높이 표본의 0 높이 값이다(UE uint16 heightfield — 높이 = (h − 32768) × sampleScale.z).
inline constexpr int32 HeightfieldZeroHeight = 32768;

// heightfield 형상 원천이다(Docs/Design/PhysicsModule 12.2절 PH13 — UE Chaos FHeightField, 지형
// 충돌). 정사각 sampleCount × sampleCount 표본이고 heights는 행 우선 y · N + x(x = 원소 +X, y =
// 원소 +Y)다. 정점은 (x · sampleScale.x, y · sampleScale.y, (h − 32768) · sampleScale.z) cm이다.
// cellMaterials는 (N − 1)² 칸 재질 번호(행 우선, 비면 모든 칸 0)로 body 부분의 삼각형 재질 표
// 번호이고 HeightfieldHoleMaterial은 구멍이다. 칸 대각선은 (x, y)–(x + 1, y + 1)이다(UE와 같다).
// 넘긴 뒤 바꾸지 않는다: 형상이 공유 사본을 쥐므로 BodyShapeElement에 SharedPtr로 넣고, 바꿀 때는
// 새 값을 PhysicsScene::ReplaceHeightfield로 넘긴다.
//
// 사용 예:
//   auto data = SharedPtr<HeightfieldData>::TryMake(allocator, allocator);
//   data.Value()->sampleCount = 65;
//   data.Value()->sampleScale = Vec3d(100.0, 100.0, 1.0 / 128.0);
//   (void)data.Value()->heights.TryResize(65 * 65); // 값은 HeightfieldZeroHeight 기준 uint16
//   geometry.Add(BodyShapeElement::Heightfield(Move(data.Value())));
struct HeightfieldData {
    explicit HeightfieldData(Allocator& allocator) noexcept
        : heights(allocator), cellMaterials(allocator) {
    }

    uint32 sampleCount = 0;
    // 표본 간격 X·Y(cm)와 높이 단위 Z(cm)다. 모두 유한한 양수다.
    Vec3d sampleScale = Vec3d::One();
    Array<uint16> heights;
    Array<uint8> cellMaterials;
};

} // namespace rocks
