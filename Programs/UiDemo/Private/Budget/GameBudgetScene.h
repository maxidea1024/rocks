#pragma once

#include "BudgetScene.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>

namespace rocks::ui {

class ProgressBar;
class TextLabel;

} // namespace rocks::ui

namespace rocks::ui::budget {

// 칸 수(10 × 10)와 칸마다 자기 그리기를 내는 Element 수(이름·값 글자, 진행 막대, 단추 배경, 그 안
// 아이콘)다.
inline constexpr uint32 GameBudgetColumns = 10;
inline constexpr uint32 GameBudgetRows = 10;
inline constexpr usize GameBudgetElementsPerCell = 5;
// CPU 목표(p95, ms)다(21.5절 — 게임 lane UI CPU·렌더 lane UI CPU).
inline constexpr double GameBudgetGameUiTarget = 1.0;
inline constexpr double GameBudgetLaneUiTarget = 1.0;
inline constexpr double GameBudgetGpuTarget = 0.75;
// 초당 모델 갱신 수다(엔진 구현 계획 21.5절).
inline constexpr uint64 GameBudgetUpdatesPerSecond = 100;
inline constexpr uint32 GameBudgetCellCount = GameBudgetColumns * GameBudgetRows;
// 아이콘 크기(논리 화소)와 아이콘이다(UiDemo가 등록한 엔진 UI 이미지).
inline constexpr Vec2 GameBudgetIconSize{16, 16};
inline constexpr StringView GameBudgetIconPath = "Common/Image";
// 진행률은 갱신 번호를 이 수로 나눈 나머지 비율이다(0–100%).
inline constexpr uint64 GameBudgetProgressSteps = 101;
inline constexpr float GameBudgetPercent = 100.0f;

// 프레임 frame이 끝날 때까지의 누적 모델 갱신 수다(초당 100, 60 Hz — 나머지는 다음 프레임으로
// 간다). Element 판과 Widget 판이 같은 순서로 칸을 바꾼다(51.10절 UG6c 3항).
constexpr uint64 GameBudgetUpdatesThrough(uint64 frame) noexcept {
    return (frame + 1) * GameBudgetUpdatesPerSecond / BudgetFramesPerSecond;
}

// 갱신 update의 칸 번호와 진행률(0–1)이다.
constexpr uint32 GameBudgetCellOf(uint64 update) noexcept {
    return static_cast<uint32>(update % GameBudgetCellCount);
}

constexpr float GameBudgetProgressOf(uint64 update) noexcept {
    return static_cast<float>(update % GameBudgetProgressSteps) / GameBudgetPercent;
}

// Game 장면이다(Docs/Design/UiToolkit 50.2절 — 21.5절 고정 장면). UniformGrid 10 × 10 칸마다
// 이름·값 TextLabel, ProgressBar, 아이콘 Image를 담은 아이콘 단추 Button(칸 왼쪽, 제 크기)을 두어
// 보이는 Element 500개를 만든다. 프레임마다 누적 분수로 초당 정확히 100번 칸 하나의 값 글과
// 진행률을 바꾼다(60 Hz 프레임 기준).
class GameBudgetScene final : public BudgetScene {
public:
    explicit GameBudgetScene(Allocator& allocator) noexcept;

    StringView CaseName(uint32 caseIndex) const noexcept override;
    Result<SharedPtr<Element>> Build(BudgetSceneContext& context,
                                     uint32 caseIndex) noexcept override;
    Result<void> Update(uint64 frame) noexcept override;
    usize ExpectedPaintingElements() const noexcept override;
    BudgetTargets Targets() const noexcept override;

private:
    struct Cell {
        SharedPtr<TextLabel> value;
        SharedPtr<ProgressBar> bar;
    };

    Result<SharedPtr<Element>> MakeCell(BudgetSceneContext& context, uint32 index) noexcept;

    Allocator& allocator_;
    Array<Cell> cells_;
    FontText* font_ = nullptr;
    // 지금까지 한 모델 갱신 수다.
    uint64 updates_ = 0;
};

} // namespace rocks::ui::budget
