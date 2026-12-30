#pragma once

#include "CurveInfoRows.h"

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

class SkeletonState;

// 고른 커브의 Details다(Docs/Design/MeshEditor 17.11절 MX9g2 7). 고른 커브가 없으면 안내 글이다.
// 소유 스레드 전용이다.
//
// 사용 예:
//   auto panel = SharedPtr<CurveDetailsPanel>::TryMake(allocator, allocator);
//   auto ready = panel.Value()->Initialize({.state = curves, .edits = edits, .skeleton = state,
//                                           .shaper = shaper, .platform = platform});
class CurveDetailsPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(CurveDetailsPanel, ui::Element)

public:
    struct Args {
        SharedPtr<CurveInfoState> state{};
        SharedPtr<CurveInfoEdits> edits{};
        SharedPtr<SkeletonState> skeleton{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    explicit CurveDetailsPanel(Allocator& allocator) noexcept;
    ~CurveDetailsPanel() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑·구독의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 상태를 그만 듣는다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    CurveInfoRows* Rows() const noexcept {
        return rows_.Get();
    }

    ui::PropertyGrid* Grid() const noexcept;
    bool IsGridShown() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 고른 것이나 커브의 값이 바뀌었다.
    void Sync() noexcept;
    void ShowContent() noexcept;
    void UpdateStates() noexcept;

    Allocator& allocator_;
    SharedPtr<CurveInfoState> state_;
    // 격자보다 오래 산다.
    SharedPtr<CurveInfoRows> rows_;
    SharedPtr<ui::PropertyGrid> grid_;
    SharedPtr<ui::TextLabel> message_;
};

} // namespace rocks::editor
