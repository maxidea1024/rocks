#include "MacFileDialogShared.h"

#include "../DesktopDialogsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>

#include <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <dispatch/dispatch.h>

// 형식 필터 목록의 처리기다. 고른 형식의 확장자만 대화상자가 받게 한다.
@interface RocksFileTypePicker : NSObject {
@public
    NSSavePanel* panel;
    // 필터마다 받을 형식의 배열이다(빈 배열은 모든 파일).
    NSArray<NSArray<UTType*>*>* types;
}
- (void)pick:(NSPopUpButton*)sender;
@end

@implementation RocksFileTypePicker

- (void)pick:(NSPopUpButton*)sender {
    const NSInteger index = [sender indexOfSelectedItem];
    if (index >= 0 && static_cast<NSUInteger>(index) < [types count]) {
        [panel setAllowedContentTypes:[types objectAtIndex:static_cast<NSUInteger>(index)]];
    }
}

- (void)dealloc {
    [types release];
    [super dealloc];
}

@end

namespace rocks::desktop_dialogs {

namespace {

// 레이블 문자열의 처음 자리다(넘으면 늘린다).
constexpr usize FilterTextInline = 256;
// 형식 목록의 여백(point)이다.
constexpr CGFloat PickerMargin = 8.0;

NSArray<UTType*>* TypesOf(const FileDialogFilter& filter) noexcept {
    NSMutableArray<UTType*>* types =
        [NSMutableArray arrayWithCapacity:static_cast<NSUInteger>(filter.extensions.Size())];
    for (const StringView& extension : filter.extensions) {
        NSString* text = MakeString(extension);
        UTType* type = text != nil ? [UTType typeWithFilenameExtension:text] : nil;
        if (type != nil) {
            [types addObject:type];
        }
    }

    return types;
}

} // namespace

Result<void> RunModalOnMainThread(StringView dialog, void (*function)(void*) noexcept,
                                  void* context) noexcept {
    if (NSApp == nil || ![NSApp isRunning]) {
        Log::Warning(LogDesktopDialogs,
                     "The {Dialog} dialog needs the Cocoa main thread host, which is not running",
                     dialog);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if ([NSThread isMainThread]) {
        @autoreleasepool {
            function(context);
        }

        return Result<void>::Success();
    }

    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    CFRunLoopRef mainLoop = CFRunLoopGetMain();
    CFRunLoopPerformBlock(mainLoop, kCFRunLoopCommonModes, ^{
      @autoreleasepool {
          function(context);
      }

      dispatch_semaphore_signal(done);
    });
    CFRunLoopWakeUp(mainLoop);
    (void)dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    dispatch_release(done);
    return Result<void>::Success();
}

NSString* MakeString(StringView text) noexcept {
    return [[[NSString alloc] initWithBytes:text.Data()
                                     length:text.ByteCount()
                                   encoding:NSUTF8StringEncoding] autorelease];
}

void PreparePanel(NSSavePanel* panel, StringView title, StringView initialDirectory) noexcept {
    if (!title.IsEmpty()) {
        // macOS 11부터 열기 대화상자는 제목 막대를 그리지 않으므로 안내문으로도 보인다.
        NSString* text = MakeString(title);
        if (text != nil) {
            [panel setTitle:text];
            [panel setMessage:text];
        }
    }

    if (initialDirectory.IsEmpty()) {
        return;
    }

    NSString* directory = MakeString(initialDirectory);
    BOOL isDirectory = NO;
    if (directory != nil &&
        [[NSFileManager defaultManager] fileExistsAtPath:directory isDirectory:&isDirectory] &&
        isDirectory) {
        [panel setDirectoryURL:[NSURL fileURLWithPath:directory isDirectory:YES]];
        return;
    }

    Log::Warning(LogDesktopDialogs,
                 "The initial folder {Folder} of a file dialog cannot be used; the system default "
                 "is shown",
                 initialDirectory);
}

id AttachFilters(NSSavePanel* panel, Span<const FileDialogFilter> filters) noexcept {
    if (filters.IsEmpty()) {
        return nil;
    }

    [panel setAllowedContentTypes:TypesOf(filters[0])];
    if (filters.Size() == 1) {
        return nil;
    }

    NSMutableArray<NSArray<UTType*>*>* types =
        [NSMutableArray arrayWithCapacity:static_cast<NSUInteger>(filters.Size())];
    NSPopUpButton* button = [[[NSPopUpButton alloc] initWithFrame:NSZeroRect
                                                        pullsDown:NO] autorelease];
    for (const FileDialogFilter& filter : filters) {
        SystemAllocator allocator;
        StringBuilder<FilterTextInline> label(allocator);
        NSString* text = AppendFileDialogLabel(filter, label) ? MakeString(label.View()) : nil;
        // addItemWithTitle:은 같은 이름의 앞 항목을 지우므로 메뉴에 바로 더한다.
        [[button menu] addItemWithTitle:text != nil ? text : @"" action:nil keyEquivalent:@""];
        [types addObject:TypesOf(filter)];
    }

    RocksFileTypePicker* picker = [[[RocksFileTypePicker alloc] init] autorelease];
    picker->panel = panel;
    picker->types = [types copy];
    [button setTarget:picker];
    [button setAction:@selector(pick:)];
    [button selectItemAtIndex:0];
    [button sizeToFit];
    const NSSize size = [button frame].size;
    NSView* accessory =
        [[[NSView alloc] initWithFrame:NSMakeRect(0.0, 0.0, size.width + PickerMargin * 2.0,
                                                  size.height + PickerMargin * 2.0)] autorelease];
    [button setFrameOrigin:NSMakePoint(PickerMargin, PickerMargin)];
    [accessory addSubview:button];
    [panel setAccessoryView:accessory];
    if ([panel isKindOfClass:[NSOpenPanel class]]) {
        // 열기 대화상자는 목록을 접어 두는 것이 기본이다.
        [static_cast<NSOpenPanel*>(panel) setAccessoryViewDisclosed:YES];
    }

    return picker;
}

bool RunPanel(NSSavePanel* panel, const platform::NativeWindowHandle& parent) noexcept {
    const bool chosen = [panel runModal] == NSModalResponseOK;
    // 창 backend의 핸들은 window가 내용 view, instance가 NSWindow다(MacPlatform 4절).
    NSWindow* window = static_cast<NSWindow*>(parent.instance);
    if (window != nil) {
        [window makeKeyAndOrderFront:nil];
    }

    return chosen;
}

Result<void> ReadUrlPath(NSURL* url, String& path) noexcept {
    const char* bytes = [url isFileURL] ? [url fileSystemRepresentation] : nullptr;
    if (bytes == nullptr) {
        Log::Warning(LogDesktopDialogs, "A file dialog returned an item without a file path");
        return Result<void>::Failure(ErrorCode::IoError);
    }

    return path.TryAssign(StringView(bytes));
}

} // namespace rocks::desktop_dialogs
