#include <PlatformWindow/Clipboard.h>
#include <PlatformWindow/Window.h>

#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <UIKit/UIKit.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// iOS 클립보드다(일반 UIPasteboard의 문자열과 그림 — macOS NSPasteboard와 같은 계약). UTF-8을
// 주고받고 줄 끝은 그대로 둔다. 창 호스트의 게임 lane에서 부르고, UIKit 호출은 메인 스레드로
// 넘긴다.
namespace rocks::platform {

namespace {

struct ReadRequest {
    String* output = nullptr;
    Result<void> result = Result<void>::Failure(ErrorCode::NotFound);
};

void ReadOnMainThread(void* raw) noexcept {
    auto& request = *static_cast<ReadRequest*>(raw);
    NSString* text = [[UIPasteboard generalPasteboard] string];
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

    [[UIPasteboard generalPasteboard] setString:text];
    request.written = true;
}

void HasImageOnMainThread(void* raw) noexcept {
    *static_cast<bool*>(raw) = [[UIPasteboard generalPasteboard] hasImages] == YES;
}

struct ImageRequest {
    Array<uint8>* file = nullptr;
    Result<void> result = Result<void>::Failure(ErrorCode::NotFound);
};

void ReadImageOnMainThread(void* raw) noexcept {
    auto& request = *static_cast<ImageRequest*>(raw);
    UIImage* image = [[UIPasteboard generalPasteboard] image];
    if (image == nil) {
        return;
    }

    NSData* data = UIImagePNGRepresentation(image);
    if (data == nil) {
        request.result = Result<void>::Failure(ErrorCode::CorruptData);
        return;
    }

    request.file->Clear();
    request.result = request.file->TryAppend(
        Span<const uint8>(static_cast<const uint8*>([data bytes]), [data length]));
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

bool HasClipboardImage() noexcept {
    bool found = false;
    RunOnMainThread(&HasImageOnMainThread, &found);
    return found;
}

Result<void> ReadClipboardImage(Array<uint8>& file) noexcept {
    ImageRequest request;
    request.file = &file;
    RunOnMainThread(&ReadImageOnMainThread, &request);
    return Move(request.result);
}

} // namespace rocks::platform
