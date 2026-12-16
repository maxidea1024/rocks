#include <SourceCodeAccess/SourceCodeLauncher.h>

// VS Code 찾기가 아직 없는 플랫폼이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 f4-D9
// 정정 — Mac은 bundle identifier com.microsoft.VSCode, Linux는 플랫폼 층이 생길 때 PATH의 code).
namespace rocks::source_code {

Result<void> PlatformSourceCodeLauncher::FindVisualStudioCode(String& executable) noexcept {
    (void)executable;
    (void)allocator_;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::source_code
