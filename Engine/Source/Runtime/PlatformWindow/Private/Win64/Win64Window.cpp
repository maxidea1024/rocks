#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <Platform/AppLifecycle.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>
#include <Platform/DynamicLibrary.h>
#include <Platform/Win64/WideString.h>
#include <Input/TouchIndexAllocator.h>
#include <PlatformWindow/Window.h>
#include <PlatformWindow/MouseLockArea.h>
#include <PlatformWindow/WindowScaleOverride.h>
#include <PlatformWindow/WorkAreaLimit.h>

#include "../Common/DisplayFocus.h"
#include "../Common/DisplayMode.h"
#include "../Common/GamepadMotorMapping.h"
#include "../Common/ModifierLatch.h"
#include "../Common/PointerLock.h"
#include "../Common/PointerTouchMapping.h"
#include "../Common/RawMouseDelta.h"
#include "../Common/OsFileDragSession.h"
#include "../Common/TextInputSession.h"
#include "Win64Accessibility.h"
#include "Win64FileDropTarget.h"
#include "Win64FrontWindow.h"
#include "Win64TextServices.h"

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <ole2.h>
#include <imm.h>
#include <WtsApi32.h>
#include <Xinput.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

using input::Key;

constexpr wchar_t WindowClassName[] = L"RocksWindow";
// 직접 그린 창의 DWM 그림자를 살리는 위쪽 프레임 확장(화소)이다.
constexpr int CustomFrameShadowMargin = 1;
// 최대화 중 자동 숨김 작업 표시줄 쪽에 남기는 틈(화소)이다.
constexpr LONG AutoHideTaskbarGap = 1;
// WM_SYSCOMMAND wParam의 아래 4 bit는 OS가 쓰므로 명령 비교 전에 지운다(SC_* 문서).
constexpr WPARAM SysCommandMask = 0xFFF0;
// SC_KEYMENU의 lParam이 이 글자면 Alt+Space(시스템 메뉴)다.
constexpr LPARAM SystemMenuKey = ' ';
constexpr usize MaxTitleCharacters = 256;
inline constexpr LogCategory LogWin64Window{"Platform.Window"};
// GCS_CURSORPOS 값에서 커서는 아래 16 bit다(UE WindowsTextInputMethodSystem.cpp 1131행).
constexpr uint32 CompositionCursorMask = 0xFFFF;

// 스캔코드 set 1(make code) → Key. 확장 키(E0 접두)는 ExtendedKey가 처리한다.
Key BaseKey(uint32 scanCode) noexcept {
    switch (scanCode) {
    case 0x01:
        return Key::Escape;
    case 0x02:
        return Key::Digit1;
    case 0x03:
        return Key::Digit2;
    case 0x04:
        return Key::Digit3;
    case 0x05:
        return Key::Digit4;
    case 0x06:
        return Key::Digit5;
    case 0x07:
        return Key::Digit6;
    case 0x08:
        return Key::Digit7;
    case 0x09:
        return Key::Digit8;
    case 0x0A:
        return Key::Digit9;
    case 0x0B:
        return Key::Digit0;
    case 0x0C:
        return Key::Minus;
    case 0x0D:
        return Key::Equals;
    case 0x0E:
        return Key::Backspace;
    case 0x0F:
        return Key::Tab;
    case 0x10:
        return Key::Q;
    case 0x11:
        return Key::W;
    case 0x12:
        return Key::E;
    case 0x13:
        return Key::R;
    case 0x14:
        return Key::T;
    case 0x15:
        return Key::Y;
    case 0x16:
        return Key::U;
    case 0x17:
        return Key::I;
    case 0x18:
        return Key::O;
    case 0x19:
        return Key::P;
    case 0x1A:
        return Key::LeftBracket;
    case 0x1B:
        return Key::RightBracket;
    case 0x1C:
        return Key::Enter;
    case 0x1D:
        return Key::LeftControl;
    case 0x1E:
        return Key::A;
    case 0x1F:
        return Key::S;
    case 0x20:
        return Key::D;
    case 0x21:
        return Key::F;
    case 0x22:
        return Key::G;
    case 0x23:
        return Key::H;
    case 0x24:
        return Key::J;
    case 0x25:
        return Key::K;
    case 0x26:
        return Key::L;
    case 0x27:
        return Key::Semicolon;
    case 0x28:
        return Key::Apostrophe;
    case 0x29:
        return Key::Grave;
    case 0x2A:
        return Key::LeftShift;
    case 0x2B:
        return Key::Backslash;
    case 0x2C:
        return Key::Z;
    case 0x2D:
        return Key::X;
    case 0x2E:
        return Key::C;
    case 0x2F:
        return Key::V;
    case 0x30:
        return Key::B;
    case 0x31:
        return Key::N;
    case 0x32:
        return Key::M;
    case 0x33:
        return Key::Comma;
    case 0x34:
        return Key::Period;
    case 0x35:
        return Key::Slash;
    case 0x36:
        return Key::RightShift;
    case 0x37:
        return Key::NumpadMultiply;
    case 0x38:
        return Key::LeftAlt;
    case 0x39:
        return Key::Space;
    case 0x3A:
        return Key::CapsLock;
    case 0x3B:
        return Key::F1;
    case 0x3C:
        return Key::F2;
    case 0x3D:
        return Key::F3;
    case 0x3E:
        return Key::F4;
    case 0x3F:
        return Key::F5;
    case 0x40:
        return Key::F6;
    case 0x41:
        return Key::F7;
    case 0x42:
        return Key::F8;
    case 0x43:
        return Key::F9;
    case 0x44:
        return Key::F10;
    case 0x45:
        // Pause다(WM_KEYDOWN은 E1 1D 45를 확장 플래그 없는 0x45로 준다 — 확장 0x45는 NumLock,
        // UE WindowsPlatformInput.cpp 24행 VK_PAUSE).
        return Key::Pause;
    case 0x47:
        return Key::Numpad7;
    case 0x48:
        return Key::Numpad8;
    case 0x49:
        return Key::Numpad9;
    case 0x4A:
        return Key::NumpadSubtract;
    case 0x4B:
        return Key::Numpad4;
    case 0x4C:
        return Key::Numpad5;
    case 0x4D:
        return Key::Numpad6;
    case 0x4E:
        return Key::NumpadAdd;
    case 0x4F:
        return Key::Numpad1;
    case 0x50:
        return Key::Numpad2;
    case 0x51:
        return Key::Numpad3;
    case 0x52:
        return Key::Numpad0;
    case 0x53:
        return Key::NumpadDecimal;
    case 0x57:
        return Key::F11;
    case 0x58:
        return Key::F12;
    default:
        return Key::None;
    }
}

Key ExtendedKey(uint32 scanCode) noexcept {
    switch (scanCode) {
    case 0x1C:
        return Key::NumpadEnter;
    case 0x1D:
        return Key::RightControl;
    case 0x35:
        return Key::NumpadDivide;
    case 0x38:
        return Key::RightAlt;
    case 0x47:
        return Key::Home;
    case 0x48:
        return Key::Up;
    case 0x49:
        return Key::PageUp;
    case 0x4B:
        return Key::Left;
    case 0x4D:
        return Key::Right;
    case 0x4F:
        return Key::End;
    case 0x50:
        return Key::Down;
    case 0x51:
        return Key::PageDown;
    case 0x52:
        return Key::Insert;
    case 0x53:
        return Key::Delete;
    case 0x5B:
        return Key::LeftSuper;
    case 0x5C:
        return Key::RightSuper;
    default:
        return Key::None;
    }
}

// GetAsyncKeyState 결과에서 지금 눌림을 뜻하는 비트다.
constexpr SHORT AsyncKeyDownMask = static_cast<SHORT>(0x8000);

// modifier 키의 좌우 구분 가상 키다(놓친 뗌 확인 — 23.5a절). modifier가 아니면 0이다.
int ModifierVirtualKey(Key key) noexcept {
    switch (key) {
    case Key::LeftShift:
        return VK_LSHIFT;
    case Key::RightShift:
        return VK_RSHIFT;
    case Key::LeftControl:
        return VK_LCONTROL;
    case Key::RightControl:
        return VK_RCONTROL;
    case Key::LeftAlt:
        return VK_LMENU;
    case Key::RightAlt:
        return VK_RMENU;
    case Key::LeftSuper:
        return VK_LWIN;
    case Key::RightSuper:
        return VK_RWIN;
    default:
        return 0;
    }
}

// lParam의 스캔코드(16–23비트)와 확장 플래그(24비트)로 물리 키를 정한다.
Key KeyFromMessage(LPARAM lParam) noexcept {
    const uint32 scanCode = static_cast<uint32>((lParam >> 16) & 0xFF);
    const bool extended = ((lParam >> 24) & 1) != 0;
    return extended ? ExtendedKey(scanCode) : BaseKey(scanCode);
}

// 창 제목 UTF-8 → UTF-16(널 종료). 넘치면 글자 경계에서 자른다. 잘못된 UTF-8이면 거짓이다.
bool ToWide(StringView text, wchar_t (&buffer)[MaxTitleCharacters]) noexcept {
    return static_cast<bool>(windows::ConvertUtf8ToWide(
        text.Data(), text.ByteCount(), buffer, MaxTitleCharacters, windows::TextFit::Truncate));
}

// 논리 크기를 dpi 물리 크기로 올림해 바꾼다(내용이 잘리지 않게 — Docs/Design/UiToolkit 41.3절).
LONG ScaleUpForDpi(uint32 logical, UINT dpi) noexcept {
    return static_cast<LONG>((static_cast<uint64>(logical) * dpi + USER_DEFAULT_SCREEN_DPI - 1) /
                             USER_DEFAULT_SCREEN_DPI);
}

// monitorDpi인 모니터에 있는 창이 쓸 DPI다. 시험이 정한 배율(WindowScaleOverride)이 있으면
// 그것이다.
UINT EffectiveDpi(UINT monitorDpi) noexcept {
    const float scale = WindowScaleOverride();
    if (scale > 0) {
        return static_cast<UINT>(math::Round(scale * static_cast<float>(USER_DEFAULT_SCREEN_DPI)));
    }

    return monitorDpi != 0 ? monitorDpi : USER_DEFAULT_SCREEN_DPI;
}

// 창을 놓을 수 있는 작업 영역이다. 시험이 정한 상한(WorkAreaLimit)이 있으면 그만큼만 쓴다.
RECT UsableWorkArea(const MONITORINFO& monitor) noexcept {
    RECT work = monitor.rcWork;
    const IntVec2 limit = WorkAreaLimit();
    if (limit.x > 0 && limit.y > 0) {
        work.right = math::Min(work.right, work.left + static_cast<LONG>(limit.x));
        work.bottom = math::Min(work.bottom, work.top + static_cast<LONG>(limit.y));
    }

    return work;
}

// width×height 창을 reference 창 가운데에 놓을 왼쪽 위다(Docs/Design/UiToolkit 41.3절 — 모달 창).
// reference가 최소화돼 있으면 그 모니터 작업 영역 가운데다. 크기는 작업 영역으로 줄이고 자리는 작업
// 영역 안으로 밀어 넣는다. 창·모니터 정보를 못 읽으면 거짓이다.
bool PlaceOverWindow(HWND reference, LONG& width, LONG& height, POINT& placed) noexcept {
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromWindow(reference, MONITOR_DEFAULTTONEAREST), &monitor)) {
        return false;
    }

    const RECT work = UsableWorkArea(monitor);
    RECT rect = work;
    if (!IsIconic(reference) && !GetWindowRect(reference, &rect)) {
        return false;
    }

    const LONG workWidth = work.right - work.left;
    const LONG workHeight = work.bottom - work.top;
    width = width < workWidth ? width : workWidth;
    height = height < workHeight ? height : workHeight;
    LONG left = rect.left + ((rect.right - rect.left) - width) / 2;
    LONG top = rect.top + ((rect.bottom - rect.top) - height) / 2;
    left = left + width > work.right ? work.right - width : left;
    top = top + height > work.bottom ? work.bottom - height : top;
    placed.x = left < work.left ? work.left : left;
    placed.y = top < work.top ? work.top : top;
    return true;
}

class Win64Window;

// 이 스레드가 만든 창 목록이다(펌프 수준 대기가 창 대기 큐를 본다 — Docs/Design/UiToolkit 19.2절).
// 창은 만든 스레드에서만 쓰므로 스레드마다 따로 둔다.
thread_local Win64Window* threadWindows = nullptr;
// 마지막으로 메시지를 펌프한 스레드 ID다(WakeMessageWait가 빈 메시지를 게시한다). 0이면 없다.
volatile LONG pumpThread = 0;
// 창 대기 큐 용량이다(한 펌프 동안 다른 창 메시지를 처리하는 사이 쌓이는 입력).
constexpr usize WindowPendingEvents = 256;
// OS 두 번 누르기 메시지의 누름 횟수다.
constexpr uint8 DoubleClickCount = 2;

// Raw Input 마우스 장치다(HID 사용 페이지 1 Generic Desktop·사용 2 Mouse).
constexpr USHORT RawMouseUsagePage = 0x01;
constexpr USHORT RawMouseUsage = 0x02;

class Win64Window final : public Window, private Win64FileDropHost {
    // 등록한 그림 커서다(25.2절 — 그림은 복사해 두고 DPI가 바뀌면 다시 고른다).
    struct CustomCursor {
        input::MouseCursor shape = input::MouseCursor::Arrow;
        Array<uint8> pixels;
        Array<WindowIconImage> images;
        Vec2 hotspot{};
        HCURSOR handle = nullptr;
    };

public:
    explicit Win64Window(Allocator& allocator) noexcept
        : customCursors_(allocator), allocator_(allocator), pending_(allocator),
          textServices_(allocator, textInput_), accessibility_(allocator) {
    }

    ~Win64Window() override {
        // OS 파일 끌기 콜백 안에서 창을 부수면 OLE 호출 도중 대상이 사라진다(계약 위반 — 36.9절).
        if (osFileDragSession_.IsDispatching()) {
            platform::Fatal("A window was destroyed inside its OS file drag callback");
        }

        Unlink();
        StopRawInput();
        ReleaseMouseClip();
        RestoreDisplay();
        DisableOsFileDrag();
        // TSF 문서를 창보다 먼저 뗀다(창 문서 연결을 되돌린다).
        textServices_.Shutdown();
        accessibility_.Shutdown();
        if (window_ != nullptr) {
            SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
            DestroyWindow(window_);
        }

        // 창이 쓰던 아이콘은 창을 지운 뒤 지운다.
        if (bigIcon_ != nullptr) {
            DestroyIcon(bigIcon_);
        }

        if (smallIcon_ != nullptr) {
            DestroyIcon(smallIcon_);
        }

        for (CustomCursor& custom : customCursors_) {
            if (custom.handle != nullptr) {
                DestroyCursor(custom.handle);
            }
        }
    }

    Result<void> SetOsFileDropHandler(OsFileDropHandler&& handler) noexcept override {
        AssertOwnerThread();
        osFileDrop_ = Move(handler);
        // OLE 대상이 있으면 그쪽이 Drop을 받는다(같은 드롭을 두 경로에서 처리하지 않는다).
        DragAcceptFiles(window_, osFileDrop_.IsBound() && !osFileDropTarget_ ? TRUE : FALSE);
        return Result<void>::Success();
    }

