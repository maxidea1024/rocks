#include <SourceCodeAccess/SourceCodeLauncher.h>

// 원천 편집기 찾기와 Visual Studio 부르기가 아직 없는 플랫폼이다(Docs/Design/ScriptRuntime/
// 36-EI6f4.ko.md 32.122절 f4-D9 정정 — Mac은 bundle identifier com.microsoft.VSCode, Linux는 플랫폼
// 층이 생길 때 PATH의 code. Visual Studio는 Windows에만 있다).
namespace rocks::source_code {

Result<void> PlatformSourceCodeLauncher::FindVisualStudioCode(String& executable) noexcept {
    (void)executable;
    (void)allocator_;
    return Result<void>::Failure(ErrorCode::Unsupported);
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
