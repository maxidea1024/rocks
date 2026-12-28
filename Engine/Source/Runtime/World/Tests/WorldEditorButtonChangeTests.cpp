#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/EditorScriptScope.h>
#include <Object/EditorWriteObserver.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/ScriptObjectHost.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

// 실행 취소로 기록하는 에디터 버튼 호출 안의 구조 변경 거부 시험이다(Docs/Design/ScriptRuntime/
// 55-EI13.ko.md 55.4절 13b-D10): 관찰하는 구간에서 World는 Actor·Component·Level·스크립트 객체의
// 생성·파괴·편입을 Unsupported로 거부하고 Error를 남기며, 아무것도 바꾸지 않는다. 관찰자 없는
// 구간과 구간 밖에서는 그대로 된다.
using namespace rocks;
namespace world_editor_button_change_tests_file {

namespace {

// 아무것도 뜨지 않는 관찰자다(구간이 관찰하게만 한다).
class SilentObserver final : public EditorWriteObserver {
public:
    Result<void> OnBeforeWrite(ObjectHandle, EditorWriteCertainty) noexcept override {
        return Result<void>::Success();
    }
};

// 한 객체가 처음 알려질 때의 월드 위치를 남기는 관찰자다.
class LocationObserver final : public EditorWriteObserver {
public:
    LocationObserver(World& world, ObjectHandle component) noexcept
        : world_(world), component_(component) {
    }

    Result<void> OnBeforeWrite(ObjectHandle object, EditorWriteCertainty) noexcept override {
        if (object != component_ || told) {
            return Result<void>::Success();
        }

        told = true;
        auto location = world_.With<SceneComponent>(
            object, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
        if (!location) {
            return Result<void>::Failure(location.Error());
        }

        before = location.Value();
        return Result<void>::Success();
    }

    bool told = false;
    Vec3d before{};

private:
    World& world_;
    ObjectHandle component_;
};

// 만들기·파괴 요청만 세는 스크립트 객체 host다.
class CountingScriptHost final : public ScriptObjectHost {
public:
    Result<RootRef<Object>> CreateScriptObject(TypeId, ObjectHandle,
                                               const ScriptObjectPrepare&) noexcept override {
        ++creates;
        return Result<RootRef<Object>>::Failure(ErrorCode::NotFound);
    }

    void DestroyScriptObject(ObjectHandle) noexcept override {
        ++destroys;
    }

    void CancelPendingScriptCalls(ObjectHandle) noexcept override {
    }

    uint32 ScriptRevision() const noexcept override {
        return 0;
    }

    bool IsScriptObjectIsolated(ObjectHandle) const noexcept override {
        return false;
    }

    void OnSavedValuesRestored(ObjectHandle) noexcept override {
    }

    bool MaySaveWithWorld(ObjectHandle) const noexcept override {
        return false;
    }

    Result<uint64> BeginCreation() noexcept override {
        return Result<uint64>::Success(0);
    }

    void EndCreation(uint64) noexcept override {
    }

    uint32 creates = 0;
    uint32 destroys = 0;
};

// World가 거부하며 남긴 Error 수다.
class RefusalSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error &&
            event.message.Contains(
                "code run by an editor button cannot create, destroy or adopt objects",
                StringComparison::CaseSensitive)) {
            ++refusals;
        }

        return Result<void>::Success();
    }

    uint32 refusals = 0;
};