    Result<void> SetOsFileDragHandler(OsFileDragHandler&& handler) noexcept override {
        AssertOwnerThread();
        if (!handler.IsBound()) {
            if (osFileDragSession_.IsDispatching()) {
                // 콜백 안이면 처리기는 콜백 뒤에 비우고, 대상 해제는 다음 TakeEvents에서 한다(OLE
                // 호출 도중 RevokeDragDrop·OleUninitialize를 하지 않는다 — 36.9절).
                osFileDragSession_.SetHandler({});
                osFileDragDisablePending_ = true;
                return Result<void>::Success();
            }

            DisableOsFileDrag();
            return Result<void>::Success();
        }

        osFileDragDisablePending_ = false;
        if (osFileDropTarget_) {
            osFileDragSession_.SetHandler(Move(handler));
            return Result<void>::Success();
        }

        const HRESULT initialized = OleInitialize(nullptr);
        if (FAILED(initialized)) {
            Log::Warning(LogWin64Window, "OLE initialization failed for file dragging: {Code}",
                         static_cast<int32>(initialized));
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        oleInitialized_ = true;
        auto storage =
            allocator_.Allocate(sizeof(Win64FileDropTarget), alignof(Win64FileDropTarget));
        if (!storage) {
            DisableOsFileDrag();
            return Result<void>::Failure(storage.Error());
        }

        Win64FileDropHost& host = *this;
        osFileDropTarget_ = InitializeAt<Win64FileDropTarget>(storage.Value(), allocator_, host);
        DragAcceptFiles(window_, FALSE);
        const HRESULT registered = RegisterDragDrop(window_, osFileDropTarget_);
        if (FAILED(registered)) {
            // 드롭만은 WM_DROPFILES로 받을 수 있지만 끄는 동안의 후보 표시는 없다 — 호출자가 안다.
            Log::Warning(LogWin64Window, "File drop target registration failed: {Code}",
                         static_cast<int32>(registered));
            DisableOsFileDrag();
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        osFileDropRegistered_ = true;
        osFileDragSession_.SetHandler(Move(handler));
        return Result<void>::Success();
    }

    void DisableOsFileDrag() noexcept {
        osFileDragDisablePending_ = false;
        osFileDragSession_.SetHandler({});
        if (osFileDropTarget_) {
            osFileDropTarget_->Detach();
            if (osFileDropRegistered_) {
                if (const HRESULT revoked = RevokeDragDrop(window_); FAILED(revoked)) {
                    Log::Warning(LogWin64Window, "File drop target could not be revoked: {Code}",
                                 static_cast<int32>(revoked));
                }
            }

            osFileDropRegistered_ = false;
            osFileDropTarget_->Release();
            osFileDropTarget_ = nullptr;
        }

        if (oleInitialized_) {
            OleUninitialize();
            oleInitialized_ = false;
        }

        if (window_ && osFileDrop_) {
            DragAcceptFiles(window_, TRUE);
        }
    }

    HWND DropWindow() const noexcept override {
        return window_;
    }

    OsFileDragSession& DropSession() noexcept override {
        return osFileDragSession_;
    }

    void HandleOsFileDrop(HDROP drop) noexcept {
        ROCKS_ON_SCOPE_EXIT {
            DragFinish(drop);
        };
        if (!osFileDrop_) {
            return;
        }

        POINT position{};
        if (!DragQueryPoint(drop, &position)) {
            Log::Warning(LogWin64Window, "The dropped file position could not be read");
            return;
        }

        Array<String> paths(allocator_);
        if (ReadDroppedFilePaths(drop, allocator_, paths)) {
            osFileDrop_.Execute({position.x, position.y}, paths.View());
        }
    }

    // OS 크기 target 이상 중 가장 작은 그림, 없으면 가장 큰 그림이다(19.6절).
    static const WindowIconImage& PickIcon(Span<const WindowIconImage> icons, int target) noexcept {
        const WindowIconImage* above = nullptr;
        const WindowIconImage* largest = &icons[0];
        for (const WindowIconImage& icon : icons) {
            if (icon.width > largest->width) {
                largest = &icon;
            }

            if (static_cast<int>(icon.width) >= target && (!above || icon.width < above->width)) {
                above = &icon;
            }
        }

        return above ? *above : *largest;
    }

    // straight alpha RGBA 그림으로 HICON을 만든다(32비트 BGRA DIB + 빈 mask). cursor면 hotspot
    // (화소)을 가진 커서다(25.2절). 실패면 nullptr다.
    static HICON MakeIcon(const WindowIconImage& image, bool cursor = false, DWORD hotspotX = 0,
                          DWORD hotspotY = 0) noexcept {
        BITMAPV5HEADER header{};
        header.bV5Size = sizeof(header);
        header.bV5Width = static_cast<LONG>(image.width);
        // 음수 높이는 첫 줄이 위인 DIB다.
        header.bV5Height = -static_cast<LONG>(image.height);
        header.bV5Planes = 1;
        header.bV5BitCount = 32;
        header.bV5Compression = BI_BITFIELDS;
        header.bV5RedMask = 0x00FF0000;
        header.bV5GreenMask = 0x0000FF00;
        header.bV5BlueMask = 0x000000FF;
        header.bV5AlphaMask = 0xFF000000;
        void* bits = nullptr;
        HDC screen = GetDC(nullptr);
        HBITMAP color = CreateDIBSection(screen, reinterpret_cast<const BITMAPINFO*>(&header),
                                         DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (color == nullptr) {
            return nullptr;
        }

        auto* pixels = static_cast<uint8*>(bits);
        for (usize i = 0; i < image.rgba.Size(); i += 4) {
            pixels[i] = image.rgba[i + 2];
            pixels[i + 1] = image.rgba[i + 1];
            pixels[i + 2] = image.rgba[i];
            pixels[i + 3] = image.rgba[i + 3];
        }

        HBITMAP mask = CreateBitmap(static_cast<int>(image.width), static_cast<int>(image.height),
                                    1, 1, nullptr);
        HICON icon = nullptr;
        if (mask != nullptr) {
            ICONINFO info{cursor ? FALSE : TRUE, hotspotX, hotspotY, mask, color};
            icon = CreateIconIndirect(&info);
            DeleteObject(mask);
        }

        DeleteObject(color);
        return icon;
    }

    // 창 아이콘(작업 표시줄·Alt+Tab·OS 제목 막대)을 건다(19.6절). 만들지 못하면 경고를 남기고 OS
    // 기본 아이콘으로 둔다.
    void ApplyIcons(Span<const WindowIconImage> icons, UINT dpi) noexcept {
        if (icons.IsEmpty()) {
            return;
        }

        HICON big = MakeIcon(PickIcon(icons, GetSystemMetricsForDpi(SM_CXICON, dpi)));
        HICON small = MakeIcon(PickIcon(icons, GetSystemMetricsForDpi(SM_CXSMICON, dpi)));
        if (big == nullptr || small == nullptr) {
            Log::Warning(LogPlatformWindow,
                         "Could not create the window icon (error {Error}); keeping the default "
                         "icon",
                         static_cast<uint64>(GetLastError()));
            if (big != nullptr) {
                DestroyIcon(big);
            }

            if (small != nullptr) {
                DestroyIcon(small);
            }

            return;
        }

        SendMessageW(window_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big));
        SendMessageW(window_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small));
        bigIcon_ = big;
        smallIcon_ = small;
    }

    Result<void> SetCursorImages(input::MouseCursor shape, Span<const WindowIconImage> images,
                                 Vec2 hotspotFraction) noexcept override {
        AssertOwnerThread();
        if (images.IsEmpty() || !AreWindowIconsValid(images) || !hotspotFraction.IsFinite() ||
            hotspotFraction.x < 0 || hotspotFraction.x > 1 || hotspotFraction.y < 0 ||
            hotspotFraction.y > 1 || shape > input::LastMouseCursor) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        CustomCursor* custom = nullptr;
        for (CustomCursor& entry : customCursors_) {
            if (entry.shape == shape) {
                custom = &entry;
            }
        }

        if (custom == nullptr) {
            auto added = customCursors_.TryPushBack(CustomCursor{
                shape, Array<uint8>(allocator_), Array<WindowIconImage>(allocator_), {}, nullptr});
            if (!added) {
                return added;
            }

            custom = &customCursors_[customCursors_.Size() - 1];
        }

        // 그림을 복사한다(DPI가 바뀌면 다시 고른다).
        usize total = 0;
        for (const WindowIconImage& image : images) {
            total += image.rgba.Size();
        }

        if (!custom->pixels.TryResize(total) || !custom->images.TryResize(images.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        usize offset = 0;
        for (usize i = 0; i < images.Size(); ++i) {
            for (usize b = 0; b < images[i].rgba.Size(); ++b) {
                custom->pixels[offset + b] = images[i].rgba[b];
            }

            custom->images[i] = {
                images[i].width, images[i].height,
                Span<const uint8>(custom->pixels.Data() + offset, images[i].rgba.Size())};
            offset += images[i].rgba.Size();
        }

        custom->hotspot = hotspotFraction;
        if (!RebuildCustomCursor(*custom)) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        // 지금 그 모양이면 새 그림으로 바꿔 보인다.
        if (cursorShape_ == shape) {
            cursorShape_ = input::MouseCursor::Arrow;
            SetMouseCursor(shape);
        }

        return Result<void>::Success();
    }

    // 창 DPI의 커서 크기에 맞는 그림으로 커서를 다시 만든다. 실패면 앞의 커서를 남기고 false다.
    bool RebuildCustomCursor(CustomCursor& custom) noexcept {
        const UINT dpi = EffectiveDpi(window_ != nullptr ? GetDpiForWindow(window_) : 0);
        const int target = GetSystemMetricsForDpi(SM_CXCURSOR, dpi);
        const WindowIconImage& image = PickIcon(custom.images.View(), target);
        const auto hotspotX =
            static_cast<DWORD>(custom.hotspot.x * static_cast<float>(image.width - 1) + 0.5f);
        const auto hotspotY =
            static_cast<DWORD>(custom.hotspot.y * static_cast<float>(image.height - 1) + 0.5f);
        HICON made = MakeIcon(image, true, hotspotX, hotspotY);
        if (made == nullptr) {
            Log::Warning(LogPlatformWindow, "Could not create a cursor image (error {Error})",
                         static_cast<uint64>(GetLastError()));
            return false;
        }

        if (custom.handle != nullptr) {
            DestroyCursor(custom.handle);
        }

        custom.handle = made;
        return true;
    }

    const CustomCursor* FindCustomCursor(input::MouseCursor shape) const noexcept {
        for (const CustomCursor& custom : customCursors_) {
            if (custom.shape == shape && custom.handle != nullptr) {
                return &custom;
            }
        }

        return nullptr;
    }

    // 이 스레드의 OS 메시지를 모두 디스패치한다. 창 프로시저가 입력을 그 창의 대기 큐에 넣는다.
    static void PumpThreadMessages() noexcept {
        (void)InterlockedExchange(&pumpThread, static_cast<LONG>(GetCurrentThreadId()));
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            // 스레드 닫기 요청은 이 스레드의 모든 창에 알린다.
            if (message.message == WM_QUIT) {
                for (Win64Window* window = threadWindows; window; window = window->next_) {
                    window->closeRequested_ = true;
                }

                continue;
            }

            TranslateMessage(&message);
            DispatchMessageW(&message);
        }

        // 키를 누르지 않고 마우스만 써도 놓친 modifier 뗌이 풀린다(23.5a절).
        for (Win64Window* window = threadWindows; window; window = window->next_) {
            window->ReconcileModifiers();
            window->SettleDisplay();
        }
    }

    // 이 스레드의 창 중 대기 큐에 이벤트가 남은 창이 있는지다.
    static bool AnyPendingEvents() noexcept {
        for (Win64Window* window = threadWindows; window; window = window->next_) {
            if (!window->pending_.Events().IsEmpty()) {
                return true;
            }
        }

        return false;
    }

    Result<void> Create(const WindowDesc& desc) noexcept {
        // 메시지 펌프가 디스패치한 이 창의 입력을 호스트가 TakeEvents로 가져갈 때까지 보관한다.
        auto initialized = pending_.TryInitialize(WindowPendingEvents);
        if (!initialized) {
            return initialized;
        }

        // 창 목록에 먼저 넣는다(생성 중 메시지도 이 창 대기 큐로 간다). 소멸자가 뺀다.
        Link();

        // 제목은 OS 호출 전에 바꿔 둔다. 잘못된 UTF-8은 입력 오류다(Window::Create가 먼저 거른다).
        wchar_t title[MaxTitleCharacters];
        if (!ToWide(desc.title, title)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        instance_ = GetModuleHandleW(nullptr);
        WNDCLASSEXW windowClass = {};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC | CS_DBLCLKS;
        windowClass.lpfnWndProc = &Win64Window::Procedure;
        windowClass.hInstance = instance_;
        windowClass.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
        cursor_ = windowClass.hCursor;
        windowClass.lpszClassName = WindowClassName;
        // 같은 프로세스의 두 번째 창은 이미 등록된 클래스를 쓴다.
        if (RegisterClassExW(&windowClass) == 0) {
            const DWORD error = GetLastError();
            if (error != ERROR_CLASS_ALREADY_EXISTS) {
                return Fail("RegisterClassExW", error);
            }
        }

        // 직접 그린 창도 OS 스타일(제목·시스템 메뉴·크기 조절 틀)은 그대로 둔다 — 화면 가장자리
        // 붙이기·애니메이션·시스템 메뉴가 이 스타일에 달려 있다. 비클라이언트 영역은
        // WM_NCCALCSIZE가 없앤다(UE FWindowsWindow도 같다).
        customFrame_ = desc.frame == WindowFrame::Custom;
        resizable_ = desc.resizable;
        minimizable_ = desc.minimizable;
        maximizable_ = desc.maximizable;
        showMaximizedPending_ = desc.initiallyMaximized && desc.resizable && desc.maximizable;
        DWORD style = desc.resizable ? WS_OVERLAPPEDWINDOW
                                     : (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX);
        // 모달 창은 최소화·최대화 단추가 없다(owner가 막힌 채 숨으면 돌아올 길이 없다 — 41.3절,
        // UE SCustomDialog SupportsMinimize(false)).
        if (!desc.minimizable) {
            style &= ~static_cast<DWORD>(WS_MINIMIZEBOX);
        }

        if (!desc.maximizable) {
            style &= ~static_cast<DWORD>(WS_MAXIMIZEBOX);
        }

        RECT rectangle = {0, 0, static_cast<LONG>(desc.width), static_cast<LONG>(desc.height)};
        if (!customFrame_) {
            AdjustWindowRectEx(&rectangle, style, FALSE, 0);
        }

        // 저장해 둔 자리가 화면 밖이면(모니터를 뺐다) 자리를 버린다(UE SWindow::Construct).
        const RECT screens = VirtualScreen();
        const bool useDesktopPosition =
            desc.useDesktopPosition &&
            (!desc.requireOnScreen ||
             PtInRect(&screens, {desc.desktopPosition.x, desc.desktopPosition.y}));
        int x = useDesktopPosition
                    ? desc.desktopPosition.x + (desc.positionClientOrigin ? rectangle.left : 0)
                    : CW_USEDEFAULT;
        int y = useDesktopPosition
                    ? desc.desktopPosition.y + (desc.positionClientOrigin ? rectangle.top : 0)
                    : CW_USEDEFAULT;
        LONG createWidth = rectangle.right - rectangle.left;
        LONG createHeight = rectangle.bottom - rectangle.top;
        // owner가 있으면 OS owner 관계다(owner 위에 늘 있음·함께 최소화·작업 표시줄 단추 없음 —
        // Docs/Design/UiToolkit 41.3절, UE FWindowsWindow ParentWindow).
        const HWND owner =
            desc.owner ? static_cast<HWND>(desc.owner->NativeHandle().window) : nullptr;
        // owner 가운데면 처음부터 owner 모니터의 DPI 크기로 그 자리에 만든다(숨긴 창은 다른
        // 모니터로 옮겨도 WM_DPICHANGED를 받지 않는다).
        const bool centerOwner = desc.centerOnOwner && owner && !useDesktopPosition;
        if (centerOwner) {
            const UINT ownerDpi = EffectiveDpi(GetDpiForWindow(owner));
            RECT scaled = {0, 0, ScaleUpForDpi(desc.width, ownerDpi),
                           ScaleUpForDpi(desc.height, ownerDpi)};
            if (!customFrame_ && !AdjustWindowRectExForDpi(&scaled, style, FALSE, 0, ownerDpi)) {
                return Fail("AdjustWindowRectExForDpi", GetLastError());
            }

            createWidth = scaled.right - scaled.left;
            createHeight = scaled.bottom - scaled.top;
            POINT placed{};
            if (!PlaceOverWindow(owner, createWidth, createHeight, placed)) {
                return Fail("GetMonitorInfoW", GetLastError());
            }

            x = placed.x;
            y = placed.y;
        }

        window_ = CreateWindowExW(0, WindowClassName, title, style, x, y, createWidth, createHeight,
                                  owner, nullptr, instance_, this);
        if (window_ == nullptr) {
            return Fail("CreateWindowExW", GetLastError());
        }

        width_ = desc.width;
        height_ = desc.height;
        minimumWidth_ = desc.minimumWidth;
        minimumHeight_ = desc.minimumHeight;
        accessibility_.Attach(window_);
        // TSF 연결(Docs/Design/UiToolkit 22.13절). 실패하면 IME는 IMM만 쓴다. 입력기 바뀜은 OS 콜백
        // 안에서 오므로 표시만 하고 TakeEvents에서 문맥을 다시 붙인다.
        (void)textServices_.Initialize(window_,
                                       Win64TextServices::MarkerSink::CreateLambda(
                                           [this](const TextInputRecordResult& result) noexcept {
                                               textServicesOverflowed_ =
                                                   textServicesOverflowed_ || result.overflowed;
                                               MarkInputMethod(result);
                                           }),
                                       Delegate<void()>::CreateLambda([this]() noexcept {
                                           textServicesProfileChanged_ = true;
                                       }));
        // 창이 놓인 모니터의 DPI로 크기를 다시 맞춘다(프로세스가 DPI를 인식할 때만 96이 아니다 —
        // WindowDesc 크기는 논리 크기, desktopPosition은 물리 픽셀이다). 아직 보이지 않으므로
        // 깜빡이지 않는다.
        const UINT dpi = EffectiveDpi(GetDpiForWindow(window_));
        dpiScale_ = static_cast<float>(dpi) / static_cast<float>(USER_DEFAULT_SCREEN_DPI);
        ApplyIcons(desc.icons, dpi);
        const bool center = desc.centerInWorkArea && !useDesktopPosition && !centerOwner;
        if (centerOwner) {
            RECT client{};
            if (GetClientRect(window_, &client)) {
                width_ = static_cast<uint32>(client.right - client.left);
                height_ = static_cast<uint32>(client.bottom - client.top);
            }
        } else if (center || dpi != USER_DEFAULT_SCREEN_DPI || desc.requireOnScreen) {
            RECT scaled = {0, 0, MulDiv(static_cast<int>(desc.width), dpi, USER_DEFAULT_SCREEN_DPI),
                           MulDiv(static_cast<int>(desc.height), dpi, USER_DEFAULT_SCREEN_DPI)};
            if (!customFrame_) {
                AdjustWindowRectExForDpi(&scaled, style, FALSE, 0, dpi);
            }

            UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            int left = 0;
            int top = 0;
            LONG width = scaled.right - scaled.left;
            LONG height = scaled.bottom - scaled.top;
            if (desc.requireOnScreen) {
                width = math::Min(width, screens.right - screens.left);
                height = math::Min(height, screens.bottom - screens.top);
            }

            if (center) {
                MONITORINFO monitor{};
                monitor.cbSize = sizeof(monitor);
                if (!GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST),
                                     &monitor)) {
                    return Fail("GetMonitorInfoW", GetLastError());
                }

                const RECT work = UsableWorkArea(monitor);
                const LONG workWidth = work.right - work.left;
                const LONG workHeight = work.bottom - work.top;
                width = width < workWidth ? width : workWidth;
                height = height < workHeight ? height : workHeight;
                left = work.left + (workWidth - width) / 2;
                top = work.top + (workHeight - height) / 2;
            } else if (useDesktopPosition && desc.positionClientOrigin) {
                // client 원점이 desktopPosition에 오도록 비client 두께만큼 옮긴다.
                left = desc.desktopPosition.x + scaled.left;
                top = desc.desktopPosition.y + scaled.top;
            } else {
                flags |= SWP_NOMOVE;
            }

            if (!SetWindowPos(window_, nullptr, left, top, width, height, flags)) {
                return Fail("SetWindowPos", GetLastError());
            }

            RECT client{};
            if (GetClientRect(window_, &client)) {
                width_ = static_cast<uint32>(client.right - client.left);
                height_ = static_cast<uint32>(client.bottom - client.top);
            }
        }

        if (customFrame_) {
            // 프레임을 다시 계산하게 해 OS 테두리를 없애고, DWM 그림자는 위 1 px 확장으로 살린다.
            const MARGINS shadow{0, 0, CustomFrameShadowMargin, 0};
            (void)DwmExtendFrameIntoClientArea(window_, &shadow);
            SetWindowPos(window_, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                             SWP_FRAMECHANGED);
        }

        if (desc.visible) {
            ShowWindow(window_, TakeFirstShowCommand(SW_SHOW));
            UpdateWindow(window_);
        }

        return Result<void>::Success();
    }

    // 생성 실패의 OS 호출과 GetLastError다(WindowCreateReport).
    const char* failedCall = nullptr;
    DWORD failedError = 0;

    void TakeEvents(input::InputQueue& queue) noexcept override {
        AssertOwnerThread();
        if (osFileDragDisablePending_ && !osFileDragSession_.IsDispatching()) {
            DisableOsFileDrag();
        }

        // 입력기 종류(TSF·IMM)가 바뀌었으면 활성 문맥의 길을 바꾼다. 남은 기록을 지금 적용하지
        // 않고(앞선 키보다 먼저 들어가지 않게) 확정 기록은 표지로 큐 순서를 지킨다(22.13절).
        if (textServicesProfileChanged_) {
            textServicesProfileChanged_ = false;
            SwitchInputMethodPath();
        }

        pending_.DrainTo(queue);
        if (hasMissedMarker_ && queue.Push(input::InputEvent::TextInputMethod(missedMarker_))) {
            hasMissedMarker_ = false;
        }

        // 프레임 경계: 이번에 넘긴 이벤트에서 끝난 손가락 번호를 돌려받는다(TouchIndexAllocator).
        touches_.EndFrame();
    }

    bool IsCloseRequested() const noexcept override {
        return closeRequested_;
    }

    void ClearCloseRequest() noexcept override {
        closeRequested_ = false;
    }

    uint32 Width() const noexcept override {
        return width_;
    }

    uint32 Height() const noexcept override {
        return height_;
    }

    bool ConsumeResize(uint32& width, uint32& height) noexcept override {
        if (!resized_) {
            return false;
        }

        resized_ = false;
        width = width_;
        height = height_;
        return true;
    }

    bool ConsumeRepaint() noexcept override {
        const bool requested = repaint_;
        repaint_ = false;
        return requested;
    }

    void PublishRegionMap(const input::WindowRegionMap& map) noexcept override {
        AssertOwnerThread();
        LockGuard guard(regionGate_);
        regionMap_ = map;
    }

    void SetLiveResizeHandler(LiveResizeHandler&& handler) noexcept override {
        liveResize_ = Move(handler);
    }

    float DpiScale() const noexcept override {
        return dpiScale_;
    }

    bool ConsumeDpiChange(float& scale) noexcept override {
        if (!dpiChanged_) {
            return false;
        }

        dpiChanged_ = false;
        scale = dpiScale_;
        return true;
    }

    void SetMouseCursor(input::MouseCursor shape) noexcept override {
        if (shape == cursorShape_) {
            return;
        }

        LPCWSTR resource = reinterpret_cast<LPCWSTR>(IDC_ARROW);
        if (shape == input::MouseCursor::ResizeHorizontal) {
            resource = reinterpret_cast<LPCWSTR>(IDC_SIZEWE);
        } else if (shape == input::MouseCursor::ResizeVertical) {
            resource = reinterpret_cast<LPCWSTR>(IDC_SIZENS);
        }

        switch (shape) {
        case input::MouseCursor::Text:
            resource = reinterpret_cast<LPCWSTR>(IDC_IBEAM);
            break;
        case input::MouseCursor::Hand:
            resource = reinterpret_cast<LPCWSTR>(IDC_HAND);
            break;
        case input::MouseCursor::Crosshair:
            resource = reinterpret_cast<LPCWSTR>(IDC_CROSS);
            break;
        case input::MouseCursor::Move:
            resource = reinterpret_cast<LPCWSTR>(IDC_SIZEALL);
            break;
        case input::MouseCursor::ResizeNorthWestSouthEast:
            resource = reinterpret_cast<LPCWSTR>(IDC_SIZENWSE);
            break;
        case input::MouseCursor::ResizeNorthEastSouthWest:
            resource = reinterpret_cast<LPCWSTR>(IDC_SIZENESW);
            break;
        case input::MouseCursor::Unavailable:
            resource = reinterpret_cast<LPCWSTR>(IDC_NO);
            break;
        case input::MouseCursor::Wait:
            resource = reinterpret_cast<LPCWSTR>(IDC_WAIT);
            break;
        default:
            break;
        }

        HCURSOR cursor = nullptr;
        if (const CustomCursor* custom = FindCustomCursor(shape)) {
            cursor = custom->handle;
        } else if (shape == input::MouseCursor::EyeDropper) {
            // 그림이 없으면 십자다(25.2절 — 창마다 한 번 알린다).
            if (!eyeDropperFallbackLogged_) {
                eyeDropperFallbackLogged_ = true;
                Log::Info(LogPlatformWindow, "EyeDropper cursor has no image; using Crosshair");
            }

            resource = reinterpret_cast<LPCWSTR>(IDC_CROSS);
        }

        if (cursor == nullptr) {
            cursor = LoadCursorW(nullptr, resource);
        }

        if (!cursor) {
            return;
        }

        cursor_ = cursor;
        cursorShape_ = shape;
        // 입력 큐를 처리한 뒤에도 현재 창의 클라이언트 영역에서만 즉시 반영한다.
        const HWND captured = GetCapture();
        RECT client{};
        POINT point{};
        if (captured == window_ ||
            (!captured && GetCursorPos(&point) && WindowFromPoint(point) == window_ &&
             ScreenToClient(window_, &point) && GetClientRect(window_, &client) &&
             PtInRect(&client, point))) {
            SetCursor(CursorHidden() ? nullptr : cursor_);
        }
    }

    // 창마다의 값이다. ShowCursor 계수(스레드 전체)를 쓰지 않고 WM_SETCURSOR에서 빈 커서를 둔다.
    Result<void> SetCursorVisible(bool visible) noexcept override {
        AssertOwnerThread();
        if (cursorHidden_ == !visible) {
            return Result<void>::Success();
        }

        cursorHidden_ = !visible;
        RefreshCursorOverClient();
        return Result<void>::Success();
    }

    Result<void> SetMouseLocked(bool locked) noexcept override {
        AssertOwnerThread();
        mouseLocked_ = locked;
        ApplyMouseClip();
        return Result<void>::Success();
    }

    Result<void> SetMouseLockArea(const IntRect& clientArea) noexcept override {
        AssertOwnerThread();
        if (!clientArea.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        mouseLockArea_ = clientArea;
        lockAreaMissReported_ = false;
        ApplyMouseClip();
        return Result<void>::Success();
    }

    // 끄는 동안의 잠금이다(23.5절). 이동량은 WM_MOUSEMOVE를 바꾸는 자리에서 잰다(PointerLock).
    Result<void> LockPointer(float x, float y) noexcept override {
        AssertOwnerThread();
        pointerLock_.Lock(x, y);
        // 잠근 동안 이동량은 Raw Input이다(23.5절 — UE high precision mouse: OS 가속·원격
        // 데스크톱의 커서 되돌림 다툼이 없다). 등록이 실패하면 원인을 남기고 되돌림 방식이다.
        rawDelta_.Reset();
        if (!rawInputActive_) {
            const RAWINPUTDEVICE device{RawMouseUsagePage, RawMouseUsage, 0, window_};
            if (RegisterRawInputDevices(&device, 1, sizeof(device))) {
                rawInputActive_ = true;
            } else {
                Log::Warning(LogPlatformWindow,
                             "Raw mouse input is unavailable (error {Error}); measuring locked "
                             "drags by recentering the cursor",
                             static_cast<uint64>(GetLastError()));
            }
        }

        ApplyMouseClip();
        RefreshCursorOverClient();
        return Result<void>::Success();
    }

    void UnlockPointer() noexcept override {
        AssertOwnerThread();
        if (!pointerLock_.IsLocked()) {
            return;
        }

        pointerLock_.Unlock();
        StopRawInput();
        ApplyMouseClip();
        RefreshCursorOverClient();
    }

    // WM_INPUT 마우스 표본을 잠근 이동량으로 낸다. 절대 좌표(원격 데스크톱·펜)는 화면 픽셀로
    // 바꿔 직전과의 차이다.
    void HandleRawMouse(HRAWINPUT handle) noexcept {
        RAWINPUT raw{};
        UINT size = sizeof(raw);
        if (GetRawInputData(handle, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) ==
                static_cast<UINT>(-1) ||
            raw.header.dwType != RIM_TYPEMOUSE) {
            return;
        }

        const RAWMOUSE& mouse = raw.data.mouse;
        const bool absolute = (mouse.usFlags & MOUSE_MOVE_ABSOLUTE) != 0;
        float x = static_cast<float>(mouse.lLastX);
        float y = static_cast<float>(mouse.lLastY);
        if (absolute) {
            const bool virtualDesktop = (mouse.usFlags & MOUSE_VIRTUAL_DESKTOP) != 0;
            x = RawMouseDelta::ToScreen(
                static_cast<int32>(mouse.lLastX),
                virtualDesktop ? GetSystemMetrics(SM_XVIRTUALSCREEN) : 0,
                GetSystemMetrics(virtualDesktop ? SM_CXVIRTUALSCREEN : SM_CXSCREEN));
            y = RawMouseDelta::ToScreen(
                static_cast<int32>(mouse.lLastY),
                virtualDesktop ? GetSystemMetrics(SM_YVIRTUALSCREEN) : 0,
                GetSystemMetrics(virtualDesktop ? SM_CYVIRTUALSCREEN : SM_CYSCREEN));
        }

        float dx = 0;
        float dy = 0;
        if (rawDelta_.Feed(absolute, x, y, dx, dy)) {
            Push(input::InputEvent::MouseMoveRelative(pointerLock_.AnchorX(),
                                                      pointerLock_.AnchorY(), dx, dy));
        }
    }

    // 잠금 Raw Input 등록을 지운다(창마다 하나 — 23.5절).
    void StopRawInput() noexcept {
        if (!rawInputActive_) {
            return;
        }

        const RAWINPUTDEVICE device{RawMouseUsagePage, RawMouseUsage, RIDEV_REMOVE, nullptr};
        (void)RegisterRawInputDevices(&device, 1, sizeof(device));
        rawInputActive_ = false;
    }

    Result<void> SetCursorPosition(float x, float y) noexcept override {
        AssertOwnerThread();
        if (!focused_) {
            return Result<void>::Success();
        }

        if (!WarpCursor(x, y)) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        pointerLock_.NoteWarp(x, y);
        return Result<void>::Success();
    }

    void ActivateTextInput(TextInputClient& client) noexcept override {
        AssertOwnerThread();
        TextInputClient* current = textInput_.Active();
        if (current && current != &client) {
            DeactivateTextInput(*current);
        }

        if (textInput_.Active() != &client) {
            inputMethodOverflowed_ = false;
            textServicesOverflowed_ = false;
            textInput_.Activate(client);
            // 활성 입력기가 TIP이면 TSF 문서로 받는다(아니면 IMM — 22.13절).
            (void)textServices_.Attach(client);
        } else {
            textInput_.UpdateInputMethodAllowed();
            if (textServices_.HasDocument() && !textInput_.AcceptsInputMethod()) {
                // 같은 문맥이 비밀번호·읽기 전용이 됐다 — 문서를 뗀다(TIP 조합·평문 거울이 남지
                // 않게).
                textServices_.Detach(true);
            } else if (!textServices_.HasDocument() && textInput_.AcceptsInputMethod()) {
                // IME를 다시 허용했다 — TIP이면 문서를 붙인다.
                (void)textServices_.Attach(client);
            }
        }

        AssociateInputMethod(client.AllowsInputMethod());
        RefreshInputMethodContext();
        PositionInputMethodWindows();
    }

    void DeactivateTextInput(TextInputClient& client) noexcept override {
        AssertOwnerThread();
        if (textInput_.Active() != &client) {
            return;
        }

        if (textServices_.HasDocument()) {
            // TSF: 조합을 확정하고(그 잠금이 기록을 낸다) 문서를 뗀다. Deactivate가 그 기록을
            // 처리한다.
            textServices_.Detach(true);
        } else {
            // 만들던 글자를 넣는다(초점을 옮기면 조합이 확정되는 Windows 관례). IMM이 확정을 이
            // 호출 안에서 WM_IME_COMPOSITION으로 보내면 기록되고, Deactivate가 남은 기록을 먼저
            // 처리한다.
            NotifyInputMethod(CPS_COMPLETE);
            // 확정을 늦게 보내는 IME(TSF·CUAS 계열)는 아직 조합 문자열이 남아 있다. 미리보기를
            // 그대로 확정하고, 늦은 확정은 배출 상태에서 삼킨다(19.2절 — 새 초점에 두 번 들어가지
            // 않게).
            inputMethodDraining_ = HasInputMethodComposition();
        }

        inputMethodOverflowed_ = false;
        textServicesOverflowed_ = false;
        if (!textInput_.Deactivate(client)) {
            // 확정의 처리기가 다른 칸을 켰다. 그 문맥의 IME를 건드리지 않는다.
            return;
        }

        AssociateInputMethod(true);
        RefreshInputMethodContext();
    }

    void CancelTextComposition(TextInputClient& client) noexcept override {
        AssertOwnerThread();
        if (textInput_.Active() != &client) {
            return;
        }

        if (textServices_.HasDocument()) {
            // TSF 조합을 끝내고 그 기록을 버린 뒤 거울을 문맥(미리보기를 버린 글자)으로 맞춘다.
            textServices_.TerminateComposition();
            (void)textInput_.Cancel(client);
            textServices_.Sync(false);
            return;
        }

        // 취소가 이 호출 안에서 보내는 조합 메시지의 기록도 Cancel이 함께 버린다.
        NotifyInputMethod(CPS_CANCEL);
        (void)textInput_.Cancel(client);
    }

    void NotifyTextInputLayoutChanged(TextInputClient& client) noexcept override {
        AssertOwnerThread();
        if (textInput_.Active() != &client) {
            return;
        }

        // TSF는 거울을 맞추고 배치 바뀜을 알린다(후보 창은 TSF가 GetTextExt로 당긴다). 글자가
        // 거울 용량을 넘으면 Sync가 문서를 떼므로 IMM 문맥을 다시 맞춘다.
        if (textServices_.HasDocument()) {
            textServices_.Sync(true);
            RefreshInputMethodContext();
        } else {
            PositionInputMethodWindows();
        }
    }

    void ProcessTextInput(uint32 record) noexcept override {
        AssertOwnerThread();
        if (inputMethodOverflowed_) {
            // 넘침은 OS 메시지 처리 밖(여기)에서 취소한다 — 메시지 처리 중 IMM을 다시 부르지
            // 않는다.
            inputMethodOverflowed_ = false;
            NotifyInputMethod(CPS_CANCEL);
        }

        const bool applied = textInput_.Process(record);
        if (textServicesOverflowed_ && textInput_.PendingCount() == 0) {
            // TSF 기록이 넘쳤다. 넘침 '끝'이 문맥 조합(세션이 따라간 범위)을 지웠다. TSF 조합도
            // 끝내고, 그 잠금이 낸 기록(버려진 기록을 전제로 한 위치)은 버린 뒤 거울을 문맥으로
            // 다시 맞춘다(22.13절 넘침).
            textServicesOverflowed_ = false;
            textServices_.TerminateComposition();
            if (TextInputClient* client = textInput_.Active()) {
                (void)textInput_.Cancel(*client);
            }
        }

        if (textServices_.HasDocument()) {
            textServices_.Sync(applied);
            RefreshInputMethodContext();
        } else if (applied) {
            PositionInputMethodWindows();
        }
    }

    // 입력기 종류가 바뀐 뒤 활성 문맥의 길을 바꾼다(22.13절). TSF → IMM: 문서를 뗀다(확정 기록은
    // 표지로). IMM → TSF: IMM 조합을 확정(기록·표지)한 뒤 문서를 붙인다(거울은 그 기록을 적용한 뒤
    // 표지 처리에서 다시 맞춘다).
    void SwitchInputMethodPath() noexcept {
        TextInputClient* client = textInput_.Active();
        if (client == nullptr) {
            return;
        }

        if (textServices_.HasDocument() && !textServices_.IsInputProcessorActive()) {
            textServices_.Detach(true);
        } else if (!textServices_.HasDocument() && textServices_.IsInputProcessorActive() &&
                   client->AllowsInputMethod()) {
            NotifyInputMethod(CPS_COMPLETE);
            (void)textServices_.Attach(*client);
        }

        RefreshInputMethodContext();
    }

    bool HasFocus() const noexcept override {
        return focused_;
    }

    bool IsMinimized() const noexcept override {
        return minimized_ || width_ == 0 || height_ == 0;
    }

    NativeWindowHandle NativeHandle() const noexcept override {
        return {window_, instance_};
    }

    Result<IntVec2> ClientToDesktop(IntVec2 point) const noexcept override {
        POINT p{point.x, point.y};
        if (!::ClientToScreen(window_, &p)) {
            return Result<IntVec2>::Failure(ErrorCode::DependencyFailed);
        }

        return Result<IntVec2>::Success({static_cast<int32>(p.x), static_cast<int32>(p.y)});
    }

    Result<IntRect> WorkAreaAt(IntVec2 clientPoint) const noexcept override {
        POINT p{clientPoint.x, clientPoint.y};
        if (!::ClientToScreen(window_, &p)) {
            return Result<IntRect>::Failure(ErrorCode::DependencyFailed);
        }

        MONITORINFO info{};
        info.cbSize = sizeof(info);
        const HMONITOR monitor = ::MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
        if (monitor == nullptr || !::GetMonitorInfoW(monitor, &info)) {
            return Result<IntRect>::Failure(ErrorCode::DependencyFailed);
        }

        // 전체 화면 창은 작업 표시줄을 덮으므로 모니터 전체가 팝업 영역이다.
        RECT area = fullscreenStyle_ != 0 ? info.rcMonitor : UsableWorkArea(info);
        POINT corners[2] = {{area.left, area.top}, {area.right, area.bottom}};
        // 창이 화면 원점에 있으면 정상 결과도 0이므로 오류 코드로 구분한다.
        ::SetLastError(0);
        if (::MapWindowPoints(nullptr, window_, corners, 2) == 0 && ::GetLastError() != 0) {
            return Result<IntRect>::Failure(ErrorCode::DependencyFailed);
        }

        return Result<IntRect>::Success(
            IntRect{{static_cast<int32>(corners[0].x), static_cast<int32>(corners[0].y)},
                    {static_cast<int32>(corners[1].x), static_cast<int32>(corners[1].y)}});
    }

    Result<IntVec2> DesktopToClient(IntVec2 point) const noexcept override {
        POINT p{point.x, point.y};
        if (!::ScreenToClient(window_, &p)) {
            return Result<IntVec2>::Failure(ErrorCode::DependencyFailed);
        }

        return Result<IntVec2>::Success({static_cast<int32>(p.x), static_cast<int32>(p.y)});
    }

    bool IsAtDesktopPoint(IntVec2 point) const noexcept override {
        const HWND hit = WindowFromPoint({point.x, point.y});
        return hit && GetAncestor(hit, GA_ROOT) == window_;
    }

    void Minimize() noexcept override {
        // 최소화를 허용하지 않는 창은 내리지 않는다(UE HasMinimizeBox).
        if (minimizable_) {
            ShowWindow(window_, SW_MINIMIZE);
        }
    }

    void ToggleMaximize() noexcept override {
        // 크기 고정 창과 최대화를 허용하지 않는 창은 최대화하지 않는다(UE HasMaximizeBox).
        if (resizable_ && maximizable_) {
            ShowWindow(window_, IsZoomed(window_) ? SW_RESTORE : SW_MAXIMIZE);
        }
    }

    bool IsResizable() const noexcept override {
        return resizable_;
    }

    bool IsMinimizable() const noexcept override {
        return minimizable_;
    }

    bool IsMaximizable() const noexcept override {
        return maximizable_;
    }

    Result<void> SetWindowMode(WindowMode mode) noexcept override {
        AssertOwnerThread();
        if (mode == GetWindowMode()) {
            return Result<void>::Success();
        }

        // 창의 자리는 원래 해상도에서 기억하고 되돌린다: 들어갈 때는 테두리를 먼저 없애고, 나올
        // 때는 해상도를 먼저 되돌린다(19.2절).
        RestoreDisplay();
        ownsDisplay_ = false;
        const bool covered = fullscreenStyle_ != 0;
        if ((mode != WindowMode::Windowed) != covered) {
            ToggleBorderlessFullscreen();
        }

        if (mode == WindowMode::Fullscreen) {
            if (auto taken = TakeDisplay(fullscreenSize_); !taken) {
                if (!covered) {
                    ToggleBorderlessFullscreen();
                }

                return taken;
            }

            ownsDisplay_ = true;
        }

        CoverMonitor();
        return Result<void>::Success();
    }

    WindowMode GetWindowMode() const noexcept override {
        if (fullscreenStyle_ == 0) {
            return WindowMode::Windowed;
        }

        return ownsDisplay_ ? WindowMode::Fullscreen : WindowMode::WindowedFullscreen;
    }

    Result<void> SetFullscreenSize(IntVec2 size) noexcept override {
        AssertOwnerThread();
        if (size == fullscreenSize_) {
            return Result<void>::Success();
        }

        if (GetWindowMode() == WindowMode::Fullscreen) {
            if (auto taken = TakeDisplay(size); !taken) {
                return taken;
            }

            CoverMonitor();
        } else if (size != IntVec2() && !SupportsFullscreenSize(size, CurrentMonitor)) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        fullscreenSize_ = size;
        return Result<void>::Success();
    }

    bool SupportsFullscreenSize(IntVec2 size, uint32 index) const noexcept override {
        AssertOwnerThread();
        const MonitorList& monitors = KnownMonitors();
        const uint32 place = index != CurrentMonitor ? index : MonitorIndex();
        if (place >= monitors.count) {
            return false;
        }

        DisplaySizes& sizes = knownSizes_[place];
        if (!sizes.read) {
            ReadDisplaySizes(monitors.items[place].szDevice, sizes);
        }

        for (uint32 known = 0; known < sizes.count; ++known) {
            if (sizes.items[known] == size) {
                return true;
            }
        }

        DEVMODEW mode{};
        return sizes.more && FindDisplayMode(monitors.items[place].szDevice, size, mode);
    }

    uint32 MonitorCount() const noexcept override {
        AssertOwnerThread();
        return math::Max(KnownMonitors().count, 1u);
    }

    uint32 MonitorIndex() const noexcept override {
        AssertOwnerThread();
        MONITORINFOEXW monitor{};
        const MonitorList& monitors = KnownMonitors();
        if (monitors.count == 0) {
            return 0;
        }

        return FindMonitor(monitor) ? math::Min(monitors.Find(monitor.szDevice), monitors.count - 1)
                                    : 0;
    }

    Result<void> MoveToMonitor(uint32 index) noexcept override {
        AssertOwnerThread();
        MonitorList monitors = ListMonitors();
        if (index >= monitors.count) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (index == MonitorIndex()) {
            return Result<void>::Success();
        }

        const bool owned = ownsDisplay_;
        if (owned && fullscreenSize_ != IntVec2() &&
            !SupportsFullscreenSize(fullscreenSize_, index)) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        // 해상도를 되돌리면 옆 모니터의 자리도 바뀌므로 다시 읽는다.
        const MONITORINFOEXW chosen = monitors.items[index];
        RestoreDisplay();
        monitors = ListMonitors();
        const uint32 found = monitors.Find(chosen.szDevice);
        if (found >= monitors.count) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        const MONITORINFOEXW& target = monitors.items[found];
        if (fullscreenStyle_ == 0) {
            MoveWindowed(target);
            return Result<void>::Success();
        }

        const RECT& bounds = target.rcMonitor;
        SetWindowPos(window_, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                     bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
        MovePlacement(target);
        Result<void> taken = Result<void>::Success();
        if (owned) {
            taken = TakeDisplay(fullscreenSize_);
            ownsDisplay_ = static_cast<bool>(taken);
        }

        CoverMonitor();
        return taken;
    }

    // 최대화된 client 사각형에서 자동 숨김 작업 표시줄이 붙은 가장자리를 1 px 남긴다. 창이 화면을
    // 꽉 채우면 OS가 그 작업 표시줄을 불러내지 못한다.
    void LeaveAutoHideTaskbarEdge(RECT& client) const noexcept {
        APPBARDATA query{};
        query.cbSize = sizeof(query);
        if ((SHAppBarMessage(ABM_GETSTATE, &query) & ABS_AUTOHIDE) == 0) {
            return;
        }

        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (!GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &monitor)) {
            return;
        }

        const UINT edges[] = {ABE_LEFT, ABE_TOP, ABE_RIGHT, ABE_BOTTOM};
        for (const UINT edge : edges) {
            APPBARDATA bar{};
            bar.cbSize = sizeof(bar);
            bar.uEdge = edge;
            bar.rc = monitor.rcMonitor;
            if (!SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &bar)) {
                continue;
            }

            switch (edge) {
            case ABE_LEFT:
                client.left += AutoHideTaskbarGap;
                break;
            case ABE_TOP:
                client.top += AutoHideTaskbarGap;
                break;
            case ABE_RIGHT:
                client.right -= AutoHideTaskbarGap;
                break;
            default:
                client.bottom -= AutoHideTaskbarGap;
                break;
            }
        }
    }

    void RequestClose() noexcept override {
        PostMessageW(window_, WM_CLOSE, 0, 0);
    }

    bool IsMaximized() const noexcept override {
        return IsZoomed(window_) != FALSE;
    }

    Result<WindowPlacement> RestoredPlacement() const noexcept override {
        const bool fullscreen = fullscreenStyle_ != 0;
        if (!fullscreen && !IsZoomed(window_) && !IsIconic(window_)) {
            return Window::RestoredPlacement();
        }

        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (fullscreen) {
            placement = windowedPlacement_;
        } else if (!GetWindowPlacement(window_, &placement)) {
            return Result<WindowPlacement>::Failure(ErrorCode::DependencyFailed);
        }

        // rcNormalPosition은 작업 영역 기준이다(도구 창이 아닌 창). 화면 좌표로 바꾼다.
        if (!GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &monitor)) {
            return Result<WindowPlacement>::Failure(ErrorCode::DependencyFailed);
        }

        RECT client = placement.rcNormalPosition;
        OffsetRect(&client, monitor.rcWork.left - monitor.rcMonitor.left,
                   monitor.rcWork.top - monitor.rcMonitor.top);
        if (!customFrame_) {
            RECT frame{};
            const auto style = static_cast<DWORD>(
                fullscreen ? fullscreenStyle_ : GetWindowLongPtrW(window_, GWL_STYLE));
            if (!AdjustWindowRectExForDpi(&frame, style, FALSE, 0, GetDpiForWindow(window_))) {
                return Result<WindowPlacement>::Failure(ErrorCode::DependencyFailed);
            }

            client = {client.left - frame.left, client.top - frame.top, client.right - frame.right,
                      client.bottom - frame.bottom};
        }

        return Result<WindowPlacement>::Success(
            {.desktopPosition = {static_cast<int32>(client.left), static_cast<int32>(client.top)},
             .size = Vec2(static_cast<float>(client.right - client.left),
                          static_cast<float>(client.bottom - client.top)) /
                     DpiScale(),
             .maximized = placement.showCmd == SW_SHOWMAXIMIZED ||
                          (placement.showCmd == SW_SHOWMINIMIZED &&
                           (placement.flags & WPF_RESTORETOMAXIMIZED) != 0)});
    }

