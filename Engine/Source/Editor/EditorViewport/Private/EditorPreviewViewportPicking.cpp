#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorPreviewViewportTool.h>

#include "EditorViewportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorViewport/EditorViewportView.h>
#include <RenderData/EditorPicking.h>
#include <UiCore/FocusCause.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 미리보기 viewport의 클릭 고르기와 클릭한 자리의 문맥 메뉴다(Docs/Design/MeshEditor 13.5절 1 —
// 렌더러 picking은 Renderer 49.4절). 레벨 viewport와 달리 고친 것을 쌓지 않으므로 마지막 클릭
// 하나만 갖는다.
namespace rocks::editor {

namespace {

// viewport 물리 픽셀을 출력 픽셀로 바꾼다(가장자리에서 뗀 클릭은 안쪽 픽셀이다).
int32 PreviewOutputPixel(double pixel, int32 size) noexcept {
    return static_cast<int32>(math::Clamp(math::Floor(pixel), 0.0, static_cast<double>(size - 1)));
}

} // namespace

void EditorPreviewViewport::SetOnPick(PickHandler&& handler) noexcept {
    onPick_ = Move(handler);
    pickState_ = PickState::None;
}

bool EditorPreviewViewport::CanPick() const noexcept {
    return onPick_.IsBound() && scene_ != nullptr && (tool_ == nullptr || !tool_->BlocksPicking());
}

void EditorPreviewViewport::RequestPick(const EditorViewportClick& click) noexcept {
    const IntVec2 size = view_->PixelSize();
    if (!CanPick() || size.x <= 0 || size.y <= 0) {
        return;
    }

    ++pickRequest_;
    pickState_ = PickState::Waiting;
    pickClick_ = click;
    pickPoint_ = IntVec2(PreviewOutputPixel(click.pointer.pixel.x, size.x),
                         PreviewOutputPixel(click.pointer.pixel.y, size.y));
    view_->RequestRedraw();
}

Result<void>
EditorPreviewViewport::CollectEditorPicks(const render::ViewDesc&,
                                          Array<render::EditorPickRequest>& out) noexcept {
    // 실은 프레임이 받아들여지지 않았으면 Loaded로 남아 다시 싣는다.
    if (pickState_ != PickState::Waiting && pickState_ != PickState::Loaded) {
        return Result<void>::Success();
    }

    render::EditorPickRequest request;
    request.request = pickRequest_;
    request.kind = render::EditorPickKind::Point;
    request.point = pickPoint_;
    if (auto added = out.TryPushBack(request); !added) {
        // 요청 없이 나간 프레임을 보낸 것으로 적지 않는다.
        pickState_ = PickState::Waiting;
        return added;
    }

    pickState_ = PickState::Loaded;
    return Result<void>::Success();
}

void EditorPreviewViewport::OnEditorPickResult(const render::EditorPickResult& result) noexcept {
    if (!IsPickPending() || result.request != pickRequest_) {
        Log::Debug(LogEditorViewport,
                   "A preview picking result for request {Request} is no longer wanted",
                   result.request);
        return;
    }

    pickState_ = PickState::None;
    if (result.status == render::EditorPickStatus::Rejected) {
        Log::Debug(LogEditorViewport, "The renderer rejected preview picking request {Request}",
                   result.request);
        return;
    }

    // 답을 기다리는 사이 도구가 켜졌을 수 있다.
    if (CanPick()) {
        onPick_.Execute(EditorPreviewPick{pickClick_, pickPoint_, result});
    }
}

void EditorPreviewViewport::OnEditorPickResultLost() noexcept {
    // 어느 요청이었는지 모른다. 보낸 클릭의 답은 오지 않는다고 본다.
    if (pickState_ == PickState::Sent) {
        pickState_ = PickState::None;
    }
}

// ---- 문맥 메뉴 ----

Result<void> EditorPreviewViewport::OpenContextMenu(const EditorViewportClick& click,
                                                    const ContextMenuFactory& makeMenu) noexcept {
    if (!makeMenu.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const IntVec2 size = view_ ? view_->PixelSize() : IntVec2{};
    if (!initialized_ || size.x <= 0 || size.y <= 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (view_->Navigation().AnyButtonDown() || drag_ != RigDrag::None || toolPress_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // anchor가 그림의 왼쪽 위에 있으므로 자리는 그림 안의 논리 좌표다.
    const Vec2 view = view_->GetGeometry().size;
    const Vec2 at{static_cast<float>(click.pointer.pixel.x / size.x) * view.x,
                  static_cast<float>(click.pointer.pixel.y / size.y) * view.y};
    contextMenu_->SetMenuFactory(ui::MenuAnchor::MenuFactory::CreateLambda(
        [this, &makeMenu]() noexcept { return makeMenu.Execute(*contextMenu_); }));
    auto opened = contextMenu_->OpenAt(at, click.pointer.user, ui::FocusCause::Pointer);
    contextMenu_->SetMenuFactory({});
    return opened;
}

void EditorPreviewViewport::CloseContextMenu() noexcept {
    if (contextMenu_) {
        contextMenu_->Close();
    }
}

ui::Element* EditorPreviewViewport::ContextMenu() const noexcept {
    return contextMenu_ ? contextMenu_->MenuContent() : nullptr;
}

} // namespace rocks::editor