struct ChangeFixture {
    ChangeFixture() noexcept
        : types(allocator), modules(types, allocator), logs(allocator, Config()),
          started(logs.Start().IsOk() && logs.AddSink(sink).IsOk()), installed(logs) {
        WorldDesc desc;
        desc.name = "ButtonChange";
        desc.context = {0x45424348ull, 1};
        desc.kind = WorldKind::Editor;
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            ready =
                started && world->Initialize().IsOk() && world->SetScriptObjectHost(&host).IsOk();
        }
    }

    ~ChangeFixture() {
        if (world) {
            CHECK(world->SetScriptObjectHost(nullptr).IsOk());
            CHECK(world->Shutdown().IsOk());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    // 아직 World의 장부에 없는 Actor다(AdoptActors가 받는 것 — prefab spawn과 같은 길로 만든다).
    Result<RootRef<Object>> MakeLooseActor() noexcept {
        using Out = Result<RootRef<Object>>;
        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return Out::Failure(permit.Error());
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return Out::Failure(context.Error());
        }

        auto actor = context.Value()->Create<Actor>(TypeIdOf<Actor>());
        if (!actor) {
            return Out::Failure(actor.Error());
        }

        RootRef<Object> out[1];
        const ObjectHandle roots[] = {actor.Value()};
        if (auto committed = context.Value()->Commit(roots, out); !committed) {
            return Out::Failure(committed.Error());
        }

        return Out::Success(Move(out[0]));
    }

    uint32 Refusals() noexcept {
        static_cast<void>(logs.Pump());
        return sink.refusals;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    RefusalSink sink;
    LogSystem logs;
    bool started;
    LogInstallScope installed;
    CountingScriptHost host;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

// 관찰하는 구간의 요청은 모두 거부되고 World는 그대로다. 요청마다 Error가 하나이며 구간의 실패가
// 남는다.
TEST(WorldEditorButtonChange_RefusedWhileObserved) {
    ChangeFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto component = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(component);
    auto level = world.CreateLevel("Side");
    REQUIRE(level);
    auto script = world.SetLevelScript(level.Value(), ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(script);
    auto loose = fixture.MakeLooseActor();
    REQUIRE(loose);
    const ObjectHandle looseActor = loose.Value().Handle();

    SilentObserver observer;
    {
        EditorScriptScope scope(world.Objects(), observer);
        CHECK(world.SpawnActor<Actor>().Error() == ErrorCode::Unsupported);
        CHECK(fixture.Refusals() == 1);
        CHECK(EditorScriptScope::Failure(world.Objects()) == ErrorCode::Unsupported);
        CHECK(world.SpawnActorDeferred<Actor>().Error() == ErrorCode::Unsupported);
        CHECK(world.DestroyActor(actor.Value()).Error() == ErrorCode::Unsupported);
        CHECK(world.AddComponent<SceneComponent>(actor.Value()).Error() == ErrorCode::Unsupported);
        CHECK(world.DestroyComponent(component.Value()).Error() == ErrorCode::Unsupported);
        CHECK(world.CreateLevel("Other").Error() == ErrorCode::Unsupported);
        CHECK(world.DestroyLevel(level.Value()).Error() == ErrorCode::Unsupported);
        CHECK(world.CreateScriptObject(TypeIdOf<Actor>(), {}, {}).Error() ==
              ErrorCode::Unsupported);
        world.DestroyScriptObject(ObjectHandle{});
        CHECK(fixture.Refusals() == 8);
        world.DestroyScriptObject(looseActor);
        CHECK(fixture.Refusals() == 9);
        CHECK(world.SetLevelScript(level.Value(), ClassRef<LevelScript>()).Error() ==
              ErrorCode::Unsupported);
        const ObjectHandle moved[] = {actor.Value()};
        CHECK(world.MoveActorsToList(moved, ActorAdoptList::Placed).Error() ==
              ErrorCode::Unsupported);
        CHECK(fixture.Refusals() == 11);

        // 편입은 받은 객체를 소비하고 거부한다.
        RootRef<Object> held[1] = {Move(loose.Value())};
        const Guid ids[] = {Guid{0x4542, 1}};
        ActorAdoptGroup groups[1];
        groups[0].actorCount = 1;
        ActorAdoptOptions options;
        options.entityIds = ids;
        options.groups = groups;
        options.list = ActorAdoptList::Spawned;
        CHECK(world.AdoptActors(held, options).Error() == ErrorCode::Unsupported);
        CHECK(held[0].Handle().IsNull());
        CHECK(!world.HasActor(looseActor));
        auto state = world.Objects().InspectLifecycle(world.Access(), looseActor);
        CHECK(!state || state.Value() != ObjectLifecycle::Alive);
        CHECK(fixture.Refusals() == 12);
    }

    CHECK(fixture.host.creates == 0);
    CHECK(fixture.host.destroys == 0);
    CHECK(world.HasActor(actor.Value()));
    CHECK(world.HasActor(script.Value()));
    CHECK(world.Objects().Resolve<SceneComponent>(world.Access(), component.Value()));
    CHECK(world.DestroyLevel(level.Value()));
}

// 구간이 닫힌 뒤와 관찰자 없는 구간에서는 같은 요청이 모두 된다(로그 없음).
TEST(WorldEditorButtonChange_AllowedWithoutObserver) {
    ChangeFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    SilentObserver observer;
    {
        EditorScriptScope scope(world.Objects(), observer);
    }

    EditorScriptScope scope(world.Objects());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto component = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(component);
    CHECK(world.DestroyComponent(component.Value()));
    CHECK(world.DestroyActor(actor.Value()));
    auto level = world.CreateLevel("Side");
    REQUIRE(level);
    CHECK(world.DestroyLevel(level.Value()));
    CHECK(world.CreateScriptObject(TypeIdOf<Actor>(), {}, {}).Error() == ErrorCode::NotFound);
    world.DestroyScriptObject(actor.Value());
    CHECK(fixture.host.creates == 1);
    CHECK(fixture.host.destroys == 1);
    CHECK(fixture.Refusals() == 0);
    CHECK(EditorScriptScope::Failure(world.Objects()) == ErrorCode::None);
}

// Actor의 위치를 바꾸면 값은 루트 컴포넌트에 있다: 함수가 따로 알리지 않아도 관찰자가 바뀌기 전의
// 루트 컴포넌트를 받는다.
TEST(WorldEditorButtonChange_ActorLocationTellsTheRootComponent) {
    ChangeFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto root = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(root);
    const auto move = [&](const Vec3d& to) noexcept {
        return world.With<Actor>(actor.Value(),
                                 [&](Actor& value) noexcept { return value.SetActorLocation(to); });
    };
    REQUIRE(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(root.Value());
    }));
    REQUIRE(move(Vec3d(10.0, 0.0, 0.0)));

    LocationObserver observer(world, root.Value());
    {
        EditorScriptScope scope(world.Objects(), observer);
        CHECK(move(Vec3d(20.0, 0.0, 0.0)));
        CHECK(EditorScriptScope::Failure(world.Objects()) == ErrorCode::None);
    }

    CHECK(observer.told);
    CHECK(observer.before.x == 10.0);
    auto after = world.With<Actor>(actor.Value(),
                                   [](Actor& value) noexcept { return value.ActorLocation(); });
    REQUIRE(after);
    CHECK(after.Value().x == 20.0);
}

} // namespace world_editor_button_change_tests_file
