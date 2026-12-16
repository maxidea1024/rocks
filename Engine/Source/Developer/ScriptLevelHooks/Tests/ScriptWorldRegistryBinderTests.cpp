#include "ScriptLevelHooksTestSupport.h"

#include <Platform/Thread.h>
#include <ScriptLevelHooks/ScriptWorldRegistryBinder.h>
#include <World/Subsystem.h>

// 레벨 임시 Registry binder 시험이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D6·R2·
// R4·R5·R7): Bind마다 합류 host가 임시 Registry에 클래스를 등록해(parent가 묶이지 않았다) Sparks
// 객체를 만들 수 있고 Release가 해제한다. 거절은 Error와 InvalidArgument·WrongContext, host가
// 없거나 링크가 거부되면 묶지 않은 성공이다(링크 거부 원인은 parent 세대마다 Error 한 번).
using namespace rocks;
using namespace rocks::test::script_level_hooks;
using reflection_fixture::CallTarget;
using rocks::test::script_world::Logs;

namespace script_world_registry_binder_tests_file {

namespace {

// 바깥 계층 창: ScriptProgramHost 키에 context(host)를 돌려준다.
void* FindHost(const void* context, SubsystemKey key) noexcept {
    return key == SubsystemKeyOf<ScriptProgramHost>() ? const_cast<void*>(context) : nullptr;
}

// 다른 스레드에서 Bind한 결과다.
struct ForeignBind {
    const ScriptWorldRegistryBinder* binder = nullptr;
    ObjectRegistry* registry = nullptr;
    ErrorCode error = ErrorCode::None;
};

// 다른 스레드에서 Release를 부르고 끝난다.
void ReleaseFromForeignThread(void* context) noexcept {
    auto& state = *static_cast<ForeignBind*>(context);
    state.binder->Release(*state.registry);
}

} // namespace

// 셸 생성자: Bind하면 합류 host가 클래스를 등록하고 Probe를 만들 수 있다(초기값은 instancing).
// Release 전 두 번째 Bind와 다른 TypeRegistry의 Registry는 InvalidArgument다. Shutdown 뒤 Release가
// 클래스를 해제하고, 같은 binder로 다시 묶을 수 있다.
TEST(ScriptWorldRegistryBinder_BindCreatesObjects) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "bind", ProbeProgram, ProbeManifest);
    REQUIRE(program.written);
    OpenedHost opened(types.env.allocator, program.ListPath());
    REQUIRE(opened.ready);
    ScriptWorldRegistryBinder binder(types.env.allocator, &opened.host, types.env.types,
                                     ScriptRegistryContext{});
    CHECK(binder.Get() == &binder);
    const uint32 before = types.env.types.Stats().registeredTypes;
    for (uint64 round = 1; round <= 2; ++round) {
        ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, round});
        REQUIRE(binder.Bind(registry));
        CHECK(binder.IsBound());
        CHECK(opened.host.JoinedCount() == 1);
        CHECK(types.env.types.Stats().registeredTypes == before + 1);
        CHECK(NewProbeScores(registry, 2, types.env.allocator));

        ObjectRegistry other(types.env.allocator, types.env.types, {HookContextHigh, 10 + round});
        CHECK(binder.Bind(other).Error() == ErrorCode::InvalidArgument);
        CHECK(logs.Contains("another temporary registry is still bound"));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder.Release(registry);
        CHECK(!binder.IsBound());
        CHECK(opened.host.JoinedCount() == 0);
        CHECK(types.env.types.Stats().registeredTypes == before);
    }

    TypeRegistry foreignTypes(types.env.allocator);
    ObjectRegistry foreign(types.env.allocator, foreignTypes, {HookContextHigh, 20});
    CHECK(binder.Bind(foreign).Error() == ErrorCode::InvalidArgument);
    CHECK(!binder.IsBound());
    CHECK(logs.Contains("another type registry than the Sparks program"));
    CHECK(ErrorsAre(logs, 3));
}

// host가 없으면 Get()이 null이고 Bind는 묶지 않은 성공(로그 없음), Release가 그 묶음을 끝낸다.
TEST(ScriptWorldRegistryBinder_NoHost) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    ScriptWorldRegistryBinder binder(types.env.allocator, nullptr, types.env.types,
                                     ScriptRegistryContext{});
    CHECK(binder.Get() == nullptr);
    const uint32 before = types.env.types.Stats().registeredTypes;
    ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 30});
    REQUIRE(binder.Bind(registry));
    CHECK(binder.IsBound());
    CHECK(types.env.types.Stats().registeredTypes == before);
    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    binder.Release(registry);
    CHECK(!binder.IsBound());
    CHECK(logs.Warnings() == 0);
}

