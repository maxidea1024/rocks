#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeTexelRect.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

// 라이트맵 tile 한 변(texel)이다. 가장자리 tile은 더 작을 수 있다.
inline constexpr uint32 BakeTileSize = 64;

// 나눠 계산하고 파일 하나로 남기는 작업 단위다(Docs/Design/Ignis 3.4·14.10.12절).
struct BakeWorkUnit {
    friend constexpr bool operator==(const BakeWorkUnit&, const BakeWorkUnit&) noexcept = default;

    // 장면 안 단위 번호다. 파일 이름에 쓴다.
    uint32 index = 0;
    // BakeScene::allocations 번호다.
    uint32 allocation = 0;
    BakeTexelRect rect;
};

// 장면의 라이트맵 tile을 (할당, tile y, tile x) 순서로 나열한다.
//
// 실패: OutOfMemory, CapacityExceeded(단위 수가 uint32를 넘음).
ROCKS_IGNISCORE_API Result<Array<BakeWorkUnit>> ListBakeWorkUnits(const BakeScene& scene,
                                                                  Allocator& allocator) noexcept;

} // namespace rocks::ignis