    bool IsShown() const noexcept override {
        return IsWindowVisible(window_) != FALSE;
    }

    bool IsActive() const noexcept override {
        return active_;
    }

    WindowFrame Frame() const noexcept override {
        return customFrame_ ? WindowFrame::Custom : WindowFrame::System;
    }

    void SetAccessibilityEnabled(bool enabled) noexcept override {
        AssertOwnerThread();
        accessibility_.SetEnabled(enabled);
    }

    bool IsAccessibilityActive() const noexcept override {
        AssertOwnerThread();
        return accessibility_.IsActive();
    }

    void PublishAccessibility(UniquePtr<AccessibilitySnapshot> snapshot) noexcept override {
        AssertOwnerThread();
        accessibility_.Publish(Move(snapshot));
    }

    Result<void>
    TakeAccessibilityRequests(Array<AccessibilityRequest>& requests) noexcept override {
        AssertOwnerThread();
        return accessibility_.TakeRequests(requests);
    }

    void AnnounceAccessibility(StringView text) noexcept override {
        AssertOwnerThread();
        accessibility_.Announce(text);
    }

    Result<void> SetTitle(StringView text) noexcept override {
        wchar_t title[MaxTitleCharacters];
        if (!ToWide(text, title)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return SetWindowTextW(window_, title) ? Result<void>::Success()
                                              : Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    Result<void> SetClientSize(uint32 width, uint32 height) noexcept override {
        if (width == 0 || height == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 논리 크기를 창 DPI로 바꾸고 OS 테두리 두께를 더한다(직접 그린 창은 client와 같다). DPI는
        // DpiScale()과 같은 값이다: 부르는 쪽이 픽셀을 논리 크기로 바꿀 때 쓴 값이 그것이다.
        const UINT dpi =
            static_cast<UINT>(math::Round(dpiScale_ * static_cast<float>(USER_DEFAULT_SCREEN_DPI)));
        return ResizeClient(ScaleUpForDpi(width, dpi), ScaleUpForDpi(height, dpi), dpi);
    }

    Result<void> SetClientPixels(IntVec2 size) noexcept override {
        if (size.x <= 0 || size.y <= 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ResizeClient(size.x, size.y,
                            static_cast<UINT>(math::Round(
                                dpiScale_ * static_cast<float>(USER_DEFAULT_SCREEN_DPI))));
    }

    // client를 픽셀 크기로 바꾼다. OS 테두리의 두께는 dpi로 정한다.
    Result<void> ResizeClient(LONG width, LONG height, UINT dpi) noexcept {
        RECT scaled = {0, 0, width, height};
        if (!customFrame_) {
            const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_STYLE));
            if (!AdjustWindowRectExForDpi(&scaled, style, FALSE, 0, dpi)) {
                return Result<void>::Failure(ErrorCode::DependencyFailed);
            }
        }

        if (!SetWindowPos(window_, nullptr, 0, 0, scaled.right - scaled.left,
                          scaled.bottom - scaled.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE)) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        // 전체 화면에서 막 돌아온 창은 배율이 돌아올 때 기억한 자리를 다시 쓴다. 새 크기를
        // 기억한다.
        if (placementPending_) {
            (void)GetWindowPlacement(window_, &windowedPlacement_);
        }

        return Result<void>::Success();
    }

    Result<void> SetClientArea(const IntRect& area) noexcept override {
        if (area.max.x <= area.min.x || area.max.y <= area.min.y) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        RECT placed = {area.min.x, area.min.y, area.max.x, area.max.y};
        if (!customFrame_) {
            const UINT windowDpi = GetDpiForWindow(window_);
            const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_STYLE));
            if (!AdjustWindowRectExForDpi(&placed, style, FALSE, 0,
                                          windowDpi != 0 ? windowDpi : USER_DEFAULT_SCREEN_DPI)) {
                return Result<void>::Failure(ErrorCode::DependencyFailed);
            }
        }

        if (!SetWindowPos(window_, nullptr, placed.left, placed.top, placed.right - placed.left,
                          placed.bottom - placed.top, SWP_NOZORDER | SWP_NOACTIVATE)) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        return Result<void>::Success();
    }

