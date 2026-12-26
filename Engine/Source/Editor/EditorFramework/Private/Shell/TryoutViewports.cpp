#include <EditorFramework/Shell/TryoutViewports.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/Element.h>

// Tryout 게임 화면 자리의 등록부다(Docs/Design/RocksStrata 53.3절).
namespace rocks::editor {

TryoutViewports::TryoutViewports(Allocator& allocator) noexcept : slots_(allocator) {
}

TryoutViewports::~TryoutViewports() noexcept {
    if (slots_.Size() != 0) {
        Log::Error(LogEditorFramework,
                   "The Tryout viewport registry was destroyed with {Count} viewports still "
                   "registered",
                   static_cast<uint64>(slots_.Size()));
    }
}

Result<void> TryoutViewports::Add(TryoutViewportSlot& slot) noexcept {
    for (const TryoutViewportSlot* existing : slots_) {
        if (existing == &slot) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (auto pushed = slots_.TryPushBack(&slot); !pushed) {
        return pushed;
    }

    if (current_ == nullptr) {
        current_ = &slot;
    }

    Place();
    return Result<void>::Success();
}

void TryoutViewports::Remove(TryoutViewportSlot& slot) noexcept {
    for (usize index = 0; index < slots_.Size(); ++index) {
        if (slots_[index] != &slot) {
            continue;
        }

        (void)slots_.TryRemoveAt(index);
        if (current_ == &slot) {
            current_ = slots_.Size() != 0 ? slots_[slots_.Size() - 1] : nullptr;
        }

        if (shownIn_ == &slot) {
            shownIn_ = nullptr;
            slot.HideTryoutView();
        }

        Place();
        return;
    }
}

void TryoutViewports::SetCurrent(TryoutViewportSlot& slot) noexcept {
    for (const TryoutViewportSlot* existing : slots_) {
        if (existing == &slot) {
            current_ = &slot;
            Place();
            return;
        }
    }
}

void TryoutViewports::Show(SharedPtr<ui::Element> view,
                           SharedPtr<ui::Element> toolBarHint) noexcept {
    Hide();
    view_ = Move(view);
    toolBarHint_ = Move(toolBarHint);
    Place();
}

void TryoutViewports::Hide() noexcept {
    if (TryoutViewportSlot* const slot = shownIn_; slot != nullptr) {
        shownIn_ = nullptr;
        slot->HideTryoutView();
    }

    view_.Reset();
    toolBarHint_.Reset();
}

void TryoutViewports::AdjustView(render::ViewDesc& view) const noexcept {
    if (shownIn_ != nullptr) {
        shownIn_->AdjustTryoutView(view);
    }
}

void TryoutViewports::Place() noexcept {
    if (!view_ || shownIn_ != nullptr || current_ == nullptr) {
        return;
    }

    if (auto shown = current_->ShowTryoutView(view_, toolBarHint_); !shown) {
        Log::Warning(LogEditorFramework,
                     "The Tryout game view could not be shown in the level viewport ({Error})",
                     ErrorCodeName(shown.Error()));
        return;
    }

    shownIn_ = current_;
}

} // namespace rocks::editor
