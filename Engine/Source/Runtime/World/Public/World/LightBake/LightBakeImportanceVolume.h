#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/LightBake/LightBakeImportanceVolumeComponent.h>
#include <World/Primitives/BoxComponent.h>

namespace rocks {

// 굽기 중요도 볼륨 Actor다(UE ALightmassImportanceVolume — Docs/Design/Ignis 14.8.2절). root는
// 영역 형상 BoxComponent(반폭 100 cm, 충돌 없음, 게임에서 숨김, Static)이고 그 자식이
// LightBakeImportanceVolumeComponent다. 크기는 root의 상자 크기·축척으로 바꾼다.
ROCKS_CLASS()
class ROCKS_WORLD_API LightBakeImportanceVolume : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit LightBakeImportanceVolume(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 선언 root 상자다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle BoundsHandle() const noexcept {
        return bounds.Handle();
    }

    // 선언 역할 컴포넌트다(root에 붙는다).
    ObjectHandle VolumeHandle() const noexcept {
        return importanceVolume.Handle();
    }

    // 선언 subobject의 기본값을 정한다(Docs/Design/Prefab 10.2절).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxComponent> bounds;
    ROCKS_PROPERTY(Subobject, AttachParent = "bounds")
    ObjectRef<LightBakeImportanceVolumeComponent> importanceVolume;
};

} // namespace rocks
