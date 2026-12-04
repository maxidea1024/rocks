#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

#include "../Private/Common/OsFileDragSession.h"

// OS 파일 끌기 단계 규칙 시험이다(Docs/Design/UiToolkit 36.9절): 파일·복사 허용일 때만 세션,
// 복사 허용이 사라지면 Leave 한 번·돌아오면 Enter부터, 끝 신호는 세션마다 한 번(Drop 뒤 Leave
// 없음), 콜백 안 처리기 교체·비우기는 콜백 뒤 적용.

namespace rocks::platform {

namespace {

// 받은 단계를 차례로 적는 처리기 기록이다.
struct PhaseLog {
    static constexpr usize Capacity = 16;

    OsFileDragPhase phases[Capacity] = {};
    usize count = 0;
    usize paths = 0;
    bool accept = true;

    Window::OsFileDragHandler Handler() noexcept {
        return Window::OsFileDragHandler::CreateLambda(
            [this](OsFileDragPhase phase, IntVec2, Span<const String> dropped) noexcept {
                if (count < Capacity) {
                    phases[count] = phase;
                }

                ++count;
                paths += dropped.Size();
                return accept;
            });
    }

    bool Is(usize index, OsFileDragPhase phase) const noexcept {
        return index < count && index < Capacity && phases[index] == phase;
    }
};

constexpr IntVec2 InsidePoint{10, 20};

} // namespace

TEST(PlatformWindow_OsFileDragSessionStartsOnlyForCopyableFiles) {
    PhaseLog log;
    OsFileDragSession session;
    // 처리기가 없으면 받지 않는다.
    CHECK(!session.Enter(true, true, InsidePoint));
    session.SetHandler(log.Handler());
    CHECK(session.HasHandler());
    // 파일이 아니거나 복사를 막은 원본은 세션을 시작하지 않는다(처리기를 부르지 않는다).
    CHECK(!session.Enter(false, true, InsidePoint));
    CHECK(!session.Over(true, InsidePoint));
    session.Leave();
    CHECK(!session.Enter(true, false, InsidePoint));
    session.Leave();
    CHECK(log.count == 0);
    // 파일·복사 허용이면 Enter·Over를 보내고 처리기의 판정을 돌려준다.
    CHECK(session.Enter(true, true, InsidePoint) && session.IsActive());
    CHECK(session.Over(true, InsidePoint));
    log.accept = false;
    CHECK(!session.Over(true, InsidePoint));
    session.Leave();
    session.Leave();
    CHECK(log.count == 4 && log.Is(0, OsFileDragPhase::Enter) && log.Is(1, OsFileDragPhase::Over) &&
          log.Is(3, OsFileDragPhase::Leave));
    CHECK(!session.IsActive());
}

TEST(PlatformWindow_OsFileDragSessionLeavesOnceWhenCopyIsWithdrawn) {
    PhaseLog log;
    OsFileDragSession session;
    session.SetHandler(log.Handler());
    REQUIRE(session.Enter(true, true, InsidePoint));
    // 원본이 복사를 막으면 Leave를 한 번만 보내고(이동마다가 아니다), 다시 허용하면 Enter부터.
    CHECK(!session.Over(false, InsidePoint));
    CHECK(!session.Over(false, InsidePoint));
    CHECK(!session.Over(false, InsidePoint));
    CHECK(session.Over(true, InsidePoint));
    CHECK(log.count == 4);
    CHECK(log.Is(0, OsFileDragPhase::Enter) && log.Is(1, OsFileDragPhase::Leave) &&
          log.Is(2, OsFileDragPhase::Enter) && log.Is(3, OsFileDragPhase::Over));
    // Leave 없이 다시 Enter가 오면 앞 세션을 먼저 끝낸다.
    REQUIRE(session.Enter(true, true, InsidePoint));
    CHECK(log.Is(4, OsFileDragPhase::Leave) && log.Is(5, OsFileDragPhase::Enter));
}

TEST(PlatformWindow_OsFileDragSessionEndsOnceOnDrop) {
    SystemAllocator allocator;
    PhaseLog log;
    OsFileDragSession session;
    session.SetHandler(log.Handler());
    String path(allocator);
    REQUIRE(path.TryAssign("C:/Content/Rock.png"));
    const String paths[] = {Move(path)};
    REQUIRE(session.Enter(true, true, InsidePoint));
    // 놓기: 다시 판정(Over) → Drop, 그 뒤 Leave는 보내지 않는다.
    REQUIRE(session.BeginDrop(InsidePoint));
    CHECK(session.Drop(InsidePoint, Span<const String>(paths, 1)));
    session.Leave();
    CHECK(log.count == 3 && log.Is(2, OsFileDragPhase::Drop) && log.paths == 1);
    // 경로를 읽지 못한 놓기는 Leave로 끝난다.
    REQUIRE(session.Enter(true, true, InsidePoint));
    REQUIRE(session.BeginDrop(InsidePoint));
    session.Leave();
    CHECK(log.count == 6 && log.Is(5, OsFileDragPhase::Leave));
    // 마지막 Over에서 복사를 막았으면 놓기는 Drop 없이 끝난다(Leave는 그 Over에서 이미 보냈다).
    REQUIRE(session.Enter(true, true, InsidePoint));
    CHECK(!session.Over(false, InsidePoint));
    CHECK(!session.BeginDrop(InsidePoint));
    CHECK(!session.Drop(InsidePoint, Span<const String>(paths, 1)));
    CHECK(log.count == 8 && log.Is(7, OsFileDragPhase::Leave));
}

TEST(PlatformWindow_OsFileDragSessionReplacesHandlerAfterCallback) {
    PhaseLog second;
    OsFileDragSession session;
    int first = 0;
    // 첫 처리기는 자기 콜백 안에서 처리기를 바꾼다(실행 중인 delegate를 파괴하지 않는다).
    session.SetHandler(Window::OsFileDragHandler::CreateLambda(
        [&](OsFileDragPhase, IntVec2, Span<const String>) noexcept {
            ++first;
            session.SetHandler(second.Handler());
            return true;
        }));
    CHECK(session.Enter(true, true, InsidePoint));
    CHECK(first == 1 && session.HasHandler());
    CHECK(session.Over(true, InsidePoint));
    CHECK(first == 1 && second.count == 1 && second.Is(0, OsFileDragPhase::Over));
    // 콜백 안에서 비우면 콜백 뒤 세션이 끝난다(받을 곳이 없다 — Leave를 보내지 않는다).
    PhaseLog third;
    session.SetHandler(Window::OsFileDragHandler::CreateLambda(
        [&](OsFileDragPhase, IntVec2, Span<const String>) noexcept {
            ++third.count;
            session.SetHandler({});
            CHECK(!session.HasHandler());
            return true;
        }));
    CHECK(session.Over(true, InsidePoint));
    CHECK(!session.IsActive() && !session.HasHandler());
    session.Leave();
    CHECK(third.count == 1);
}

} // namespace rocks::platform
