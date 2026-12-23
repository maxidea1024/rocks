#include "LevelViewportTracker.h"

#include "../LevelEditorLog.h"
#include "LevelViewportPanel.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/LevelViewportKeys.h>

namespace rocks::editor {

LevelViewportTracker::LevelViewportTracker(Allocator& allocator) noexcept : panels_(allocator) {
}

LevelViewportTracker::~LevelViewportTracker() noexcept {
    if (!panels_.IsEmpty()) {
        Log::Error(LogLevelEditor,
                   "{Count} level viewport panels outlived the viewport tracker; they must remove "
                   "themselves first",
                   panels_.Size());
    }
}

Result<void> LevelViewportTracker::Add(LevelViewportPanel& panel) noexcept {
    for (const LevelViewportPanel* existing : panels_) {
        if (existing == &panel) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return panels_.TryPushBack(&panel);
}

void LevelViewportTracker::ReceiveKeys(LevelViewportKeys& keys) noexcept {
    if (keys_ == &keys || panels_.IsEmpty()) {
        return;
    }

    keys_ = &keys;
    keys_->SetReceiver(LevelViewportKeys::Receiver::CreateLambda(
        [this](const ui::KeyChord& chord, bool repeat) noexcept {
            return ProcessForwardedKey(chord, repeat);
        }));
}

void LevelViewportTracker::Remove(LevelViewportPanel& panel) noexcept {
    for (usize index = 0; index < panels_.Size(); ++index) {
        if (panels_[index] == &panel) {
            // 순서를 지킨다(첫 패널이 지금 viewport 대신이다) — 줄이기는 실패하지 않는다.
            (void)panels_.TryRemoveAt(index);
            break;
        }
    }

    if (current_ == &panel) {
        current_ = nullptr;
    }

    if (panels_.IsEmpty() && keys_ != nullptr) {
        keys_->SetReceiver({});
        keys_ = nullptr;
    }
}

void LevelViewportTracker::SetCurrent(LevelViewportPanel& panel) noexcept {
    for (LevelViewportPanel* existing : panels_) {
        if (existing == &panel) {
            current_ = existing;
            return;
        }
    }
}

LevelViewportPanel* LevelViewportTracker::Current() const noexcept {
    if (current_ != nullptr) {
        return current_;
    }

    return panels_.IsEmpty() ? nullptr : panels_[0];
}

Optional<EditorViewportCamera> LevelViewportTracker::CurrentCamera() const noexcept {
    const LevelViewportPanel* panel = Current();
    if (panel == nullptr) {
        return Optional<EditorViewportCamera>();
    }

    return Optional<EditorViewportCamera>(panel->Viewport().Navigation().Camera());
}

bool LevelViewportTracker::ProcessForwardedKey(const ui::KeyChord& chord,
                                               bool repeat) const noexcept {
    LevelViewportPanel* panel = Current();
    return panel != nullptr && panel->ProcessForwardedKey(chord, repeat);
}

} // namespace rocks::editor