    Result<void> CenterOn(const Window& other) noexcept override {
        const HWND target = static_cast<HWND>(other.NativeHandle().window);
        RECT own{};
        if (!target) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!GetWindowRect(window_, &own)) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        // 작업 영역보다 크면 줄인다(내용에 맞춘 모달이 화면을 넘지 않게).
        LONG width = own.right - own.left;
        LONG height = own.bottom - own.top;
        POINT placed{};
        if (!PlaceOverWindow(target, width, height, placed)) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        if (!SetWindowPos(window_, nullptr, placed.x, placed.y, width, height,
                          SWP_NOZORDER | SWP_NOACTIVATE)) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        return Result<void>::Success();
    }

    void ShowAndActivate() noexcept override {
        // 숨긴 채 만든 창을 보이고 앞으로 가져온다. 같은 프로세스의 창(스플래시)이 전경이면 OS가
        // 허용하고, 사용자가 다른 앱으로 옮겼으면 SetForegroundWindow가 실패해 작업 표시줄 단추만
        // 깜빡인다(강제하지 않는다 — Docs/Design/SplashScreen 9.4절).
        // 최소화된 창은 되살린다(모달을 앞으로 가져올 때 — 41.3절).
        ShowWindow(window_, TakeFirstShowCommand(IsIconic(window_) ? SW_RESTORE : SW_SHOW));
        UpdateWindow(window_);
        (void)SetForegroundWindow(window_);
        // 숨은 동안 이미 활성 창이었으면 WM_ACTIVATE가 다시 오지 않는다.
        if (IsInFront()) {
            HandleActivation();
        }
    }

    // 모든 모니터를 감싼 사각형이다(화면 좌표).
    static RECT VirtualScreen() noexcept {
        const int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
        const int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
        return {left, top, left + GetSystemMetrics(SM_CXVIRTUALSCREEN),
                top + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    }

    // 처음 보이는 명령이다: 처음 최대화가 남았으면 SW_SHOWMAXIMIZED로 한 번만 바꾼다
    // (WindowDesc::initiallyMaximized).
    int TakeFirstShowCommand(int command) noexcept {
        if (!showMaximizedPending_) {
            return command;
        }

        showMaximizedPending_ = false;
        return SW_SHOWMAXIMIZED;
    }

    Result<void> DrawAttention(WindowAttention request) noexcept override {
        // UE FWindowsWindow::DrawAttention(WindowsWindow.cpp 1170–1191행)과 같은 플래그다.
        FLASHWINFO info{};
        info.cbSize = sizeof(info);
        info.hwnd = window_;
        switch (request) {
        case WindowAttention::UntilActivated:
            info.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
            break;
        case WindowAttention::Stop:
            info.dwFlags = FLASHW_STOP;
            break;
        default:
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 반환값은 호출 전 활성 상태일 뿐 실패를 뜻하지 않는다.
        (void)FlashWindowEx(&info);
        return Result<void>::Success();
    }

    Result<void> SetInputEnabled(bool enabled) noexcept override {
        // 반환값은 호출 전 꺼짐 상태일 뿐 실패를 뜻하지 않는다(UE FWindowsWindow::Enable).
        (void)EnableWindow(window_, enabled ? TRUE : FALSE);
        return Result<void>::Success();
    }

private:
    // 실패한 OS 호출과 오류를 기억하고 DependencyFailed를 돌려준다(Window::Create가 report로
    // 옮긴다).
    Result<void> Fail(const char* call, DWORD error) noexcept {
        failedCall = call;
        failedError = error;
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    void Push(const input::InputEvent& event) noexcept {
        pending_.Push(event);
    }

    // IMM 메시지를 기록하는지다(활성 문맥이 IME를 받고 TSF 문서로 받지 않을 때 — 22.13절).
    bool RecordsInputMethodMessages() const noexcept {
        return textInput_.AcceptsInputMethod() && !textServices_.HasDocument();
    }

    bool HasInputMethodComposition() noexcept {
        HIMC context = ImmGetContext(window_);
        if (!context) {
            return false;
        }

        const LONG bytes = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0);
        ImmReleaseContext(window_, context);
        return bytes > 0;
    }

    // 기본 조합 창 표시(ISC_SHOWUICOMPOSITIONWINDOW)는 WM_IME_SETCONTEXT 때 정해진다. 문맥 수락이
    // 바뀌면 초점이 있을 때 다시 받는다(19.2절 — 문맥 밖 게임 문자 입력은 OS 조합 창을 쓴다).
    void RefreshInputMethodContext() noexcept {
        const bool accepts = RecordsInputMethodMessages();
        if (accepts == inputMethodAccepted_) {
            return;
        }

        inputMethodAccepted_ = accepts;
        // TSF 문서가 붙은 동안은 다시 받지 않는다 — IMM 문맥 활성이 CUAS 문서로 TSF 초점을 옮길 수
        // 있다. 문서를 뗀 뒤에는 다시 받아 CUAS가 IMM 문맥 문서로 초점을 옮기게 한다(22.13절 —
        // 문맥 밖 게임 문자 입력).
        if (GetFocus() == window_ && !textServices_.HasDocument()) {
            (void)SendMessageW(window_, WM_IME_SETCONTEXT, TRUE, ISC_SHOWUIALL);
        }
    }

    // 활성 문맥이 IME를 허용하면 창 IME 문맥을 잇고, 아니면 뗀다(비밀번호 — UE와 같다). 떼면 IME가
    // 켜지지 않아 확정 문자가 WM_CHAR로만 온다.
    void AssociateInputMethod(bool allow) noexcept {
        if (allow && inputMethodDetached_) {
            (void)ImmAssociateContextEx(window_, nullptr, IACE_DEFAULT);
            inputMethodDetached_ = false;
        } else if (!allow && !inputMethodDetached_) {
            NotifyInputMethod(CPS_CANCEL);
            (void)ImmAssociateContext(window_, nullptr);
            inputMethodDetached_ = true;
        }
    }

    void NotifyInputMethod(DWORD action) noexcept {
        if (HIMC context = ImmGetContext(window_)) {
            (void)ImmNotifyIME(context, NI_COMPOSITIONSTR, action, 0);
            ImmReleaseContext(window_, context);
        }
    }

    // 조합 창·후보 창을 문맥 caret으로 옮긴다. 후보 창은 caret 사각형을 가리지 않게
    // CFS_EXCLUDE로 둔다(UE FWindowsTextInputMethodSystem::UpdateIMMWindowPositions).
    void PositionInputMethodWindows() noexcept {
        TextInputClient* client = textInput_.Active();
        if (!client || !client->AllowsInputMethod()) {
            return;
        }

        uint32 begin = 0;
        uint32 length = 0;
        client->GetSelection(begin, length);
        Box2<float> caret;
        int32 left = 0, top = 0, right = 0, bottom = 0;
        if (!client->GetTextBounds(begin, 0, caret) || !math::TryRoundToInt32(caret.min.x, left) ||
            !math::TryRoundToInt32(caret.min.y, top) ||
            !math::TryRoundToInt32(caret.max.x, right) ||
            !math::TryRoundToInt32(caret.max.y, bottom)) {
            return;
        }

        HIMC context = ImmGetContext(window_);
        if (!context) {
            return;
        }

        ROCKS_ON_SCOPE_EXIT {
            ImmReleaseContext(window_, context);
        };
        // 조합 창은 caret 아래다(UE UpdateIMMWindowPositions — ISC 플래그를 무시하는 IME도 글자를
        // 가리지 않는다).
        COMPOSITIONFORM composition{};
        composition.dwStyle = CFS_POINT;
        composition.ptCurrentPos = {left, bottom};
        (void)ImmSetCompositionWindow(context, &composition);
        CANDIDATEFORM candidates{};
        candidates.dwIndex = 0;
        candidates.dwStyle = CFS_EXCLUDE;
        candidates.ptCurrentPos = {left, bottom};
        candidates.rcArea = {left, top, right, bottom};
        (void)ImmSetCandidateWindow(context, &candidates);
    }

    // IME 문자열을 메시지 시점에 읽어 기록하고 표지를 큐에 넣는다(Docs/Design/UiToolkit 19.2절 —
    // 처리 시점에 읽으면 한 펌프 안의 연속 확정 중 앞의 것을 GCS_RESULTSTR이 덮는다). 한 메시지가
    // 앞 조합을 확정하고 새 조합을 시작할 수 있어 확정을 먼저 기록한다.
    void RecordInputMethod(LPARAM flags) noexcept {
        // 취소다: lParam 0(UE CancelIMMComposition — WindowsTextInputMethodSystem.cpp 1052–1055행).
        if (flags == 0) {
            MarkInputMethod(textInput_.Record(TextInputRecordKind::End, {}, 0));
            return;
        }

        HIMC context = ImmGetContext(window_);
        if (!context) {
            CancelUnreadInputMethod();
            return;
        }

        ROCKS_ON_SCOPE_EXIT {
            ImmReleaseContext(window_, context);
        };
        if ((flags & GCS_RESULTSTR) != 0 &&
            !RecordInputMethodString(context, GCS_RESULTSTR, TextInputRecordKind::Commit, flags)) {
            return;
        }

        if ((flags & (GCS_COMPSTR | GCS_CURSORPOS)) != 0) {
            (void)RecordInputMethodString(context, GCS_COMPSTR, TextInputRecordKind::Composition,
                                          flags);
        }
    }

    // 문자열 하나를 읽어 기록한다. 읽지 못했으면(삼킨 메시지라 기본 처리로 넘길 수 없다) 조합을
    // 취소하고 false다.
    bool RecordInputMethodString(HIMC context, DWORD kind, TextInputRecordKind record,
                                 LPARAM flags) noexcept {
        const LONG bytes = ImmGetCompositionStringW(context, kind, nullptr, 0);
        if (bytes < 0 || bytes % sizeof(wchar_t) != 0) {
            CancelUnreadInputMethod();
            return false;
        }

        const usize units = static_cast<usize>(bytes) / sizeof(wchar_t);
        if (units > MaxTextInputCodeUnits) {
            MarkInputMethod(textInput_.RecordOverflow());
            return false;
        }

        if (units != 0 && ImmGetCompositionStringW(context, kind, inputMethodText_,
                                                   static_cast<DWORD>(bytes)) != bytes) {
            CancelUnreadInputMethod();
            return false;
        }

        if (record == TextInputRecordKind::Composition && units == 0 &&
            (flags & GCS_RESULTSTR) == 0) {
            // 확정 없이 조합 문자열이 비었다 — 취소다(Esc에 '끝'을 보내지 않는 IME가 있다 — UE
            // 1094–1097행).
            MarkInputMethod(textInput_.Record(TextInputRecordKind::End, {}, 0));
            return true;
        }

        // 커서는 플래그가 있을 때만 읽는다(UE 1127–1131행). 기본은 조합 끝이다.
        uint32 cursor = static_cast<uint32>(units);
        if (record == TextInputRecordKind::Composition && (flags & GCS_CURSORPOS) != 0 &&
            (flags & CS_NOMOVECARET) == 0) {
            const LONG position = ImmGetCompositionStringW(context, GCS_CURSORPOS, nullptr, 0);
            if (position >= 0) {
                const uint32 low = static_cast<uint32>(position) & CompositionCursorMask;
                cursor = low < cursor ? low : cursor;
            }
        }

        static_assert(sizeof(wchar_t) == sizeof(char16_t), "IMM strings are UTF-16");
        MarkInputMethod(
            textInput_.Record(record, {reinterpret_cast<const char16_t*>(inputMethodText_), units},
                              record == TextInputRecordKind::Commit ? 0 : cursor));
        return true;
    }

    void CancelUnreadInputMethod() noexcept {
        const auto result = textInput_.RecordOverflow();
        if (result.serial) {
            inputMethodOverflowed_ = true;
            Log::Warning(LogWin64Window,
                         "IME string could not be read; the composition was cancelled");
            PushInputMethodMarker(*result.serial);
        }
    }

    void MarkInputMethod(const TextInputRecordResult& result) noexcept {
        if (result.overflowed) {
            inputMethodOverflowed_ = true;
            Log::Warning(LogWin64Window,
                         "IME records overflowed the window buffer; the composition was cancelled");
        }

        if (result.serial) {
            PushInputMethodMarker(*result.serial);
        }
    }

    // 대기 큐가 차서 표지를 넣지 못하면 번호를 기억했다가 다음 TakeEvents에서 넣는다(19.2절 —
    // 뒤 번호 하나가 앞 기록을 모두 처리한다).
    void PushInputMethodMarker(uint32 serial) noexcept {
        if (!pending_.Push(input::InputEvent::TextInputMethod(serial))) {
            missedMarker_ = serial;
            hasMissedMarker_ = true;
        }
    }

    // 창 객체는 만든 스레드(게임 lane)에서만 쓴다(Docs/Design/UiToolkit 19.2절 스레드 계약).
    void AssertOwnerThread() const noexcept {
#if !ROCKS_BUILD_RELEASE
        ROCKS_ASSERT(ownerThread_ == CurrentThreadId());
#endif
    }

    void Link() noexcept {
        ownerThread_ = CurrentThreadId();
        next_ = threadWindows;
        threadWindows = this;
    }

    void Unlink() noexcept {
        for (Win64Window** link = &threadWindows; *link; link = &(*link)->next_) {
            if (*link == this) {
                *link = next_;
                break;
            }
        }

        next_ = nullptr;
    }

    void PushText(wchar_t unit) noexcept {
        // UTF-16 대리 쌍을 하나의 code point로 합친다.
        const uint32 value = static_cast<uint32>(unit);
        if (value >= 0xD800 && value <= 0xDBFF) {
            highSurrogate_ = value;
            return;
        }

        uint32 codePoint = value;
        if (value >= 0xDC00 && value <= 0xDFFF) {
            if (highSurrogate_ == 0) {
                return;
            }

            codePoint = 0x10000 + ((highSurrogate_ - 0xD800) << 10) + (value - 0xDC00);
        }

        highSurrogate_ = 0;
        // 제어 문자(Backspace·Enter 등)는 키 이벤트로 처리하므로 문자 입력에서 뺀다.
        if (codePoint >= 0x20 && codePoint != 0x7F) {
            Push(input::InputEvent::Text(codePoint));
        }
    }

    // OS가 다른 창에 준 modifier 뗌을 보정한다(23.5a절 — UE CheckForShiftUpEvents를 모든
    // modifier로). Win+. 이모지 패널은 Win 뗌을 가져가고 창 초점은 그대로다.
    void ReconcileModifiers() noexcept {
        const uint8 held = modifiers_.Held();
        if (held == 0) {
            return;
        }

        // 스레드 큐에 키 메시지가 남았으면 진짜 뗌이 순서대로 오게 둔다.
        const bool pending = (HIWORD(GetQueueStatus(QS_KEY)) & QS_KEY) != 0;
        uint8 physical = 0;
        for (uint32 i = 0; i < ModifierLatch::Capacity; ++i) {
            const auto bit = static_cast<uint8>(1u << i);
            if ((held & bit) != 0 &&
                (GetAsyncKeyState(ModifierVirtualKey(ModifierLatch::KeyOf(bit))) &
                 AsyncKeyDownMask) != 0) {
                physical = static_cast<uint8>(physical | bit);
            }
        }

        input::Key released[ModifierLatch::Capacity] = {};
        const uint32 count = modifiers_.Reconcile(pending, physical, released);
        for (uint32 i = 0; i < count; ++i) {
            Log::Info(LogWin64Window,
                      "Releasing {Key}: the system no longer holds it but the window did not "
                      "receive its key-up",
                      input::KeyName(released[i]));
            Push(input::InputEvent::KeyUp(released[i]));
        }
    }

    void MouseButton(input::MouseButton button, bool down, LPARAM position,
                     uint8 clicks = 1) noexcept {
        if (down) {
            ReconcileModifiers();
        }

        float x = static_cast<float>(static_cast<int16>(LOWORD(position)));
        float y = static_cast<float>(static_cast<int16>(HIWORD(position)));
        // 잠금 중 버튼 위치는 잠금 자리다(23.5절 — 커서는 보이지 않고 그 자리에 붙어 있다).
        if (pointerLock_.IsLocked()) {
            x = pointerLock_.AnchorX();
            y = pointerLock_.AnchorY();
        } else {
            pointerLock_.NoteMove(x, y);
        }

        // 버튼을 누른 채 창 밖으로 나가도 놓기 이벤트를 받도록 캡처한다.
        const uint32 bit = 1u << static_cast<uint32>(button);
        if (down) {
            if (!capturedButtons_) {
                SetCapture(window_);
            }

            capturedButtons_ |= bit;
            Push(input::InputEvent::MouseDown(button, x, y, clicks));
        } else {
            capturedButtons_ &= ~bit;
            if (!capturedButtons_ && GetCapture() == window_) {
                ReleaseCapture();
            }

            Push(input::InputEvent::MouseUp(button, x, y));
        }
    }

    input::WindowRegion ClientRegion(LPARAM coordinates) noexcept {
        POINT point{static_cast<short>(LOWORD(coordinates)),
                    static_cast<short>(HIWORD(coordinates))};
        if (ScreenToClient(window_, &point)) {
            return LookupRegion({point.x, point.y}).region;
        }

        return input::WindowRegion::Client;
    }

    struct RegionLookup {
        input::WindowRegion region;
        bool popupOpen;
        bool inputBlocked;
    };

    // 게시한 지도에서 한 점의 영역을 찾는다(잠금 — OS 질의는 다른 스레드에서도 올 수 있다).
    RegionLookup LookupRegion(IntVec2 point) const noexcept {
        LockGuard guard(regionGate_);
        return {regionMap_.Find(point), regionMap_.popupOpen, regionMap_.inputBlocked};
    }

    // 모달이 이 창의 입력을 막고 있는지다(게시한 지도의 표지 — 41.7절 9항).
    bool RegionInputBlocked() const noexcept {
        LockGuard guard(regionGate_);
        return regionMap_.inputBlocked;
    }

    // 데스크톱의 모니터다. OS가 붙인 장치 번호의 순서다(\\.\DISPLAY2가 \\.\DISPLAY10보다 앞).
    struct MonitorList {
        static constexpr uint32 MaxCount = 16;

        // 그 장치의 자리다. 없으면 count다.
        uint32 Find(const wchar_t* device) const noexcept {
            uint32 index = 0;
            while (index < count && CompareStringOrdinal(items[index].szDevice, -1, device, -1,
                                                         TRUE) != CSTR_EQUAL) {
                ++index;
            }

            return index;
        }

        MONITORINFOEXW items[MaxCount];
        uint32 count = 0;
    };

    static bool IsDeviceBefore(const wchar_t* left, const wchar_t* right) noexcept {
        const int leftLength = lstrlenW(left);
        const int rightLength = lstrlenW(right);
        return leftLength != rightLength
                   ? leftLength < rightLength
                   : CompareStringOrdinal(left, -1, right, -1, TRUE) == CSTR_LESS_THAN;
    }

    static BOOL CALLBACK CollectMonitor(HMONITOR handle, HDC, LPRECT, LPARAM context) noexcept {
        auto& list = *reinterpret_cast<MonitorList*>(context);
        MONITORINFOEXW monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetMonitorInfoW(handle, &monitor) == FALSE) {
            return TRUE;
        }

        uint32 place = list.count;
        while (place > 0 && IsDeviceBefore(monitor.szDevice, list.items[place - 1].szDevice)) {
            list.items[place] = list.items[place - 1];
            --place;
        }

        list.items[place] = monitor;
        ++list.count;
        return list.count < MonitorList::MaxCount ? TRUE : FALSE;
    }

    static MonitorList ListMonitors() noexcept {
        MonitorList list;
        (void)EnumDisplayMonitors(nullptr, nullptr, &CollectMonitor,
                                  reinterpret_cast<LPARAM>(&list));
        return list;
    }

    // 모니터 하나의 해상도다. OS에 모드를 하나씩 묻는 데 모니터에 따라 수십 ms가 걸리므로 한 번
    // 읽어 둔다.
    struct DisplaySizes {
        static constexpr uint32 MaxCount = 96;

        IntVec2 items[MaxCount];
        uint32 count = 0;
        bool read = false;
        // 자리가 모자라 다 담지 못했다.
        bool more = false;
    };

    // 물어볼 때 쓰는 모니터 목록이다. 구성이 바뀌면(WM_DISPLAYCHANGE) 다시 읽는다. 해상도를 바꾸는
    // 도중의 코드는 OS에 바로 묻는다(ListMonitors).
    const MonitorList& KnownMonitors() const noexcept {
        if (!monitorsKnown_) {
            knownMonitors_ = ListMonitors();
            for (DisplaySizes& sizes : knownSizes_) {
                sizes = DisplaySizes{};
            }

            monitorsKnown_ = true;
        }

        return knownMonitors_;
    }

    static void ReadDisplaySizes(const wchar_t* device, DisplaySizes& sizes) noexcept {
        sizes.read = true;
        DEVMODEW chosen{};
        if (!ReadChosenMode(device, chosen)) {
            return;
        }

        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        for (DWORD index = 0; EnumDisplaySettingsExW(device, index, &mode, 0) != FALSE; ++index) {
            const IntVec2 size(static_cast<int32>(mode.dmPelsWidth),
                               static_cast<int32>(mode.dmPelsHeight));
            // 같은 해상도의 주사율은 이어서 온다.
            if (mode.dmBitsPerPel != chosen.dmBitsPerPel ||
                (sizes.count > 0 && sizes.items[sizes.count - 1] == size)) {
                continue;
            }

            if (sizes.count == DisplaySizes::MaxCount) {
                sizes.more = true;
                return;
            }

            sizes.items[sizes.count++] = size;
        }
    }

    // 사용자가 정해 둔 표시 모드다. 없으면 지금 모드다.
    static bool ReadChosenMode(const wchar_t* device, DEVMODEW& chosen) noexcept {
        chosen.dmSize = sizeof(chosen);
        return EnumDisplaySettingsExW(device, ENUM_REGISTRY_SETTINGS, &chosen, 0) != FALSE ||
               EnumDisplaySettingsExW(device, ENUM_CURRENT_SETTINGS, &chosen, 0) != FALSE;
    }

    // 보통 창을 모니터의 작업 영역 가운데로 옮긴다. 최대화한 창은 거기서 다시 최대화한다.
    void MoveWindowed(const MONITORINFOEXW& target) noexcept {
        const bool maximized = IsZoomed(window_) != FALSE;
        if (maximized || IsIconic(window_)) {
            ShowWindow(window_, SW_RESTORE);
        }

        placementPending_ = false;
        // 옮기는 동안 배율이 바뀌면 크기도 바뀌므로(WM_DPICHANGED) 한 번 더 가운데에 놓는다.
        for (int32 pass = 0; pass < 2; ++pass) {
            RECT own{};
            if (!GetWindowRect(window_, &own)) {
                break;
            }

            const RECT& work = target.rcWork;
            const LONG left =
                math::Max(work.left, (work.left + work.right - (own.right - own.left)) / 2);
            const LONG top =
                math::Max(work.top, (work.top + work.bottom - (own.bottom - own.top)) / 2);
            SetWindowPos(window_, nullptr, left, top, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }

        if (maximized) {
            ShowWindow(window_, SW_MAXIMIZE);
        }
    }

    // 전체 화면에서 돌아올 자리를 창을 옮긴 모니터의 가운데로 옮긴다. 크기는 그 배율로 바꾼다.
    void MovePlacement(const MONITORINFOEXW& target) noexcept {
        RECT& normal = windowedPlacement_.rcNormalPosition;
        const float ratio = dpiScale_ / placementScale_;
        const LONG width =
            static_cast<LONG>(math::Round(static_cast<float>(normal.right - normal.left) * ratio));
        const LONG height =
            static_cast<LONG>(math::Round(static_cast<float>(normal.bottom - normal.top) * ratio));
        // rcNormalPosition은 작업 영역이 모니터의 왼쪽 위에서 시작한다고 본 좌표다.
        const LONG workWidth = target.rcWork.right - target.rcWork.left;
        const LONG workHeight = target.rcWork.bottom - target.rcWork.top;
        normal.left = target.rcMonitor.left + math::Max<LONG>(0, (workWidth - width) / 2);
        normal.top = target.rcMonitor.top + math::Max<LONG>(0, (workHeight - height) / 2);
        normal.right = normal.left + width;
        normal.bottom = normal.top + height;
        placementScale_ = dpiScale_;
        placementPending_ = false;
    }

    static DisplayMode ToDisplayMode(const DEVMODEW& mode) noexcept {
        return {{static_cast<int32>(mode.dmPelsWidth), static_cast<int32>(mode.dmPelsHeight)},
                static_cast<uint32>(mode.dmBitsPerPel),
                static_cast<uint32>(mode.dmDisplayFrequency)};
    }

    // 창의 모니터다. 해상도를 바꾼 동안은 바꾼 모니터다: 해상도가 줄면 창의 옛 사각형이 옆 모니터에
    // 더 많이 걸쳐, 창의 자리로 찾으면 엉뚱한 모니터를 덮는다.
    bool FindMonitor(MONITORINFOEXW& monitor) const noexcept {
        if (changedDisplay_[0] != L'\0') {
            const MonitorList monitors = ListMonitors();
            const uint32 changed = monitors.Find(changedDisplay_);
            if (changed < monitors.count) {
                monitor = monitors.items[changed];
                return true;
            }
        }

        monitor.cbSize = sizeof(monitor);
        return GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &monitor) !=
               FALSE;
    }

    // 모니터가 가진 해상도 size의 표시 모드다. 주사율은 사용자가 정해 둔 값이 있으면 그것, 없으면
    // 가장 높은 값이다. 지금 값은 이 창이 낮춘 것일 수 있어 보지 않는다.
    static bool FindDisplayMode(const wchar_t* device, IntVec2 size, DEVMODEW& found) noexcept {
        DEVMODEW chosen{};
        if (!ReadChosenMode(device, chosen)) {
            return false;
        }

        bool any = false;
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        for (DWORD index = 0; EnumDisplaySettingsExW(device, index, &mode, 0) != FALSE; ++index) {
            if (static_cast<int32>(mode.dmPelsWidth) != size.x ||
                static_cast<int32>(mode.dmPelsHeight) != size.y ||
                mode.dmBitsPerPel != chosen.dmBitsPerPel) {
                continue;
            }

            const bool same = mode.dmDisplayFrequency == chosen.dmDisplayFrequency;
            if (!any || same || mode.dmDisplayFrequency > found.dmDisplayFrequency) {
                found = mode;
                any = true;
            }

            if (same) {
                break;
            }
        }

        return any;
    }

    // 이 프로세스가 앞에 있고 창이 보이는지다.
    bool IsInFront() const noexcept {
        DWORD process = 0;
        const HWND front = GetForegroundWindow();
        return front != nullptr && IsWindowVisible(window_) != FALSE &&
               GetWindowThreadProcessId(front, &process) != 0 && process == GetCurrentProcessId();
    }

    // Fullscreen의 해상도를 잡는다. 아직 앞에 나오지 않은 창(숨긴 채 만든 창)은 쓸 수 있는
    // 해상도인지만 보고, 앞에 나올 때 바꾼다(HandleActivation): 사용자가 다른 일을 하는 동안
    // 모니터를 바꾸지 않는다.
    Result<void> TakeDisplay(IntVec2 size) noexcept {
        if (size == IntVec2() || IsInFront()) {
            return ChangeDisplay(size);
        }

        return SupportsFullscreenSize(size, CurrentMonitor)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 창이 놓인 모니터의 해상도를 바꾼다. (0, 0)은 원래 해상도다. 프로세스가 죽으면 OS가 되돌린다.
    Result<void> ChangeDisplay(IntVec2 size) noexcept {
        if (size == IntVec2()) {
            RestoreDisplay();
            return Result<void>::Success();
        }

        MONITORINFOEXW monitor{};
        DEVMODEW mode{};
        if (!FindMonitor(monitor)) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        if (!FindDisplayMode(monitor.szDevice, size, mode)) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        // 사용자가 정해 둔 해상도면 이 창이 바꾼 것부터 되돌린다. 되돌린 것도 모니터를 바꾼 것이다.
        DEVMODEW chosen{};
        (void)ReadChosenMode(monitor.szDevice, chosen);
        if (changedDisplay_[0] != L'\0' &&
            IsSameDisplaySize(ToDisplayMode(mode), ToDisplayMode(chosen))) {
            RestoreDisplay();
            displayFocus_.NoteChanged(MonotonicNanoseconds());
        }

        // 이미 그 모드면 바꾸지 않는다. 같은 모드로 바꾸라고 하면 화면은 그대로인데 렌더 lane이
        // 전체 화면을 벗어날 때까지 멈추는 컴퓨터가 있다(RTX 3070 Ti — Troubleshooting 6.10).
        DEVMODEW now{};
        now.dmSize = sizeof(now);
        if (EnumDisplaySettingsExW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &now, 0) != FALSE &&
            IsDisplayReady(ToDisplayMode(mode), ToDisplayMode(now), ToDisplayMode(chosen))) {
            displayTaken_ = true;
            Log::Info(LogPlatformWindow, "The monitor already runs at {Width}x{Height}, {Rate} Hz",
                      size.x, size.y, static_cast<uint32>(now.dmDisplayFrequency));
            return Result<void>::Success();
        }

        mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;
        // 바꾸는 동안 OS가 창 프로시저를 부른다. 그 안에서 다시 바꾸지 않는다.
        changingDisplay_ = true;
        const LONG changed =
            ChangeDisplaySettingsExW(monitor.szDevice, &mode, nullptr, CDS_FULLSCREEN, nullptr);
        changingDisplay_ = false;
        displayFocus_.NoteChanged(MonotonicNanoseconds());
        if (changed != DISP_CHANGE_SUCCESSFUL) {
            Log::Warning(LogPlatformWindow,
                         "The monitor could not change to {Width}x{Height} (result {Result})",
                         size.x, size.y, static_cast<int32>(changed));
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        static_assert(sizeof(changedDisplay_) == sizeof(monitor.szDevice));
        MemoryCopy(changedDisplay_, monitor.szDevice, sizeof(changedDisplay_));
        displayTaken_ = true;
        Log::Info(LogPlatformWindow, "The monitor changed to {Width}x{Height} at {Rate} Hz", size.x,
                  size.y, static_cast<uint32>(mode.dmDisplayFrequency));
        return Result<void>::Success();
    }

    // 바꾼 해상도를 사용자가 정해 둔 값으로 되돌린다. 바꾸지 않았으면 아무것도 하지 않는다.
    void RestoreDisplay() noexcept {
        displayTaken_ = false;
        if (changedDisplay_[0] == L'\0') {
            return;
        }

        changingDisplay_ = true;
        (void)ChangeDisplaySettingsExW(changedDisplay_, nullptr, nullptr, 0, nullptr);
        changingDisplay_ = false;
        changedDisplay_[0] = L'\0';
        Log::Info(LogPlatformWindow, "The monitor returned to its own resolution");
    }

    // 전체 화면 창을 지금 모니터 크기에 맞춘다. 내려진 창은 올라올 때 맞춘다(WM_SIZE).
    void CoverMonitor() noexcept {
        MONITORINFOEXW monitor{};
        RECT now{};
        if (fullscreenStyle_ == 0 || IsIconic(window_) || !FindMonitor(monitor) ||
            !GetWindowRect(window_, &now) || EqualRect(&now, &monitor.rcMonitor)) {
            return;
        }

        const RECT& bounds = monitor.rcMonitor;
        SetWindowPos(window_, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                     bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    // Fullscreen 창이 앞에 나오면 모니터를 고른 해상도로 바꾼다. 바꾸지 못하면 테두리 없는 창으로
    // 남는다(GetWindowMode가 알린다 — 다시 고를 수 있다).
    void HandleActivation() noexcept {
        if (GetWindowMode() != WindowMode::Fullscreen || fullscreenSize_ == IntVec2() ||
            displayTaken_ || changingDisplay_) {
            return;
        }

        if (!ChangeDisplay(fullscreenSize_)) {
            ownsDisplay_ = false;
        }

        CoverMonitor();
    }

    // Fullscreen 모드에서 앱을 떠나면 모니터를 돌려주고 창을 내린다. 다른 창을 앞으로 밀지 않는다.
    // 떠났는지는 메시지를 모두 처리한 뒤 앞에 있는 창으로 정한다(DisplayFocus).
    void SettleDisplay() noexcept {
        if (!ownsDisplay_) {
            return;
        }

        const Win64FrontWindow front = Win64FrontWindow::Current();
        // 해상도를 바꾸는 동안 놓친 활성화다. 창이 이미 앞에 있으면 WM_ACTIVATE가 다시 오지 않는다.
        if (front.window == window_ && !IsIconic(window_)) {
            HandleActivation();
        }

        if (!displayFocus_.HasLeft()) {
            return;
        }

        DisplayFocus::Front place = DisplayFocus::Front::Nobody;
        if (front.process == GetCurrentProcessId()) {
            place = DisplayFocus::Front::Ours;
        } else if (front.process != 0 && !front.IsTransition()) {
            place = front.IsSeen() ? DisplayFocus::Front::Other : DisplayFocus::Front::Hidden;
        }

        switch (displayFocus_.Settle(place, MonotonicNanoseconds())) {
        case DisplayFocus::Action::None:
            break;
        case DisplayFocus::Action::Reclaim:
            front.Report("The full screen window comes back to the front");
            (void)SetForegroundWindow(window_);
            break;
        case DisplayFocus::Action::Leave:
            // 바꾸지 않은 모니터는 돌려줄 것이 없다. 창은 뒤에 남는다.
            if (changedDisplay_[0] == L'\0') {
                break;
            }

            front.Report("The full screen window is minimized for another program");
            RestoreDisplay();
            ShowWindow(window_, SW_SHOWMINNOACTIVE);
            break;
        }
    }

    void ToggleBorderlessFullscreen() noexcept {
        if (fullscreenStyle_) {
            // 표지를 먼저 지운다 — 아래 SWP_FRAMECHANGED의 WM_NCCALCSIZE가 직접 그린 창 규칙(OS
            // 테두리 없음)을 따라야 한다.
            const LONG_PTR windowedStyle = fullscreenStyle_;
            fullscreenStyle_ = 0;
            // 해상도를 바꾸며 배율도 바뀌었으면 되돌아가는 배율의 WM_DPICHANGED가 뒤에 온다.
            placementPending_ = dpiScale_ != placementScale_;
            SetWindowLongPtrW(window_, GWL_STYLE, windowedStyle);
            SetWindowPlacement(window_, &windowedPlacement_);
            SetWindowPos(window_, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
            return;
        }

        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        windowedPlacement_.length = sizeof(windowedPlacement_);
        if (!GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &monitor) ||
            !GetWindowPlacement(window_, &windowedPlacement_)) {
            return;
        }

        placementScale_ = dpiScale_;
        placementPending_ = false;
        fullscreenStyle_ = GetWindowLongPtrW(window_, GWL_STYLE);
        SetWindowLongPtrW(window_, GWL_STYLE,
                          (fullscreenStyle_ & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW)) |
                              WS_POPUP);
        const RECT bounds = monitor.rcMonitor;
        SetWindowPos(window_, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                     bounds.bottom - bounds.top,
                     SWP_NOZORDER | SWP_FRAMECHANGED |
                         (IsWindowVisible(window_) != FALSE ? 0u : SWP_NOACTIVATE));
    }

    WindowZone HitZone(IntVec2 clientPoint) const noexcept override {
        const RegionLookup lookup = LookupRegion(clientPoint);
        const input::WindowRegion region = lookup.region;
        // 모달이 입력을 막는 동안은 모든 점이 Client다: 끌기·크기 조절·창 단추가 시작되지 않고
        // 누름은 막힌 입력 처리(모달을 앞으로)로 간다(UE WindowsApplication.cpp 2844–2853행).
        if (lookup.inputBlocked) {
            return WindowZone::Client;
        }

        // OS 테두리 창은 UI 영역만 본다: client·팝업 말고는 끌기 영역이다.
        if (!customFrame_) {
            return region == input::WindowRegion::Client || region == input::WindowRegion::Popup
                       ? WindowZone::Client
                       : WindowZone::Caption;
        }

        // 팝업 위 지점은 크기 조절 가장자리보다 앞선다.
        if (region == input::WindowRegion::Popup) {
            return WindowZone::Client;
        }

        // 열린 팝업(메뉴)이 있으면 크기 조절 가장자리를 끈다(UE AnyMenusVisible — 19.2절).
        RECT client{};
        if (resizable_ && !IsZoomed(window_) && !fullscreenStyle_ && !lookup.popupOpen &&
            GetClientRect(window_, &client)) {
            const UINT dpi = EffectiveDpi(GetDpiForWindow(window_));
            const int border = MulDiv(CustomFrameResizeBorder, dpi, USER_DEFAULT_SCREEN_DPI);
            const int corner =
                border + MulDiv(CustomFrameCornerExtension, dpi, USER_DEFAULT_SCREEN_DPI);
            const int x = clientPoint.x;
            const int y = clientPoint.y;
            const bool left = x < client.left + border;
            const bool right = x >= client.right - border;
            const bool top = y < client.top + border;
            const bool bottom = y >= client.bottom - border;
            // 한 축이 가장자리 안이면 다른 축은 모서리 폭(두께 + 확장)까지 모서리로 본다.
            const bool nearLeft = x < client.left + corner;
            const bool nearRight = x >= client.right - corner;
            const bool nearTop = y < client.top + corner;
            const bool nearBottom = y >= client.bottom - corner;
            if ((top && nearLeft) || (left && nearTop)) {
                return WindowZone::TopLeftBorder;
            }

            if ((top && nearRight) || (right && nearTop)) {
                return WindowZone::TopRightBorder;
            }

            if ((bottom && nearLeft) || (left && nearBottom)) {
                return WindowZone::BottomLeftBorder;
            }

            if ((bottom && nearRight) || (right && nearBottom)) {
                return WindowZone::BottomRightBorder;
            }

            if (left) {
                return WindowZone::LeftBorder;
            }

            if (right) {
                return WindowZone::RightBorder;
            }

            if (top) {
                return WindowZone::TopBorder;
            }

            if (bottom) {
                return WindowZone::BottomBorder;
            }
        }

        switch (region) {
        case input::WindowRegion::Caption:
            return WindowZone::Caption;
        case input::WindowRegion::MinimizeButton:
            return WindowZone::MinimizeButton;
        case input::WindowRegion::MaximizeButton:
            return WindowZone::MaximizeButton;
        case input::WindowRegion::CloseButton:
            return WindowZone::CloseButton;
        case input::WindowRegion::SystemMenu:
            return WindowZone::SystemMenu;
        default:
            return WindowZone::Client;
        }
    }

    // 직접 그린 창의 비클라이언트 판정이다. 최대화 버튼만 HTMAXBUTTON(Win11 스냅 레이아웃은 그
    // hover에만 뜬다 — 크기 고정 창은 최대화가 없어 HTCLIENT)이고, 최소화·닫기는 HTCLIENT로 두어
    // UI 버튼이 평소 입력으로 처리한다(Docs/Design/UiToolkit 9.1절 UW7b).
    LRESULT CustomHitTest(LPARAM coordinates) const noexcept {
        POINT point{static_cast<short>(LOWORD(coordinates)),
                    static_cast<short>(HIWORD(coordinates))};
        if (!ScreenToClient(window_, &point)) {
            return HTNOWHERE;
        }

        switch (HitZone({point.x, point.y})) {
        case WindowZone::Caption:
            return HTCAPTION;
        case WindowZone::TopLeftBorder:
            return HTTOPLEFT;
        case WindowZone::TopBorder:
            return HTTOP;
        case WindowZone::TopRightBorder:
            return HTTOPRIGHT;
        case WindowZone::LeftBorder:
            return HTLEFT;
        case WindowZone::RightBorder:
            return HTRIGHT;
        case WindowZone::BottomLeftBorder:
            return HTBOTTOMLEFT;
        case WindowZone::BottomBorder:
            return HTBOTTOM;
        case WindowZone::BottomRightBorder:
            return HTBOTTOMRIGHT;
        case WindowZone::MaximizeButton:
            return resizable_ && maximizable_ ? HTMAXBUTTON : HTCLIENT;
        case WindowZone::SystemMenu:
            return HTSYSMENU;
        default:
            return HTCLIENT;
        }
    }

    // 커서가 아직 이 창 위에 있는지다(클라이언트↔비클라이언트로 옮길 때 오는 leave를 거른다).
    bool CursorStillInside() const noexcept {
        POINT cursor{};
        return GetCursorPos(&cursor) && WindowFromPoint(cursor) == window_;
    }

    void PushMouseLeave() noexcept {
        input::InputEvent leave;
        leave.type = input::InputEventType::MouseLeave;
        Push(leave);
    }

    void PushNonClientPressed() noexcept {
        input::InputEvent pressed;
        pressed.type = input::InputEventType::NonClientPressed;
        Push(pressed);
    }

    // 최대화 버튼 위 비클라이언트 마우스 메시지를 클라이언트 입력으로 바꾼다(UI 버튼의 올림·눌림).
    // 눌린 뒤에는 캡처가 클라이언트 메시지로 이어진다.
    LPARAM ScreenToClientParam(LPARAM coordinates) const noexcept {
        POINT point{static_cast<short>(LOWORD(coordinates)),
                    static_cast<short>(HIWORD(coordinates))};
        (void)ScreenToClient(window_, &point);
        return MAKELPARAM(static_cast<WORD>(static_cast<short>(point.x)),
                          static_cast<WORD>(static_cast<short>(point.y)));
    }

    // 논리 픽셀로 받은 가장 작은 client 크기를 지금 DPI의 창 크기로 넣는다. 정하지 않은 축은
    // 그대로다.
    void ApplyMinimumSize(MINMAXINFO& info) const noexcept {
        if (window_ == nullptr || fullscreenStyle_ || (minimumWidth_ == 0 && minimumHeight_ == 0)) {
            return;
        }

        const UINT dpi = EffectiveDpi(GetDpiForWindow(window_));
        RECT frame = {0, 0, MulDiv(static_cast<int>(minimumWidth_), dpi, USER_DEFAULT_SCREEN_DPI),
                      MulDiv(static_cast<int>(minimumHeight_), dpi, USER_DEFAULT_SCREEN_DPI)};
        if (!customFrame_) {
            AdjustWindowRectExForDpi(
                &frame, static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_STYLE)), FALSE, 0, dpi);
        }

        if (minimumWidth_ != 0) {
            info.ptMinTrackSize.x = frame.right - frame.left;
        }

        if (minimumHeight_ != 0) {
            info.ptMinTrackSize.y = frame.bottom - frame.top;
        }
    }

    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam) noexcept {
        switch (message) {
        case WM_DROPFILES:
            HandleOsFileDrop(reinterpret_cast<HDROP>(wParam));
            return 0;
        case WM_GETOBJECT: {
            LRESULT answer = 0;
            return accessibility_.HandleGetObject(wParam, lParam, answer)
                       ? answer
                       : DefWindowProcW(window_, message, wParam, lParam);
        }
        case WM_GETMINMAXINFO:
            // OS가 정한 최대화 크기는 그대로 두고 가장 작은 크기만 바꾼다(UE
            // WindowsApplication.cpp WM_GETMINMAXINFO).
            ApplyMinimumSize(*reinterpret_cast<MINMAXINFO*>(lParam));
            break;
        case WM_NCCALCSIZE:
            // 직접 그린 창은 창 전체가 client다. 최대화 중에는 OS가 화면 밖으로 내미는 테두리
            // 두께만큼 안으로 들인다(UE WindowsApplication.cpp 2490–2520행).
            if (customFrame_ && wParam && !fullscreenStyle_) {
                if (IsZoomed(window_)) {
                    WINDOWINFO info{};
                    info.cbSize = sizeof(info);
                    if (GetWindowInfo(window_, &info)) {
                        auto* rects = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                        const LONG inset = static_cast<LONG>(info.cxWindowBorders);
                        rects->rgrc[0].left += inset;
                        rects->rgrc[0].top += inset;
                        rects->rgrc[0].right -= inset;
                        rects->rgrc[0].bottom -= inset;
                        LeaveAutoHideTaskbarEdge(rects->rgrc[0]);
                        rects->rgrc[1] = rects->rgrc[0];
                        return WVR_VALIDRECTS;
                    }
                }

                return 0;
            }
            break;
        case WM_NCACTIVATE:
            active_ = wParam != FALSE;
            repaint_ = true;
            // 직접 그린 창은 OS가 옛 비클라이언트 틀을 다시 그리지 않게 한다.
            if (customFrame_) {
                return DefWindowProcW(window_, message, wParam, -1);
            }
            break;
        case WM_NCMOUSEMOVE:
            // 직접 그린 창은 비클라이언트(제목·가장자리) 이동도 UI에 보낸다 — 최대화 버튼에서 제목
            // 빈 곳으로 옮기면 올림이 풀려야 한다(UE WindowsApplication.cpp 3527행). 기본 처리는
            // 최대화 버튼만 막는다(OS 버튼 추적 대신 UI 버튼).
            if (customFrame_) {
                if (!trackingNonClient_) {
                    TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT), TME_LEAVE | TME_NONCLIENT,
                                             window_, 0};
                    trackingNonClient_ = TrackMouseEvent(&tracking) != FALSE;
                }

                const LPARAM local = ScreenToClientParam(lParam);
                Push(input::InputEvent::MouseMove(
                    static_cast<float>(static_cast<int16>(LOWORD(local))),
                    static_cast<float>(static_cast<int16>(HIWORD(local)))));
                if (wParam == HTMAXBUTTON) {
                    return 0;
                }
            }
            break;
        case WM_NCMOUSELEAVE:
            if (customFrame_) {
                trackingNonClient_ = false;
                // 클라이언트로 옮겨 간 것이면 버린다(뒤따르는 이동이 올림을 다시 정한다).
                if (!CursorStillInside()) {
                    PushMouseLeave();
                }

                return 0;
            }
            break;
        case WM_NCLBUTTONDOWN:
            if (customFrame_ && wParam == HTMAXBUTTON) {
                MouseButton(input::MouseButton::Left, true, ScreenToClientParam(lParam));
                return 0;
            }

            // 제목·가장자리 누름은 열린 메뉴·툴팁을 닫는다(기본 처리로 창 옮기기·크기 조절은
            // 이어진다).
            PushNonClientPressed();
            // 전체 화면 창은 제목을 끌어도 움직이지 않는다(모니터를 덮은 채로 — VS Code·Edge F11).
            // 전체 화면에서 UI 제목 줄은 Client로 답하고 두 번 누르기를 위젯이 받는다(19.2절).
            if (fullscreenStyle_ && wParam == HTCAPTION) {
                return 0;
            }
            break;
        case WM_NCRBUTTONDOWN:
            PushNonClientPressed();
            break;
        case WM_NCLBUTTONUP:
            if (customFrame_ && wParam == HTMAXBUTTON) {
                MouseButton(input::MouseButton::Left, false, ScreenToClientParam(lParam));
                return 0;
            }
            break;
        case WM_DPICHANGED: {
            // 배율을 먼저 바꾸고 OS가 제안한 사각형으로 옮긴다(UE ProcessDeferredMessage — 이동
            // modal 루프 안이어도 그 WM_SIZE의 live resize가 새 배율로 그린다, 19.2절).
            dpiScale_ = static_cast<float>(EffectiveDpi(LOWORD(wParam))) /
                        static_cast<float>(USER_DEFAULT_SCREEN_DPI);
            dpiChanged_ = true;
            // 등록한 그림 커서를 새 DPI 크기로 다시 고른다(25.2절).
            for (CustomCursor& custom : customCursors_) {
                (void)RebuildCustomCursor(custom);
            }

            if (FindCustomCursor(cursorShape_) != nullptr) {
                const input::MouseCursor shape = cursorShape_;
                cursorShape_ = input::MouseCursor::Arrow;
                SetMouseCursor(shape);
            }

            // 전체 화면 창은 제안과 상관없이 모니터를 덮는다.
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            if (fullscreenStyle_ != 0) {
                CoverMonitor();
            } else if (placementPending_ && dpiScale_ == placementScale_) {
                // 전체 화면에서 막 돌아온 창이다. 기억한 자리는 이 배율의 것이라 제안한 사각형(다른
                // 배율에서 늘리거나 줄인 것) 대신 그대로 쓴다.
                placementPending_ = false;
                SetWindowPlacement(window_, &windowedPlacement_);
            } else if (suggested != nullptr) {
                SetWindowPos(window_, nullptr, suggested->left, suggested->top,
                             suggested->right - suggested->left, suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }

            return 0;
        }
        case WM_NCHITTEST: {
            if (customFrame_ && !fullscreenStyle_) {
                return CustomHitTest(lParam);
            }

            // OS 테두리 창도 모달 동안 제목·가장자리·창 단추를 Client로 답한다(41.7절 9항 — UE는
            // 직접 그린 창만 막는다). 창 밖 점(HTNOWHERE 등)은 OS 답 그대로다.
            const auto frame = DefWindowProcW(window_, message, wParam, lParam);
            if (RegionInputBlocked() && frame != HTNOWHERE && frame != HTERROR &&
                frame != HTTRANSPARENT) {
                return HTCLIENT;
            }

            const input::WindowRegion region =
                frame == HTCLIENT ? ClientRegion(lParam) : input::WindowRegion::Client;
            if (region == input::WindowRegion::Caption) {
                return HTCAPTION;
            }

            return frame;
        }
        case WM_NCLBUTTONDBLCLK:
            // 최대화 버튼의 빠른 두 번 누름은 두 번째 누름으로 보낸다(UI 버튼이 처리).
            if (customFrame_ && wParam == HTMAXBUTTON) {
                MouseButton(input::MouseButton::Left, true, ScreenToClientParam(lParam));
                return 0;
            }

            break;
        case WM_SETCURSOR:
            if (reinterpret_cast<HWND>(wParam) == window_ && LOWORD(lParam) == HTCLIENT &&
                (cursor_ || CursorHidden())) {
                SetCursor(CursorHidden() ? nullptr : cursor_);
                return TRUE;
            }
            break;
        case WM_MOVE:
            // 잠근 영역은 화면 좌표라 창을 옮기면 다시 잡는다.
            ApplyMouseClip();
            break;
        case WM_CLOSE:
            closeRequested_ = true;
            return 0;
        case WM_PAINT:
            repaint_ = true;
            break;
        case WM_ENTERSIZEMOVE:
            sizeMoveLoop_ = true;
            placementPending_ = false;
            PushNonClientPressed();
            return 0;
        case WM_EXITSIZEMOVE:
            sizeMoveLoop_ = false;
            return 0;
        case WM_SIZE:
            repaint_ = true;
            minimized_ = wParam == SIZE_MINIMIZED;
            width_ = LOWORD(lParam);
            height_ = HIWORD(lParam);
            resized_ = true;
            // 내려져 있던 전체 화면 창은 그동안 모니터가 바뀌었을 수 있다.
            if (!minimized_) {
                CoverMonitor();
            }

            ApplyMouseClip();
            // modal 루프 안에서는 호스트 루프가 멈춰 있으므로 여기서 바로 그리게 한다(UW7a).
            if (sizeMoveLoop_ && !minimized_ && !liveResizing_ && liveResize_.IsBound()) {
                liveResizing_ = true;
                liveResize_.Execute();
                liveResizing_ = false;
            }

            return 0;
        case WM_DISPLAYCHANGE:
            monitorsKnown_ = false;
            // 바꾸지 않고 쓰던 모니터를 다른 프로그램이 바꿨을 수 있다. 펌프 끝에서 다시 본다.
            if (!changingDisplay_ && changedDisplay_[0] == L'\0') {
                displayTaken_ = false;
            }

            CoverMonitor();
            break;
        case WM_ACTIVATE:
            // 같은 앱의 다른 창(스플래시)에서 넘어오면 WM_ACTIVATEAPP이 오지 않는다.
            if (LOWORD(wParam) != WA_INACTIVE) {
                HandleActivation();
            }

            break;
        case WM_ACTIVATEAPP:
            if (wParam == FALSE) {
                displayFocus_.NoteLeft();
                // 바꾸지 않고 쓰던 모니터는 떠난 사이에 달라질 수 있다. 돌아오면 다시 본다.
                displayTaken_ = displayTaken_ && changedDisplay_[0] != L'\0';
            }

            // 앱의 모든 창에 온다. 같은 상태는 큐가 거른다.
            PostAppLifecycleEvent(wParam != FALSE ? AppLifecycleEvent::Activated
                                                  : AppLifecycleEvent::Deactivated);
            return 0;
        case WM_SETFOCUS:
            focused_ = true;
            ApplyMouseClip();
            return 0;
        case WM_KILLFOCUS: {
            focused_ = false;
            // 초점이 없는 창이 커서를 가두지 않는다(다른 창·OS를 쓸 수 있게). 끄는 동안의 잠금도
            // 푼다(UI는 FocusLost로 capture를 푼다 — 23.5절).
            ReleaseMouseClip();
            UnlockPointer();
            // FocusLost가 입력 상태 전체를 되돌린다 — 적힌 modifier도 비운다(23.5a절).
            modifiers_.Clear();
            capturedButtons_ = 0;
            if (GetCapture() == window_) {
                ReleaseCapture();
            }

            // 닿아 있던 손가락은 FocusLost가 InputState에서 취소로 끝낸다. 배정기도 같이 비운다.
            uint8 ended[input::MaxTouches];
            (void)touches_.ReleaseAll(ended);
            Push(input::InputEvent::FocusLost());
            return 0;
        }
        case WM_CAPTURECHANGED:
            // 다른 창·시스템이 버튼을 누른 채인 capture를 가져갔다. 뗌이 오지 않으므로 취소를
            // 보낸다 (UE OnMouseCaptureLost — 클릭으로 처리하지 않는다). 마지막 버튼을 놓아 스스로
            // 해제할 때는 이미 0이라 보내지 않는다.
            if (capturedButtons_ != 0) {
                capturedButtons_ = 0;
                Push(input::InputEvent::CaptureLost());
            }

            return 0;
        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
        case WM_POINTERCAPTURECHANGED:
            // 터치·펜은 처리하고 DefWindowProc에 넘기지 않는다. 그러면 OS가 마우스 메시지를 따로
            // 만들지 않는다(UE 기본 — Docs/Design/TouchInput.ko.md 4.1절). 마우스 포인터는 아래로
            // 넘겨 WM_MOUSE*가 그대로 온다.
            if (HandlePointer(message, wParam)) {
                return 0;
            }

            break;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            ReconcileModifiers();
            const Key key = KeyFromMessage(lParam);
            const bool repeat = ((lParam >> 30) & 1) != 0;
            if (key != Key::None) {
                modifiers_.NoteDown(key);
                Push(input::InputEvent::KeyDown(key, repeat));
            }

            // Alt+F4 같은 시스템 키 동작은 OS 기본 처리로 넘긴다.
            break;
        }
        case WM_SYSCOMMAND:
            // F10·Alt·Alt+글자는 OS 메뉴 모드(SC_KEYMENU)로 가지 않는다 — UI 메뉴 막대 가속키가
            // 받고, 메뉴 없는 창의 경고음도 없다(UE도 처리한 WM_SYSKEYDOWN에 0). Alt+Space(lParam '
            // ')는 시스템 메뉴를 그대로 연다.
            if ((wParam & SysCommandMask) == SC_KEYMENU && lParam != SystemMenuKey) {
                return 0;
            }
            break;
        case WM_KEYUP:
        case WM_SYSKEYUP: {
            // 이 메시지의 키를 먼저 지운 뒤 나머지를 보정한다 — 메시지가 이미 큐에서 빠져 이 키는
            // 비동기 상태도 뗌이라, 먼저 보정하면 정상 뗌을 놓친 뗌으로 잘못 본다.
            const Key key = KeyFromMessage(lParam);
            // 보정 뒤 늦게 온 뗌·창 밖에서 누른 modifier의 뗌은 버린다(23.5a절).
            if (key != Key::None && modifiers_.NoteUp(key)) {
                Push(input::InputEvent::KeyUp(key));
            }

            ReconcileModifiers();
            break;
        }

        // IME(Docs/Design/UiToolkit 19.2절). 활성 문맥이 IME를 받으면 조합을 UI가 그린다: 기본 조합
        // 창을 숨기고, 조합 메시지를 DefWindowProc에 넘기지 않아 확정이 WM_IME_CHAR → WM_CHAR로 두
        // 번 오지 않는다(UE WindowsTextInputMethodSystem). 문맥이 없으면 기본 처리 → WM_CHAR →
        // Text다.
        case WM_IME_SETCONTEXT:
            if (RecordsInputMethodMessages()) {
                lParam &= ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW);
            }
            break;
        case WM_IME_REQUEST:
            // 진단(문서 질의 — 재변환·한자 변환이 묻는다). 기본 처리다(UE와 같다).
            Log::Trace(LogWin64Window, "IMM request {Request}", static_cast<uint64>(wParam));
            break;
        case WM_IME_STARTCOMPOSITION:
            Log::Trace(LogWin64Window, "IMM composition starts");
            // 새 조합이 시작되면 앞 문맥의 늦은 확정 배출은 끝났다.
            inputMethodDraining_ = false;
            if (RecordsInputMethodMessages()) {
                return 0;
            }
            break;
        case WM_IME_COMPOSITION:
            Log::Trace(LogWin64Window, "IMM composition flags {Flags}",
                       static_cast<uint64>(lParam));
            if (inputMethodDraining_) {
                return 0;
            }

            if (RecordsInputMethodMessages()) {
                RecordInputMethod(lParam);
                return 0;
            }
            break;
        case WM_IME_ENDCOMPOSITION:
            Log::Trace(LogWin64Window, "IMM composition ends");
            if (inputMethodDraining_) {
                inputMethodDraining_ = false;
                return 0;
            }

            if (RecordsInputMethodMessages()) {
                MarkInputMethod(textInput_.Record(TextInputRecordKind::End, {}, 0));
                return 0;
            }
            break;
        case WM_IME_CHAR:
            if (inputMethodDraining_ || RecordsInputMethodMessages()) {
                return 0;
            }
            break;
        case WM_CHAR:
            ReconcileModifiers();
            PushText(static_cast<wchar_t>(wParam));
            return 0;
        case WM_MOUSELEAVE: {
            trackingMouse_ = false;
            // 직접 그린 창에서 비클라이언트(제목·최대화 버튼)로 옮겨 간 것이면 버린다 —
            // 비클라이언트 이동이 이어서 온다.
            if (!customFrame_ || !CursorStillInside()) {
                PushMouseLeave();
            }

            return 0;
        }
        case WM_MOUSEMOVE:
            if (!trackingMouse_) {
                TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT), TME_LEAVE, window_, 0};
                trackingMouse_ = TrackMouseEvent(&tracking) != FALSE;
            }

            {
                const float x = static_cast<float>(static_cast<int16>(LOWORD(lParam)));
                const float y = static_cast<float>(static_cast<int16>(HIWORD(lParam)));
                if (!pointerLock_.IsLocked()) {
                    pointerLock_.NoteMove(x, y);
                    Push(input::InputEvent::MouseMove(x, y));
                    return 0;
                }

                // Raw Input 잠금이면 이동량은 WM_INPUT이 낸다(커서는 잠금 자리에 갇혀 있다).
                if (rawInputActive_) {
                    return 0;
                }

                // 되돌림 방식(Raw Input을 못 쓸 때): 이동량을 싣고 커서를 잠금 자리로 되돌린다.
                // 되돌림이 만든 이동은 이동량 0이라 내지 않는다(23.5절).
                const PointerLockMove move = pointerLock_.Move(x, y);
                if (move.warp) {
                    (void)WarpCursor(move.x, move.y);
                }

                if (move.push) {
                    Push(input::InputEvent::MouseMoveRelative(move.x, move.y, move.deltaX,
                                                              move.deltaY));
                }
            }

            return 0;
        case WM_INPUT:
            // 잠근 끌기의 원시 마우스 이동량이다(23.5절). 끝에 DefWindowProc이 정리한다.
            if (pointerLock_.IsLocked() && rawInputActive_) {
                HandleRawMouse(reinterpret_cast<HRAWINPUT>(lParam));
            }

            break;
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
            MouseButton(input::MouseButton::Left, message != WM_LBUTTONUP, lParam,
                        message == WM_LBUTTONDBLCLK ? DoubleClickCount : 1);
            return 0;
        case WM_RBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
            MouseButton(input::MouseButton::Right, message != WM_RBUTTONUP, lParam);
            return 0;
        case WM_MBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
            MouseButton(input::MouseButton::Middle, message != WM_MBUTTONUP, lParam);
            return 0;
        case WM_XBUTTONDBLCLK:
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
            MouseButton(HIWORD(wParam) == XBUTTON1 ? input::MouseButton::X1
                                                   : input::MouseButton::X2,
                        message != WM_XBUTTONUP, lParam);
            return TRUE;
        case WM_MOUSEWHEEL: {
            const float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) /
                                static_cast<float>(WHEEL_DELTA);
            POINT point{static_cast<int16>(LOWORD(lParam)), static_cast<int16>(HIWORD(lParam))};
            if (ScreenToClient(window_, &point)) {
                Push(input::InputEvent::MouseWheel(delta, static_cast<float>(point.x),
                                                   static_cast<float>(point.y)));
            } else {
                Push(input::InputEvent::MouseWheel(delta));
            }

            return 0;
        }
        default:
            break;
        }

        return DefWindowProcW(window_, message, wParam, lParam);
    }

    // WM_POINTER 터치·펜 메시지를 터치 이벤트로 바꾼다. 터치·펜이 아니면 false다(마우스는
    // WM_MOUSE*).
    bool HandlePointer(UINT message, WPARAM wParam) noexcept {
        const UINT32 pointerId = GET_POINTERID_WPARAM(wParam);
        POINTER_INPUT_TYPE type = PT_POINTER;
        if (!GetPointerType(pointerId, &type) ||
            !pointer::IsTouchPointerType(static_cast<uint32>(type))) {
            return false;
        }

        POINTER_INFO info = {};
        float force = 1.0f;
        bool hasForce = false;
        if (type == PT_TOUCH) {
            POINTER_TOUCH_INFO touch = {};
            if (!GetPointerTouchInfo(pointerId, &touch)) {
                return false;
            }

            info = touch.pointerInfo;
            if ((touch.touchMask & TOUCH_MASK_PRESSURE) != 0) {
                force = pointer::NormalizePointerPressure(touch.pressure);
                hasForce = true;
            }
        } else {
            POINTER_PEN_INFO pen = {};
            if (!GetPointerPenInfo(pointerId, &pen)) {
                return false;
            }

            info = pen.pointerInfo;
            if ((pen.penMask & PEN_MASK_PRESSURE) != 0) {
                force = pointer::NormalizePointerPressure(pen.pressure);
                hasForce = true;
            }
        }

        POINT location = info.ptPixelLocation;
        (void)ScreenToClient(window_, &location);
        const auto x = static_cast<float>(location.x);
        const auto y = static_cast<float>(location.y);
        switch (pointer::TouchActionOf(message, static_cast<uint32>(info.pointerFlags))) {
        case pointer::PointerTouchAction::Began: {
            const uint8 index = touches_.Acquire(pointerId);
            if (index != input::NoTouchIndex) {
                Push(input::InputEvent::TouchBegan(index, x, y, force, hasForce));
            }

            break;
        }
        case pointer::PointerTouchAction::Moved: {
            const uint8 index = touches_.Find(pointerId);
            if (index != input::NoTouchIndex) {
                Push(input::InputEvent::TouchMoved(index, x, y, force, hasForce));
            }

            break;
        }
        case pointer::PointerTouchAction::Ended:
        case pointer::PointerTouchAction::Cancelled: {
            const bool cancelled =
                pointer::TouchActionOf(message, static_cast<uint32>(info.pointerFlags)) ==
                pointer::PointerTouchAction::Cancelled;
            const uint8 index = touches_.Release(pointerId);
            if (index != input::NoTouchIndex) {
                Push(input::InputEvent::TouchEnded(index, x, y, cancelled));
            }

            break;
        }
        case pointer::PointerTouchAction::None:
            break;
        }

        return true;
    }

    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam,
                                      LPARAM lParam) noexcept {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            auto* self = static_cast<Win64Window*>(create->lpCreateParams);
            self->window_ = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }

        auto* self = reinterpret_cast<Win64Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self == nullptr) {
            return DefWindowProcW(window, message, wParam, lParam);
        }

        return self->Handle(message, wParam, lParam);
    }

    // 잠금이 켜져 있고 초점이 있으며 최소화되지 않았으면 client 영역(화면 좌표)에 가두고, 아니면
    // 이 창이 건 잠금을 푼다(Docs/Design/UiToolkit 21.3절).
    void ApplyMouseClip() noexcept {
        // Raw Input으로 잠근 동안은 커서를 잠금 자리 1 px에 가둔다(이동마다 되돌리지 않는다).
        if (pointerLock_.IsLocked() && rawInputActive_ && focused_ && !minimized_) {
            POINT anchor{static_cast<LONG>(pointerLock_.AnchorX()),
                         static_cast<LONG>(pointerLock_.AnchorY())};
            if (ClientToScreen(window_, &anchor)) {
                const RECT spot{anchor.x, anchor.y, anchor.x + 1, anchor.y + 1};
                if (ClipCursor(&spot)) {
                    clipping_ = true;
                }

                return;
            }
        }

        RECT client{};
        POINT corners[2]{};
        if (mouseLocked_ && focused_ && !minimized_ && GetClientRect(window_, &client)) {
            // 영역이 있으면 client로 자른 그 사각형에 가둔다(SetMouseLockArea).
            const IntRect clip =
                MouseLockClip(static_cast<int32>(client.right - client.left),
                              static_cast<int32>(client.bottom - client.top), mouseLockArea_);
            if (clip.IsEmpty()) {
                // 이동·크기 바뀜마다 불리므로 겹침이 없어질 때 한 번만 알린다.
                if (!mouseLockArea_.IsEmpty() && !lockAreaMissReported_) {
                    Log::Warning(LogWin64Window,
                                 "The mouse lock area does not overlap the client area; the "
                                 "cursor is not confined");
                    lockAreaMissReported_ = true;
                }

                ReleaseMouseClip();
                return;
            }

            lockAreaMissReported_ = false;
            corners[0] = {client.left + clip.min.x, client.top + clip.min.y};
            corners[1] = {client.left + clip.max.x, client.top + clip.max.y};
            if (ClientToScreen(window_, &corners[0]) && ClientToScreen(window_, &corners[1])) {
                const RECT area{corners[0].x, corners[0].y, corners[1].x, corners[1].y};
                if (ClipCursor(&area)) {
                    clipping_ = true;
                }

                return;
            }
        }

        ReleaseMouseClip();
    }

    // client 영역 위의 커서를 숨김 상태에 맞춘다(SetCursorVisible·LockPointer 뒤).
    void RefreshCursorOverClient() noexcept {
        POINT point{};
        RECT client{};
        if (GetCursorPos(&point) && WindowFromPoint(point) == window_ &&
            ScreenToClient(window_, &point) && GetClientRect(window_, &client) &&
            PtInRect(&client, point)) {
            SetCursor(CursorHidden() ? nullptr : cursor_);
        }
    }

    // SetCursorVisible(false)이거나 끄는 동안 잠갔으면 client 영역에서 빈 커서다.
    bool CursorHidden() const noexcept {
        return cursorHidden_ || pointerLock_.IsLocked();
    }

    // 커서를 client (x, y)로 옮긴다.
    bool WarpCursor(float x, float y) noexcept {
        POINT point{static_cast<LONG>(x), static_cast<LONG>(y)};
        return ClientToScreen(window_, &point) != FALSE && SetCursorPos(point.x, point.y) != FALSE;
    }

    // 이 창이 건 잠금만 푼다(다른 프로그램의 ClipCursor를 지우지 않게).
    void ReleaseMouseClip() noexcept {
        if (clipping_) {
            clipping_ = false;
            ClipCursor(nullptr);
        }
    }

    HWND window_ = nullptr;
    HCURSOR cursor_ = nullptr;
    // SetCursorVisible(false)이면 client 영역에서 빈 커서다.
    bool cursorHidden_ = false;
    // SetMouseLocked 값과 지금 이 창이 ClipCursor를 걸었는지다.
    bool mouseLocked_ = false;
    bool clipping_ = false;
    // SetMouseLockArea 값이다(빈 사각형은 client 전체).
    IntRect mouseLockArea_{};
    // 잠금 영역이 client와 겹치지 않음을 이미 알렸다(겹치거나 영역이 바뀌면 다시 알린다).
    bool lockAreaMissReported_ = false;
    // 끄는 동안 커서를 붙여 두는 잠금이다(23.5절 — LockPointer).
    PointerLock pointerLock_;
    // 잠근 동안 Raw Input 마우스를 이 창에 등록했는지와 이동량 계산이다(23.5절).
    bool rawInputActive_ = false;
    RawMouseDelta rawDelta_;
    // 창에 건 OS 아이콘이다(19.6절 — 없으면 nullptr).
    HICON bigIcon_ = nullptr;
    HICON smallIcon_ = nullptr;
    // 등록한 그림 커서(25.2절)와 그림 없는 스포이드를 알렸는지다.
    Array<CustomCursor> customCursors_;
    bool eyeDropperFallbackLogged_ = false;
    // 누름을 보고한 modifier다(23.5a절 — 놓친 뗌 보정).
    ModifierLatch modifiers_;
    // UI가 게시한 영역 지도다(OS 질의가 다른 스레드에서 와도 읽도록 잠금 아래 둔다).
    mutable Mutex regionGate_;
    input::WindowRegionMap regionMap_;
    LONG_PTR fullscreenStyle_ = 0;
    // DPI 배율(유효 DPI / 96)과 마지막 소비 이후 바뀌었는지다.
    float dpiScale_ = 1.0f;
    bool dpiChanged_ = false;
    WINDOWPLACEMENT windowedPlacement_{};
    // windowedPlacement_를 기억할 때의 배율과, 그 배율로 돌아오면 자리를 다시 맞출지다.
    float placementScale_ = 1.0f;
    bool placementPending_ = false;
    // Fullscreen 모드인지와 그 해상도, 해상도를 바꾼 모니터의 장치 이름(비었으면 바꾸지 않음)이다.
    bool ownsDisplay_ = false;
    IntVec2 fullscreenSize_;
    wchar_t changedDisplay_[CCHDEVICENAME] = {};
    // 모니터가 고른 해상도인지다. 원래 그 해상도였으면 changedDisplay_는 비어 있다.
    bool displayTaken_ = false;
    // 해상도를 바꾸는 OS 호출 안인지와, 앱을 떠났는지의 판정이다.
    bool changingDisplay_ = false;
    DisplayFocus displayFocus_;
    // 물어볼 때 채운다(KnownMonitors).
    mutable MonitorList knownMonitors_;
    mutable DisplaySizes knownSizes_[MonitorList::MaxCount];
    mutable bool monitorsKnown_ = false;
    bool trackingMouse_ = false;
    // 최대화 버튼 위 비클라이언트 이동을 추적 중인지다(WM_NCMOUSELEAVE).
    bool trackingNonClient_ = false;
    bool customFrame_ = false;
    bool resizable_ = true;
    bool minimizable_ = true;
    bool maximizable_ = true;
    // 처음 보일 때 최대화할지다(WindowDesc::initiallyMaximized — 한 번 보이면 끈다).
    bool showMaximizedPending_ = false;
    bool active_ = false;
    input::MouseCursor cursorShape_ = input::MouseCursor::Arrow;
    HINSTANCE instance_ = nullptr;
    Allocator& allocator_;
    OsFileDropHandler osFileDrop_;
    // OS 파일 끌기 단계 규칙·처리기와 OLE 대상이다(36.9절). 콜백 안에서 끈 대상은 다음
    // TakeEvents에서 푼다.
    OsFileDragSession osFileDragSession_;
    Win64FileDropTarget* osFileDropTarget_ = nullptr;
    bool osFileDragDisablePending_ = false;
    bool osFileDropRegistered_ = false;
    bool oleInitialized_ = false;
    input::InputQueue pending_;
    TextInputSession textInput_;
    // TSF 연결이다(22.13절 — textInput_ 뒤에 둔다: 그 기록 세션을 쓴다).
    Win64TextServices textServices_;
    // UI Automation 연결이다(Docs/Design/UiToolkit 53.14절).
    Win64Accessibility accessibility_;
    // TSF 기록이 넘쳤다(다음 ProcessTextInput이 TSF 조합을 끝낸다).
    bool textServicesOverflowed_ = false;
    // 활성 입력기 종류가 바뀌었다(다음 TakeEvents가 문맥을 다시 붙인다).
    bool textServicesProfileChanged_ = false;
    // IME 문자열을 읽는 자리다(OS 메시지 처리 중 할당하지 않는다).
    wchar_t inputMethodText_[MaxTextInputCodeUnits]{};
    bool inputMethodDetached_ = false;
    bool inputMethodOverflowed_ = false;
    // 마지막 WM_IME_SETCONTEXT 판정이 본 문맥 수락이다.
    bool inputMethodAccepted_ = false;
    // 끈 문맥의 늦은 확정을 삼키는 중이다(19.2절).
    bool inputMethodDraining_ = false;
    // 대기 큐가 차서 넣지 못한 표지 번호다.
    uint32 missedMarker_ = 0;
    bool hasMissedMarker_ = false;
    // 이 스레드의 창 목록 다음 창과 만든 스레드다.
    Win64Window* next_ = nullptr;
    uint64 ownerThread_ = 0;
    // 터치·펜 포인터의 손가락 번호 배정이다(창 스레드만 만진다).
    input::TouchIndexAllocator touches_;
    uint32 width_ = 0;
    // 줄일 수 있는 가장 작은 client 크기다(논리 픽셀, 0이면 없음 — WindowDesc).
    uint32 minimumWidth_ = 0;
    uint32 minimumHeight_ = 0;
    uint32 height_ = 0;
    uint32 highSurrogate_ = 0;
    uint32 capturedButtons_ = 0;
    bool closeRequested_ = false;
    bool resized_ = false;
    // WM_ENTERSIZEMOVE와 WM_EXITSIZEMOVE 사이(크기·이동 modal 루프)인지, 실시간 그리기 콜백
    // 중인지다.
    bool sizeMoveLoop_ = false;
    bool liveResizing_ = false;
    LiveResizeHandler liveResize_{};
    bool repaint_ = true;
    bool focused_ = false;
    bool minimized_ = false;
};

