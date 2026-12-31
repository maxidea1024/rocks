#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

// 식생의 프로젝트 설정이다(Docs/Design/Foliage 2.2절). 값은 `<Project>/Config/Engine.json5`에
// 저장된다. Foliage 모듈의 수명 객체가 등록하고, 식생을 놓는 도구가 새 칸을 만들 때 읽는다.
//
// 사용 예:
//   FoliageSettings settings;
//   const int32 size = settings.gridSize;   // 12800 cm
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "Foliage"), DisplayName = "Foliage",
             Help = "Foliage placement settings.")
struct FoliageSettings {
    ROCKS_GENERATED_BODY()

    // 칸 한 변의 최소와 최대(cm)다. 최소보다 작으면 액터가 나무 수만큼 늘고, 최대보다 크면 칸 안의
    // 자리를 float로 적을 때 mm보다 거칠어진다.
    static constexpr int32 MinGridSize = 1600;
    static constexpr int32 MaxGridSize = 1638400;
    // gridSize의 기본값이다.
    static constexpr int32 DefaultGridSize = 12800;

    // 식생을 나눠 저장하는 칸 한 변의 길이(cm)다. 기본은 월드 스트리밍 셀의 기본 크기와 같다(UE
    // InstancedFoliageGridSize는 25600). 바꿔도 이미 놓은 칸은 만들 때의 크기 그대로다.
    ROCKS_PROPERTY(Edit, Category = "Grid", Min = 1600, Max = 1638400, Units = "Centimeters",
                   Help = "Size of the grid cells that store foliage. Keep it equal to the cell "
                          "size of world streaming, or foliage loads from farther away than it "
                          "needs to. The streaming grid origin must be a multiple of it. Foliage "
                          "that is already placed keeps the size it was made with.")
    int32 gridSize = DefaultGridSize;

    // 지형의 높이를 고치거나 구멍을 뚫으면 그 위의 식생을 따라가게 하는지다(12.6절). 끄면 식생이
    // 제자리에 남는다. UE의 기본은 끔이다(FoliageLandscapeSnappingMode).
    ROCKS_PROPERTY(Edit, Category = "Editing",
                   Help = "Keep foliage on the terrain when the terrain is sculpted: the plants "
                          "move with the ground and are removed where a hole is painted. The "
                          "changes are part of the same undo step.")
    bool followTerrain = true;

    // 설정 문맥이 층을 게시할 때 부른다(Validate 훅 — 어긴 층은 얹을 때 거부한다). 오류: gridSize가
    // [MinGridSize, MaxGridSize] 밖이면 InvalidArgument(칸 이름을 담은 Warning을 남긴다).
    ROCKS_FOLIAGE_API static Result<void> Validate(const FoliageSettings& settings) noexcept;
};

} // namespace rocks
