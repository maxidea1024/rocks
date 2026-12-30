#include <PlatformWindowTestFixtures/OsFileDropProbe.h>

namespace rocks::platform::testing {

Result<OsFileDropProbeResult> ProbeOsFileDropTarget(Window&, IntVec2, IntVec2,
                                                    const char16_t*) noexcept {
    // 이 플랫폼에는 OS 파일 드롭 대상이 없다(Docs/Design/UiToolkit 36.5절 — 미지원은 명시적으로).
    return Result<OsFileDropProbeResult>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::platform::testing