// XInput 버튼 비트 → GamepadButton 순서 비트.
uint32 MapButtons(WORD buttons) noexcept {
    struct Mapping {
        WORD xinput;
        input::GamepadButton button;
    };
    static constexpr Mapping mappings[] = {
        {XINPUT_GAMEPAD_A, input::GamepadButton::South},
        {XINPUT_GAMEPAD_B, input::GamepadButton::East},
        {XINPUT_GAMEPAD_X, input::GamepadButton::West},
        {XINPUT_GAMEPAD_Y, input::GamepadButton::North},
        {XINPUT_GAMEPAD_LEFT_SHOULDER, input::GamepadButton::LeftShoulder},
        {XINPUT_GAMEPAD_RIGHT_SHOULDER, input::GamepadButton::RightShoulder},
        {XINPUT_GAMEPAD_BACK, input::GamepadButton::Back},
        {XINPUT_GAMEPAD_START, input::GamepadButton::Start},
        {XINPUT_GAMEPAD_LEFT_THUMB, input::GamepadButton::LeftThumb},
        {XINPUT_GAMEPAD_RIGHT_THUMB, input::GamepadButton::RightThumb},
        {XINPUT_GAMEPAD_DPAD_UP, input::GamepadButton::DPadUp},
        {XINPUT_GAMEPAD_DPAD_DOWN, input::GamepadButton::DPadDown},
        {XINPUT_GAMEPAD_DPAD_LEFT, input::GamepadButton::DPadLeft},
        {XINPUT_GAMEPAD_DPAD_RIGHT, input::GamepadButton::DPadRight},
    };
    uint32 result = 0;
    for (const Mapping& mapping : mappings) {
        if ((buttons & mapping.xinput) != 0) {
            result |= 1u << static_cast<uint32>(mapping.button);
        }
    }

    return result;
}

