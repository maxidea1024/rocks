#include <SourceCodeAccess/SourceCodeLauncher.h>

#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <Cocoa/Cocoa.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// macOS의 원천 편집기 찾기다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 f4-D9 정정). VS
// Code는 bundle identifier로 찾는다. Visual Studio는 Windows에만 있다.
namespace rocks::source_code {

namespace {

NSString* const VisualStudioCodeBundle = @"com.microsoft.VSCode";
// `-g 파일:줄:열`과 폴더 인자를 받는 명령줄 시작 프로그램이다(app bundle 안).
NSString* const VisualStudioCodeCommand = @"Contents/Resources/app/bin/code";

} // namespace

Result<void> PlatformSourceCodeLauncher::FindVisualStudioCode(String& executable) noexcept {
    (void)allocator_;
    @autoreleasepool {
        NSURL* bundle = [[NSWorkspace sharedWorkspace]
            URLForApplicationWithBundleIdentifier:VisualStudioCodeBundle];
        NSString* command = [[bundle path] stringByAppendingPathComponent:VisualStudioCodeCommand];
        if (command == nil || ![[NSFileManager defaultManager] isExecutableFileAtPath:command]) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return executable.TryAssign(StringView([command fileSystemRepresentation]));
    }
}

Result<void> PlatformSourceCodeLauncher::FindVisualStudio(String& devenv) noexcept {
    (void)devenv;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<VisualStudioOpen>
PlatformSourceCodeLauncher::OpenInRunningVisualStudio(StringView path, uint32 line,
                                                      uint32 column) noexcept {
    (void)line;
    (void)column;
    // 경로 검사가 먼저다(헤더의 순서 — d2 리뷰 N3).
    if (auto checked = CheckSourceFile(path); !checked) {
        return Result<VisualStudioOpen>::Failure(checked.Error());
    }

    return Result<VisualStudioOpen>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::source_code
