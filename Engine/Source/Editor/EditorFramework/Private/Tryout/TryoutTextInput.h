#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <UiCore/TextInputContext.h>
#include <UiCore/TextInputService.h>

namespace rocks::editor {

class TryoutGameView;

// 게임 화면의 편집 칸을 그 화면이 놓인 창의 IME에 잇는 어댑터다(Docs/Design/UiToolkit 53.19절).
// 게임 UI의 Application에 서비스로 넣는다. 게임이 켠 문맥을 감싸 창의 서비스에 넘기며, 글자 자리를
// 게임 화면 픽셀에서 창 좌표로 옮긴다.
//
// 게임은 화면이 셸 초점을 갖기 전에도 편집 칸에 초점을 줄 수 있고, 화면이 초점을 잃은 뒤에도 미룬
// FocusLost를 거를 때까지는 편집 칸이 게임 UI의 초점을 쥐고 있다. 그래서 창과는 화면이 초점을 가진
// 동안만 잇는다(Connect·Disconnect).
//
// 사용 예(TryoutGameInput):
//   (void)viewport.App().SetTextInputService(text);   // 게임 화면 UI를 만들 때
//   text->SetView(view);                               // 화면을 열 때
//   text->Connect();                                   // 화면이 초점을 얻었다
//   text->Disconnect(TryoutTextInput::Ending::Commit); // 잃었다. 게임 세션 안에서 부른다
//
// 수명: 게임의 편집 칸이 SharedPtr로 더 오래 쥘 수 있다. 끊은 뒤의 호출은 창에 닿지 않는다. 셸 UI
// 스레드 전용이다.
class TryoutTextInput final : public ui::TextInputService, private ui::TextInputContext {
public:
    // 창과 끊을 때 만들던 글자를 다루는 방법이다.
    enum class Ending : uint8 {
        // 창에 남은 기록까지 넣고 확정한다. 게임의 처리기가 불린다.
        Commit,
        // 게임을 부르지 않는다. 만들던 글자는 미리보기로 남고 CommitHeld가 확정한다. 창에 남은
        // 기록은 버린다.
        Hold
    };

    TryoutTextInput() noexcept = default;
    ~TryoutTextInput() noexcept override;

    // 글자 자리와 창의 서비스를 찾을 화면이다. 이어져 있으면 먼저 끊고 부른다.
    void SetView(SharedPtr<TryoutGameView> view) noexcept;

    // 화면이 초점을 얻었다. 게임이 켠 문맥이 있으면 바로, 없으면 켤 때 창과 잇는다. 미룬 확정이
    // 남아 있으면 CommitHeld 뒤에 잇는다.
    void Connect() noexcept;
    // 화면이 초점을 잃었거나 화면을 닫는다. 이어져 있지 않아도 된다.
    void Disconnect(Ending ending) noexcept;
    // Hold로 끊으며 미룬 확정을 한다. 게임의 처리기가 불린다. 미룬 것이 없으면 아무 일도 없다.
    void CommitHeld() noexcept;

    bool IsConnected() const noexcept {
        return static_cast<bool>(window_);
    }

    bool HasHeld() const noexcept {
        return held_;
    }

    // 이을 문맥이 있는데 지금 창의 서비스가 이은 것과 다른지다(화면이 다른 창으로 옮겨 갔다).
    bool NeedsReconnect() const noexcept;
    // 화면이 배치되었다. 창이 글자 자리를 다시 묻게 한다.
    void NotifyViewArranged() noexcept;

    // TextInputService(게임의 편집 칸이 부른다)
    void Activate(ui::TextInputContext& context) noexcept override;
    void Deactivate(ui::TextInputContext& context) noexcept override;
    void CancelComposition(ui::TextInputContext& context) noexcept override;
    void NotifyLayoutChanged(ui::TextInputContext& context) noexcept override;
    void Process(uint32 record) noexcept override;

private:
    // TextInputContext(창의 서비스가 부른다). 게임의 문맥이 없으면 빈 글자로 답한다.
    bool IsReadOnly() const noexcept override;
    bool AllowsInputMethod() const noexcept override;
    bool IsComposing() const noexcept override;
    uint32 GetTextLength() const noexcept override;
    void GetSelection(uint32& begin, uint32& length) const noexcept override;
    void SetSelection(uint32 begin, uint32 length) noexcept override;
    Result<void> GetText(uint32 begin, uint32 length, Array<char16_t>& out) const noexcept override;
    void SetText(uint32 begin, uint32 length, Span<const char16_t> text) noexcept override;
    Optional<uint32> GetCharacterIndexFromPoint(Vec2 window) const noexcept override;
    bool GetTextBounds(uint32 begin, uint32 length, Box2<float>& window) const noexcept override;
    bool GetScreenBounds(Box2<float>& window) const noexcept override;
    void BeginComposition() noexcept override;
    void UpdateCompositionRange(uint32 begin, uint32 length) noexcept override;
    void EndComposition() noexcept override;

    // 이을 수 있으면 창과 잇는다.
    void TryConnect() noexcept;
    // 창과 끊는다. 창이 끊으며 확정하므로 처리기가 불릴 수 있다.
    void Detach() noexcept;
    // 창이 바꾸라고 한 것을 받을 문맥이다. 게임을 부르지 않는 동안에는 null이다.
    ui::TextInputContext* Writable() const noexcept {
        return muted_ ? nullptr : game_;
    }

    SharedPtr<TryoutGameView> view_;
    // 게임이 켠 문맥이다(없으면 null). 켠 쪽이 지워지기 전에 끈다.
    ui::TextInputContext* game_ = nullptr;
    // 이어진 창의 서비스다. 끊겨 있으면 비어 있다.
    SharedPtr<ui::TextInputService> window_;
    // 화면이 초점을 가졌다.
    bool wanted_ = false;
    // 창과 끊는 중이다. 그 안에서 게임이 문맥을 바꿔도 끊은 뒤에 잇는다.
    bool detaching_ = false;
    // 창이 바꾸라는 것을 게임에 주지 않는다(Ending::Hold).
    bool muted_ = false;
    // 게임의 문맥에 확정하지 않은 미리보기가 남아 있다.
    bool held_ = false;
};

} // namespace rocks::editor
