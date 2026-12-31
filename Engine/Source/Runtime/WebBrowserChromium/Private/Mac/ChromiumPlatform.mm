#include "ChromiumPlatform.h"

#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <pthread.h>

// CEF가 NSApplication에 묻는 규약이다(cef_application_mac.h의 CrAppProtocol·CrAppControlProtocol과
// 같은 선언). 그 헤더는 C++ 래퍼를 들이므로 여기서 다시 선언한다.
@protocol CrAppProtocol
- (BOOL)isHandlingSendEvent;
@end

@protocol CrAppControlProtocol <CrAppProtocol>
- (void)setHandlingSendEvent:(BOOL)handlingSendEvent;
@end

namespace rocks::web {

namespace {

// 이벤트를 처리하는 중인가다(메인 스레드에서만 쓴다).
BOOL handlingSendEvent = NO;

BOOL IsHandlingSendEvent(id, SEL) {
    return handlingSendEvent;
}

void SetHandlingSendEvent(id, SEL, BOOL value) {
    handlingSendEvent = value;
}

} // namespace

const ChromiumLayout& PlatformChromiumLayout() noexcept {
    static constexpr ChromiumLayout Layout{.library = "Chromium.framework/Chromium",
                                           .helper = "RocksWebHelper",
                                           .framework = "Chromium.framework",
                                           .resources = "Chromium.framework/Resources",
                                           .locales = {}};
    return Layout;
}

cef_main_args_t PlatformMainArgs() noexcept {
    static char name[] = "Rocks";
    static char* arguments[] = {name, nullptr};
    cef_main_args_t result{};
    result.argc = 1;
    result.argv = arguments;
    return result;
}

void PlatformPrepareProcess() noexcept {
    // CEF는 NSApp이 CrAppProtocol을 따르지 않으면 -isHandlingSendEvent를 부르다 죽는다. 엔진의
    // NSApplication 클래스를 바꾸지 않고 실행 중에 두 메서드를 더한다.
    Class application = object_getClass([NSApplication sharedApplication]);
    class_addMethod(application, @selector(isHandlingSendEvent),
                    reinterpret_cast<IMP>(&IsHandlingSendEvent), "c@:");
    class_addMethod(application, @selector(setHandlingSendEvent:),
                    reinterpret_cast<IMP>(&SetHandlingSendEvent), "v@:c");
    class_addProtocol(application, @protocol(CrAppProtocol));
    class_addProtocol(application, @protocol(CrAppControlProtocol));
}

Span<const StringView> PlatformSwitches() noexcept {
    // 쿠키를 디스크에 남기지 않으므로 키체인을 열 까닭이 없다. 없으면 처음 열 때 암호를 묻는
    // 창이 뜬다.
    static constexpr StringView Switches[] = {"use-mock-keychain"};
    return Switches;
}

void RunOnChromiumThread(void (*function)(void* context) noexcept, void* context) noexcept {
    if (pthread_main_np() != 0) {
        function(context);
        return;
    }

    struct Call {
        void (*function)(void*) noexcept;
        void* context;
    };

    Call call{function, context};
    dispatch_sync_f(dispatch_get_main_queue(), &call, [](void* argument) {
        const Call& target = *static_cast<const Call*>(argument);
        target.function(target.context);
    });
}

int32 PlatformNativeKeyCode(input::Key key, int32) noexcept {
    using input::Key;
    // HIToolbox kVK_* 값이다(ANSI 배열의 자리). Input의 키 순서를 바꿔도 맞도록 이름으로 찾는다.
    struct Entry {
        Key key;
        int32 code;
    };

    static constexpr Entry Entries[] = {
        {Key::A, 0x00},
        {Key::S, 0x01},
        {Key::D, 0x02},
        {Key::F, 0x03},
        {Key::H, 0x04},
        {Key::G, 0x05},
        {Key::Z, 0x06},
        {Key::X, 0x07},
        {Key::C, 0x08},
        {Key::V, 0x09},
        {Key::B, 0x0B},
        {Key::Q, 0x0C},
        {Key::W, 0x0D},
        {Key::E, 0x0E},
        {Key::R, 0x0F},
        {Key::Y, 0x10},
        {Key::T, 0x11},
        {Key::Digit1, 0x12},
        {Key::Digit2, 0x13},
        {Key::Digit3, 0x14},
        {Key::Digit4, 0x15},
        {Key::Digit6, 0x16},
        {Key::Digit5, 0x17},
        {Key::Equals, 0x18},
        {Key::Digit9, 0x19},
        {Key::Digit7, 0x1A},
        {Key::Minus, 0x1B},
        {Key::Digit8, 0x1C},
        {Key::Digit0, 0x1D},
        {Key::RightBracket, 0x1E},
        {Key::O, 0x1F},
        {Key::U, 0x20},
        {Key::LeftBracket, 0x21},
        {Key::I, 0x22},
        {Key::P, 0x23},
        {Key::Enter, 0x24},
        {Key::L, 0x25},
        {Key::J, 0x26},
        {Key::Apostrophe, 0x27},
        {Key::K, 0x28},
        {Key::Semicolon, 0x29},
        {Key::Backslash, 0x2A},
        {Key::Comma, 0x2B},
        {Key::Slash, 0x2C},
        {Key::N, 0x2D},
        {Key::M, 0x2E},
        {Key::Period, 0x2F},
        {Key::Tab, 0x30},
        {Key::Space, 0x31},
        {Key::Grave, 0x32},
        {Key::Backspace, 0x33},
        {Key::Escape, 0x35},
        {Key::RightSuper, 0x36},
        {Key::LeftSuper, 0x37},
        {Key::LeftShift, 0x38},
        {Key::CapsLock, 0x39},
        {Key::LeftAlt, 0x3A},
        {Key::LeftControl, 0x3B},
        {Key::RightShift, 0x3C},
        {Key::RightAlt, 0x3D},
        {Key::RightControl, 0x3E},
        {Key::NumpadDecimal, 0x41},
        {Key::NumpadMultiply, 0x43},
        {Key::NumpadAdd, 0x45},
        {Key::NumpadDivide, 0x4B},
        {Key::NumpadEnter, 0x4C},
        {Key::NumpadSubtract, 0x4E},
        {Key::Numpad0, 0x52},
        {Key::Numpad1, 0x53},
        {Key::Numpad2, 0x54},
        {Key::Numpad3, 0x55},
        {Key::Numpad4, 0x56},
        {Key::Numpad5, 0x57},
        {Key::Numpad6, 0x58},
        {Key::Numpad7, 0x59},
        {Key::Numpad8, 0x5B},
        {Key::Numpad9, 0x5C},
        {Key::F5, 0x60},
        {Key::F6, 0x61},
        {Key::F7, 0x62},
        {Key::F3, 0x63},
        {Key::F8, 0x64},
        {Key::F9, 0x65},
        {Key::F11, 0x67},
        {Key::F10, 0x6D},
        {Key::F12, 0x6F},
        {Key::Insert, 0x72},
        {Key::Home, 0x73},
        {Key::PageUp, 0x74},
        {Key::Delete, 0x75},
        {Key::F4, 0x76},
        {Key::End, 0x77},
        {Key::F2, 0x78},
        {Key::PageDown, 0x79},
        {Key::F1, 0x7A},
        {Key::Left, 0x7B},
        {Key::Right, 0x7C},
        {Key::Down, 0x7D},
        {Key::Up, 0x7E},
    };

    for (const Entry& entry : Entries) {
        if (entry.key == key) {
            return entry.code;
        }
    }

    return 0;
}

char16_t PlatformKeyCharacter(input::Key key, int32 windowsKeyCode, bool shift) noexcept {
    using input::Key;
    // 실제 키보드의 NSEvent.characters와 같은 값이다.
    switch (key) {
    case Key::Backspace:
        return NSDeleteCharacter;
    case Key::Tab:
        return NSTabCharacter;
    case Key::Escape:
        return 0x1B;
    case Key::Delete:
        return NSDeleteFunctionKey;
    case Key::Insert:
        return NSInsertFunctionKey;
    case Key::Home:
        return NSHomeFunctionKey;
    case Key::End:
        return NSEndFunctionKey;
    case Key::PageUp:
        return NSPageUpFunctionKey;
    case Key::PageDown:
        return NSPageDownFunctionKey;
    case Key::Left:
        return NSLeftArrowFunctionKey;
    case Key::Right:
        return NSRightArrowFunctionKey;
    case Key::Up:
        return NSUpArrowFunctionKey;
    case Key::Down:
        return NSDownArrowFunctionKey;
    case Key::F1:
        return NSF1FunctionKey;
    case Key::F2:
        return NSF2FunctionKey;
    case Key::F3:
        return NSF3FunctionKey;
    case Key::F4:
        return NSF4FunctionKey;
    case Key::F5:
        return NSF5FunctionKey;
    case Key::F6:
        return NSF6FunctionKey;
    case Key::F7:
        return NSF7FunctionKey;
    case Key::F8:
        return NSF8FunctionKey;
    case Key::F9:
        return NSF9FunctionKey;
    case Key::F10:
        return NSF10FunctionKey;
    case Key::F11:
        return NSF11FunctionKey;
    case Key::F12:
        return NSF12FunctionKey;
    default:
        break;
    }

    // 문자 키와 숫자 키의 Windows 키 코드는 대문자·숫자의 ASCII 값이다.
    if (windowsKeyCode >= 'A' && windowsKeyCode <= 'Z') {
        return static_cast<char16_t>(shift ? windowsKeyCode : windowsKeyCode - 'A' + 'a');
    }

    const bool digit = windowsKeyCode >= '0' && windowsKeyCode <= '9';
    return digit && !shift ? static_cast<char16_t>(windowsKeyCode) : char16_t{0};
}

bool PlatformNeedsEditCommands() noexcept {
    return true;
}

} // namespace rocks::web
