#include "ScriptLevelHooksTestSupport.h"

#include <Object/TypeRegistry.h>
#include <Platform/Thread.h>
#include <ScriptGame/ScriptRegistryBinder.h>
#include <World/Subsystem.h>

// 임시 Registry의 Sparks 묶기 시험이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절): Bind마다
// 합류 host가 임시 Registry에 클래스를 등록해(parent가 묶이지 않았다) Sparks 객체를 만들 수 있고
// Release가 해제한다. 여러 Registry를 함께 묶을 수 있다. 거절은 Error와
// InvalidArgument·WrongContext, host가 없거나 링크가 거부되면 묶지 않은 성공이다(링크 거부 원인은
// parent 세대마다 Error 한 번).
using namespace rocks;
using namespace rocks::test::script_level_hooks;
using reflection_fixture::CallTarget;
using rocks::test::script_world::Logs;

namespace script_registry_binder_tests_file {

namespace {

// 다른 스레드에서 Bind한 결과다.
struct ForeignBind {
    const ScriptRegistryBinder* binder = nullptr;
    ObjectRegistry* registry = nullptr;
    ErrorCode error = ErrorCode::None;
};

// 다른 스레드에서 Release를 부르고 끝난다.
void ReleaseFromForeignThread(void* context) noexcept {
    auto& state = *static_cast<ForeignBind*>(context);
    state.binder->Release(*state.registry);
}

} // namespace

// Bind하면 합류 host가 클래스를 등록하고 Probe를 만들 수 있다(초기값은 instancing). 둘을 함께 묶을
// 수 있고, 이미 묶은 Registry와 다른 TypeRegistry의 Registry는 InvalidArgument다. Shutdown 뒤
// Release가 클래스를 해제하고, 같은 binder로 다시 묶을 수 있다.
TEST(ScriptRegistryBinder_BindCreatesObjects) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "bind", ProbeProgram, ProbeManifest);
    REQUIRE(program.written);
    OpenedHost opened(types.env.allocator, program.ListPath());
    REQUIRE(opened.ready);
    ScriptRegistryBinder binder(types.env.allocator, types.env.types, ScriptRegistryContext{});
    REQUIRE(binder.SetHost(&opened.host));
    const uint32 before = types.env.types.Stats().registeredTypes;
    for (uint64 round = 1; round <= 2; ++round) {
        ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, round});
        REQUIRE(binder.Bind(registry));
        CHECK(binder.BoundCount() == 1);
        CHECK(opened.host.JoinedCount() == 1);
        CHECK(types.env.types.Stats().registeredTypes == before + 1);
        CHECK(NewProbeScores(registry, 2, types.env.allocator));

        // 같은 Registry는 한 번만이다. 다른 Registry는 함께 묶이고 등록은 나눈다.
        CHECK(binder.Bind(registry).Error() == ErrorCode::InvalidArgument);
        CHECK(logs.Contains("the registry is already bound"));
        ObjectRegistry other(types.env.allocator, types.env.types, {HookContextHigh, 10 + round});
        REQUIRE(binder.Bind(other));
        CHECK(binder.BoundCount() == 2);
        CHECK(opened.host.JoinedCount() == 2);
        CHECK(types.env.types.Stats().registeredTypes == before + 1);
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder.Release(registry);
        // 먼저 묶은 것을 풀어도 남은 쪽은 계속 만든다.
        CHECK(binder.BoundCount() == 1);
        CHECK(NewProbeScores(other, 2, types.env.allocator));
        REQUIRE(other.Shutdown(other.OwnerAccess()));
        binder.Release(other);
        CHECK(binder.BoundCount() == 0);
        CHECK(opened.host.JoinedCount() == 0);
        CHECK(types.env.types.Stats().registeredTypes == before);
    }

    TypeRegistry foreignTypes(types.env.allocator);
    ObjectRegistry foreign(types.env.allocator, foreignTypes, {HookContextHigh, 20});
    CHECK(binder.Bind(foreign).Error() == ErrorCode::InvalidArgument);
    CHECK(binder.BoundCount() == 0);
    CHECK(logs.Contains("another type registry than the Sparks program"));
    CHECK(ErrorsAre(logs, 3));
}

