#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

// 지형 Actor(주인이나 region) 하나의 Polyte 메시(TerrainPolyteComponent)를 담는
// Actor다(Docs/Design/Terrain 16.7절). TerrainPolyteSystem이 그 지형 Actor의 Level에 저장하지 않는
// Actor(SpawnParams::transient)로 만들고 지운다. Outliner에 나오지 않고 고를 수 없다. 직접 만들지
// 않는다.
//
// UE는 메시를 지형 Actor의 컴포넌트로 둔다. 따로 두는 까닭은 TerrainGrassActor와 같다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(HiddenInPicker)
class ROCKS_TERRAIN_API TerrainPolyteActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainPolyteActor(Allocator& allocator) noexcept;

    // 선언 root의 기본값이다(Mobility Static).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    // 지형의 정점 공간을 따르는 root다. 메시가 여기에 붙는다.
    ObjectHandle SceneRootHandle() const noexcept {
        return sceneRoot.Handle();
    }

    // 놓이는 Level이 정하므로 셀로 나뉘지 않는다.
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

#if ROCKS_WITH_EDITOR_DATA
    bool IsListedInOutliner() const noexcept override {
        return false;
    }
#endif

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> sceneRoot;
};

} // namespace rocks
