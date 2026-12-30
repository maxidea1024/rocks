#pragma once

#include "EditorBudgetParts.h"
#include "WidgetBudgetScene.h"

#include <UiBudgetModels/BudgetStatusModel.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>

namespace rocks::ui::budget {

// Editor 장면의 Widget 판이다(Docs/Design/UiToolkit 51.10절 UG6c 4항). 세로 상자(메뉴 막대·도구
// 막대 NativeWidgetHost, 가운데 가로 상자, 상태 TextLabelWidget) 안 가로 상자에 TreeViewWidget·
// PropertyGrid·Output Log를 Element 판 세 칸 비율의 Fill 가중치로 둔다(Widget 층에 Splitter가
// 없다). 메뉴·도구·격자·로그는 ToolElements 부품이라 NativeWidgetHost로 넣고 Element 판과 같은
// EditorBudgetParts로 짓고 갱신한다. 상태 글은 BudgetStatusModel에 결합한다.
class EditorWidgetBudgetScene final : public WidgetBudgetScene {
public:
    explicit EditorWidgetBudgetScene(Allocator& allocator) noexcept;
    ~EditorWidgetBudgetScene() noexcept override;

    StringView CaseName(uint32 caseIndex) const noexcept override;
    Result<SharedPtr<Element>> Build(BudgetSceneContext& context,
                                     uint32 caseIndex) noexcept override;
    Result<void> Update(uint64 frame) noexcept override;
    ListView* CountedView() const noexcept override;
    BudgetTargets Targets() const noexcept override;

private:
    // 부품 Element를 담은 NativeWidgetHost를 만든다(handle을 hosts_에 둔다).
    Result<ObjectHandle> HostElement(const SharedPtr<Element>& content, StringView name) noexcept;
    // NativeWidgetHost들이 쥔 부품을 비운다(부품 원본보다 먼저 — 격자가 원본을 빌린다).
    void ClearHostedParts() noexcept;

    Allocator& allocator_;
    EditorBudgetParts parts_;
    RootRef<BudgetStatusModel> status_;
    UniquePtr<WidgetFieldBindings> bindings_;
    Array<ObjectHandle> hosts_;
};

} // namespace rocks::ui::budget
