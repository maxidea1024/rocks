#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Brush.h>
#include <UiCore/PaintList.h>
#include <UiWebBrowser/WebBrowserPresenter.h>
#include <UiWebBrowser/WebBrowserView.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWebBrowserView{"UiWebBrowser"};

// 처리기에 알리기 전에 쌓아 두는 알림의 상한이다. 페이지가 보내는 메시지로 메모리가 끝없이 늘지
// 않게 한다.
constexpr usize MaxPendingNotices = 1024;

constexpr uint8 ButtonBit(input::MouseButton button) noexcept {
    return static_cast<uint8>(1u << static_cast<uint32>(button));
}

uint32 PageSide(float side) noexcept {
    const float rounded = math::Ceil(side);
    if (!(rounded > 1.0f)) {
        return 1;
    }

    return rounded < static_cast<float>(web::MaxBrowserSide) ? static_cast<uint32>(rounded)
                                                             : web::MaxBrowserSide;
}

} // namespace

WebBrowserView::WebBrowserView(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), html_(allocator), url_(allocator),
      title_(allocator), upload_(allocator), composition_(allocator), notices_(allocator) {
    SetClipToBounds(true);
}

WebBrowserView::~WebBrowserView() noexcept {
    // 서비스가 남은 기록을 이 문맥에 적용하지 않게 조합을 먼저 버린 뒤 끈다(19.2절).
    composing_ = false;
    StopTextInput();
    Detach();
}

void WebBrowserView::OnUiHostServicesChanged() noexcept {
    Element::OnUiHostServicesChanged();
    WebBrowserPresenter* next = WebBrowserPresenter::Find(*this);
    if (next == presenter_) {
        return;
    }

    Detach();
    failed_ = false;
    if (!next) {
        return;
    }

    if (auto added = next->Add(*this); !added) {
        Log::Error(LogWebBrowserView, "A web browser view could not join its window ({Error})",
                   ErrorCodeName(added.Error()));
        return;
    }

    presenter_ = next;
}

void WebBrowserView::Detach() noexcept {
    ReleaseTexture();
    if (browser_) {
        browser_.Reset();
        // 다음 페이지에서 같은 문서를 다시 연다. LoadText로 연 문서에서 옮겨 갔으면 주소를 연다.
        if (pending_ == PendingLoad::None && !url_.IsEmpty()) {
            pending_ = html_.IsEmpty() ? PendingLoad::Url : PendingLoad::Text;
        }

        editable_ = false;
        composing_ = false;
        composition_.Clear();
        compositionBounds_ = {};
        cursor_ = input::MouseCursor::Arrow;
        heldButtons_ = 0;
    }

    if (presenter_) {
        presenter_->Remove(*this);
        presenter_ = nullptr;
    }
}

