#include "TryoutTextInput.h"

#include "TryoutGameView.h"

#include <Core/Move.h>

// 게임 화면의 IME 어댑터다(Docs/Design/UiToolkit 53.19절).
namespace rocks::editor {

TryoutTextInput::~TryoutTextInput() noexcept {
    // 창이 사라진 문맥을 부르지 않게 한다.
    Disconnect(Ending::Hold);
}

void TryoutTextInput::SetView(SharedPtr<TryoutGameView> view) noexcept {
    view_ = Move(view);
}

void TryoutTextInput::Connect() noexcept {
    wanted_ = true;
    TryConnect();
}

void TryoutTextInput::Disconnect(Ending ending) noexcept {
    wanted_ = false;
    if (!window_) {
        return;
    }

    if (ending == Ending::Commit) {
        Detach();
        // 확정의 처리기가 화면의 초점을 되찾았으면 다시 잇는다.
        TryConnect();
        return;
    }

    muted_ = true;
    Detach();
    muted_ = false;
    held_ = game_ != nullptr && game_->IsComposing();
}

void TryoutTextInput::CommitHeld() noexcept {
    if (!held_) {
        return;
    }

    held_ = false;
    if (game_ != nullptr && game_->IsComposing()) {
        game_->EndComposition();
    }

    // 확정을 기다리는 동안 초점을 되찾았다.
    TryConnect();
}

bool TryoutTextInput::NeedsReconnect() const noexcept {
    if (!wanted_ || held_ || game_ == nullptr || !view_) {
        return false;
    }

    return view_->FindTextInputService().Get() != window_.Get();
}

void TryoutTextInput::NotifyViewArranged() noexcept {
    if (window_) {
        window_->NotifyLayoutChanged(*this);
    }
}

void TryoutTextInput::TryConnect() noexcept {
    if (!wanted_ || held_ || detaching_ || window_ || game_ == nullptr || !view_) {
        return;
    }

    window_ = view_->FindTextInputService();
    if (window_) {
        window_->Activate(*this);
    }
}

void TryoutTextInput::Detach() noexcept {
    // 처리기가 다시 들어와도 한 번만 끊는다.
    const SharedPtr<ui::TextInputService> window = Move(window_);
    if (!window) {
        return;
    }

    detaching_ = true;
    window->Deactivate(*this);
    detaching_ = false;
}

void TryoutTextInput::Activate(ui::TextInputContext& context) noexcept {
    if (game_ == &context && window_) {
        // 다시 켜기다. 창이 IME 허용 여부를 다시 읽는다.
        window_->Activate(*this);
        return;
    }

    if (game_ != &context) {
        // 앞 문맥의 조합을 먼저 확정한다.
        Detach();
        held_ = false;
        game_ = &context;
    }

    TryConnect();
}

void TryoutTextInput::Deactivate(ui::TextInputContext& context) noexcept {
    if (game_ != &context) {
        return;
    }

    Detach();
    // 확정의 처리기가 다른 칸을 켰으면 그 문맥을 둔다. 미룬 확정은 끄는 편집 칸이 스스로 한다.
    if (game_ == &context) {
        game_ = nullptr;
        held_ = false;
    }

    TryConnect();
}

void TryoutTextInput::CancelComposition(ui::TextInputContext& context) noexcept {
    if (game_ != &context) {
        return;
    }

    held_ = false;
    if (window_) {
        window_->CancelComposition(*this);
        return;
    }

    TryConnect();
}

void TryoutTextInput::NotifyLayoutChanged(ui::TextInputContext& context) noexcept {
    if (window_ && game_ == &context) {
        window_->NotifyLayoutChanged(*this);
    }
}

void TryoutTextInput::Process(uint32 record) noexcept {
    // 처리기가 끊어도 이 호출 동안 살아 있게 쥔다.
    if (const SharedPtr<ui::TextInputService> window = window_) {
        window->Process(record);
    }
}

bool TryoutTextInput::IsReadOnly() const noexcept {
    return game_ == nullptr || game_->IsReadOnly();
}

bool TryoutTextInput::AllowsInputMethod() const noexcept {
    return game_ != nullptr && game_->AllowsInputMethod();
}

bool TryoutTextInput::IsComposing() const noexcept {
    return game_ != nullptr && game_->IsComposing();
}

uint32 TryoutTextInput::GetTextLength() const noexcept {
    return game_ != nullptr ? game_->GetTextLength() : 0;
}

void TryoutTextInput::GetSelection(uint32& begin, uint32& length) const noexcept {
    begin = 0;
    length = 0;
    if (game_ != nullptr) {
        game_->GetSelection(begin, length);
    }
}

void TryoutTextInput::SetSelection(uint32 begin, uint32 length) noexcept {
    if (ui::TextInputContext* context = Writable()) {
        context->SetSelection(begin, length);
    }
}

Result<void> TryoutTextInput::GetText(uint32 begin, uint32 length,
                                      Array<char16_t>& out) const noexcept {
    if (game_ == nullptr) {
        return begin == 0 && length == 0 ? Result<void>::Success()
                                         : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return game_->GetText(begin, length, out);
}

void TryoutTextInput::SetText(uint32 begin, uint32 length, Span<const char16_t> text) noexcept {
    if (ui::TextInputContext* context = Writable()) {
        context->SetText(begin, length, text);
    }
}

Optional<uint32> TryoutTextInput::GetCharacterIndexFromPoint(Vec2 window) const noexcept {
    const Optional<Vec2> pixel = view_ ? view_->PixelPointOf(window) : Optional<Vec2>{};
    return game_ != nullptr && pixel ? game_->GetCharacterIndexFromPoint(pixel.Value())
                                     : Optional<uint32>{};
}

bool TryoutTextInput::GetTextBounds(uint32 begin, uint32 length,
                                    Box2<float>& window) const noexcept {
    Box2<float> pixels;
    if (game_ == nullptr || !view_ || !game_->GetTextBounds(begin, length, pixels)) {
        return false;
    }

    window = view_->WindowBoxOf(pixels);
    return true;
}

bool TryoutTextInput::GetScreenBounds(Box2<float>& window) const noexcept {
    Box2<float> pixels;
    if (game_ == nullptr || !view_ || !game_->GetScreenBounds(pixels)) {
        return false;
    }

    window = view_->WindowBoxOf(pixels);
    return true;
}

void TryoutTextInput::BeginComposition() noexcept {
    if (ui::TextInputContext* context = Writable()) {
        context->BeginComposition();
    }
}

void TryoutTextInput::UpdateCompositionRange(uint32 begin, uint32 length) noexcept {
    if (ui::TextInputContext* context = Writable()) {
        context->UpdateCompositionRange(begin, length);
    }
}

void TryoutTextInput::EndComposition() noexcept {
    if (ui::TextInputContext* context = Writable()) {
        context->EndComposition();
    }
}

} // namespace rocks::editor
