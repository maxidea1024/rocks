#pragma once

#include "BakeTextureSource.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 표면 평가의 텍스처 묶음 나누기다(Docs/Design/Ignis 14.9.4절 "빌드"). 조합을 순서대로 받아, 함께
// 살아 있는 텍스처의 예상 byte가 상한을 넘지 않게 묶음 번호를 정한다. 묶음 나누기는 결과에 영향이
// 없다(값은 텍스처마다 정해진다).
namespace rocks::bake_texture {

// 텍스처 하나의 예상 byte다.
struct BakeTextureCost {
    // 완성한 mip 사슬(RGBA32F)이다.
    uint64 chainBytes = 0;
    // 빌드하는 동안 드는 입력 사본이다(원본과 합성 원본, 또는 쿠킹 mip).
    uint64 inputBytes = 0;
};

// source(failure가 없는 검사 결과)의 예상 byte다. mip 하나만 남기는 텍스처(OnlyFirstMip)도 빌드는
// 모든 mip을 만들므로 전체 사슬로 센다.
ROCKS_IGNIS_API BakeTextureCost BakeTextureCostOf(const BakeTextureSource& source) noexcept;

// 사용 예:
//   BakeTextureBatchPlanner planner(allocator, workingBytes);
//   if (auto ready = planner.Initialize(costs.View()); !ready) { return ready; }
//   for (each combo) {
//       const uint32 batch = planner.Place(combo.sources.View());   // 같거나 하나 큰 번호
//   }
class ROCKS_IGNIS_API BakeTextureBatchPlanner {
public:
    BakeTextureBatchPlanner(Allocator& allocator, uint64 limitBytes) noexcept;

    // costs는 텍스처 번호마다의 예상 byte다(복사하지 않는다 — 마지막 Place까지 살아 있어야 한다).
    // 오류: 할당 실패.
    Result<void> Initialize(Span<const BakeTextureCost> costs) noexcept;

    // 다음 조합이 textures(겹치지 않는 번호)를 쓸 때의 묶음 번호다. 새로 빌드하는 텍스처는 사슬의
    // 세 배와 입력, 바로 앞 묶음에서 남는 텍스처는 사슬만 센다. 조합 하나가 상한을 넘으면 그 조합
    // 혼자 한 묶음이다. textures가 비면 지금 묶음이다.
    uint32 Place(Span<const uint32> textures) noexcept;

private:
    uint64 AddedBytes(Span<const uint32> textures) const noexcept;

    Span<const BakeTextureCost> costs_;
    // 텍스처마다 마지막으로 쓴 묶음 번호 + 1이다(0 = 아직 쓰지 않음).
    Array<uint32> lastUse_;
    uint64 limitBytes_ = 0;
    uint64 usedBytes_ = 0;
    uint32 batch_ = 0;
};

} // namespace rocks::bake_texture
