#include <EditorViewport/EditorViewportDisplay.h>

#include <Core/Move.h>

// viewport 표시 값이다(Docs/Design/RocksStrata 37.20절).
namespace rocks::editor {

Result<bool> EditorViewportDisplayMode::SetViewMode(render::RenderViewMode mode) noexcept {
    if (static_cast<uint8>(mode) > render::LastRenderViewMode) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const bool changed = viewMode != mode || !visualization.IsNone();
    viewMode = mode;
    visualization = {};
    return Result<bool>::Success(changed);
}

Result<bool>
EditorViewportDisplayMode::SetVisualization(const EditorViewportVisualization& value) noexcept {
    const bool none = value == EditorViewportVisualization{};
    if (!none && FindEditorViewportVisualization(value) == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (visualization == value) {
        return Result<bool>::Success(false);
    }

    visualization = value;
    if (!none) {
        // 시각화는 조명한 장면 위에 그린다.
        viewMode = render::RenderViewMode::Lit;
    }

    return Result<bool>::Success(true);
}

EditorViewportDisplayMode EditorViewportDisplayMode::WithoutLighting() const noexcept {
    return render::HasSceneLighting(viewMode)
               ? EditorViewportDisplayMode{.viewMode = render::RenderViewMode::Unlit}
               : *this;
}

Result<void> EditorViewportDisplayState::SetViewMode(render::RenderViewMode mode) noexcept {
    const auto changed = mode_.SetViewMode(mode);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    if (changed.Value()) {
        onChanged_.ExecuteIfBound();
    }

    return Result<void>::Success();
}

Result<void> EditorViewportDisplayState::SetVisualization(
    const EditorViewportVisualization& visualization) noexcept {
    const auto changed = mode_.SetVisualization(visualization);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    if (changed.Value()) {
        onChanged_.ExecuteIfBound();
    }

    return Result<void>::Success();
}

void EditorViewportDisplayState::SetShowFlags(const EditorViewportShowFlags& flags) noexcept {
    if (showFlags_ == flags) {
        return;
    }

    showFlags_ = flags;
    onChanged_.ExecuteIfBound();
}

void EditorViewportDisplayState::UseDefaultShowFlags() noexcept {
    SetShowFlags({});
}

void EditorViewportDisplayState::Reset() noexcept {
    mode_ = {};
    showFlags_ = {};
    onChanged_.ExecuteIfBound();
}

void EditorViewportDisplayState::SetOnChanged(Delegate<void()>&& handler) noexcept {
    onChanged_ = Move(handler);
}

void EditorViewportDisplayState::Apply(render::ViewDesc& view) const noexcept {
    view.viewMode = mode_.viewMode;
    ApplyEditorViewportVisualization(mode_.visualization, view);
    ApplyEditorViewportShowFlags(showFlags_, view);
}

} // namespace rocks::editor