float StickAxis(SHORT value) noexcept {
    // [-32768, 32767] → [-1, 1]. 음수 쪽이 한 칸 더 넓으므로 각 방향의 최대값으로 나눈다.
    return value < 0 ? static_cast<float>(value) / 32768.0f : static_cast<float>(value) / 32767.0f;
}

using XInputGetStateFunction = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
using XInputSetStateFunction = DWORD(WINAPI*)(DWORD, XINPUT_VIBRATION*);

class XInputGamepads final : public GamepadBackend {
public:
    ~XInputGamepads() override {
        // 진동 중인 패드를 멈춘다(엔진 종료 — Docs/Design/InputActions 6.3절).
        for (DWORD index = 0; index < input::MaxGamepads; ++index) {
            const Slot& slot = slots_[index];
            if (setState_ != nullptr && slot.connected &&
                !(slot.motors == platform::gamepad::XInputMotorPair{})) {
                XINPUT_VIBRATION stop = {};
                (void)setState_(index, &stop);
            }
        }

        // 함수 표를 먼저 놓아야 DLL을 내릴 수 있다.
        getState_ = nullptr;
        setState_ = nullptr;
        lease_.Reset();
        (void)library_.Close();
    }

    // System32의 XInput DLL을 연다(Windows 8 이상 xinput1_4, 이전 호환 xinput9_1_0).
    Result<void> Load() noexcept {
        if (!library_.OpenSystem("xinput1_4.dll") && !library_.OpenSystem("xinput9_1_0.dll")) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        void* getState = nullptr;
        if (!library_.Find("XInputGetState", getState, lease_)) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        // 진동은 선택이다(없으면 SetMotors가 Unsupported — 입력은 그대로 쓴다).
        void* setState = nullptr;
        if (library_.Find("XInputSetState", setState, lease_)) {
            setState_ = reinterpret_cast<XInputSetStateFunction>(setState);
        }

        getState_ = reinterpret_cast<XInputGetStateFunction>(getState);
        return Result<void>::Success();
    }

