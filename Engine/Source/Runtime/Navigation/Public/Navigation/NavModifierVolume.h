#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Volume.h>

namespace rocks {

// navmesh area를 칠하는 영역이다(UE ANavModifierVolume — NavigationSystem
// NavModifierVolume.cpp, Docs/Design/Navigation 4.8절 NV3c). 선언 root BoxComponent의 꼭짓점 8개
// (반 크기 · 컴포넌트 transform)를 수평 Convex로 칠한다(UE brush convex — cell 중심이 안쪽인
// cell만). 상자는 충돌이 없고 내비 형상이 아니며 Mobility Static이다(NavMeshBoundsVolume과 같다).
//
// area가 비면 Null(구멍 — UE 기본 UNavArea_Null), areaToReplace가 비면 바꾸기 없음이다. area가
// Default이고 바꾸기가 없으면 modifier를 내지 않는다(UE). 모르는 이름·Null 바꾸기·LowHeight
// 바꾸기(효과 없음)는 수집이 Warning 뒤 뺀다. maskFillCollisionUnderneath는 상자의 2D 자리에서
// PrimitiveComponent::fillCollisionUnderneathForNavigation을 막는다(지형을 뚫은 동굴 — 11.3절).
// 옮김·크기 바꿈은 통지가 없다(NV4 — 다음 빌드에 반영).
//
// 사용 예:
//   auto volume = world.SpawnActor<NavModifierVolume>(SpawnParams::At(transform));
//   volume.Value()->SetArea(roadName);
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_NAVIGATION_API NavModifierVolume : public Volume {
    ROCKS_GENERATED_BODY()

public:
    // 기본 상자 반 크기(cm)다(UE 기본 brush UCubeBuilder 200 × 200 × 200).
    static constexpr double DefaultVolumeHalfExtent = 100.0;
    // 상자 충돌 profile이다(UE UCollisionProfile::NoCollision_ProfileName).
    static constexpr const char* VolumeCollisionProfileName = "NoCollision";

    explicit NavModifierVolume(Allocator& allocator) noexcept : Volume(allocator) {
    }

    // 선언 root BoxComponent다(SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle VolumeComponentHandle() const noexcept {
        return volumeComponent.Handle();
    }

    // 칠할 area 이름이다(비면 Null).
    Name Area() const noexcept {
        return area;
    }

    // 바뀌면 volume 상자의 DataChanged를 알린다(UE ANavModifierVolume::SetAreaClass →
    // UpdateActorData — Navigation 2.5절).
    void SetArea(Name value) noexcept;

    // 바꿀 area 이름이다(비면 바꾸기 없음 — 칠하기).
    Name AreaToReplace() const noexcept {
        return areaToReplace;
    }

    void SetAreaToReplace(Name value) noexcept;

    // 상자의 2D 자리에서 표면 아래 채우기를 막는지다(UE bMaskFillCollisionUnderneathForNavmesh).
    bool MasksFillCollisionUnderneath() const noexcept {
        return maskFillCollisionUnderneath;
    }

    // 바뀌면 volume 상자의 DataChanged를 알린다.
    void SetMaskFillCollisionUnderneath(bool mask) noexcept;

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    // 오류: 상자 값 설정 실패(할당 실패 — 그 오류).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    // volume 상자에 DataChanged를 알린다(World 장부 밖이거나 상자가 없으면 아무것도 하지 않는다).
    void NotifyVolumeChanged() noexcept;

    // 편집·undo가 아래 필드를 바꾸면 알린다.
    void OnNavigationValuesEdited() noexcept override {
        NotifyVolumeChanged();
    }

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxComponent> volumeComponent;
    ROCKS_PROPERTY(Apply = "OnNavigationValueAssigned", Edit, Category = "Navigation",
                   Help = "Navigation area painted inside the volume; empty is Null (a hole).")
    Name area;
    ROCKS_SETTER(AssignArea, area)
    ROCKS_PROPERTY(Apply = "OnNavigationValueAssigned", Edit, Category = "Navigation",
                   Help = "Only this area is replaced when set; empty paints everything.")
    Name areaToReplace;
    ROCKS_SETTER(AssignAreaToReplace, areaToReplace)
    ROCKS_PROPERTY(Apply = "OnNavigationValueAssigned", Edit, Advanced, Category = "Navigation",
                   Help = "Ignore Fill Collision Underneath For Navigation in the 2D space of the "
                          "volume box.")
    bool maskFillCollisionUnderneath = false;
    ROCKS_SETTER(AssignMaskFillCollisionUnderneath, maskFillCollisionUnderneath)
};

} // namespace rocks
