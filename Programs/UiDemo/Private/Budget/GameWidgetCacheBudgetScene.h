#pragma once

#include "GameWidgetBudgetScene.h"

namespace rocks::ui::budget {

// 캐시와 보관 표면의 이득을 재는 장면이다(Docs/Design/UiToolkit 53.10.5절 3항). GameWidget과 같은
// 칸 100개·같은 갱신을 세 가지로 돈다: 캐시 없음, 칸마다 CachePanelWidget, 칸마다 내용이 바뀔 때만
// 다시 그리는 OffscreenLayerWidget. 프레임마다 한 칸 이상의 글이 바뀌므로 창 기록은 매번 다시
// 만들어진다. 비교 자료라 시간 목표와 그리기 수 판정이 없다.
class GameWidgetCacheBudgetScene final : public GameWidgetBudgetScene {
public:
    explicit GameWidgetCacheBudgetScene(Allocator& allocator) noexcept;

    uint32 CaseCount() const noexcept override;
    StringView CaseName(uint32 caseIndex) const noexcept override;
    usize ExpectedPaintingElements() const noexcept override;
    BudgetTargets Targets() const noexcept override;

protected:
    Result<ObjectHandle> WrapCell(ObjectHandle cell, uint32 index,
                                  uint32 caseIndex) noexcept override;

private:
    Allocator& allocator_;
};

} // namespace rocks::ui::budget
