#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/LightBake/VolumeLightmapDensityVolumeComponent.h>
#include <World/Primitives/BoxComponent.h>

namespace rocks {

// 볼륨 라이트맵 밀도 볼륨 Actor다(UE AVolumetricLightmapDensityVolume — Docs/Design/Ignis
// 14.8.2절). root는 영역 형상 BoxComponent(반폭 100 cm, 충돌 없음, 게임에서 숨김, Static)이고 그
// 자식이 VolumeLightmapDensityVolumeComponent다.
ROCKS_CLASS()
class ROCKS_WORLD_API VolumeLightmapDensityVolume : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit VolumeLightmapDensityVolume(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 선언 root 상자다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle BoundsHandle() const noexcept {
        return bounds.Handle();
    }

    // 선언 역할 컴포넌트다(root에 붙는다).
    ObjectHandle VolumeHandle() const noexcept {
        return densityVolume.Handle();
    }

    // 선언 subobject의 기본값을 정한다(Docs/Design/Prefab 10.2절).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxComponent> bounds;
    ROCKS_PROPERTY(Subobject, AttachParent = "bounds")
    ObjectRef<VolumeLightmapDensityVolumeComponent> densityVolume;
};

} // namespace rocks
