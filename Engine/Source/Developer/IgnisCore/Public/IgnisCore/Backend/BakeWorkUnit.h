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

// 볼륨 단위 하나의 벽돌 수 상한이다.
inline constexpr uint32 BakeBricksPerUnit = 64;

// 단위가 할당이나 광원을 가리키지 않는다.
inline constexpr uint32 BakeNoIndex = NumericLimits<uint32>::Max();

// 나눠 계산하고 파일 하나로 남기는 작업 단위다(Docs/Design/Ignis 3.4·14.10.12·14.11.4·14.18.6절).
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
    // 표본을 뽑는 벽돌의 목록(SelectBakeVolumeBricks) 안의 자리와 수다. 볼륨 단위만 쓴다.
    uint32 firstBrick = 0;
    uint32 brickCount = 0;
};

// 장면의 작업 단위를 종류 순서로 나열한다. 라이트맵은 tile마다 하나((할당, tile y, tile x)
// 순서)이고, 정적 그림자는 채널을 가진 광원이 인스턴스의 경계 상자를 비추는 할당마다 하나(할당
// 순서)다. 깊이 맵은 그림자를 만드는 Stationary 광원마다 하나(광원 순서)이고 채널이 없어도 있다.
// 볼륨은 벽돌 BakeBricksPerUnit개마다 하나다. 볼륨의 단위가 마지막이라 brickCount가 앞 단위의
// 번호를 바꾸지 않는다.
//
// 인자: brickCount는 표본을 뽑을 벽돌 수(SelectBakeVolumeBricks)다. 볼륨 단위가 필요 없으면 0이다.
//
// 실패: OutOfMemory, CapacityExceeded(단위 수가 uint32를 넘음).
ROCKS_IGNISCORE_API Result<Array<BakeWorkUnit>>
ListBakeWorkUnits(const BakeScene& scene, uint32 brickCount, Allocator& allocator) noexcept;

// ListBakeWorkUnits의 앞에 모인 라이트맵 단위만 나열한다. 메시와 광원을 보지 않으므로 게임
// 스레드에서 불러도 된다.
//
// 실패: OutOfMemory, CapacityExceeded(단위 수가 uint32를 넘음).
ROCKS_IGNISCORE_API Result<Array<BakeWorkUnit>>
ListBakeLightmapUnits(const BakeScene& scene, Allocator& allocator) noexcept;

} // namespace rocks::ignis
