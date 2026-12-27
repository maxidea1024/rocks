#pragma once

#include <Collision/BodyCollisionDefaults.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class TerrainCollisionComponent;

// 지형 proxy가 자기 충돌 component에 넣는 값 묶음이다(Docs/Design/Terrain 4.6절 1 "주인 값" — UE
// ULandscapeHeightfieldCollisionComponent가 Proxy->BodyInstance에서 읽는 충돌 값,
// L/Private/LandscapeCollision.cpp:320–352, 그리고 bGenerateOverlapEvents).
// TerrainProxy::SharedCollisionSettings가 채우고 ApplyTo가 component에 넣는다. 리플렉션 밖 값
// 형식이다(World::With 범위 밖으로 값을 옮기려고 쓴다). 데이터를 만들 때 쓰는 값(기본 물리 재질·
// 충돌 mip)은 여기 없다 — 병합 처리가 proxy에서 읽는다.
//
// 사용 예:
//   auto settings = world.With<TerrainProxy>(owner, [](TerrainProxy& proxy) noexcept {
//       return proxy.SharedCollisionSettings();
//   });
//   if (settings && settings.Value()) { (void)settings.Value().Value().ApplyTo(component); }
struct ROCKS_TERRAIN_API TerrainSharedCollisionSettings {
    explicit TerrainSharedCollisionSettings(Allocator& allocator) noexcept
        : bodyCollision(allocator) {
    }

    // profile·충돌 켬·object type·응답이다(UE Proxy->BodyInstance).
    BodyCollisionDefaults bodyCollision;

    // overlap 사건을 낼지다(UE bGenerateOverlapEvents — 기본 끔).
    bool generateOverlapEvents = false;

    // 내비 형상에 드는지와 표면 아래를 채울지다(UE bUsedForNavigation·
    // bFillCollisionUnderLandscapeForNavmesh — LandscapeEdit.cpp:494–497, 4.5절).
    bool usedForNavigation = true;
    bool fillCollisionUnderneathForNavigation = false;

    // component에 값을 넣는다: bodyCollision은 UseExternalCollision으로, generateOverlapEvents는
    // 값이 바뀌었을 때 SetGenerateOverlapEvents 뒤 등록돼 있으면 UpdateOverlaps(UE는 이 값이 바뀌면
    // 충돌 component를 다시 만든다). 내비 값 둘은 component의 같은 이름 setter로 넣는다. 한 값이
    // 실패해도 나머지는 넣고 첫 오류를 돌려준다. 오류: UseExternalCollision의 오류(World 밖
    // InvalidArgument, 할당 실패).
    Result<void> ApplyTo(TerrainCollisionComponent& component) const noexcept;
};

} // namespace rocks
