#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeTexelRect.h>
#include <IgnisCore/Backend/BakeWorkUnitKind.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

// 라이트맵 tile 한 변(texel)이다. 가장자리 tile은 더 작을 수 있다.
inline constexpr uint32 BakeTileSize = 64;

// 단위가 할당이나 광원을 가리키지 않는다.
inline constexpr uint32 BakeNoIndex = NumericLimits<uint32>::Max();

// 나눠 계산하고 파일 하나로 남기는 작업 단위다(Docs/Design/Ignis 3.4·14.10.12·14.11.4절).
struct BakeWorkUnit {
    friend constexpr bool operator==(const BakeWorkUnit&, const BakeWorkUnit&) noexcept = default;

    // 장면 안 단위 번호다. 파일 이름에 쓴다.
    uint32 index = 0;
    // BakeScene::allocations 번호이거나 BakeNoIndex다.
    uint32 allocation = 0;
    BakeTexelRect rect;
    BakeWorkUnitKind kind = BakeWorkUnitKind::Lightmap;
    // BakeScene::lights 번호다. 라이트맵과 정적 그림자 단위는 BakeNoIndex다.
    uint32 light = BakeNoIndex;
};

// 장면의 작업 단위를 종류 순서로 나열한다. 라이트맵은 tile마다 하나((할당, tile y, tile x)
// 순서)이고, 정적 그림자는 채널을 가진 광원이 인스턴스의 경계 상자를 비추는 할당마다 하나(할당
// 순서)다. 깊이 맵은 그림자를 만드는 Stationary 광원마다 하나(광원 순서)이고 채널이 없어도 있다.
//
// 실패: OutOfMemory, CapacityExceeded(단위 수가 uint32를 넘음).
ROCKS_IGNISCORE_API Result<Array<BakeWorkUnit>> ListBakeWorkUnits(const BakeScene& scene,
                                                                  Allocator& allocator) noexcept;

} // namespace rocks::ignis
