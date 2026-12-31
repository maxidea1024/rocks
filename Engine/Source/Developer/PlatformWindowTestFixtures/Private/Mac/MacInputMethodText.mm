#include <PlatformWindowTestFixtures/InputMethodText.h>

// AssertMacros.h의 소문자 매크로(check·verify·require)를 만들지 않게 한다.
#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <Cocoa/Cocoa.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

namespace rocks::platform::testing {

namespace {

struct InputMethodRequest {
    Window& window;
    const char16_t* text;
    bool composes;
    bool sent = false;
};

void SendOnMainThread(void* raw) noexcept {
    auto& request = *static_cast<InputMethodRequest*>(raw);
    NSView* view = static_cast<NSView*>(request.window.NativeHandle().window);
    if (![view conformsToProtocol:@protocol(NSTextInputClient)]) {
        return;
    }

    NSUInteger length = 0;
    while (request.text[length] != 0) {
        ++length;
    }

    @autoreleasepool {
        id<NSTextInputClient> client = static_cast<id<NSTextInputClient>>(view);
        NSString* text =
            [NSString stringWithCharacters:reinterpret_cast<const unichar*>(request.text)
                                    length:length];
        const NSRange replaced = NSMakeRange(NSNotFound, 0);
        if (request.composes) {
            [client setMarkedText:text
                    selectedRange:NSMakeRange(length, 0)
                 replacementRange:replaced];
        } else {
            [client insertText:text replacementRange:replaced];
        }
    }

    request.sent = true;
}

Result<void> Send(Window& window, const char16_t* text, bool composes) noexcept {
    InputMethodRequest request{window, text, composes};
    RunOnMainThread(&SendOnMainThread, &request);
    return request.sent ? Result<void>::Success()
                        : Result<void>::Failure(ErrorCode::DependencyFailed);
}

} // namespace

Result<void> ComposeInputMethodText(Window& window, const char16_t* text) noexcept {
    return Send(window, text, true);
}

Result<void> CommitInputMethodText(Window& window, const char16_t* text) noexcept {
    return Send(window, text, false);
}

} // namespace rocks::platform::testing