// 링크 거부(액션 사전 없는 액션 리터럴): Bind는 묶지 않은 성공이고 원인 Error가 한 번이다(같은
// parent 세대의 두 번째 Bind는 로그가 없다). 형이 등록되지 않아 Pressed를 만들 수 없다.
TEST(ScriptWorldRegistryBinder_LinkRefusedBindsNothing) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "refused", ActionProgram, ActionManifest);
    REQUIRE(program.written);
    OpenedHost opened(types.env.allocator, program.ListPath());
    REQUIRE(opened.ready);
    ScriptWorldRegistryBinder binder(types.env.allocator, &opened.host, types.env.types,
                                     ScriptRegistryContext{});
    const uint32 before = types.env.types.Stats().registeredTypes;
    for (uint64 round = 1; round <= 2; ++round) {
        ObjectRegistry registry(types.env.allocator, types.env.types,
                                {HookContextHigh, 40 + round});
        REQUIRE(binder.Bind(registry));
        CHECK(binder.IsBound());
        CHECK(opened.host.JoinedCount() == 0);
        CHECK(types.env.types.Stats().registeredTypes == before);
        CHECK(!registry.NewObject<CallTarget>(registry.OwnerAccess(), PressedType));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder.Release(registry);
        CHECK(!binder.IsBound());
    }

    CHECK(logs.Contains("Sparks classes are unavailable in a temporary level registry"));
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

// 묶인 동안 SetHost는 InvalidArgument다(옛 host를 닫지 말라는 신호 — R5). Release 뒤
// SetHost(nullptr)는 성공하고 Get()이 null이 된다.
TEST(ScriptWorldRegistryBinder_StuckJoinBlocksSetHost) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "stuck", ProbeProgram, ProbeManifest);
    REQUIRE(program.written);
    OpenedHost opened(types.env.allocator, program.ListPath());
    REQUIRE(opened.ready);
    ScriptWorldRegistryBinder binder(types.env.allocator, &opened.host, types.env.types,
                                     ScriptRegistryContext{});
    ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 50});
    REQUIRE(binder.Bind(registry));
    CHECK(binder.SetHost(nullptr).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Contains("a temporary registry is still bound"));
    CHECK(opened.host.Close().Error() == ErrorCode::Busy);
    CHECK(binder.Get() == &binder);
    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    binder.Release(registry);
    REQUIRE(binder.SetHost(nullptr));
    CHECK(binder.Get() == nullptr);
}

// 만든 스레드가 아닌 곳의 Bind는 Error와 WrongContext다(묶지 않은 성공으로 숨기지 않는다 — R2).
// 다른 스레드는 Join으로 끝을 기다린다.
TEST(ScriptWorldRegistryBinder_OtherThread) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    ScriptWorldRegistryBinder binder(types.env.allocator, nullptr, types.env.types,
                                     ScriptRegistryContext{});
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
    CHECK(!binder.IsBound());
    CHECK(logs.Contains("off the thread that made it"));

    // 다른 스레드의 Release도 거절이고 묶임은 그대로다(만든 스레드의 Release가 푼다).
    REQUIRE(binder.Bind(registry));
    platform::Thread releaser;
    REQUIRE(releaser.Start(&ReleaseFromForeignThread, &foreign) == platform::ThreadStatus::Success);
    REQUIRE(releaser.Join() == platform::ThreadStatus::Success);
    CHECK(binder.IsBound());
    CHECK(logs.Contains("got a registry it did not bind on this thread"));
    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    binder.Release(registry);
    CHECK(!binder.IsBound());
}

// World 생성자는 바깥 subsystem의 host를 찾고(없으면 Get() null) World 문맥으로 묶는다. 셸 생성자에
// World를 주면 Error 한 번 뒤 모든 Bind가 InvalidArgument다.
TEST(ScriptWorldRegistryBinder_WorldContext) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "world", ProbeProgram, ProbeManifest);
    REQUIRE(program.written);
    OpenedHost opened(types.env.allocator, program.ListPath());
    REQUIRE(opened.ready);

    WorldDesc desc;
    desc.name = "Tryout";
    desc.context = {HookContextHigh, 70};
    desc.kind = WorldKind::Editor;
    desc.outerSubsystems = {&FindHost, &opened.host};
    World world(types.env.allocator, types.env.types, desc);
    REQUIRE(world.Initialize());
    {
        ScriptWorldRegistryBinder binder(types.env.allocator, world);
        CHECK(binder.Get() == &binder);
        ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 71});
        REQUIRE(binder.Bind(registry));
        CHECK(NewProbeScores(registry, 2, types.env.allocator));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder.Release(registry);
    }

    {
        ScriptRegistryContext context;
        context.world = &world;
        ScriptWorldRegistryBinder refused(types.env.allocator, &opened.host, types.env.types,
                                          context);
        CHECK(logs.Contains("got a World in its registry context"));
        ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 72});
        CHECK(refused.Bind(registry).Error() == ErrorCode::InvalidArgument);
        CHECK(refused.Bind(registry).Error() == ErrorCode::InvalidArgument);
        CHECK(logs.Contains("its registry context gives a World"));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    }

    CHECK(world.Shutdown().IsOk());
    WorldDesc lone;
    lone.name = "Lone";
    lone.context = {HookContextHigh, 73};
    lone.kind = WorldKind::Editor;
    World alone(types.env.allocator, types.env.types, lone);
    REQUIRE(alone.Initialize());
    {
        ScriptWorldRegistryBinder binder(types.env.allocator, alone);
        CHECK(binder.Get() == nullptr);
    }

    CHECK(alone.Shutdown().IsOk());
    CHECK(ErrorsAre(logs, 3));
}

} // namespace script_world_registry_binder_tests_file
