#pragma once

#include "AnimationGraphPoseWatchState.h"

#include <Base/Guid.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Button;
class ColorPickerButton;
class Frame;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphPoseWatchList;

// AnimationGraphPoseWatchList의 행이다(Docs/Design/AnimationGraph 28.5절): 눈, 색, 노드의 이름,
// 그래프의 이름. 자세가 없으면 글이 흐리고 툴팁이 까닭을 말한다. 칸의 자리는 열 머리를 따른다.
// 목록이 행을 다시 쓰므로 Bind가 노드를 바꾼다. UI 스레드 전용이다.
class AnimationGraphPoseWatchRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationGraphPoseWatchRow, ui::Element)

public:
    AnimationGraphPoseWatchRow(Allocator& allocator, AnimationGraphPoseWatchList& list) noexcept;
    ~AnimationGraphPoseWatchRow() noexcept override;

    // 오류: 두 번 AlreadyExists, 할당과 글자의 오류.
    Result<void> Initialize() noexcept;
    // item의 지금 상태를 보인다. 색을 고르는 동안 색 칸은 그대로다. 오류: Initialize 전이거나
    // 목록에 없는 키 NotReady, 글자의 오류.
    Result<void> Bind(ui::TableItem item) noexcept;
    // 색을 고르던 것을 더 지켜보지 않으면 색 고르기를 닫는다.
    void CloseStaleColor() noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    Guid Node() const noexcept {
        return node_;
    }

    ui::Button* Eye() const noexcept;
    // 눈의 그림이다.
    ui::Frame* EyeImage() const noexcept;
    ui::ColorPickerButton* Color() const noexcept;
    ui::TextLabel* NameLabel() const noexcept;
    ui::TextLabel* GraphLabel() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildEye() noexcept;
    Result<void> BuildColor() noexcept;
    Result<SharedPtr<ui::TextLabel>> MakeLabel() noexcept;
    Result<void> ShowText(ui::TextLabel& label, StringView text) noexcept;
    Result<void> ShowState(AnimationGraphPoseWatchState state) noexcept;
    void ToggleVisible() noexcept;
    void HandleColor(LinearColor color) noexcept;
    void HandleColorClosed() noexcept;

    Allocator& allocator_;
    AnimationGraphPoseWatchList& list_;
    SharedPtr<ui::Button> eye_;
    SharedPtr<ui::Frame> eyeImage_;
    SharedPtr<ui::ColorPickerButton> color_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> graph_;
    ui::TableItem item_{};
    Guid node_{};
    // 색 칸이 보이는 노드다. 고르는 동안 행이 다른 노드를 받아도 고른 색은 앞 노드의 것이다.
    Guid colorNode_{};
};

} // namespace rocks::editor
