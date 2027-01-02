#include <Input/InputEvent.h>
#include <MeshModelingTools/MeshTool.h>
#include <MeshModelingTools/MeshToolSession.h>
#include <UiCore/KeyEvent.h>

// viewport 입력을 켜진 도구에 넘긴다(Docs/Design/MeshModeling 2.3절). 도구의 함수가 끝난 뒤 그
// 안에서 온 요청을 한다.
namespace rocks::editor {

Result<void> MeshToolSession::DrawElements(const render::ViewDesc& view,
                                           SceneViewElements& out) noexcept {
    if (!AcceptsInput()) {
        return Result<void>::Success();
    }

    Call call(*this);
    return active_->tool->DrawElements(view, out);
}

bool MeshToolSession::BlocksPicking() const noexcept {
    return IsActive() && (!AcceptsInput() || active_->tool->BlocksPicking());
}

Optional<Box<double>> MeshToolSession::FocusBounds() const noexcept {
    return AcceptsInput() ? active_->tool->FocusBounds() : Optional<Box<double>>();
}

bool MeshToolSession::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (!AcceptsInput()) {
        return false;
    }

    bool taken = false;
    {
        Call call(*this);
        taken = active_->tool->OnKeyEvent(key);
    }

    RunRequest();
    const bool isPlainPress = key.input.type == input::InputEventType::KeyDown &&
                              !key.input.repeat && !key.chord.shift && !key.chord.control &&
                              !key.chord.alt && !key.chord.super;
    if (taken || !isPlainPress || !AcceptsInput()) {
        return taken;
    }

    if (key.input.key == input::Key::Enter && (!HasAccept() || CanAccept())) {
        (void)AcceptOrComplete();
        return true;
    }

    if (key.input.key == input::Key::Escape) {
        (void)CancelOrComplete();
        return true;
    }

    return false;
}

bool MeshToolSession::OnKey(const EditorViewportKey& key) noexcept {
    if (!AcceptsInput()) {
        return false;
    }

    bool taken = false;
    {
        Call call(*this);
        taken = active_->tool->OnKey(key);
    }

    RunRequest();
    return taken;
}

bool MeshToolSession::OnPress(const EditorViewportPointer& pointer) noexcept {
    if (!AcceptsInput() || !active_->tool->BlocksPicking()) {
        return false;
    }

    bool taken = false;
    {
        Call call(*this);
        // 도구가 누름 안에서 초점을 옮기면 OnPressLost가 먼저 온다.
        pressed_ = true;
        taken = active_->tool->OnPress(pointer);
        pressed_ = pressed_ && taken;
    }

    RunRequest();
    return taken;
}

void MeshToolSession::OnDrag(const EditorViewportPointer& pointer) noexcept {
    // 누름을 받은 도구가 끝났으면 pressed_가 거짓이라 다음 도구에 가지 않는다.
    if (!pressed_ || !AcceptsInput()) {
        return;
    }

    {
        Call call(*this);
        active_->tool->OnDrag(pointer);
    }

    RunRequest();
}

void MeshToolSession::OnRelease(const EditorViewportPointer& pointer) noexcept {
    if (!pressed_ || !AcceptsInput()) {
        return;
    }

    {
        Call call(*this);
        pressed_ = false;
        active_->tool->OnRelease(pointer);
    }

    RunRequest();
}

void MeshToolSession::OnPressLost() noexcept {
    LosePress();
    RunRequest();
}

void MeshToolSession::LosePress() noexcept {
    if (!pressed_ || active_ == nullptr) {
        return;
    }

    pressed_ = false;
    Call call(*this);
    active_->tool->OnPressLost();
}

void MeshToolSession::LoseGesture() noexcept {
    if (gesture_.IsOpen() && AcceptsInput()) {
        Call call(*this);
        active_->tool->OnGestureLost();
    }

    EndGesture();
}

void MeshToolSession::OnOtherButtonDown(EditorViewportButton button) noexcept {
    if (!pressed_ || !AcceptsInput()) {
        return;
    }

    {
        Call call(*this);
        active_->tool->OnOtherButtonDown(button);
    }

    RunRequest();
}

bool MeshToolSession::OnWheel(const EditorViewportPointer& pointer, float notches) noexcept {
    if (!AcceptsInput()) {
        return false;
    }

    bool taken = false;
    {
        Call call(*this);
        taken = active_->tool->OnWheel(pointer, notches);
    }

    RunRequest();
    return taken;
}

void MeshToolSession::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    if (!AcceptsInput()) {
        return;
    }

    {
        Call call(*this);
        active_->tool->OnHover(pointer);
    }

    RunRequest();
}

void MeshToolSession::OnClick(const EditorViewportClick& click) noexcept {
    if (!AcceptsInput()) {
        return;
    }

    {
        Call call(*this);
        active_->tool->OnClick(click);
    }

    RunRequest();
}

void MeshToolSession::OnMarquee(const EditorViewportMarquee& marquee) noexcept {
    if (!AcceptsInput()) {
        return;
    }

    {
        Call call(*this);
        active_->tool->OnMarquee(marquee);
    }

    RunRequest();
}

void MeshToolSession::OnViewFocusLost() noexcept {
    if (!AcceptsInput()) {
        return;
    }

    {
        Call call(*this);
        active_->tool->OnViewFocusLost();
    }

    // 누르고 있던 키의 뗌이 오지 않는다.
    LoseGesture();
    RunRequest();
}

Optional<input::MouseCursor>
MeshToolSession::Cursor(const EditorViewportPointer& pointer) const noexcept {
    return AcceptsInput() ? active_->tool->Cursor(pointer) : Optional<input::MouseCursor>{};
}

} // namespace rocks::editor
