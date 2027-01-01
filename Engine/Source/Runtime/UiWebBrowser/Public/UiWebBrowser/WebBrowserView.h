#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiCore/Rendering/UiTexture.h>
#include <UiCore/TextInputContext.h>
#include <UiCore/TextInputService.h>
#include <WebBrowser/Browser.h>

namespace rocks::ui {

class Application;
class WebBrowserPresenter;

// 배치 전에 쓰는 웹 화면의 기본 크기다.
inline constexpr Vec2 WebBrowserDefaultSize{640.0f, 480.0f};

// 웹 페이지를 텍스처로 보여 주고 입력을 넘기는 요소다(UE SWebBrowserView). 페이지는
// WebBrowserPresenter가 붙은 Application에서 처음 배치된 프레임에 만든다. 그 전에 부른
// LoadUrl·LoadText는 마지막 것만 기억했다가 연다. 다른 Application으로 옮기면 페이지를 새로 만들어
// 마지막 주소를 다시 연다.
//
// 페이지의 화소 수는 배치 크기와 창 배율을 따르고, 회전·기울임 등 렌더 변환은 텍스처에 그대로
// 걸린다. 텍스처라 메뉴·툴팁과 그리는 순서대로 겹친다.
//
// 스레드: 게임 lane에서만 쓴다. 처리기는 엔진이 이번 프레임의 일을 마친 뒤 일어난 순서대로 불리며,
// 그 안에서 이 요소를 떼거나 다른 주소를 열어도 된다. 트리에서 떨어진 동안의 알림은 다시 붙은 뒤
// 온다.
//
// 사용 예:
//   auto view = SharedPtr<WebBrowserView>::TryMake(allocator, allocator);
//   (void)view.Value()->LoadUrl("https://example.com");
//   view.Value()->SetOnTitleChanged(Delegate<void(StringView)>::CreateLambda(...));
class ROCKS_UIWEBBROWSER_API WebBrowserView final : public Element,
                                                    public TextInputContext,
                                                    private web::BrowserObserver {
    ROCKS_UI_ELEMENT(WebBrowserView, Element)

public:
    explicit WebBrowserView(Allocator& allocator) noexcept;
    ~WebBrowserView() noexcept override;

    // 주소를 연다. 오류: 빈 주소 InvalidArgument, 복사 실패 OutOfMemory, 엔진 오류.
    Result<void> LoadUrl(StringView url) noexcept;
    // html을 url 주소의 문서로 연다(web::Browser::LoadText). 오류는 LoadUrl과 같다.
    Result<void> LoadText(StringView html, StringView url) noexcept;
    void Reload() noexcept;
    void StopLoad() noexcept;
    bool CanGoBack() const noexcept;
    bool CanGoForward() const noexcept;
    void GoBack() noexcept;
    void GoForward() noexcept;
    // 페이지가 아직 없으면 NotReady다.
    Result<void> ExecuteScript(StringView script) noexcept;

    // 지금 주소다. 페이지를 만들기 전이면 열기로 한 주소다.
    StringView Url() const noexcept;
    StringView Title() const noexcept;
    web::DocumentState State() const noexcept;
    // 페이지가 있는지다.
    bool HasPage() const noexcept;

    // 페이지가 칠하지 않은 곳을 투명하게 둔다. 페이지를 만들기 전에만 바꿀 수 있다(뒤에는 Busy).
    Result<void> SetTransparent(bool transparent) noexcept;
    // 첫 화면이 오기 전에 보이는 바탕이다. 유한하지 않으면 InvalidArgument다.
    Result<void> SetBackground(LinearColor color) noexcept;
    // 원하는 크기다. 음수·비유한이면 InvalidArgument다.
    Result<void> SetPreferredSize(Vec2 size) noexcept;

    using TextHandler = Delegate<void(StringView)>;
    void SetOnUrlChanged(TextHandler&& handler) noexcept;
    void SetOnTitleChanged(TextHandler&& handler) noexcept;
    void SetOnStateChanged(Delegate<void(web::DocumentState)>&& handler) noexcept;
    // 페이지가 새 창을 열려고 했다. 창은 열리지 않는다. 처리기가 같은 뷰에서 열거나 새 뷰를 만든다.
    void SetOnPopupRequested(TextHandler&& handler) noexcept;
    void SetOnScriptMessage(TextHandler&& handler) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    bool IsInteractable() const noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    void OnFocusReceived(uint32 user) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;
    void OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept override;
    void OnTextInputOwnerChanged(uint32 user, bool allowed) noexcept override;
    const StyleBrush* FocusOutlineBrush() const noexcept override;

    // TextInputContext다. 페이지의 글은 다른 프로세스에 있어 조합 중인 글자만 문맥으로 내준다
    // (UE CEFImeHandler와 같다).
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

protected:
    void OnUiHostServicesChanged() noexcept override;

private:
    friend class WebBrowserPresenter;

    enum class PendingLoad : uint8 {
        None,
        Url,
        Text
    };

    enum class NoticeKind : uint8 {
        Url,
        Title,
        State,
        Popup,
        ScriptMessage
    };

    // 처리기에 아직 알리지 않은 일이다.
    struct Notice {
        NoticeKind kind;
        web::DocumentState state;
        String text;
    };

    void OnFramePainted(const web::BrowserFrame& frame) noexcept override;
    void OnUrlChanged(StringView url) noexcept override;
    void OnTitleChanged(StringView title) noexcept override;
    void OnDocumentStateChanged(web::DocumentState state) noexcept override;
    void OnCursorChanged(input::MouseCursor cursor) noexcept override;
    void OnPopupRequested(StringView url) noexcept override;
    void OnTextInputChanged(bool editable) noexcept override;
    void OnCompositionBoundsChanged(const Box2<float>& bounds) noexcept override;
    void OnScriptMessage(StringView message) noexcept override;

    // presenter가 프레임마다 부른다: 페이지를 만들고, 크기·보임을 맞춘다.
    void Update() noexcept;
    // 쌓인 알림을 처리기에 준다(엔진 밖에서 — 처리기가 페이지를 부숴도 된다).
    void DispatchNotices() noexcept;
    void Queue(NoticeKind kind, StringView text,
               web::DocumentState state = web::DocumentState::NoDocument) noexcept;
    bool IsShownIn(const Application& app) const noexcept;
    // 페이지·텍스처를 놓고 presenter를 잊는다. 다시 만들 때 마지막 문서를 연다.
    void Detach() noexcept;
    Result<void> OpenPending() noexcept;
    Result<void> Store(PendingLoad kind, StringView html, StringView url) noexcept;
    web::BrowserViewport CurrentViewport() const noexcept;
    // 창 좌표를 페이지 좌표(CSS 화소)로 바꾼다.
    Vec2 ToPage(Vec2 window) const noexcept;
    web::BrowserModifiers Modifiers(uint32 user) const noexcept;
    Result<void> Upload(const web::BrowserFrame& frame) noexcept;
    void ReleaseTexture() noexcept;
    void StartTextInput() noexcept;
    void StopTextInput() noexcept;
    void SendComposition() noexcept;
    PointerReply OnTouch(const PointerEvent& event) noexcept;

    Allocator& allocator_;
    WebBrowserPresenter* presenter_ = nullptr;
    UniquePtr<web::Browser> browser_;
    web::BrowserViewport viewport_{};
    bool shown_ = true;
    bool transparent_ = false;
    // 페이지를 만들지 못했다. 같은 presenter에서 프레임마다 다시 해 보지 않는다.
    bool failed_ = false;
    LinearColor background_{1, 1, 1, 1};
    Vec2 preferredSize_ = WebBrowserDefaultSize;

    PendingLoad pending_ = PendingLoad::None;
    String html_;
    String url_;
    String title_;
    web::DocumentState state_ = web::DocumentState::NoDocument;

    UiTextureId texture_{};
    uint32 textureWidth_ = 0;
    uint32 textureHeight_ = 0;
    Array<uint8> upload_;

    input::MouseCursor cursor_ = input::MouseCursor::Arrow;
    uint8 heldButtons_ = 0;
    bool focused_ = false;
    uint32 focusUser_ = 0;

    SharedPtr<TextInputService> textInput_;
    bool editable_ = false;
    bool composing_ = false;
    Array<char16_t> composition_;
    uint32 selectionBegin_ = 0;
    uint32 selectionLength_ = 0;
    Optional<Box2<float>> compositionBounds_;

    Array<Notice> notices_;
    // 이번에 넘친 알림을 로그에 남겼는지다.
    bool noticesDropped_ = false;

    TextHandler urlChanged_;
    TextHandler titleChanged_;
    Delegate<void(web::DocumentState)> stateChanged_;
    TextHandler popupRequested_;
    TextHandler scriptMessage_;
};

} // namespace rocks::ui
