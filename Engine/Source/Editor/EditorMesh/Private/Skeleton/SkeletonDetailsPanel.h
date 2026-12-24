#pragma once

#include "SkeletonSocketRows.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class PropertyGrid;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonSocketEditing;
class SkeletonState;

// 스킨 메시 창의 Details 탭 내용이다(Docs/Design/MeshEditor 17.8절 1): 고른 소켓의 값 행이다. 고른
// 소켓이 없으면 안내 글이다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto panel = SharedPtr<SkeletonDetailsPanel>::TryMake(allocator, allocator);
//   auto ready = panel.Value()->Initialize({.state = state, .editing = editing, .shaper = shaper,
//                                           .platform = platform});
class SkeletonDetailsPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonDetailsPanel, ui::Element)

public:
    struct Args {
        SharedPtr<SkeletonState> state{};
        SharedPtr<SkeletonSocketEditing> editing{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    explicit SkeletonDetailsPanel(Allocator& allocator) noexcept;
    ~SkeletonDetailsPanel() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑·구독의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 상태를 그만 듣는다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    // 행의 원본과 격자, 안내 글이다(Initialize 뒤 — 시험).
    SkeletonSocketRows* Rows() const noexcept {
        return rows_.Get();
    }

    ui::PropertyGrid* Grid() const noexcept;
    bool IsGridShown() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 고른 것이나 두 에셋이 바뀌었다.
    void Sync() noexcept;
    void HandleAssetsRead() noexcept;
    void HandlePreviewChanged() noexcept;
    void ShowContent() noexcept;
    void UpdateStates() noexcept;

    Allocator& allocator_;
    SharedPtr<SkeletonState> state_;
    // 격자보다 오래 산다.
    SharedPtr<SkeletonSocketRows> rows_;
    SharedPtr<ui::PropertyGrid> grid_;
    SharedPtr<ui::TextLabel> message_;
};

} // namespace rocks::editor
