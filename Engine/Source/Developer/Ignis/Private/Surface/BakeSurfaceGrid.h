#pragma once

#include "BakeGridGeometry.h"
#include "BakeSurfaceQuad.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 표면 격자 덮기다(Docs/Design/Ignis 14.9.5·14.9.9절). texel마다 자기 삼각형을 정하고 평가 목록을
// 만든다. 정수 계산이라 기계·스레드와 관계없이 같다.
namespace rocks::bake_surface {

// 주인 없는 texel이다.
inline constexpr uint32 NoBakeTexelOwner = NumericLimits<uint32>::Max();
// 이웃 값으로 채운 texel이다(FillBakeSurfaceNeighbors가 적는다).
inline constexpr uint32 FilledBakeTexelOwner = NoBakeTexelOwner - 1;
// 보수적으로 덮은 texel의 표시 bit다. 나머지 bit가 삼각형 번호다(번호는 index 수 ÷ 3이라 2^31보다
// 작다).
inline constexpr uint32 ConservativeBakeOwnerBit = 1u << 31;

struct BakeSurfaceGrid {
    explicit BakeSurfaceGrid(Allocator& allocator) noexcept : owners(allocator), quads(allocator) {
    }

    uint32 side = 0;
    // texel마다의 주인이다(행 우선, side²개).
    Array<uint32> owners;
    // 평가 목록이다. 8 × 8 tile 행 우선, tile 안 quad 행 우선, 삼각형 번호 순이고 같은 삼각형이면
    // 중심 덮기 다음에 보수적 덮기의 칸 번호 순이다.
    Array<BakeSurfaceQuad> quads;
};

// 격자 하나의 작업 자료 byte 상한이다(주인 격자와 평가 목록 — 둘 다 많아야 side²개).
constexpr uint64 BakeSurfaceGridBytes(uint32 side) noexcept {
    return static_cast<uint64>(side) * side * (sizeof(uint32) + sizeof(BakeSurfaceQuad));
}

// geometry를 한 변 side인 격자에 덮는다. conservative면 중심을 덮는 삼각형이 없는 texel을 겹치는
// 삼각형으로 한 번 더 덮는다(인스턴스 공간). out의 앞 내용은 바꾼다.
// 오류: 할당 실패, side가 0·홀수·65536 이상이거나 삼각형 범위·꼭짓점 번호가 배열 밖이면
// InvalidArgument.
//
// 예:
//   BakeSurfaceGrid grid(allocator);
//   if (auto covered = CoverBakeSurfaceGrid(BakeCanvasGeometry(), 128, false, grid); !covered)
//   {...}
ROCKS_IGNIS_API Result<void> CoverBakeSurfaceGrid(const BakeGridGeometry& geometry, uint32 side,
                                                  bool conservative, BakeSurfaceGrid& out) noexcept;

} // namespace rocks::bake_surface
