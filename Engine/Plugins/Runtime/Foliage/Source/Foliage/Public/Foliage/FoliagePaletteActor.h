#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Foliage/FoliageType.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.h>

namespace rocks {

// 레벨의 식생 팔레트다(Docs/Design/Foliage 11.9절). 아직 하나도 놓지 않은 타입도 목록에 남게
// 레벨에 저장해 팀이 함께 쓴다. 식생 모드가 첫 타입을 더할 때 만들고, 목록이 비면 지운다. 직접
// 놓지 않는다.
//
// 편집기 전용이다: 쿠킹한 레벨과 Tryout에는 없다. Outliner에 나오지 않고 고를 수 없다. 다른 사람의
// 레벨과 병합하면 둘이 될 수 있는데, 그때 목록은 둘을 합친 것이다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(EditorOnly, HiddenInPicker)
class ROCKS_FOLIAGE_API FoliagePaletteActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit FoliagePaletteActor(Allocator& allocator) noexcept;

    // 레벨 전체의 값이므로 늘 읽혀 있다.
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

#if ROCKS_WITH_EDITOR_DATA
    bool IsListedInOutliner() const noexcept override {
        return false;
    }

    // FoliageWorldSubsystem::Palettes에 넣고 뺀다. 편집 World에서도 부른다.
    void OnFrameworkComponentsRegistered() noexcept override;
    void OnFrameworkComponentsUnregistering() noexcept override;
#endif

    // 더한 차례다. 같은 타입은 한 번만 있다.
    ROCKS_PROPERTY() Array<SoftObjectRef<FoliageType>> types;
};

} // namespace rocks
