#include <Core/Memory/SystemAllocator.h>
#include <PlatformWindow/Window.h>
#include <PlatformWindowTestFixtures/OsFileDropProbe.h>
#include <TestSupport/Test.h>

// OS 파일 드롭 대상 왕복 시험이다(Docs/Design/UiToolkit 36.9절 — 사용자 브랜치의 UiDemo
// self-test를 옮김): 숨긴 창에 등록된 실제 OS 대상을 가짜 원본 데이터로 불러 거부 점의 Enter,
// 받는 점의 Over, Drop(입력 효과를 비워도 마지막 허용 효과로 복사)과 UTF-16 → UTF-8 경로를 본다.
// OS 끌기를 지원하지 않는 플랫폼은 Unsupported를 단언한다.

namespace rocks::platform {

namespace {

constexpr uint32 ProbeWidth = 320;
constexpr uint32 ProbeHeight = 200;
// 처리기는 x가 이 값 이상인 점만 받는다(왼쪽은 거부 영역).
constexpr int32 AcceptFromX = 100;
constexpr IntVec2 RejectedPoint{10, 20};
constexpr IntVec2 AcceptedPoint{120, 20};
// "C:\Samples\한글.png"(UTF-16)와 처리기가 받을 UTF-8이다.
constexpr char16_t ProbePath[] = u"C:\\Samples\\\uD55C\uAE00.png";
constexpr StringView ProbePathUtf8 = "C:\\Samples\\\xED\x95\x9C\xEA\xB8\x80.png";

} // namespace

TEST(PlatformWindow_OsFileDropTargetRoundTrip) {
    SystemAllocator allocator;
    auto created = Window::Create(
        allocator,
        {.title = "OsFileDrop", .width = ProbeWidth, .height = ProbeHeight, .visible = false});
    if (!created) {
        // 창 backend가 없는 플랫폼이다(그때 드롭 왕복도 없다).
        CHECK(created.Error() == ErrorCode::Unsupported);
        return;
    }

    Window& window = *created.Value();
    usize drops = 0;
    bool utf8 = false;
    auto registered = window.SetOsFileDragHandler(Window::OsFileDragHandler::CreateLambda(
        [&](OsFileDragPhase phase, IntVec2 point, Span<const String> paths) noexcept {
            if (phase == OsFileDragPhase::Drop) {
                ++drops;
                utf8 = paths.Size() == 1 && paths[0].View() == ProbePathUtf8;
            }

            return phase != OsFileDragPhase::Leave && point.x >= AcceptFromX;
        }));
    auto probed = testing::ProbeOsFileDropTarget(window, RejectedPoint, AcceptedPoint, ProbePath);
    if (!registered) {
        // OS 끌기가 없는 창 backend다 — 왕복도 Unsupported여야 한다(조용히 통과하지 않는다).
        CHECK(registered.Error() == ErrorCode::Unsupported);
        CHECK(!probed && probed.Error() == ErrorCode::Unsupported);
        return;
    }

    REQUIRE(probed);
    CHECK(probed.Value().rejectedOutside);
    CHECK(probed.Value().acceptedInside);
    CHECK(probed.Value().droppedCopy);
    CHECK(drops == 1 && utf8);
    REQUIRE(window.SetOsFileDragHandler({}));
}

} // namespace rocks::platform
