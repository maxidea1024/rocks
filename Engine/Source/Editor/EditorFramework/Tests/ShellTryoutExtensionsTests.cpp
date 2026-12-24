#include "../Private/Shell/ShellTryoutExtensions.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Engine/Engine.h>
#include <TestSupport/Test.h>

// 세션 하나에 넣은 Tryout 확장 시험이다(Docs/Design/AudioSystem 3.60c.3절): 등록 순서로 Subsystem을
// 더하고, 시작은 등록 순서, 끝은 역순으로 한 번씩 알린다. 시작하지 않은 세션에는 끝을 알리지
// 않는다. 세션 중에 등록하거나 놓은 확장은 부르지 않는다. 코드 lease는 Clear까지 쥔다.
namespace shell_tryout_extensions_tests_file {

using namespace rocks;
using editor::ShellExtensions;
using editor::ShellTryoutExtensions;
using editor::TryoutExtension;

namespace {

int firstKey = 0;
int secondKey = 0;
int shellKey = 0;

EngineSubsystemType TypeOf(SubsystemKey key) noexcept {
    EngineSubsystemType type;
    type.key = key;
    return type;
}

// 알림을 온 순서로 적는다.
struct NoticeLog {
    explicit NoticeLog(Allocator& allocator) noexcept : calls(allocator) {
    }

    TryoutExtension Make(StringView owner, SubsystemKey key, ModuleLease lease = {}) noexcept {
        NoticeLog* out = this;
        const auto note = [out, owner](StringView what) noexcept {
            REQUIRE(out->calls.TryAppend(owner));
            REQUIRE(out->calls.TryAppend(what));
        };
        return {.owner = owner,
                .subsystem = TypeOf(key),
                .started =
                    Delegate<void(Engine&)>::CreateLambda([note](Engine&) noexcept { note("+ "); }),
                .ending =
                    Delegate<void(Engine&)>::CreateLambda([note](Engine&) noexcept { note("- "); }),
                .lease = Move(lease)};
    }

    String calls;
};

struct LeaseCounter {
    int32 held = 0;

