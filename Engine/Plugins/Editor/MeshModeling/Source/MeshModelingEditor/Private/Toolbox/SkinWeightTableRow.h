#pragma once

#include "SkinWeightPanelLink.h"

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/SpinCommitReason.h>

namespace rocks::ui {

class Button;
class HeaderRow;
class NumericEntryBox;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

// 본마다의 표의 한 줄이다(Docs/Design/MeshModeling 7.6절 — UE SVertexWeightItem). 본의 이름, 고른
// 정점의 평균 가중치, 그 본을 빼는 단추가 있다. 칸은 머리줄의 자리를 따른다. 숫자를 끌면 정점
// 사이의 차이가 비율대로 남고, 쳐 넣으면 모두 그 값이 된다. UI 스레드 전용이다.
class SkinWeightTableRow final : public ui::Element {
    ROCKS_UI_ELEMENT(SkinWeightTableRow, ui::Element)

public:
    SkinWeightTableRow(Allocator& allocator, const SkinWeightPanelLink& link,
                       SharedPtr<ui::HeaderRow> header) noexcept;
    ~SkinWeightTableRow() noexcept override;

    // 한 번만 부른다. 오류: 요소 만들기의 오류.
    Result<void> Initialize(const InspectorRowUi& rowUi) noexcept;
    // 이 줄이 보일 본을 바꾼다. 오류: 그런 본이 없으면 NotFound, 글자 만들기의 오류.
    Result<void> Bind(uint32 bone) noexcept;
    // 밖에서 바뀐 평균을 보인다. 끌거나 치는 중이면 그대로 둔다.
    void ShowWeight(float weight) noexcept;

    uint32 Bone() const noexcept {
        return bone_;
    }
    // 시험용이다.
    ui::TextLabel* Name() const noexcept {
        return name_.Get();
    }
    ui::NumericEntryBox* Weight() const noexcept {
        return weight_.Get();
    }
    ui::Button* PruneButton() const noexcept {
        return prune_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildWeight() noexcept;
    Result<void> BuildPrune() noexcept;
    void BeginSlide() noexcept;
    void EndSlide() noexcept;
    void CommitWeight(double weight, ui::SpinCommitReason reason) noexcept;

    Allocator& allocator_;
    SkinWeightPanelLink link_;
    SharedPtr<ui::HeaderRow> header_;
    InspectorRowUi rowUi_{};
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::NumericEntryBox> weight_;
    SharedPtr<ui::Button> prune_;
    uint32 bone_ = 0;
    float shown_ = 0.0f;
    bool sliding_ = false;
};

} // namespace rocks::editor