    Result<void> SetMotors(uint32 index, const input::MotorValues& values) noexcept override {
        if (index >= input::MaxGamepads || !platform::gamepad::MotorValuesAreFinite(values)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (setState_ == nullptr) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        Slot& slot = slots_[index];
        if (!slot.connected) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 바뀐 값만 쓴다(UE XInputInterface.cpp:373-385).
        const platform::gamepad::XInputMotorPair speeds =
            platform::gamepad::XInputMotorSpeeds(values);
        if (speeds == slot.motors) {
            return Result<void>::Success();
        }

        XINPUT_VIBRATION vibration = {};
        vibration.wLeftMotorSpeed = speeds.left;
        vibration.wRightMotorSpeed = speeds.right;
        if (setState_(static_cast<DWORD>(index), &vibration) != ERROR_SUCCESS) {
            // 직전 값은 그대로다(다음 호출이 다시 쓴다).
            return Result<void>::Failure(ErrorCode::IoError);
        }

        slot.motors = speeds;
        return Result<void>::Success();
    }

    void Poll(input::InputQueue& queue) noexcept override {
        const uint64 now = MonotonicNanoseconds();
        for (DWORD index = 0; index < input::MaxGamepads; ++index) {
            Slot& slot = slots_[index];
            // 연결되지 않은 슬롯 조회는 느리므로 1초에 한 번만 다시 확인한다.
            if (!slot.connected && slot.lastProbe != 0 && now - slot.lastProbe < 1000000000ull) {
                continue;
            }

            XINPUT_STATE state = {};
            const DWORD result = getState_(index, &state);
            if (result != ERROR_SUCCESS) {
                slot.lastProbe = now;
                // 큐가 가득 차 넣지 못한 변화는 기억하지 않는다. 다음 Poll이 다시 알린다.
                if (slot.connected &&
                    queue.Push(input::InputEvent::Gamepad(static_cast<uint8>(index), {}))) {
                    slot.connected = false;
                }

                continue;
            }

            const bool changed = !slot.connected || state.dwPacketNumber != slot.packet;
            // 새로 연결된 패드는 모터가 멈춘 상태다(직전 값을 0으로 — 6.4절).
            if (!slot.connected) {
                slot.motors = {};
            }

            if (!changed) {
                continue;
            }

            input::GamepadSnapshot snapshot;
            snapshot.connected = true;
            snapshot.buttons = MapButtons(state.Gamepad.wButtons);
            snapshot.axes[static_cast<uint32>(input::GamepadAxis::LeftX)] =
                StickAxis(state.Gamepad.sThumbLX);
            snapshot.axes[static_cast<uint32>(input::GamepadAxis::LeftY)] =
                StickAxis(state.Gamepad.sThumbLY);
            snapshot.axes[static_cast<uint32>(input::GamepadAxis::RightX)] =
                StickAxis(state.Gamepad.sThumbRX);
            snapshot.axes[static_cast<uint32>(input::GamepadAxis::RightY)] =
                StickAxis(state.Gamepad.sThumbRY);
            snapshot.axes[static_cast<uint32>(input::GamepadAxis::LeftTrigger)] =
                static_cast<float>(state.Gamepad.bLeftTrigger) / 255.0f;
            snapshot.axes[static_cast<uint32>(input::GamepadAxis::RightTrigger)] =
                static_cast<float>(state.Gamepad.bRightTrigger) / 255.0f;
            if (queue.Push(input::InputEvent::Gamepad(static_cast<uint8>(index), snapshot))) {
                slot.connected = true;
                slot.packet = state.dwPacketNumber;
            }
        }
    }

private:
    struct Slot {
        bool connected = false;
        DWORD packet = 0;
        uint64 lastProbe = 0;
        // 마지막으로 장치에 쓴 모터 속도다.
        platform::gamepad::XInputMotorPair motors;
    };

    // lease_가 살아 있는 동안 getState_가 유효하다. 소멸자가 lease_를 먼저 놓고 library_를 닫는다.
    DynamicLibrary library_;
    DynamicLibraryLease lease_;
    XInputGetStateFunction getState_ = nullptr;
    XInputSetStateFunction setState_ = nullptr;
    Slot slots_[input::MaxGamepads];
};

} // namespace

