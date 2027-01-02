#include <EditorFramework/Shell/TryoutViewports.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/Element.h>

// Tryout 게임 화면 자리의 등록부다(Docs/Design/RocksStrata 53.3절).
namespace rocks::editor {

namespace {

void ReportShowFailed(ErrorCode error) noexcept {
    Log::Warning(LogEditorFramework,
                 "The Tryout game view could not be shown in the level viewport ({Error})",
                 ErrorCodeName(error));
}

} // namespace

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
            if (ejected_) {
                lastEjectedView_ = slot.EjectedViewPoint();
            }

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
    ejectPoint_.Reset();
    lastEjectedView_.Reset();
    ejected_ = false;
}

Result<void> TryoutViewports::Eject(const Optional<TryoutViewPoint>& point) noexcept {
    if (!CanEject()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ejected_ = true;
    ejectPoint_ = point;
    lastEjectedView_.Reset();
    shownIn_->EjectTryoutView(point);
    return Result<void>::Success();
}

void TryoutViewports::Possess() noexcept {
    if (!ejected_) {
        return;
    }

    ejected_ = false;
    ejectPoint_.Reset();
    lastEjectedView_.Reset();
    TryoutViewportSlot* const slot = shownIn_;
    if (slot == nullptr) {
        return;
    }

    if (auto shown = slot->ShowTryoutView(view_, toolBarHint_); !shown) {
        ReportShowFailed(shown.Error());
        shownIn_ = nullptr;
        slot->HideTryoutView();
    }
}

Optional<TryoutViewPoint> TryoutViewports::EjectedViewPoint() const noexcept {
    if (!ejected_) {
        return {};
    }

    return shownIn_ != nullptr ? Optional<TryoutViewPoint>(shownIn_->EjectedViewPoint())
                               : lastEjectedView_;
}

Optional<TryoutEjectedView> TryoutViewports::EjectedView() const noexcept {
    return ejected_ && shownIn_ != nullptr ? shownIn_->EjectedView()
                                           : Optional<TryoutEjectedView>();
}

Optional<TryoutViewPoint> TryoutViewports::StartingViewPoint() const noexcept {
    const TryoutViewportSlot* const slot = shownIn_ != nullptr ? shownIn_ : current_;
    return slot != nullptr ? Optional<TryoutViewPoint>(slot->EjectedViewPoint())
                           : Optional<TryoutViewPoint>();
}

void TryoutViewports::AdjustView(render::ViewDesc& view) const noexcept {
    if (shownIn_ != nullptr && !ejected_) {
        shownIn_->AdjustTryoutView(view);
    }
}

void TryoutViewports::Place() noexcept {
    if (!view_ || shownIn_ != nullptr || current_ == nullptr) {
        return;
    }

    if (auto shown = current_->ShowTryoutView(view_, toolBarHint_); !shown) {
        ReportShowFailed(shown.Error());
        return;
    }

    shownIn_ = current_;
    if (!ejected_) {
        return;
    }

    if (current_->CanEjectTryoutView()) {
        current_->EjectTryoutView(ejectPoint_);
    } else {
        ejected_ = false;
    }
}

} // namespace rocks::editor
