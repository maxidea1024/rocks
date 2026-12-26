#include "LevelViewportDebugTexts.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <UiWorld/DebugTextLayer.h>
#include <UiWorld/DebugTextView.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/World.h>

namespace rocks::editor {

LevelViewportDebugTexts::LevelViewportDebugTexts() noexcept = default;
LevelViewportDebugTexts::~LevelViewportDebugTexts() noexcept = default;

Result<void> LevelViewportDebugTexts::Initialize(Allocator& allocator,
                                                 SharedPtr<ui::TextShaper> shaper) noexcept {
    if (layer_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto layer = SharedPtr<ui::DebugTextLayer>::TryMake(allocator, allocator);
    if (!layer) {
        return Result<void>::Failure(layer.Error());
    }

    layer_ = Move(layer.Value());
    layer_->SetTextShaper(Move(shaper));
    return Result<void>::Success();
}

void LevelViewportDebugTexts::Show(World* world, const EditorViewportCamera& camera,
                                   IntVec2 pixelSize, float dpiScale) noexcept {
    shown_ = false;
    if (!layer_) {
        return;
    }

    auto* const texts = world != nullptr ? world->GetSubsystem<DebugTextSubsystem>() : nullptr;
    const auto projection = EditorViewportProjection::Make(camera, pixelSize);
    if (texts == nullptr || !projection) {
        layer_->Clear();
        return;
    }

    const DebugDrawView drawView{projection->ViewLocation(), DebugViewNoPlayer};
    texts->DrawSources(&drawView);
    ui::DebugTextView view;
    view.viewProjection = projection->ViewProjection();
    view.rectSize = Vec2(static_cast<float>(pixelSize.x), static_cast<float>(pixelSize.y));
    view.uiScale = dpiScale;
    view.textScale = dpiScale;
    const auto drawn = layer_->Show(view, texts->Texts(), texts->SourceBatch());
    ErrorCode error = drawn ? ErrorCode::None : drawn.Error();
    // 셰이핑하지 못한 글자는 다시 해도 같으므로 보인 것으로 친다. 글자를 모두 지운 오류면 다음
    // 프레임에 다시 보인다.
    shown_ = error != ErrorCode::OutOfMemory && error != ErrorCode::NotReady;

    // 창 배치는 이미 끝났다. 새 자리로 바로 놓아야 글자가 장면보다 한 프레임 늦지 않는다.
    if (auto arranged = layer_->ArrangeIfNeeded(layer_->GetGeometry());
        !arranged && error == ErrorCode::None) {
        error = arranged.Error();
    }

    ReportFailure(error);
}

void LevelViewportDebugTexts::NoteShown(World* world) noexcept {
    if (!shown_) {
        return;
    }

    shown_ = false;
    if (auto* const texts = world != nullptr ? world->GetSubsystem<DebugTextSubsystem>() : nullptr;
        texts != nullptr) {
        texts->NoteShown();
    }
}

void LevelViewportDebugTexts::Clear() noexcept {
    shown_ = false;
    if (layer_) {
        layer_->Clear();
    }
}

void LevelViewportDebugTexts::ReportFailure(ErrorCode error) noexcept {
    if (error == reported_) {
        return;
    }

    reported_ = error;
    if (error != ErrorCode::None) {
        Log::Warning(LogLevelEditor, "Some debug texts of the level could not be shown ({Error})",
                     ErrorCodeName(error));
    }
}

} // namespace rocks::editor
