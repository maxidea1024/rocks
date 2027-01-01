#include <PlatformWindow/Clipboard.h>
#include <PlatformWindow/Window.h>

#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <Cocoa/Cocoa.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// macOS 클립보드다(일반 NSPasteboard의 NSPasteboardTypeString, 그림은 PNG와 TIFF). Windows와 같은 계약으로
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

struct ImageRequest {
    // null이면 있는지만 본다.
    Array<uint8>* file = nullptr;
    Result<void> result = Result<void>::Failure(ErrorCode::NotFound);
};

void ReadImageOnMainThread(void* raw) noexcept {
    auto& request = *static_cast<ImageRequest*>(raw);
    NSPasteboard* board = [NSPasteboard generalPasteboard];
    NSString* type =
        [board availableTypeFromArray:@[ NSPasteboardTypePNG, NSPasteboardTypeTIFF ]];
    if (type == nil) {
        return;
    }

    if (request.file == nullptr) {
        request.result = Result<void>::Success();
        return;
    }

    NSData* data = [board dataForType:type];
    if (data != nil && ![type isEqualToString:NSPasteboardTypePNG]) {
        NSBitmapImageRep* bitmap = [NSBitmapImageRep imageRepWithData:data];
        data = [bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    }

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
    ImageRequest request;
    RunOnMainThread(&ReadImageOnMainThread, &request);
    return request.result.IsOk();
}

Result<void> ReadClipboardImage(Array<uint8>& file) noexcept {
    ImageRequest request;
    request.file = &file;
    RunOnMainThread(&ReadImageOnMainThread, &request);
    return Move(request.result);
}

} // namespace rocks::platform