bool Window::SupportsFrame(WindowFrame frame) noexcept {
    return frame == WindowFrame::System || frame == WindowFrame::Custom;
}

Result<UniquePtr<Window>> Window::Create(Allocator& allocator, const WindowDesc& desc,
                                         WindowCreateReport* report) noexcept {
    auto fail = [report](ErrorCode error, const char* call, DWORD osError) noexcept {
        if (report != nullptr) {
            *report = WindowCreateReport{};
            report->code = error;
            report->osError = static_cast<int64>(osError);
            usize length = 0;
            while (call != nullptr && call[length] != '\0' && length + 1 < sizeof(report->call)) {
                report->call[length] = call[length];
                ++length;
            }

            report->truncated = call != nullptr && call[length] != '\0';
        }

        return Result<UniquePtr<Window>>::Failure(error);
    };

    if (!AreWindowSizesValid(desc) || !desc.title.IsValidUtf8() ||
        !AreWindowIconsValid(desc.icons)) {
        return fail(ErrorCode::InvalidArgument, nullptr, 0);
    }

    auto created = UniquePtr<Win64Window>::TryMake(allocator, allocator);
    if (!created) {
        return fail(created.Error(), nullptr, 0);
    }

    auto opened = created.Value()->Create(desc);
    if (!opened) {
        return fail(opened.Error(), created.Value()->failedCall, created.Value()->failedError);
    }

    if (report != nullptr) {
        *report = WindowCreateReport{};
    }

    return Result<UniquePtr<Window>>::Success(UniquePtr<Window>(Move(created.Value())));
}

Result<UniquePtr<GamepadBackend>> GamepadBackend::Create(Allocator& allocator) noexcept {
    auto created = UniquePtr<XInputGamepads>::TryMake(allocator);
    if (!created) {
        return Result<UniquePtr<GamepadBackend>>::Failure(created.Error());
    }

    auto loaded = created.Value()->Load();
    if (!loaded) {
        return Result<UniquePtr<GamepadBackend>>::Failure(loaded.Error());
    }

    return Result<UniquePtr<GamepadBackend>>::Success(
        UniquePtr<GamepadBackend>(Move(created.Value())));
}

void PumpMessages() noexcept {
    Win64Window::PumpThreadMessages();
}

void WaitForMessages(uint32 milliseconds) noexcept {
    // 다른 창 메시지를 처리하는 사이 쌓인 대기 이벤트가 있으면 기다리지 않는다(19.1절 결함 — OS
    // 큐는 비어 있어도 그 이벤트가 아직 호스트로 가지 않았다).
    if (Win64Window::AnyPendingEvents()) {
        return;
    }

    (void)MsgWaitForMultipleObjectsEx(0, nullptr, milliseconds, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

bool HasPendingWindowEvents() noexcept {
    return Win64Window::AnyPendingEvents();
}

void WakeMessageWait() noexcept {
    const LONG thread = InterlockedCompareExchange(&pumpThread, 0, 0);
    if (thread != 0) {
        // 빈 메시지 하나로 대기를 푼다(다음 PumpMessages가 버린다).
        (void)PostThreadMessageW(static_cast<DWORD>(thread), WM_NULL, 0, 0);
    }
}

bool IsApplicationForeground() noexcept {
    // 포커스가 옮겨 가는 동안은 앞 창이 없을 수 있다. 그때는 앞이 아니다.
    const HWND window = GetForegroundWindow();
    DWORD process = 0;
    return window != nullptr && GetWindowThreadProcessId(window, &process) != 0 &&
           process == GetCurrentProcessId();
}

bool EnableHighDpiAwareness() noexcept {
    return SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE;
}

void PumpSentMessages() noexcept {
    // PM_QS_SENDMESSAGE로 보낸 메시지만 디스패치한다(PeekMessage가 대기 중인 보낸 메시지를 먼저
    // 처리한다). PM_NOREMOVE라 게시 메시지는 큐에 남는다.
    MSG message;
    (void)PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
}

DesktopSessionState QueryDesktopSessionState() noexcept {
    LPWSTR buffer = nullptr;
    DWORD bytes = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                     WTSConnectState, &buffer, &bytes) ||
        buffer == nullptr) {
        return DesktopSessionState::Unknown;
    }

    DesktopSessionState state = DesktopSessionState::Unknown;
    if (bytes >= sizeof(WTS_CONNECTSTATE_CLASS)) {
        const auto connect = *reinterpret_cast<const WTS_CONNECTSTATE_CLASS*>(buffer);
        if (connect == WTSActive) {
            state = DesktopSessionState::Connected;
        } else if (connect == WTSDisconnected) {
            state = DesktopSessionState::Disconnected;
        }
    }

    WTSFreeMemory(buffer);
    return state;
}

Result<bool> QueryDesktopSessionLocked() noexcept {
    LPWSTR buffer = nullptr;
    DWORD bytes = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                     WTSSessionInfoEx, &buffer, &bytes) ||
        buffer == nullptr) {
        return Result<bool>::Failure(ErrorCode::IoError);
    }

    Result<bool> locked = Result<bool>::Failure(ErrorCode::NotFound);
    if (bytes >= sizeof(WTSINFOEXW)) {
        const auto* info = reinterpret_cast<const WTSINFOEXW*>(buffer);
        if (info->Level == 1) {
            const LONG flags = info->Data.WTSInfoExLevel1.SessionFlags;
            if (flags == WTS_SESSIONSTATE_LOCK) {
                locked = Result<bool>::Success(true);
            } else if (flags == WTS_SESSIONSTATE_UNLOCK) {
                locked = Result<bool>::Success(false);
            }
        }
    }

    WTSFreeMemory(buffer);
    return locked;
}

// 메인 스레드를 나누지 않는 플랫폼이다(Docs/Design/MacPlatform.ko.md 3절).
int RunMainThreadHost(int (*body)(void*) noexcept, void* context, void (*)(int) noexcept) noexcept {
    return body(context);
}

void RunOnMainThread(void (*function)(void*) noexcept, void* context) noexcept {
    function(context);
}

} // namespace rocks::platform
