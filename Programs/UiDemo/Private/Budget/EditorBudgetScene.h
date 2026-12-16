#pragma once

#include "BudgetPropertySource.h"
#include "BudgetRowSource.h"
#include "BudgetScene.h"

#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks::ui {

class OutputLog;
class TextLabel;

} // namespace rocks::ui

namespace rocks::ui::budget {

// 트리 item 수(펼친 행 수)·Output Log 줄 수·툴바 버튼 수·메뉴 수다(Docs/Design/UiToolkit 50.2절).
inline constexpr uint32 EditorBudgetTreeItems = 100000;
inline constexpr usize EditorBudgetLogLines = 10000;
inline constexpr uint32 EditorBudgetToolBarButtons = 30;
// CPU 목표(p95, ms)다(50.2절 "목표" — 60 Hz 프레임의 1/4 이하, 20.12절).
inline constexpr double EditorBudgetGameUiTarget = 4.0;
inline constexpr double EditorBudgetLaneUiTarget = 2.0;
inline constexpr double EditorBudgetGpuTarget = 1.5;
// 프레임마다 값을 바꾸는 PropertyGrid 숫자 칸 수다.
inline constexpr uint32 EditorBudgetValueUpdates = 3;

// Editor 장면이다(Docs/Design/UiToolkit 50.2절 — Strata 배치를 본뜬 에디터 규모). 위에 MenuBar(메뉴
// 다섯)·ToolBar(버튼 30), 가운데 세 칸 Splitter(왼쪽 TreeView item 10만 모두 펼침, 가운데
// PropertyGrid 범주 10 × 속성 30, 오른쪽 OutputLog 줄 1만), 아래 상태 막대 TextLabel이다.
// 프레임마다 로그 한 줄을 더하고(고리 sink — 1만 줄을 넘으면 오래된 줄부터 덮는다) Output Log를
// 바로 다시 읽으며(실시간 타이머를 기다리지 않는다), PropertyGrid 숫자 칸 셋과 상태 글자를 바꾼다.
class EditorBudgetScene final : public BudgetScene {
public:
    explicit EditorBudgetScene(Allocator& allocator) noexcept;
    ~EditorBudgetScene() noexcept override;

    StringView CaseName(uint32 caseIndex) const noexcept override;
    Result<SharedPtr<Element>> Build(BudgetSceneContext& context,
                                     uint32 caseIndex) noexcept override;
    Result<void> Update(uint64 frame) noexcept override;
    // Output Log 목록이다 — 새 줄이 목록 Refresh(모두 다시 묶음)를 부르지 않는지 센다(50.6절).
    ListView* CountedView() const noexcept override;
    BudgetTargets Targets() const noexcept override;

private:
    Result<SharedPtr<Element>> MakeMenuBar(BudgetSceneContext& context) noexcept;
    Result<SharedPtr<Element>> MakeToolBar(BudgetSceneContext& context) noexcept;
    Result<SharedPtr<Element>> MakeTree(BudgetSceneContext& context) noexcept;
    Result<SharedPtr<Element>> MakeGrid(BudgetSceneContext& context) noexcept;
    Result<SharedPtr<Element>> MakeLog(BudgetSceneContext& context) noexcept;
    Result<void> WriteLogLine(uint64 index) noexcept;

    Allocator& allocator_;
    FontText* font_ = nullptr;
    UniquePtr<BudgetRowSource> treeSource_;
    UniquePtr<BudgetPropertySource> gridSource_;
    SharedPtr<RingLogSink> sink_;
    SharedPtr<OutputLog> log_;
    SharedPtr<TextLabel> status_;
    // 격자는 원본보다 먼저 풀려야 한다(원본을 빌린다) — 장면 내용(root_)을 원본보다 먼저 놓는다.
    SharedPtr<Element> root_;
    uint64 logLines_ = 0;
};

} // namespace rocks::ui::budget