    ModuleLease Acquire() noexcept {
        auto lease = ModuleLease::Acquire(
            this, [](void* self) noexcept { ++static_cast<LeaseCounter*>(self)->held; },
            [](void* self) noexcept { --static_cast<LeaseCounter*>(self)->held; });
        CHECK(lease);
        return lease ? Move(lease.Value()) : ModuleLease{};
    }
};

} // namespace

TEST(ShellTryoutExtensions_CollectAndNotify) {
    SystemAllocator allocator;
    ShellExtensions registry(allocator);
    NoticeLog log(allocator);
    auto first = registry.RegisterTryoutExtension(log.Make("A", &firstKey));
    auto listener = registry.RegisterTryoutExtension(log.Make("L", nullptr));
    auto second = registry.RegisterTryoutExtension(log.Make("B", &secondKey));
    REQUIRE(first && listener && second);

    Engine engine(allocator);
    ShellTryoutExtensions session(allocator, registry);
    Array<EngineSubsystemType> subsystems(allocator);
    REQUIRE(subsystems.TryPushBack(TypeOf(&shellKey)));
    REQUIRE(session.Collect(subsystems));
    REQUIRE(subsystems.Size() == 3 && session.Size() == 3);
    CHECK(subsystems[1].key == &firstKey && subsystems[2].key == &secondKey);

    // 시작하지 못한 세션이다.
    session.NotifyEnding(engine);
    CHECK(log.calls.IsEmpty());
    session.NotifyStarted(engine);
    session.NotifyStarted(engine);
    CHECK(log.calls.View() == "A+ L+ B+ ");
    log.calls.Clear();
    session.NotifyEnding(engine);
    session.NotifyEnding(engine);
    CHECK(log.calls.View() == "B- L- A- ");
}

TEST(ShellTryoutExtensions_RegistryChangesDuringSession) {
    SystemAllocator allocator;
    ShellExtensions registry(allocator);
    NoticeLog log(allocator);
    LeaseCounter code;
    auto first = registry.RegisterTryoutExtension(log.Make("A", &firstKey, code.Acquire()));
    REQUIRE(first && code.held == 1);

    Engine engine(allocator);
    ShellTryoutExtensions session(allocator, registry);
    Array<EngineSubsystemType> subsystems(allocator);
    REQUIRE(session.Collect(subsystems));
    CHECK(code.held == 2);
    const uint64 firstHandle = registry.TryoutExtensionHandleAt(0);
    auto late = registry.RegisterTryoutExtension(log.Make("B", &secondKey));
    REQUIRE(late);
    CHECK(session.Contains(firstHandle) && !session.Contains(registry.TryoutExtensionHandleAt(1)));
    session.NotifyStarted(engine);
    CHECK(log.calls.View() == "A+ ");
    log.calls.Clear();

    // 놓은 확장은 부르지 않지만 세션이 코드를 쥔다.
    first.Value().Reset();
    CHECK(code.held == 1 && session.Contains(firstHandle));
    session.NotifyEnding(engine);
    CHECK(log.calls.IsEmpty());
    session.Clear();
    CHECK(code.held == 0 && session.Size() == 0);

    // 다음 세션은 지금 목록이다.
    subsystems.Clear();
    REQUIRE(session.Collect(subsystems));
    session.NotifyStarted(engine);
    CHECK(log.calls.View() == "B+ " && subsystems.Size() == 1);
}

// 알림 안에서 자기 등록을 놓거나 새로 등록해도 부르던 함수는 끝까지 돌고 다음 확장으로 간다.
TEST(ShellTryoutExtensions_RegistryChangesInsideNotice) {
    SystemAllocator allocator;
    ShellExtensions registry(allocator);
    NoticeLog log(allocator);
    struct State {
        ShellExtensions& registry;
        NoticeLog& log;
        editor::ShellExtensionToken self;
        editor::ShellExtensionToken added;
    } state{registry, log, {}, {}};
    auto self = registry.RegisterTryoutExtension(
        {.owner = "S", .started = Delegate<void(Engine&)>::CreateLambda([&state](Engine&) noexcept {
                           state.self.Reset();
                           auto added = state.registry.RegisterTryoutExtension(
                               state.log.Make("N", &firstKey));
                           REQUIRE(added);
                           state.added = Move(added.Value());
                           REQUIRE(state.log.calls.TryAppend("S+ "));
                       })});
    auto next = registry.RegisterTryoutExtension(log.Make("B", &secondKey));
    REQUIRE(self && next);
    state.self = Move(self.Value());

    Engine engine(allocator);
    ShellTryoutExtensions session(allocator, registry);
    Array<EngineSubsystemType> subsystems(allocator);
    REQUIRE(session.Collect(subsystems));
    session.NotifyStarted(engine);
    CHECK(log.calls.View() == "S+ B+ ");
    CHECK(registry.TryoutExtensionCount() == 2);
}

// 셸이 넣은 Subsystem과 겹치는 확장은 세션 시작 실패다.
TEST(ShellTryoutExtensions_RejectsShellSubsystem) {
    SystemAllocator allocator;
    ShellExtensions registry(allocator);
    NoticeLog log(allocator);
    auto clash = registry.RegisterTryoutExtension(log.Make("A", &shellKey));
    REQUIRE(clash);
    ShellTryoutExtensions session(allocator, registry);
    Array<EngineSubsystemType> subsystems(allocator);
    REQUIRE(subsystems.TryPushBack(TypeOf(&shellKey)));
    CHECK(session.Collect(subsystems).Error() == ErrorCode::AlreadyExists);
    CHECK(session.Size() == 0);
}

} // namespace shell_tryout_extensions_tests_file
