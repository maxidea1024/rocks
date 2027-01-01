#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

// 칸 하나의 인스턴스 컴포넌트를 담는 Actor다(Docs/Design/Foliage 8.5절). FoliageWorldSubsystem이
// 칸 Actor와 같은 Level에 저장하지 않는 Actor(SpawnParams::transient)로 만들고 칸을 따라 옮기고
// 숨기고 지운다. Outliner에 나오지 않고 고를 수 없다. 직접 만들지 않는다.
//
// 칸 Actor에 컴포넌트를 두지 않는 까닭: 저장과 되돌리기와 Inspector에 섞인다. 칸에 붙이지도
// 않는다. 칸을 지울 때 편집기가 붙은 자식을 떼는 기록을 남겨, 되돌리면 이미 없는 자식을 찾는다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(HiddenInPicker)
class ROCKS_FOLIAGE_API FoliageDisplayActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit FoliageDisplayActor(Allocator& allocator) noexcept;

    // 선언 root의 기본값이다(Mobility Static).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    // 칸을 따르는 root다. 인스턴스 컴포넌트가 여기에 붙는다.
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
