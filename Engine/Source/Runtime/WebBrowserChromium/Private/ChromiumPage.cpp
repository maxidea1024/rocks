#include "ChromiumPage.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

#include "ChromiumClient.h"
#include "ChromiumEngine.h"
#include "ChromiumInput.h"
#include "ChromiumLog.h"
#include "ChromiumPlatform.h"
#include "ChromiumText.h"

namespace rocks::web {

namespace {

// 1초에 그리는 상한이다. 화면이 바뀔 때만 그린다(CEF의 상한도 60이다).
constexpr int MaxFramesPerSecond = 60;

// 휠 한 칸의 이동량이다(WHEEL_DELTA와 같다).
constexpr float WheelStep = 120.0f;

constexpr cef_color_t OpaqueWhite = NumericLimits<cef_color_t>::Max();

// 바꿀 자리가 없다는 뜻이다(CefRange::InvalidRange).
constexpr cef_range_t NoRange{NumericLimits<uint32>::Max(), NumericLimits<uint32>::Max()};

cef_mouse_event_t MouseEvent(Vec2 position, uint32 modifiers) noexcept {
    cef_mouse_event_t event{};
    event.x = static_cast<int>(math::Floor(position.x));
    event.y = static_cast<int>(math::Floor(position.y));
    event.modifiers = modifiers;
    return event;
}

} // namespace

ChromiumPage::ChromiumPage(ChromiumEngine& engine, BrowserObserver& observer) noexcept
    : engine_(engine), observer_(observer) {
}

ChromiumPage::~ChromiumPage() noexcept {
    engine_.Remove(*this);
    if (client_ != nullptr) {
        client_->Close();
    }

    OnChromiumThread([this]() noexcept {
        if (host_) {
            host_->close_browser(host_.Get(), 1);
        }

        host_.Reset();
        browser_.Reset();
        if (client_ != nullptr) {
            (void)client_->ReleaseReference();
            client_ = nullptr;
        }
    });
    engine_.FinishClosing();
}

Result<void> ChromiumPage::Open(Allocator& allocator, const BrowserDesc& desc) noexcept {
    const ChromiumFunctions& functions = engine_.Functions();
    auto client =
        ChromiumClient::Create(allocator, functions, desc.viewport, engine_.OpenBrowsers());
    if (!client) {
        return Result<void>::Failure(client.Error());
    }

    client_ = client.Value();
    OnChromiumThread([&]() noexcept {
        cef_window_info_t window{};
        window.size = sizeof(window);
        window.windowless_rendering_enabled = 1;
        window.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
        cef_browser_settings_t settings{};
        settings.size = sizeof(settings);
        settings.windowless_frame_rate = MaxFramesPerSecond;
        // 알파가 0이면 CEF가 배경을 칠하지 않는다.
        settings.background_color = desc.transparent ? 0u : OpaqueWhite;
        const ChromiumText empty(functions);
        browser_ = ChromiumRef<cef_browser_t>(functions.createBrowserSync(
            &window, client_->Share(), empty.Get(), &settings, nullptr, nullptr));
        if (browser_) {
            host_ = ChromiumRef<cef_browser_host_t>(browser_->get_host(browser_.Get()));
        }
    });
    if (!host_) {
        Log::Error(LogWebBrowserChromium, "Chromium could not create a web page");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

void ChromiumPage::Deliver() noexcept {
    client_->Deliver(observer_);
}

Result<void> ChromiumPage::Navigate(StringView url) noexcept {
    ChromiumText text(engine_.Functions());
    if (!text.Assign(url)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    client_->BeginDocument();
    OnChromiumThread([&]() noexcept {
        const ChromiumRef<cef_frame_t> frame(browser_->get_main_frame(browser_.Get()));
        if (frame) {
            frame->load_url(frame.Get(), text.Get());
        }
    });
    return Result<void>::Success();
}

Result<void> ChromiumPage::LoadUrl(StringView url) noexcept {
    if (url.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 앞서 LoadText에 쓴 주소라도 이제는 네트워크에서 읽는다.
    if (auto cleared = client_->SetDocument({}, {}); !cleared) {
        return cleared;
    }

    return Navigate(url);
}

Result<void> ChromiumPage::LoadText(StringView html, StringView url) noexcept {
    if (url.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Chromium이 요청할 때 쓰는 정규화한 철자로 견준다.
    const ChromiumFunctions& functions = engine_.Functions();
    ChromiumText text(functions);
    if (!text.Assign(url)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    cef_urlparts_t parts{};
    parts.size = sizeof(parts);
    const bool parsed = functions.parseUrl(text.Get(), &parts) != 0;
    String address(engine_.GetAllocator());
    auto read = parsed ? ReadChromiumText(functions, &parts.spec, address)
                       : Result<void>::Failure(ErrorCode::InvalidArgument);
    cef_string_t* const fields[] = {&parts.spec,  &parts.scheme,  &parts.username, &parts.password,
                                    &parts.host,  &parts.port,    &parts.origin,   &parts.path,
                                    &parts.query, &parts.fragment};
    for (cef_string_t* field : fields) {
        functions.utf16Clear(field);
    }

    if (!read) {
        return read;
    }

    // about:·data: 같은 주소는 요청이 없어 문서를 넣을 수 없다.
    if (!address.View().StartsWith("http://") && !address.View().StartsWith("https://")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 조각(#…)은 문서를 가르지 않으므로 빼고 견준다.
    StringView request = address.View();
    if (const usize fragment = request.Find("#"); fragment != StringView::NotFound) {
        request = StringView(request.Data(), fragment);
    }

    if (auto kept = client_->SetDocument(request, html); !kept) {
        return kept;
    }

    return Navigate(address.View());
}

void ChromiumPage::Reload() noexcept {
    OnChromiumThread([this]() noexcept { browser_->reload(browser_.Get()); });
}

void ChromiumPage::StopLoad() noexcept {
    OnChromiumThread([this]() noexcept { browser_->stop_load(browser_.Get()); });
}

bool ChromiumPage::CanGoBack() const noexcept {
    return client_->CanGoBack();
}

bool ChromiumPage::CanGoForward() const noexcept {
    return client_->CanGoForward();
}

void ChromiumPage::GoBack() noexcept {
    OnChromiumThread([this]() noexcept { browser_->go_back(browser_.Get()); });
}

void ChromiumPage::GoForward() noexcept {
    OnChromiumThread([this]() noexcept { browser_->go_forward(browser_.Get()); });
}

Result<void> ChromiumPage::ExecuteScript(StringView script) noexcept {
    ChromiumText text(engine_.Functions());
    if (!text.Assign(script)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    OnChromiumThread([&]() noexcept {
        const ChromiumRef<cef_frame_t> frame(browser_->get_main_frame(browser_.Get()));
        const ChromiumText source(engine_.Functions());
        if (frame) {
            frame->execute_java_script(frame.Get(), text.Get(), source.Get(), 0);
        }
    });
    return Result<void>::Success();
}

Result<void> ChromiumPage::SetViewport(const BrowserViewport& viewport) noexcept {
    if (!IsValidViewport(viewport)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    client_->SetViewport(viewport);
    OnChromiumThread([this]() noexcept {
        host_->notify_screen_info_changed(host_.Get());
        host_->was_resized(host_.Get());
    });
    return Result<void>::Success();
}

void ChromiumPage::SetVisible(bool visible) noexcept {
    OnChromiumThread([&]() noexcept { host_->was_hidden(host_.Get(), visible ? 0 : 1); });
}

void ChromiumPage::SetFocused(bool focused) noexcept {
    OnChromiumThread([&]() noexcept { host_->set_focus(host_.Get(), focused ? 1 : 0); });
}

void ChromiumPage::SendPointer(const BrowserPointer& pointer) noexcept {
    const uint32 modifiers =
        ChromiumModifiers(pointer.modifiers) | ChromiumButtons(pointer.heldButtons);
    OnChromiumThread([&]() noexcept {
        const cef_mouse_event_t event = MouseEvent(pointer.position, modifiers);
        if (pointer.action == BrowserPointerAction::Move ||
            pointer.action == BrowserPointerAction::Leave) {
            host_->send_mouse_move_event(host_.Get(), &event,
                                         pointer.action == BrowserPointerAction::Leave ? 1 : 0);
            return;
        }

        const bool up = pointer.action == BrowserPointerAction::Up;
        cef_mouse_button_type_t button = MBT_LEFT;
        switch (pointer.button) {
        case input::MouseButton::Left:
            break;
        case input::MouseButton::Right:
            button = MBT_RIGHT;
            break;
        case input::MouseButton::Middle:
            button = MBT_MIDDLE;
            break;
        case input::MouseButton::X1:
            if (up) {
                browser_->go_back(browser_.Get());
            }

            return;
        case input::MouseButton::X2:
            if (up) {
                browser_->go_forward(browser_.Get());
            }

            return;
        case input::MouseButton::Count:
            return;
        }

        host_->send_mouse_click_event(host_.Get(), &event, button, up ? 1 : 0,
                                      math::Max<int>(pointer.clickCount, 1));
    });
}

void ChromiumPage::SendWheel(Vec2 position, float steps, BrowserModifiers modifiers) noexcept {
    OnChromiumThread([&]() noexcept {
        const cef_mouse_event_t event = MouseEvent(position, ChromiumModifiers(modifiers));
        host_->send_mouse_wheel_event(host_.Get(), &event, 0,
                                      static_cast<int>(math::Round(steps * WheelStep)));
    });
}

void ChromiumPage::SendTouch(const BrowserTouch& touch) noexcept {
    cef_touch_event_t event{};
    event.id = static_cast<int>(touch.id);
    event.x = touch.position.x;
    event.y = touch.position.y;
    event.modifiers = ChromiumModifiers(touch.modifiers);
    event.pointer_type = CEF_POINTER_TYPE_TOUCH;
    switch (touch.phase) {
    case BrowserTouchPhase::Began:
        event.type = CEF_TET_PRESSED;
        break;
    case BrowserTouchPhase::Moved:
        event.type = CEF_TET_MOVED;
        break;
    case BrowserTouchPhase::Ended:
        event.type = CEF_TET_RELEASED;
        break;
    case BrowserTouchPhase::Cancelled:
        event.type = CEF_TET_CANCELLED;
        break;
    }

    OnChromiumThread([&]() noexcept { host_->send_touch_event(host_.Get(), &event); });
}

bool ChromiumPage::SendEditCommand(const BrowserKey& key) noexcept {
    if (!PlatformNeedsEditCommands() || !key.down || !key.modifiers.super) {
        return false;
    }

    const ChromiumRef<cef_frame_t> frame(browser_->get_focused_frame(browser_.Get()));
    if (!frame) {
        return false;
    }

    switch (key.key) {
    case input::Key::A:
        frame->select_all(frame.Get());
        return true;
    case input::Key::C:
        frame->copy(frame.Get());
        return true;
    case input::Key::V:
        frame->paste(frame.Get());
        return true;
    case input::Key::X:
        frame->cut(frame.Get());
        return true;
    case input::Key::Z:
        if (key.modifiers.shift) {
            frame->redo(frame.Get());
        } else {
            frame->undo(frame.Get());
        }

        return true;
    default:
        return false;
    }
}

void ChromiumPage::SendKey(const BrowserKey& key) noexcept {
    const int32 code = ChromiumKeyCode(key.key);
    if (code == 0) {
        return;
    }

    cef_key_event_t event{};
    event.size = sizeof(event);
    event.type = key.down ? KEYEVENT_RAWKEYDOWN : KEYEVENT_KEYUP;
    event.modifiers = ChromiumModifiers(key.modifiers) | ChromiumKeyLocation(key.key);
    event.modifiers |= key.repeat ? static_cast<uint32>(CEF_EVENTFLAG_IS_REPEAT) : 0u;
    event.windows_key_code = code;
    event.native_key_code = PlatformNativeKeyCode(key.key, code);
    const bool enter = key.key == input::Key::Enter || key.key == input::Key::NumpadEnter;
    event.character = enter ? u'\r' : PlatformKeyCharacter(key.key, code, key.modifiers.shift);
    event.unmodified_character = event.character;

    OnChromiumThread([&]() noexcept {
        if (SendEditCommand(key)) {
            return;
        }

        host_->send_key_event(host_.Get(), &event);
        // 줄 바꿈과 폼 보내기는 글자 이벤트에서 일어난다. 엔진의 글자 입력에는 Enter가 없다.
        if (enter && key.down) {
            event.type = KEYEVENT_CHAR;
            event.windows_key_code = u'\r';
            host_->send_key_event(host_.Get(), &event);
        }
    });
}

void ChromiumPage::SendCharacter(uint32 codePoint, BrowserModifiers modifiers) noexcept {
    char16_t units[2] = {};
    usize count = 1;
    if (codePoint >= 0x10000u) {
        const uint32 offset = codePoint - 0x10000u;
        units[0] = static_cast<char16_t>(0xD800u + (offset >> 10));
        units[1] = static_cast<char16_t>(0xDC00u + (offset & 0x3FFu));
        count = 2;
    } else {
        units[0] = static_cast<char16_t>(codePoint);
    }

    OnChromiumThread([&]() noexcept {
        for (usize index = 0; index < count; ++index) {
            cef_key_event_t event{};
            event.size = sizeof(event);
            event.type = KEYEVENT_CHAR;
            event.modifiers = ChromiumModifiers(modifiers);
            event.windows_key_code = units[index];
            event.character = units[index];
            event.unmodified_character = units[index];
            host_->send_key_event(host_.Get(), &event);
        }
    });
}

void ChromiumPage::SetComposition(Span<const char16_t> text, uint32 selectionBegin,
                                  uint32 selectionLength) noexcept {
    ChromiumText composition(engine_.Functions());
    if (!composition.Assign(text)) {
        return;
    }

    cef_composition_underline_t underline{};
    underline.size = sizeof(underline);
    underline.range = {0, static_cast<uint32_t>(text.Size())};
    underline.color = 0xFF000000u;
    const cef_range_t selection{selectionBegin, selectionBegin + selectionLength};
    OnChromiumThread([&]() noexcept {
        host_->ime_set_composition(host_.Get(), composition.Get(), 1, &underline, &NoRange,
                                   &selection);
    });
}

void ChromiumPage::CommitComposition(Span<const char16_t> text) noexcept {
    ChromiumText committed(engine_.Functions());
    if (!committed.Assign(text)) {
        return;
    }

    OnChromiumThread(
        [&]() noexcept { host_->ime_commit_text(host_.Get(), committed.Get(), &NoRange, 0); });
}

void ChromiumPage::CancelComposition() noexcept {
    OnChromiumThread([this]() noexcept { host_->ime_cancel_composition(host_.Get()); });
}

} // namespace rocks::web
