#pragma once

#include <Base/Compiler.h>
#include <Core/Math/IntVector.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/FoliageSettings.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// 한 칸의 식생을 갖는 Actor다(Docs/Design/Foliage 8.4절 — UE AInstancedFoliageActor). 칸의
// 가운데(z = 0)에 놓인다. 월드 스트리밍은 이 Actor를 다른 Actor처럼 셀에 넣으므로 식생이 칸마다
// 읽히고 내려간다. 사람이 놓지 않고 식생 도구가 만든다.
//
// 옮기거나 돌려도 식생은 함께 움직이고 지울 수 있다. 다만 제자리가 아니게 되어(IsInPlace) 새 식생은
// 받지 않는다.
//
// 사용 예:
//   world.With<FoliageCellActor>(cell, [&](FoliageCellActor& actor) noexcept {
//       component = actor.FoliageHandle();
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Foliage Cell", HiddenInPicker)
class ROCKS_FOLIAGE_API FoliageCellActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit FoliageCellActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 식생 데이터를 갖는 루트 컴포넌트(FoliageCellComponent)다.
    ObjectHandle FoliageHandle() const noexcept {
        return foliage.Handle();
    }

    // 루트가 칸의 가운데에 회전과 크기 변화 없이 있는지다.
    bool IsInPlace() const noexcept;

#if ROCKS_WITH_EDITOR
    // 번호가 같은 칸이 둘이 되므로 복제하지 않는다. 식생은 바닥의 사본을 따라 복사된다.
    bool CanBeDuplicated() const noexcept override {
        return false;
    }
#endif

    // 격자 안의 칸 번호다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Foliage",
                   Help = "Position of this cell in the foliage grid.")
    IntVec2 cell{};

    // 칸을 만들 때의 한 변(cm)이다. 프로젝트 설정을 바꿔도 이미 만든 칸은 그대로다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Foliage", Units = "Centimeters",
                   Help = "Size of the cell when it was made. Changing the project setting does "
                          "not change existing cells.")
    int32 gridSize = FoliageSettings::DefaultGridSize;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<FoliageCellComponent> foliage;
};

} // namespace rocks
