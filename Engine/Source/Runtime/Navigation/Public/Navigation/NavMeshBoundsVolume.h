#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Volume.h>

namespace rocks {

// navmesh를 지을 영역이다(UE ANavMeshBoundsVolume — NavigationSystem
// NavMesh/NavMeshBoundsVolume.cpp:35–50, Docs/Design/Navigation 4.6절 NV2d). 선언 root
// BoxComponent의 월드 AABB가 빌드 경계 하나다(CollectNavBounds). 상자는 충돌이 없고(NoCollision
// profile) 내비 형상이 아니며(canEverAffectNavigation 거짓) Mobility Static이다(UE 생성자와 같다).
// UE SupportedAgents 마스크는 없다 — 모든 agent가 쓴다(4.4절 차이 8).
//
// 사용 예:
//   auto bounds = world.SpawnActor<NavMeshBoundsVolume>(SpawnParams::At(transform));
//   (void)world.With<BoxComponent>(boundsBox, [](BoxComponent& box) noexcept {
//       return box.SetBoxExtent(Vec3d(5000.0, 5000.0, 500.0));
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_NAVIGATION_API NavMeshBoundsVolume : public Volume {
    ROCKS_GENERATED_BODY()

public:
    // 기본 상자 반 크기(cm)다(UE 기본 brush UCubeBuilder 200 × 200 × 200).
    static constexpr double DefaultVolumeHalfExtent = 100.0;
    // 상자 충돌 profile이다(UE UCollisionProfile::NoCollision_ProfileName).
    static constexpr const char* BoundsCollisionProfileName = "NoCollision";

    // 기본은 늘 읽는다(Docs/Design/WorldStreaming 2.3절 표 — 바꿀 수 있다).
    explicit NavMeshBoundsVolume(Allocator& allocator) noexcept : Volume(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 선언 root BoxComponent다(SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle BoundsComponentHandle() const noexcept {
        return boundsComponent.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    // 오류: 상자 값 설정 실패(할당 실패 — 그 오류).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxComponent> boundsComponent;
};

} // namespace rocks