Result<void> WebBrowserView::Store(PendingLoad kind, StringView html, StringView url) noexcept {
    if (url.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 두 글자를 모두 복사한 뒤에만 바꾼다(실패하면 앞 상태 그대로).
    String nextHtml(allocator_);
    String nextUrl(allocator_);
    if (auto copied = nextHtml.TryAssign(html); !copied) {
        return copied;
    }

    if (auto copied = nextUrl.TryAssign(url); !copied) {
        return copied;
    }

    html_ = Move(nextHtml);
    url_ = Move(nextUrl);
    pending_ = kind;
    failed_ = false;
    return browser_ ? OpenPending() : Result<void>::Success();
}

Result<void> WebBrowserView::OpenPending() noexcept {
    const PendingLoad kind = pending_;
    pending_ = PendingLoad::None;
    switch (kind) {
    case PendingLoad::Url:
        return browser_->LoadUrl(url_.View());
    case PendingLoad::Text:
        return browser_->LoadText(html_.View(), url_.View());
    case PendingLoad::None:
        break;
    }

    return Result<void>::Success();
}

Result<void> WebBrowserView::LoadUrl(StringView url) noexcept {
    return Store(PendingLoad::Url, {}, url);
}

Result<void> WebBrowserView::LoadText(StringView html, StringView url) noexcept {
    return Store(PendingLoad::Text, html, url);
}

void WebBrowserView::Reload() noexcept {
    if (browser_) {
        browser_->Reload();
    }
}

void WebBrowserView::StopLoad() noexcept {
    if (browser_) {
        browser_->StopLoad();
    }
}

bool WebBrowserView::CanGoBack() const noexcept {
    return browser_ && browser_->CanGoBack();
}

bool WebBrowserView::CanGoForward() const noexcept {
    return browser_ && browser_->CanGoForward();
}

void WebBrowserView::GoBack() noexcept {
    if (CanGoBack()) {
        browser_->GoBack();
    }
}

void WebBrowserView::GoForward() noexcept {
    if (CanGoForward()) {
        browser_->GoForward();
    }
}

Result<void> WebBrowserView::ExecuteScript(StringView script) noexcept {
    return browser_ ? browser_->ExecuteScript(script) : Result<void>::Failure(ErrorCode::NotReady);
}

StringView WebBrowserView::Url() const noexcept {
    return url_.View();
}

StringView WebBrowserView::Title() const noexcept {
    return title_.View();
}

web::DocumentState WebBrowserView::State() const noexcept {
    return state_;
}

bool WebBrowserView::HasPage() const noexcept {
    return static_cast<bool>(browser_);
}

Result<void> WebBrowserView::SetTransparent(bool transparent) noexcept {
    if (transparent_ == transparent) {
        return Result<void>::Success();
    }

    if (browser_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    transparent_ = transparent;
    InvalidatePaint();
    return Result<void>::Success();
}

Result<void> WebBrowserView::SetBackground(LinearColor color) noexcept {
    if (!color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    background_ = color;
    InvalidatePaint();
    return Result<void>::Success();
}

Result<void> WebBrowserView::SetPreferredSize(Vec2 size) noexcept {
    if (!size.IsFinite() || size.x < 0 || size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (preferredSize_ != size) {
        preferredSize_ = size;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

void WebBrowserView::SetOnUrlChanged(TextHandler&& handler) noexcept {
    urlChanged_ = Move(handler);
}

void WebBrowserView::SetOnTitleChanged(TextHandler&& handler) noexcept {
    titleChanged_ = Move(handler);
}

void WebBrowserView::SetOnStateChanged(Delegate<void(web::DocumentState)>&& handler) noexcept {
    stateChanged_ = Move(handler);
}

void WebBrowserView::SetOnPopupRequested(TextHandler&& handler) noexcept {
    popupRequested_ = Move(handler);
}

void WebBrowserView::SetOnScriptMessage(TextHandler&& handler) noexcept {
    scriptMessage_ = Move(handler);
}

Vec2 WebBrowserView::ComputeDesiredSize(float) const noexcept {
    return preferredSize_;
}

Result<void> WebBrowserView::TryAddChild(const SharedPtr<Element>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> WebBrowserView::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (texture_.IsNull()) {
        return transparent_ ? Result<void>::Success()
                            : list.TryAddBrush(GetGeometry(), Brush{}, background_, layer);
    }

    Brush brush;
    brush.resource = texture_;
    return list.TryAddBrush(GetGeometry(), brush, {1, 1, 1, 1}, layer);
}

bool WebBrowserView::IsShownIn(const Application& app) const noexcept {
    const Element* root = app.GetRoot().Get();
    for (const Element* node = this; node != nullptr; node = node->Parent()) {
        const Visibility visibility = node->GetVisibility();
        if (visibility == Visibility::Hidden || visibility == Visibility::Collapsed) {
            return false;
        }

        if (node == root) {
            return true;
        }
    }

    return false;
}

web::BrowserViewport WebBrowserView::CurrentViewport() const noexcept {
    // 애니메이션이 거는 렌더 변환마다 페이지를 다시 배치하지 않게 배치 배율만 따른다.
    const Geometry& geometry = GetGeometry();
    const float scale = math::Sqrt(geometry.layout.m00 * geometry.layout.m00 +
                                   geometry.layout.m10 * geometry.layout.m10);
    web::BrowserViewport viewport;
    viewport.width = PageSide(geometry.size.x);
    viewport.height = PageSide(geometry.size.y);
    viewport.scale = math::IsFinite(scale)
                         ? math::Clamp(scale, web::MinBrowserScale, web::MaxBrowserScale)
                         : 1.0f;
    return viewport;
}

void WebBrowserView::Update() noexcept {
    const bool shown = IsShownIn(presenter_->app_);
    if (browser_ && shown_ != shown) {
        shown_ = shown;
        browser_->SetVisible(shown);
    }

    const Vec2 size = GetGeometry().size;
    if (!shown || failed_ || !(size.x > 0.0f) || !(size.y > 0.0f)) {
        return;
    }

    const web::BrowserViewport viewport = CurrentViewport();
    if (browser_) {
        if (viewport_ != viewport) {
            viewport_ = viewport;
            if (auto resized = browser_->SetViewport(viewport); !resized) {
                Log::Warning(LogWebBrowserView, "A web page could not be resized ({Error})",
                             ErrorCodeName(resized.Error()));
            }
        }

        return;
    }

    if (pending_ == PendingLoad::None) {
        return;
    }

    auto made = presenter_->engine_.CreateBrowser(
        allocator_, {.viewport = viewport, .transparent = transparent_}, *this);
    if (made) {
        browser_ = Move(made.Value());
        viewport_ = viewport;
        shown_ = true;
        browser_->SetFocused(focused_);
    }

    const Result<void> opened = made ? OpenPending() : Result<void>::Failure(made.Error());
    if (!opened) {
        // 만들지 못한 페이지를 프레임마다 다시 해 보지 않는다. 다음 LoadUrl·LoadText가 다시 한다.
        failed_ = !browser_;
        Log::Error(LogWebBrowserView, "A web page could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        OnDocumentStateChanged(web::DocumentState::Failed);
    }
}

void WebBrowserView::Queue(NoticeKind kind, StringView text, web::DocumentState state) noexcept {
    ErrorCode error = ErrorCode::None;
    if (notices_.Size() >= MaxPendingNotices) {
        error = ErrorCode::CapacityExceeded;
    } else {
        Notice notice{kind, state, String(allocator_)};
        auto stored = notice.text.TryAssign(text);
        if (stored) {
            stored = notices_.TryPushBack(Move(notice));
        }

        error = stored ? ErrorCode::None : stored.Error();
    }

    if (error != ErrorCode::None && !noticesDropped_) {
        noticesDropped_ = true;
        Log::Warning(LogWebBrowserView, "Web page notifications were dropped ({Error})",
                     ErrorCodeName(error));
    }
}

void WebBrowserView::DispatchNotices() noexcept {
    if (notices_.IsEmpty()) {
        return;
    }

    // 처리기가 이 요소를 떼도 마칠 때까지 살려 둔다.
    const Element* parent = Parent();
    const SharedPtr<Element> keep = parent ? parent->FindChild(this) : presenter_->app_.GetRoot();
    if (keep.Get() != this) {
        return;
    }

    const Array<Notice> notices = Move(notices_);
    notices_ = Array<Notice>(allocator_);
    noticesDropped_ = false;
    for (const Notice& notice : notices) {
        switch (notice.kind) {
        case NoticeKind::Url:
            urlChanged_.ExecuteIfBound(notice.text.View());
            break;
        case NoticeKind::Title:
            titleChanged_.ExecuteIfBound(notice.text.View());
            break;
        case NoticeKind::State:
            stateChanged_.ExecuteIfBound(notice.state);
            break;
        case NoticeKind::Popup:
            if (popupRequested_.IsBound()) {
                popupRequested_.Execute(notice.text.View());
            } else {
                Log::Info(LogWebBrowserView, "A web page tried to open a window and was blocked");
            }

            break;
        case NoticeKind::ScriptMessage:
            scriptMessage_.ExecuteIfBound(notice.text.View());
            break;
        }
    }
}

Result<void> WebBrowserView::Upload(const web::BrowserFrame& frame) noexcept {
    const usize bytes =
        static_cast<usize>(frame.width) * frame.height * web::BrowserFrameBytesPerPixel;
    if (bytes == 0 || frame.pixels.Size() != bytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (upload_.Size() != bytes) {
        if (auto resized = upload_.TryResize(bytes); !resized) {
            return resized;
        }
    }

    // 렌더러의 갱신 텍스처는 RGBA다.
    const uint8* source = frame.pixels.Data();
    uint8* target = upload_.Data();
    for (usize i = 0; i < bytes; i += web::BrowserFrameBytesPerPixel) {
        target[i] = source[i + 2];
        target[i + 1] = source[i + 1];
        target[i + 2] = source[i];
        target[i + 3] = source[i + 3];
    }

    UiRenderer& renderer = presenter_->renderer_;
    if (!texture_.IsNull() && textureWidth_ == frame.width && textureHeight_ == frame.height) {
        return renderer.UpdateTexture(texture_, upload_.View());
    }

    UiTextureDesc desc;
    desc.width = frame.width;
    desc.height = frame.height;
    desc.usage = UiTextureUsage::Dynamic;
    if (transparent_) {
        // 페이지는 sRGB로 부호화한 값에 알파를 곱해 준다. 부호화한 채 섞어야 색이 맞는다.
        desc.format = UiTextureFormat::Rgba8;
        desc.sampling = UiTextureSampling::Premultiplied;
    }

    auto created = renderer.CreateTexture(desc, upload_.View());
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ReleaseTexture();
    texture_ = created.Value();
    textureWidth_ = frame.width;
    textureHeight_ = frame.height;
    return Result<void>::Success();
}

void WebBrowserView::ReleaseTexture() noexcept {
    if (texture_.IsNull()) {
        return;
    }

    presenter_->renderer_.ReleaseTexture(texture_);
    texture_ = NoUiTexture;
    InvalidatePaint();
}

void WebBrowserView::OnFramePainted(const web::BrowserFrame& frame) noexcept {
    if (auto uploaded = Upload(frame); !uploaded) {
        Log::Warning(LogWebBrowserView, "A web page frame could not be shown ({Error})",
                     ErrorCodeName(uploaded.Error()));
        return;
    }

    InvalidatePaint();
}

void WebBrowserView::OnUrlChanged(StringView url) noexcept {
    // 열기로 한 문서가 아직 남아 있으면 그 주소를 앞 문서의 주소로 덮지 않는다.
    if (pending_ == PendingLoad::None) {
        if (url_.View() != url) {
            // LoadText로 연 문서를 떠났다.
            html_.Clear();
        }

        if (auto copied = url_.TryAssign(url); !copied) {
            Log::Warning(LogWebBrowserView, "The web page address could not be stored ({Error})",
                         ErrorCodeName(copied.Error()));
        }
    }

    Queue(NoticeKind::Url, url);
}

void WebBrowserView::OnTitleChanged(StringView title) noexcept {
    if (auto copied = title_.TryAssign(title); !copied) {
        Log::Warning(LogWebBrowserView, "The web page title could not be stored ({Error})",
                     ErrorCodeName(copied.Error()));
    }

    Queue(NoticeKind::Title, title);
}

void WebBrowserView::OnDocumentStateChanged(web::DocumentState state) noexcept {
    state_ = state;
    Queue(NoticeKind::State, {}, state);
}

void WebBrowserView::OnCursorChanged(input::MouseCursor cursor) noexcept {
    cursor_ = cursor;
}

void WebBrowserView::OnPopupRequested(StringView url) noexcept {
    Queue(NoticeKind::Popup, url);
}

void WebBrowserView::OnScriptMessage(StringView message) noexcept {
    Queue(NoticeKind::ScriptMessage, message);
}

void WebBrowserView::OnTextInputChanged(bool editable) noexcept {
    if (editable_ == editable) {
        return;
    }

    editable_ = editable;
    if (editable) {
        StartTextInput();
    } else {
        StopTextInput();
    }
}

void WebBrowserView::OnCompositionBoundsChanged(const Box2<float>& bounds) noexcept {
    compositionBounds_ = bounds;
    if (textInput_) {
        textInput_->NotifyLayoutChanged(*this);
    }
}

Vec2 WebBrowserView::ToPage(Vec2 window) const noexcept {
    AffineTransform2D inverse;
    return GetGeometry().render.TryInverse(inverse) ? inverse.Apply(window) : Vec2{};
}

web::BrowserModifiers WebBrowserView::Modifiers(uint32 user) const noexcept {
    const Application* app = Application::Find(*this);
    if (!app) {
        return {};
    }

    return {.shift = app->IsShiftDown(user),
            .control = app->IsControlDown(user),
            .alt = app->IsAltDown(user),
            .super = app->IsSuperDown(user)};
}

PointerReply WebBrowserView::OnTouch(const PointerEvent& event) noexcept {
    web::BrowserTouch touch;
    touch.id = event.pointerId;
    touch.position = ToPage(event.position);
    touch.modifiers = Modifiers(event.userId);
    switch (event.type) {
    case PointerEventType::Down:
        touch.phase = web::BrowserTouchPhase::Began;
        break;
    case PointerEventType::Move:
        touch.phase = web::BrowserTouchPhase::Moved;
        break;
    case PointerEventType::Up:
        touch.phase = web::BrowserTouchPhase::Ended;
        break;
    case PointerEventType::Cancel:
        touch.phase = web::BrowserTouchPhase::Cancelled;
        break;
    case PointerEventType::Wheel:
        return {};
    }

    browser_->SendTouch(touch);
    // 손가락으로 끄는 동안의 스크롤은 페이지가 한다.
    return {.handled = true, .capture = event.type == PointerEventType::Down};
}

PointerReply WebBrowserView::OnPointerEvent(const PointerEvent& event) noexcept {
    if (!browser_) {
        return {};
    }

    if (event.source == PointerSource::Touch) {
        return OnTouch(event);
    }

    if (event.type == PointerEventType::Wheel) {
        if (math::IsFinite(event.wheel)) {
            browser_->SendWheel(ToPage(event.position), event.wheel, Modifiers(event.userId));
        }

        return {.handled = true};
    }

    // 마우스의 옆 버튼은 뒤로·앞으로다. 페이지에는 보내지 않는다.
    const bool side =
        event.button == input::MouseButton::X1 || event.button == input::MouseButton::X2;
    if (side && event.type != PointerEventType::Move) {
        if (event.type == PointerEventType::Down) {
            if (event.button == input::MouseButton::X1) {
                GoBack();
            } else {
                GoForward();
            }
        }

        return {.handled = true};
    }

    web::BrowserPointer pointer;
    pointer.position = ToPage(event.position);
    pointer.button = event.button;
    pointer.clickCount = event.clickCount;
    pointer.modifiers = Modifiers(event.userId);
    PointerReply reply{.handled = true};
    switch (event.type) {
    case PointerEventType::Down:
        pointer.action = web::BrowserPointerAction::Down;
        heldButtons_ = static_cast<uint8>(heldButtons_ | ButtonBit(event.button));
        reply.capture = true;
        break;
    case PointerEventType::Up:
        // 페이지 밖에서 누른 버튼을 여기서 뗐다.
        if ((heldButtons_ & ButtonBit(event.button)) == 0) {
            return {};
        }

        pointer.action = web::BrowserPointerAction::Up;
        heldButtons_ = static_cast<uint8>(heldButtons_ & ~ButtonBit(event.button));
        // 다른 버튼을 아직 누르고 있으면 끌기를 이어 받는다.
        reply.capture = heldButtons_ != 0;
        break;
    case PointerEventType::Move:
        pointer.action = web::BrowserPointerAction::Move;
        break;
    case PointerEventType::Cancel:
    case PointerEventType::Wheel:
        pointer.action = web::BrowserPointerAction::Leave;
        heldButtons_ = 0;
        break;
    }

    pointer.heldButtons = heldButtons_;
    browser_->SendPointer(pointer);
    return reply;
}

void WebBrowserView::OnPointerCaptureLost(PointerSource source, uint32 user,
                                          uint32 pointer) noexcept {
    if (!browser_) {
        return;
    }

    if (source == PointerSource::Touch) {
        browser_->SendTouch({.phase = web::BrowserTouchPhase::Cancelled,
                             .id = pointer,
                             .modifiers = Modifiers(user)});
    } else if (heldButtons_ != 0) {
        heldButtons_ = 0;
        browser_->SendPointer(
            {.action = web::BrowserPointerAction::Leave, .modifiers = Modifiers(user)});
    }
}

void WebBrowserView::OnMouseLeave(uint32 user) noexcept {
    // 누른 채 나간 포인터는 capture가 계속 알린다.
    if (browser_ && heldButtons_ == 0) {
        browser_->SendPointer(
            {.action = web::BrowserPointerAction::Leave, .modifiers = Modifiers(user)});
    }
}

input::MouseCursor WebBrowserView::QueryMouseCursor(Vec2) const noexcept {
    return cursor_;
}

bool WebBrowserView::IsInteractable() const noexcept {
    return true;
}

bool WebBrowserView::SupportsKeyboardFocus() const noexcept {
    return true;
}

const StyleBrush* WebBrowserView::FocusOutlineBrush() const noexcept {
    return nullptr;
}

KeyReply WebBrowserView::OnKeyEvent(const KeyEvent& key) noexcept {
    // 페이지는 자기 초점과 단축키를 스스로 다루므로 키보드는 모두 넘긴다. 게임패드는 화면 탐색에
    // 쓴다.
    if (!browser_) {
        return Element::OnKeyEvent(key);
    }

    const web::BrowserModifiers modifiers = Modifiers(key.user);
    switch (key.input.type) {
    case input::InputEventType::KeyDown:
    case input::InputEventType::KeyUp:
        if (key.input.key == input::Key::None) {
            return Element::OnKeyEvent(key);
        }

        browser_->SendKey({.key = key.input.key,
                           .down = key.input.type == input::InputEventType::KeyDown,
                           .repeat = key.input.repeat,
                           .modifiers = modifiers});
        return KeyReply::Handled();
    case input::InputEventType::Text:
        browser_->SendCharacter(key.input.codePoint, modifiers);
        return KeyReply::Handled();
    default:
        return Element::OnKeyEvent(key);
    }
}

void WebBrowserView::OnFocusReceived(uint32 user) noexcept {
    Element::OnFocusReceived(user);
    focused_ = true;
    focusUser_ = user;
    if (browser_) {
        browser_->SetFocused(true);
    }

    StartTextInput();
}

void WebBrowserView::OnFocusLost(uint32 user) noexcept {
    Element::OnFocusLost(user);
    if (!focused_ || focusUser_ != user) {
        return;
    }

    StopTextInput();
    focused_ = false;
    if (browser_) {
        browser_->SetFocused(false);
    }
}

void WebBrowserView::OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept {
    if (enabled) {
        OnFocusReceived(user);
    } else {
        OnFocusLost(user);
    }
}

void WebBrowserView::OnTextInputOwnerChanged(uint32 user, bool allowed) noexcept {
    if (!focused_ || user != focusUser_) {
        return;
    }

    if (allowed) {
        StartTextInput();
        return;
    }

    // StopTextInput은 조합을 취소한다. 입력을 잠시 넘겨줄 뿐이므로 쓰던 글자를 먼저 확정한다.
    if (auto service = Move(textInput_)) {
        service->Deactivate(*this);
    }

    if (composing_) {
        EndComposition();
    }
}

void WebBrowserView::StartTextInput() noexcept {
    if (!focused_ || !editable_ || textInput_) {
        return;
    }

    textInput_ = FindTextInputService(focusUser_);
    if (textInput_) {
        textInput_->Activate(*this);
    }
}

void WebBrowserView::StopTextInput() noexcept {
    if (auto service = Move(textInput_)) {
        if (composing_) {
            service->CancelComposition(*this);
        }

        service->Deactivate(*this);
    }

    if (composing_) {
        composing_ = false;
        composition_.Clear();
        if (browser_) {
            browser_->CancelComposition();
        }
    }
}

bool WebBrowserView::IsReadOnly() const noexcept {
    return !editable_;
}

bool WebBrowserView::AllowsInputMethod() const noexcept {
    return editable_;
}

bool WebBrowserView::IsComposing() const noexcept {
    return composing_;
}

uint32 WebBrowserView::GetTextLength() const noexcept {
    return static_cast<uint32>(composition_.Size());
}

void WebBrowserView::GetSelection(uint32& begin, uint32& length) const noexcept {
    begin = selectionBegin_;
    length = selectionLength_;
}

void WebBrowserView::SetSelection(uint32 begin, uint32 length) noexcept {
    const uint32 size = GetTextLength();
    selectionBegin_ = math::Min(begin, size);
    selectionLength_ = math::Min(length, size - selectionBegin_);
    SendComposition();
}

Result<void> WebBrowserView::GetText(uint32 begin, uint32 length,
                                     Array<char16_t>& out) const noexcept {
    out.Clear();
    const uint32 size = GetTextLength();
    const uint32 first = math::Min(begin, size);
    const uint32 count = math::Min(length, size - first);
    return out.TryAppend(Span<const char16_t>(composition_.Data() + first, count));
}

void WebBrowserView::SetText(uint32 begin, uint32 length, Span<const char16_t> text) noexcept {
    if (!browser_) {
        return;
    }

    if (!composing_) {
        // 조합 없이 넣는 글자다(이모지 판 등).
        browser_->CommitComposition(text);
        return;
    }

    const uint32 size = GetTextLength();
    const uint32 first = math::Min(begin, size);
    const uint32 last = first + math::Min(length, size - first);
    Array<char16_t> next(allocator_);
    auto stored = next.TryAppend(Span<const char16_t>(composition_.Data(), first));
    if (stored) {
        stored = next.TryAppend(text);
    }

    if (stored) {
        stored = next.TryAppend(Span<const char16_t>(composition_.Data() + last, size - last));
    }

    if (!stored) {
        Log::Warning(LogWebBrowserView, "Composed text could not be stored ({Error})",
                     ErrorCodeName(stored.Error()));
        return;
    }

    composition_ = Move(next);
    selectionBegin_ = first + static_cast<uint32>(text.Size());
    selectionLength_ = 0;
    SendComposition();
}

void WebBrowserView::SendComposition() noexcept {
    if (composing_ && browser_) {
        browser_->SetComposition(composition_.View(), selectionBegin_, selectionLength_);
    }
}

Optional<uint32> WebBrowserView::GetCharacterIndexFromPoint(Vec2) const noexcept {
    return {};
}

bool WebBrowserView::GetTextBounds(uint32, uint32, Box2<float>& window) const noexcept {
    if (!compositionBounds_) {
        return false;
    }

    const Box2<float>& box = *compositionBounds_;
    const AffineTransform2D& render = GetGeometry().render;
    const Vec2 corners[] = {render.Apply(box.min), render.Apply({box.max.x, box.min.y}),
                            render.Apply(box.max), render.Apply({box.min.x, box.max.y})};
    auto bounds = Box2<float>::TryFromPoints(corners);
    if (!bounds) {
        return false;
    }

    window = bounds.Value();
    return true;
}

bool WebBrowserView::GetScreenBounds(Box2<float>& window) const noexcept {
    auto bounds = GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    window = bounds.Value();
    return true;
}

void WebBrowserView::BeginComposition() noexcept {
    composing_ = true;
    composition_.Clear();
    selectionBegin_ = 0;
    selectionLength_ = 0;
}

void WebBrowserView::UpdateCompositionRange(uint32, uint32) noexcept {
}

void WebBrowserView::EndComposition() noexcept {
    if (!composing_) {
        return;
    }

    composing_ = false;
    const Array<char16_t> text = Move(composition_);
    composition_ = Array<char16_t>(allocator_);
    selectionBegin_ = 0;
    selectionLength_ = 0;
    if (!browser_) {
        return;
    }

    if (text.IsEmpty()) {
        browser_->CancelComposition();
    } else {
        browser_->CommitComposition(text.View());
    }
}

} // namespace rocks::ui