// host가 없으면 Bind는 묶지 않은 성공(로그 없음)이고, Release가 그 묶음을 끝낸다.
TEST(ScriptRegistryBinder_NoHost) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    ScriptRegistryBinder binder(types.env.allocator, types.env.types, ScriptRegistryContext{});
    CHECK(binder.Host() == nullptr);
    const uint32 before = types.env.types.Stats().registeredTypes;
    ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 30});
    REQUIRE(binder.Bind(registry));
    CHECK(binder.BoundCount() == 1);
    CHECK(types.env.types.Stats().registeredTypes == before);
    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    binder.Release(registry);
    CHECK(binder.BoundCount() == 0);
    CHECK(logs.Warnings() == 0);
}

// 링크 거부(액션 사전 없는 액션 리터럴): Bind는 묶지 않은 성공이고 원인 Error가 한 번이다(같은
// parent 세대의 두 번째 Bind는 로그가 없다). 형이 등록되지 않아 Pressed를 만들 수 없다.
TEST(ScriptRegistryBinder_LinkRefusedBindsNothing) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "refused", ActionProgram, ActionManifest);
    REQUIRE(program.written);
    OpenedHost opened(types.env.allocator, program.ListPath());
    REQUIRE(opened.ready);
    ScriptRegistryBinder binder(types.env.allocator, types.env.types, ScriptRegistryContext{});
    REQUIRE(binder.SetHost(&opened.host));
    const uint32 before = types.env.types.Stats().registeredTypes;
    for (uint64 round = 1; round <= 2; ++round) {
        ObjectRegistry registry(types.env.allocator, types.env.types,
                                {HookContextHigh, 40 + round});
        REQUIRE(binder.Bind(registry));
        CHECK(binder.BoundCount() == 1);
        CHECK(opened.host.JoinedCount() == 0);
        CHECK(types.env.types.Stats().registeredTypes == before);
        CHECK(!registry.NewObject<CallTarget>(registry.OwnerAccess(), PressedType));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder.Release(registry);
        CHECK(binder.BoundCount() == 0);
    }

    CHECK(logs.Contains("Sparks classes are unavailable in a temporary registry"));
    CHECK(logs.Contains("no action name dictionary"));
    CHECK(ErrorsAre(logs, 1));

    // host를 다시 붙이면(셸 다시 세우기) 원인을 다시 한 번 남긴다.
    REQUIRE(binder.SetHost(nullptr));
    REQUIRE(binder.SetHost(&opened.host));
    ObjectRegistry again(types.env.allocator, types.env.types, {HookContextHigh, 49});
    REQUIRE(binder.Bind(again));
    REQUIRE(again.Shutdown(again.OwnerAccess()));
    binder.Release(again);
    CHECK(ErrorsAre(logs, 2));
}

// 묶인 동안 SetHost는 InvalidArgument다(옛 host를 닫지 말라는 신호). Release 뒤 SetHost(nullptr)는
// 성공한다.
TEST(ScriptRegistryBinder_StuckJoinBlocksSetHost) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "stuck", ProbeProgram, ProbeManifest);
    REQUIRE(program.written);
    OpenedHost opened(types.env.allocator, program.ListPath());
    REQUIRE(opened.ready);
    ScriptRegistryBinder binder(types.env.allocator, types.env.types, ScriptRegistryContext{});
    REQUIRE(binder.SetHost(&opened.host));
    ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 50});
    REQUIRE(binder.Bind(registry));
    CHECK(binder.SetHost(nullptr).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Contains("a temporary registry is still bound"));
    CHECK(opened.host.Close().Error() == ErrorCode::Busy);
    CHECK(binder.Host() == &opened.host);
    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    binder.Release(registry);
    REQUIRE(binder.SetHost(nullptr));
    CHECK(binder.Host() == nullptr);
}

