#pragma once

#include "EditorBudgetParts.h"

namespace rocks::ui {

class TextLabel;

} // namespace rocks::ui

namespace rocks::ui::budget {

// Editor 장면이다(Docs/Design/UiToolkit 50.2절 — Strata 배치를 본뜬 에디터 규모). 위에 MenuBar(메뉴
// 다섯)·ToolBar(버튼 30), 가운데 세 칸 Splitter(왼쪽 TreeView item 10만 모두 펼침, 가운데
// PropertyGrid 범주 10 × 속성 30, 오른쪽 OutputLog 줄 1만), 아래 상태 막대 TextLabel이다.
// 프레임마다 로그 한 줄을 더하고(고리 sink — 1만 줄을 넘으면 오래된 줄부터 덮는다) Output Log를
// 바로 다시 읽으며(실시간 타이머를 기다리지 않는다), PropertyGrid 숫자 칸 셋과 상태 글자를 바꾼다.
// 부품과 갱신은 Widget 판(EditorWidgetBudgetScene)과 같은 EditorBudgetParts다.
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
    Allocator& allocator_;
    FontText* font_ = nullptr;
    EditorBudgetParts parts_;
    SharedPtr<TextLabel> status_;
    // 격자·트리는 원본보다 먼저 풀려야 한다(원본을 빌린다) — 장면 내용(root_)을 부품보다 먼저
    // 놓는다.
    SharedPtr<Element> root_;
};

} // namespace rocks::ui::budget
