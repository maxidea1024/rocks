#include <PlatformWindow/Clipboard.h>
#include <PlatformWindow/Window.h>

#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <Cocoa/Cocoa.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// macOS 텍스트 클립보드다(일반 NSPasteboard의 NSPasteboardTypeString). Windows와 같은 계약으로
// UTF-8을 주고받는다. 줄 끝은 그대로 둔다(macOS 텍스트는 LF다). 창 호스트의 게임 lane에서 부르고,
// AppKit 호출은 메인 스레드로 넘긴다.
namespace rocks::platform {

namespace {

struct ReadRequest {
    String* output = nullptr;
    Result<void> result = Result<void>::Failure(ErrorCode::NotFound);
};

void ReadOnMainThread(void* raw) noexcept {
    auto& request = *static_cast<ReadRequest*>(raw);
    NSString* text = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
    if (text == nil) {
        return;
    }

    const char* bytes = [text UTF8String];
    if (bytes == nullptr) {
        request.result = Result<void>::Failure(ErrorCode::InvalidArgument);
        return;
    }

    request.result = request.output->TryAssign(
        StringView(bytes, [text lengthOfBytesUsingEncoding:NSUTF8StringEncoding]));
}

struct WriteRequest {
    StringView text;
    bool written = false;
};

void WriteOnMainThread(void* raw) noexcept {
    auto& request = *static_cast<WriteRequest*>(raw);
    NSString* text = [[[NSString alloc] initWithBytes:request.text.Data()
                                               length:request.text.ByteCount()
                                             encoding:NSUTF8StringEncoding] autorelease];
    if (text == nil) {
        return;
    }

    NSPasteboard* board = [NSPasteboard generalPasteboard];
    [board clearContents];
    request.written = [board setString:text forType:NSPasteboardTypeString];
}

} // namespace

Result<void> ReadClipboardText(String& output) noexcept {
    ReadRequest request;
    request.output = &output;
    RunOnMainThread(&ReadOnMainThread, &request);
    return Move(request.result);
}

Result<void> WriteClipboardText(StringView text) noexcept {
    if (text.Contains(StringView("\0", 1)) || !text.ValidateUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    WriteRequest request;
    request.text = text;
    RunOnMainThread(&WriteOnMainThread, &request);
    return request.written ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace rocks::platform