// 묶는 스레드(기본은 만든 스레드)가 아닌 곳의 Bind는 Error와 WrongContext다(묶지 않은 성공으로
// 숨기지 않는다). 다른 스레드는 Join으로 끝을 기다린다.
TEST(ScriptRegistryBinder_OtherThread) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    ScriptRegistryBinder binder(types.env.allocator, types.env.types, ScriptRegistryContext{});
    ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 60});
    ForeignBind foreign{&binder, &registry};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<ForeignBind*>(context);
                    auto bound = state.binder->Bind(*state.registry);
                    state.error = bound ? ErrorCode::None : bound.Error();
                },
                &foreign) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(foreign.error == ErrorCode::WrongContext);
    CHECK(binder.BoundCount() == 0);
    CHECK(logs.Contains("off its bind thread"));

    // 다른 스레드의 Release도 거절이고 묶임은 그대로다(만든 스레드의 Release가 푼다).
    REQUIRE(binder.Bind(registry));
    platform::Thread releaser;
    REQUIRE(releaser.Start(&ReleaseFromForeignThread, &foreign) == platform::ThreadStatus::Success);
    REQUIRE(releaser.Join() == platform::ThreadStatus::Success);
    CHECK(binder.BoundCount() == 1);
    CHECK(logs.Contains("got a registry it did not bind on this thread"));
    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    binder.Release(registry);
    CHECK(binder.BoundCount() == 0);
}

// 게임 생성자는 host session이 묶인 World의 문맥으로 묶는다(ScriptLevelTryout_*가 본다). World가
// 없으면 묶지 않은 성공이고 원인 Error가 한 번이다. 다른 생성자에 World를 주면 Error 한 번 뒤 모든
// Bind가 InvalidArgument다.
TEST(ScriptRegistryBinder_WorldContext) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "world", ProbeProgram, ProbeManifest);
    REQUIRE(program.written);
    OpenedHost opened(types.env.allocator, program.ListPath());
    REQUIRE(opened.ready);
    {
        ScriptRegistryBinder binder(types.env.allocator, types.env.types);
        REQUIRE(binder.SetHost(&opened.host));
        for (uint64 round = 1; round <= 2; ++round) {
            ObjectRegistry registry(types.env.allocator, types.env.types,
                                    {HookContextHigh, 70 + round});
            REQUIRE(binder.Bind(registry));
            CHECK(opened.host.JoinedCount() == 0);
            REQUIRE(registry.Shutdown(registry.OwnerAccess()));
            binder.Release(registry);
        }

        CHECK(logs.Contains("no World runs the Sparks program"));
        CHECK(ErrorsAre(logs, 1));
    }

    ScriptRegistryContext context;
    WorldDesc desc;
    desc.name = "Refused";
    desc.context = {HookContextHigh, 80};
    desc.kind = WorldKind::Editor;
    World world(types.env.allocator, types.env.types, desc);
    REQUIRE(world.Initialize());
    context.world = &world;
    {
        ScriptRegistryBinder refused(types.env.allocator, types.env.types, context);
        CHECK(logs.Contains("got a World in its registry context"));
        ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 81});
        CHECK(refused.Bind(registry).Error() == ErrorCode::InvalidArgument);
        CHECK(refused.Bind(registry).Error() == ErrorCode::InvalidArgument);
        CHECK(logs.Contains("its registry context gives a World"));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    }

    CHECK(world.Shutdown().IsOk());
    CHECK(ErrorsAre(logs, 4));
}

// Install은 한 TypeRegistry에 하나다: 둘째는 AlreadyExists이고, 건 것이 없어지면 자리가 빈다.
TEST(ScriptRegistryBinder_Install) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    CHECK(types.env.types.GetTemporaryRegistryBinder() == nullptr);
    {
        ScriptRegistryBinder first(types.env.allocator, types.env.types);
        REQUIRE(first.Install());
        CHECK(types.env.types.GetTemporaryRegistryBinder() == &first);
        ScriptRegistryBinder second(types.env.allocator, types.env.types);
        CHECK(second.Install().Error() == ErrorCode::AlreadyExists);
        CHECK(types.env.types.GetTemporaryRegistryBinder() == &first);
    }

    CHECK(types.env.types.GetTemporaryRegistryBinder() == nullptr);
    ScriptRegistryBinder again(types.env.allocator, types.env.types);
    CHECK(again.Install().IsOk());
    CHECK(ErrorsAre(logs, 1));
}

} // namespace script_registry_binder_tests_file
