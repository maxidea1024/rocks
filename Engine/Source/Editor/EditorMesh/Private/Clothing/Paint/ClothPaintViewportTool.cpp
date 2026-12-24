#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothPaintViewportTool.h"

#include "../ClothingState.h"
#include "../ClothingTab.h"
#include "ClothPaintScene.h"

#include <Config/ConfigContext.h>
#include <Core/Move.h>
#include <EditorMesh/ClothPaintSettings.generated.h>
#include <EditorMesh/ClothPaintSettings.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <UiCore/KeyEvent.h>

namespace rocks::editor {

ClothPaintViewportTool::ClothPaintViewportTool(Allocator& allocator) noexcept
    : painter_(allocator), found_(allocator) {
}

ClothPaintViewportTool::~ClothPaintViewportTool() noexcept {
    Release();
}

Result<void> ClothPaintViewportTool::Start(StartArgs&& args) noexcept {
    if (args_.viewport != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.clothing == nullptr || args.viewport == nullptr || !args.isActive.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    args_.viewport->SetTool(this);
    args_.clothing->Paint().SetOnActiveChanged(
        Delegate<void()>::CreateRaw(this, &ClothPaintViewportTool::OnActiveChanged));
    return Result<void>::Success();
}

void ClothPaintViewportTool::Release() noexcept {
    if (args_.viewport == nullptr) {
        return;
    }

    args_.clothing->Paint().SetOnActiveChanged({});
    args_.viewport->SetTool(nullptr);
    painter_.Stop();
    state_ = nullptr;
    pointer_ = {};
    args_ = {};
}

void ClothPaintViewportTool::OnActiveChanged() noexcept {
    if (!args_.clothing->Paint().IsActive()) {
        // 켤 때마다 고른 Gradient 점이 없는 채로 시작한다(UE도 끌 때 도구를 지운다).
        painter_.Stop();
        state_ = nullptr;
    }

    // 켜진 동안은 그릴 때마다 다음 그리기를 청하므로 여기서 한 번 시작한다. 끌 때는 마지막 그림을
    // 지운다.
    args_.viewport->View().RequestRedraw();
}

bool ClothPaintViewportTool::Prepare() noexcept {
    if (args_.viewport == nullptr || !args_.isActive.Execute()) {
        return false;
    }

    ClothingState* state = args_.clothing->State();
    if (state != state_) {
        painter_.Stop();
        state_ = state;
        if (state != nullptr) {
            painter_.Start(*state);
        }
    }

    if (state == nullptr) {
        return false;
    }

    painter_.Sync(args_.clothing->Paint().Tool());
    return painter_.IsReady();
}

ClothPaintSettings ClothPaintViewportTool::Settings() const noexcept {
    const void* found = args_.settings != nullptr
                            ? args_.settings->FindSettings(GeneratedType<ClothPaintSettings>::Id())
                            : nullptr;
    return found != nullptr ? *static_cast<const ClothPaintSettings*>(found) : ClothPaintSettings{};
}

Optional<ClothPaintPointer> ClothPaintViewportTool::PointerRay() const noexcept {
    const EditorViewportView& view = args_.viewport->View();
    const auto projection =
        EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
    if (!pointer_.HasValue() || !projection.HasValue()) {
        return {};
    }

    const EditorViewportPointer& pointer = pointer_.Value();
    const Ray<double> ray = projection.Value().PixelToRay(pointer.pixel);
    return ClothPaintPointer{.origin = ray.origin,
                             .direction = ray.direction,
                             .viewPosition = ray.origin,
                             .erase = pointer.modifiers.shift,
                             .endPoints = pointer.modifiers.control};
}

Result<void> ClothPaintViewportTool::DrawElements(const render::ViewDesc& view,
                                                  SceneViewElements& out) noexcept {
    if (args_.viewport == nullptr || !args_.isActive.Execute()) {
        return Result<void>::Success();
    }

    // 값·설정·고르기가 언제 바뀌어도 따라가게 칠하기가 켜진 동안 계속 그린다(UE
    // SetRealtimeViewport). 고른 마스크가 없어도 그렇다.
    args_.viewport->View().RequestRedraw();
    if (!Prepare()) {
        return Result<void>::Success();
    }

    return DrawClothPaintScene(painter_, Settings(), PointerRay(), {}, view, found_, out);
}

Result<void> ClothPaintViewportTool::AppendHiddenSections(uint32 meshLod,
                                                          Array<uint32>& out) noexcept {
    if (!Prepare()) {
        return Result<void>::Success();
    }

    ClothingState& state = *args_.clothing->State();
    return state.Editing().AppendBoundSections(state.ClothIndex(), meshLod, out);
}

bool ClothPaintViewportTool::OnKey(const ui::KeyEvent& key) noexcept {
    // 포인터가 멈춰 있어도 Ctrl·Shift가 고를 쪽을 바꾼다.
    if (pointer_.HasValue()) {
        pointer_.Value().modifiers = {
            .control = key.chord.control, .shift = key.chord.shift, .alt = key.chord.alt};
    }

    return false;
}

bool ClothPaintViewportTool::OnLeftDown(const EditorViewportPointer& pointer) noexcept {
    pointer_ = pointer;
    return false;
}

void ClothPaintViewportTool::OnLeftDrag(const EditorViewportPointer& pointer) noexcept {
    pointer_ = pointer;
}

void ClothPaintViewportTool::OnLeftUp(const EditorViewportPointer& pointer) noexcept {
    pointer_ = pointer;
}

void ClothPaintViewportTool::OnLeftLost() noexcept {
}

void ClothPaintViewportTool::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    pointer_ = pointer;
}

void ClothPaintViewportTool::OnViewFocusLost() noexcept {
    // Ctrl·Shift의 뗌이 오지 않는다.
    if (pointer_.HasValue()) {
        pointer_.Value().modifiers = {};
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
