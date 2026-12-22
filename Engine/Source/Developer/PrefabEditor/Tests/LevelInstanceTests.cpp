#include "../../../Runtime/AssetRuntime/Tests/GateStreamedIoTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "PrefabLevelCookTestRig.h"
#include "PrefabPlacementTestScene.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssets/LevelLoader.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 레벨 인스턴스 시험이다(Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.3절 PF9b): 편집기에서
// 레벨 패키지 다섯(안쪽·바깥·자기 고리·두 단계 고리 둘)을 저장하고 제품 레벨 처리기로 쿠킹한 뒤,
// Game World의 LevelLoader·LevelInstanceSubsystem으로 LevelInstanceActor가 가리키는 레벨을 읽는다.
// 진행은 rig Settle·로더 Advance·Subsystem Advance(또는 World Tick)를 정해진 횟수로 돌린다.

namespace rocks::level_instance_tests_file {

using namespace prefab_placement_test;
using namespace prefab_level_cook_test;

namespace {

// 레벨 패키지다(Inner: SubobjectActor 하나, Outer: Inner를 가리키는 인스턴스 Actor 하나, Self:
// 자기를 가리키는 인스턴스, LoopA ↔ LoopB: 서로를 가리키는 인스턴스). Uncooked는 색인·매니페스트에
// 없다.
constexpr uint64 InnerId = 5721;
constexpr uint64 OuterId = 5722;
constexpr uint64 SelfId = 5723;
constexpr uint64 LoopAId = 5724;
constexpr uint64 LoopBId = 5725;
constexpr uint64 UncookedId = 5729;
constexpr const char* InnerPath = "/Game/Maps/InstanceInner";
constexpr const char* OuterPath = "/Game/Maps/InstanceOuter";
constexpr const char* SelfPath = "/Game/Maps/InstanceSelf";
constexpr const char* LoopAPath = "/Game/Maps/InstanceLoopA";
constexpr const char* LoopBPath = "/Game/Maps/InstanceLoopB";
constexpr uint64 CookedIds[] = {InnerId, OuterId, SelfId, LoopAId, LoopBId};
// Inner의 SubobjectActor 위치와 Outer 안 인스턴스 Actor 위치(yaw 90도)다(cm).
constexpr double InnerActorX = 10.0;
constexpr double OuterInstanceX = 1000.0;
// 런타임 인스턴스 Actor 위치다(cm).
constexpr double RuntimeY = 500.0;
constexpr double SecondRuntimeY = -700.0;
constexpr double MovedRuntimeZ = 300.0;
// 단계를 끝까지 돌리는 횟수 상한이다.
constexpr uint32 MaxRounds = 32;
constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double PositionTolerance = 1.0e-6;
// sin(45도) = cos(45도)다(yaw 90도 quaternion 성분).
constexpr double HalfRightAngle = 0.70710678118654752440;
// 직접 읽는 Outer의 레벨 인스턴스 Guid다(중첩 결정성 시험).
constexpr Guid OuterLoadGuid{0x4f555445ull, 1};

Quatd YawRightAngle() noexcept {
    return Quatd(0.0, 0.0, HalfRightAngle, HalfRightAngle);
}

Transform OuterInstanceTransform() noexcept {
    Transform at = At(OuterInstanceX, 0.0, 0.0);
    at.rotation = YawRightAngle();
    return at;
}

bool NearVector(const Vec3d& value, double x, double y, double z) noexcept {
    const bool same = fabs(value.x - x) <= PositionTolerance &&
                      fabs(value.y - y) <= PositionTolerance &&
                      fabs(value.z - z) <= PositionTolerance;
    if (!same) {
        printf("  vector (%.12g, %.12g, %.12g), expected (%g, %g, %g)\n", value.x, value.y, value.z,
               x, y, z);
    }

    return same;
}

bool NearTransform(const Transform& value, const Transform& expected) noexcept {
    return NearVector(value.translation, expected.translation.x, expected.translation.y,
                      expected.translation.z) &&
           value.rotation.Equals(expected.rotation, PositionTolerance) &&
           NearVector(value.scale, expected.scale.x, expected.scale.y, expected.scale.z);
}

// "Level instance"로 시작하는 Error 줄을 센다(Manual 모드 — Count가 Pump한다).
class InstanceErrorCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        constexpr char needle[] = "Level instance";
        const usize bytes = sizeof(needle) - 1;
        const StringView text = event.message;
        if (event.level == LogLevel::Error && text.ByteCount() >= bytes &&
            memcmp(text.Data(), needle, bytes) == 0) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

struct InstanceLogs {
    InstanceLogs() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    InstanceErrorCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 준비 실패를 단계 이름과 함께 알린다(조용한 실패 진단).
bool SetupFailed(const char* step, uint64 id = 0, ErrorCode error = ErrorCode::None) noexcept {
    printf("  level instance setup failed: %s (package %llu, %s)\n", step,
           static_cast<unsigned long long>(id), ErrorCodeName(error));
    return false;
}

// 편집 World에서 id 레벨을 열어 author로 채운 뒤 저장한다.
template <class Author>
bool SaveInstanceLevel(PlacementScene& scene, uint64 id, uint64 salt, Author&& author) noexcept {
    UniquePtr<World> world = scene.MakeWorld("LevelInstanceEditor", salt);
    if (world.Get() == nullptr) {
        return SetupFailed("editor world", id);
    }

    bool saved = false;
    auto opened = OpenLevel(scene.env.allocator, *scene.set, *world, FixedId(id));
    if (!opened) {
        SetupFailed("open level", id, opened.Error());
    } else if (!author(*world, opened.Value().level)) {
        SetupFailed("author level", id);
    } else if (auto settled = world->Settle(); !settled) {
        SetupFailed("settle", id, settled.Error());
    } else if (auto written = SaveLevel(scene.env.allocator, *scene.set, scene.lock, *world,
                                        opened.Value().level, FixedId(id));
               !written) {
        SetupFailed("save level", id, written.Error());
    } else {
        saved = true;
    }

    CHECK(world->Shutdown());
    return saved;
}

// level에 target을 가리키는 LevelInstanceActor를 at에 둔다(편집 World — 읽지 않는다).
bool PlaceInstance(World& world, ObjectHandle level, uint64 target, const Transform& at) noexcept {
    auto actor = world.SpawnActor<LevelInstanceActor>(SpawnParams::At(at, level));
    return actor &&
           world.With<LevelInstanceActor>(actor.Value(), [&](LevelInstanceActor& value) noexcept {
               return value.level.TryAssign(FixedId(target), "");
           });
}

// 레벨 다섯을 만들어 저장한다.
bool AuthorLevels(PlacementScene& scene) noexcept {
    const char* const paths[] = {InnerPath, OuterPath, SelfPath, LoopAPath, LoopBPath};
    for (usize index = 0; index < sizeof(CookedIds) / sizeof(CookedIds[0]); ++index) {
        auto logical = ParseLogicalPath(scene.env.allocator, paths[index]);
        if (!logical) {
            return SetupFailed("level path", CookedIds[index], logical.Error());
        }

        if (auto made = NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types,
                                      logical.Value(), FixedId(CookedIds[index]));
            !made) {
            return SetupFailed("new level asset", CookedIds[index], made.Error());
        }
    }

    const Transform origin;
    const bool authored =
        SaveInstanceLevel(scene, InnerId, 101,
                          [](World& world, ObjectHandle level) noexcept {
                              return world
                                  .SpawnActor<SubobjectActor>(
                                      SpawnParams::At(At(InnerActorX, 0.0, 0.0), level))
                                  .IsOk();
                          }) &&
        SaveInstanceLevel(scene, OuterId, 102,
                          [](World& world, ObjectHandle level) noexcept {
                              return PlaceInstance(world, level, InnerId, OuterInstanceTransform());
                          }) &&
        SaveInstanceLevel(scene, SelfId, 103,
                          [&](World& world, ObjectHandle level) noexcept {
                              return PlaceInstance(world, level, SelfId, origin);
                          }) &&
        SaveInstanceLevel(scene, LoopAId, 104,
                          [&](World& world, ObjectHandle level) noexcept {
                              return PlaceInstance(world, level, LoopBId, origin);
                          }) &&
        SaveInstanceLevel(scene, LoopBId, 105, [&](World& world, ObjectHandle level) noexcept {
            return PlaceInstance(world, level, LoopAId, origin);
        });
    if (!authored) {
        return false;
    }

    // 색인 항목은 첫 저장이 만든다. 첫 저장 때 색인에 없던 대상(뒤에 저장한 레벨 — LoopA → LoopB)은
    // Warning 뒤 의존 목록에서 빠지므로(쿠킹이 다시 저장하라고 거부한다), 모두 한 번 더 저장한다.
    const auto keep = [](World&, ObjectHandle) noexcept { return true; };
    for (usize index = 0; index < sizeof(CookedIds) / sizeof(CookedIds[0]); ++index) {
        if (!SaveInstanceLevel(scene, CookedIds[index], 111 + index, keep)) {
            return false;
        }
    }

    return true;
}

// 쿠킹 레벨을 올린 AssetManager와 LevelLoader·LevelInstanceSubsystem을 가진 World다.
struct InstanceScene {
    explicit InstanceScene(PlacementScene& owner) noexcept
        : scene(owner), packages(owner.env.allocator), sidecars(owner.env.allocator),
          rig(owner.env), io(owner.env.allocator) {
    }

    ~InstanceScene() {
        Stop();
    }

    // 레벨을 저장·쿠킹하고 AssetManager를 띄운다.
    bool Prepare() noexcept {
        Allocator& allocator = scene.env.allocator;
        CookRig cook(allocator, scene.env.types);
        constexpr usize count = sizeof(CookedIds) / sizeof(CookedIds[0]);
        // 노드 view가 가리키므로 먼저 칸을 다 만든다(뒤에 다시 잡지 않는다).
        if (!cook.ready) {
            return SetupFailed("cook processors");
        }

        if (!AuthorLevels(scene) || !packages.TryReserve(count) || !sidecars.TryReserve(count)) {
            return false;
        }

        for (const uint64 id : CookedIds) {
            CookOutput out(allocator);
            if (auto cooked = CookAsset(scene, cook.level, id, out); !cooked) {
                printf("  cook diagnostic %s\n", AssetDiagnosticName(out.failure.code));
                return SetupFailed("cook level", id, cooked.Error());
            }

            if (!packages.TryEmplaceBack(allocator) || !sidecars.TryEmplaceBack(allocator) ||
                !packages[packages.Size() - 1].TryAppend(out.sink.Bytes()) ||
                !sidecars[sidecars.Size() - 1].TryAppend(out.sidecar.Bytes())) {
                return false;
            }
        }

        for (usize index = 0; index < count; ++index) {
            LoaderNode& node = rig.scene.Add(CookedIds[index]);
            node.cookedPackage = packages[index].View();
            node.cookedSidecar = sidecars[index].View();
        }

        if (!rig.Cook()) {
            return SetupFailed("manager cook");
        }

        for (usize index = 0; index < rig.scene.FileCount(); ++index) {
            if (!rig.scene.SidecarAt(index).IsEmpty() &&
                !io.Add(rig.scene.SidecarPathAt(index), rig.scene.SidecarAt(index).View())) {
                return false;
            }
        }

        rig.config.streamedIo = &io;
        return rig.Start() || SetupFailed("manager start");
    }

    // World를 띄운다. withInstances가 거짓이면 LevelInstanceSubsystem을 넣지 않는다.
    bool StartWorld(uint64 salt, bool withInstances = true,
                    WorldKind kind = WorldKind::Game) noexcept {
        subsystems[0] = LevelLoader::Type();
        subsystems[1] = LevelInstanceSubsystem::Type();
        WorldDesc desc;
        desc.name = "LevelInstanceGame";
        desc.kind = kind;
        desc.context = {0x4c564c49ull, salt};
        desc.objects.names = &scene.names;
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, withInstances ? 2 : 1);
        auto made = UniquePtr<World>::TryMake(scene.env.allocator, scene.env.allocator,
                                              scene.env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        loader = world->GetSubsystem<LevelLoader>();
        instances = world->GetSubsystem<LevelInstanceSubsystem>();
        if (kind != WorldKind::Game && kind != WorldKind::Tryout) {
            return loader == nullptr && instances == nullptr;
        }

        return loader != nullptr && (instances != nullptr) == withInstances &&
               loader->BindManager(*rig.manager);
    }

    void Stop() noexcept {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        loader = nullptr;
        instances = nullptr;
    }

    // 영구 Level에 target을 가리키는 LevelInstanceActor를 at에 spawn한다(실패하면 null).
    ObjectHandle SpawnInstance(uint64 target, const Transform& at) noexcept {
        auto actor = world->SpawnActorDeferred<LevelInstanceActor>(SpawnParams::At(at));
        if (!actor) {
            return ObjectHandle{};
        }

        auto assigned =
            world->With<LevelInstanceActor>(actor.Value(), [&](LevelInstanceActor& value) noexcept {
                return value.level.TryAssign(FixedId(target), "");
            });
        if (!assigned || !world->FinishSpawning(actor.Value())) {
            return ObjectHandle{};
        }

        return actor.Value();
    }

    // 에셋을 상주시키고 로더·Subsystem 단계를 한 번 넘긴다(틱 없는 경로).
    bool Step() noexcept {
        if (!rig.Settle()) {
            return false;
        }

        loader->Advance();
        instances->Advance();
        return world->Settle().IsOk();
    }

    // World Tick 한 번이다(Subsystem OnTick 경로).
    bool Frame() noexcept {
        return rig.Settle() && world->Tick(FrameSeconds).IsOk();
    }

    template <typename Done>
    bool StepUntil(Done done) noexcept {
        for (uint32 round = 0; round < MaxRounds; ++round) {
            if (!Step()) {
                return false;
            }

            if (done()) {
                return true;
            }
        }

        return false;
    }

    // n번 Step한다.
    bool Steps(uint32 count) noexcept {
        for (uint32 round = 0; round < count; ++round) {
            if (!Step()) {
                return false;
            }
        }

        return true;
    }

    LevelInstanceState State(ObjectHandle actor) const noexcept {
        return instances->GetState(actor);
    }

    bool LevelAlive(ObjectHandle level) const noexcept {
        return !level.IsNull() && world->GetLevelAsset(level).IsOk();
    }

    // level의 T Actor 가운데 첫 것이다(없으면 null).
    template <class T>
    ObjectHandle FirstActor(ObjectHandle level) noexcept {
        Array<ObjectHandle> actors(scene.env.allocator);
        (void)world->With<Level>(level, [&](Level& value) noexcept {
            for (const ObjectHandle actor : value.Actors()) {
                (void)actors.TryPushBack(actor);
            }
        });
        for (const ObjectHandle actor : actors) {
            if (world->With<T>(actor, [](T&) noexcept {})) {
                return actor;
            }
        }

        return ObjectHandle{};
    }

    Vec3d RootLocation(ObjectHandle actor) noexcept {
        const ObjectHandle root = RootOf(*world, actor);
        auto location = world->With<SceneComponent>(
            root, [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        return location ? location.Value() : Vec3d();
    }

    Transform LevelTransformOf(ObjectHandle level) noexcept {
        auto transform = world->GetLevelTransform(level);
        CHECK(transform);
        return transform ? transform.Value() : Transform{};
    }

    // id 레벨을 로더로 직접 읽는다(인스턴스 Guid instance — 끝나면 out에 둔다).
    bool LoadDirect(uint64 id, Guid instance, LoadedLevel& out) noexcept {
        uint32 calls = 0;
        SoftObjectRef<LevelAsset> asset(scene.env.allocator);
        if (!asset.TryAssign(FixedId(id), "")) {
            return false;
        }

        LevelLoadOptions options;
        options.levelInstanceGuid = instance;
        auto callback = LevelLoadCallback::TryCreate(scene.env.allocator,
                                                     [&](Result<LoadedLevel> loaded) noexcept {
                                                         ++calls;
                                                         if (loaded) {
                                                             out = Move(loaded.Value());
                                                         }
                                                     });
        if (!callback) {
            return false;
        }

        auto requested = loader->RequestLevel(asset, options, Move(callback.Value()));
        if (!requested) {
            return false;
        }

        // callback이 오면 요청은 끝난 것이라 티켓 해제는 무동작이다.
        LevelLoadTicket ticket = Move(requested.Value());
        return StepUntil([&]() noexcept { return calls != 0; }) && out.IsValid();
    }

    // Outer를 읽은 runtime Actor와 그 안 인스턴스 Actor·Inner Level을 끝까지 읽는다.
    struct Nested {
        ObjectHandle outerActor{};
        ObjectHandle outerLevel{};
        ObjectHandle innerActor{};
        ObjectHandle innerLevel{};
    };

    bool LoadNested(const Transform& at, Nested& out) noexcept {
        out.outerActor = SpawnInstance(OuterId, at);
        if (out.outerActor.IsNull() || !StepUntil([&]() noexcept {
                return State(out.outerActor) == LevelInstanceState::Loaded;
            })) {
            return false;
        }

        out.outerLevel = instances->GetLoadedLevel(out.outerActor);
        out.innerActor = FirstActor<LevelInstanceActor>(out.outerLevel);
        if (out.innerActor.IsNull() || !StepUntil([&]() noexcept {
                return State(out.innerActor) == LevelInstanceState::Loaded;
            })) {
            return false;
        }

        out.innerLevel = instances->GetLoadedLevel(out.innerActor);
        return !out.innerLevel.IsNull();
    }

    PlacementScene& scene;
    Array<Array<uint8>> packages;
    Array<Array<uint8>> sidecars;
    asset_test::ManagerRig rig;
    asset_test::GateStreamedIo io;
    WorldSubsystemType subsystems[2];
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
    LevelInstanceSubsystem* instances = nullptr;
};

} // namespace

// World Tick(Subsystem OnTick)만으로 읽는다: 런타임 인스턴스 (0, 500, 0) → Outer(레벨 Transform이
// Actor root 월드 Transform) → 안쪽 인스턴스 (1000, 0, 0)·yaw 90도 → Inner. Inner의 SubobjectActor
// (10, 0, 0)은 (1000, 510, 0)에 놓인다. GetOwner는 읽은 Actor를 돌려준다.
TEST(LevelInstance_LoadsAtActorTransform) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-loads");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(1));
    const ObjectHandle outer = game.SpawnInstance(OuterId, At(0.0, RuntimeY, 0.0));
    REQUIRE(!outer.IsNull());
    CHECK(game.State(outer) == LevelInstanceState::None);
    ObjectHandle inner{};
    for (uint32 round = 0; round < MaxRounds; ++round) {
        REQUIRE(game.Frame());
        const ObjectHandle outerLevel = game.instances->GetLoadedLevel(outer);
        if (inner.IsNull() && !outerLevel.IsNull()) {
            inner = game.FirstActor<LevelInstanceActor>(outerLevel);
        }

        if (!inner.IsNull() && game.State(inner) == LevelInstanceState::Loaded) {
            break;
        }
    }

    REQUIRE(!inner.IsNull());
    REQUIRE(game.State(inner) == LevelInstanceState::Loaded);
    const ObjectHandle outerLevel = game.instances->GetLoadedLevel(outer);
    const ObjectHandle innerLevel = game.instances->GetLoadedLevel(inner);
    CHECK(game.instances->GetOwner(outerLevel) == outer);
    CHECK(game.instances->GetOwner(innerLevel) == inner);
    CHECK(game.instances->GetOwner(game.world->PersistentLevel()).IsNull());
    CHECK(NearTransform(game.LevelTransformOf(outerLevel), At(0.0, RuntimeY, 0.0)));
    Transform innerExpected = At(OuterInstanceX, RuntimeY, 0.0);
    innerExpected.rotation = YawRightAngle();
    CHECK(NearTransform(game.LevelTransformOf(innerLevel), innerExpected));
    CHECK(NearVector(game.RootLocation(inner), OuterInstanceX, RuntimeY, 0.0));
    const ObjectHandle placed = game.FirstActor<SubobjectActor>(innerLevel);
    REQUIRE(!placed.IsNull());
    CHECK(NearVector(game.RootLocation(placed), OuterInstanceX, RuntimeY + InnerActorX, 0.0));
    CHECK(game.world->GetLevelAsset(innerLevel).Value() == FixedId(InnerId));
    CHECK(logs.Count() == 0);
}

// 읽은 뒤 Actor를 옮겨도 Level과 그 Actor는 그대로다(UE 게임 World와 같다 — I4).
TEST(LevelInstance_MovingActorAfterLoadKeepsLevel) {
    PlacementScene scene("level-instance-moving");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(2));
    const ObjectHandle actor = game.SpawnInstance(InnerId, At(0.0, RuntimeY, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(
        game.StepUntil([&]() noexcept { return game.State(actor) == LevelInstanceState::Loaded; }));
    const ObjectHandle level = game.instances->GetLoadedLevel(actor);
    const ObjectHandle placed = game.FirstActor<SubobjectActor>(level);
    REQUIRE(!placed.IsNull());
    REQUIRE(game.world->With<SceneComponent>(
        RootOf(*game.world, actor), [](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(0.0, 0.0, MovedRuntimeZ));
        }));
    REQUIRE(game.Steps(3));
    CHECK(NearVector(game.RootLocation(actor), 0.0, 0.0, MovedRuntimeZ));
    CHECK(game.instances->GetLoadedLevel(actor) == level);
    CHECK(NearTransform(game.LevelTransformOf(level), At(0.0, RuntimeY, 0.0)));
    CHECK(NearVector(game.RootLocation(placed), InnerActorX, RuntimeY, 0.0));
}

// 같은 레벨을 두 Actor가 읽으면 Level 둘이 각각 자리를 갖고 안의 Actor Entity ID가 서로 다르다.
TEST(LevelInstance_TwoInstancesHaveDistinctEntities) {
    PlacementScene scene("level-instance-two");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(3));
    const ObjectHandle first = game.SpawnInstance(InnerId, At(0.0, RuntimeY, 0.0));
    const ObjectHandle second = game.SpawnInstance(InnerId, At(0.0, SecondRuntimeY, 0.0));
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    REQUIRE(game.StepUntil([&]() noexcept {
        return game.State(first) == LevelInstanceState::Loaded &&
               game.State(second) == LevelInstanceState::Loaded;
    }));
    const ObjectHandle firstLevel = game.instances->GetLoadedLevel(first);
    const ObjectHandle secondLevel = game.instances->GetLoadedLevel(second);
    CHECK(firstLevel != secondLevel);
    const ObjectHandle firstPlaced = game.FirstActor<SubobjectActor>(firstLevel);
    const ObjectHandle secondPlaced = game.FirstActor<SubobjectActor>(secondLevel);
    REQUIRE(!firstPlaced.IsNull());
    REQUIRE(!secondPlaced.IsNull());
    // 레벨 지역 값은 같고 World 안 값은 다르다(WE-D15).
    CHECK(EntityOf(*game.world, firstPlaced) == EntityOf(*game.world, secondPlaced));
    CHECK(game.world->GetEntityId(firstPlaced) != game.world->GetEntityId(secondPlaced));
    CHECK(NearVector(game.RootLocation(firstPlaced), InnerActorX, RuntimeY, 0.0));
    CHECK(NearVector(game.RootLocation(secondPlaced), InnerActorX, SecondRuntimeY, 0.0));
}

// 런타임에 spawn한 Actor 둘(spawn이 준 무작위 Entity ID)의 인스턴스 Guid가 서로 다르고 비지 않는다.
TEST(LevelInstance_RuntimeSpawnedInstancesDistinct) {
    PlacementScene scene("level-instance-runtime");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(4));
    const ObjectHandle first = game.SpawnInstance(InnerId, At(0.0, 0.0, 0.0));
    const ObjectHandle second = game.SpawnInstance(InnerId, At(0.0, 0.0, 0.0));
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    CHECK(game.world->GetEntityId(first) != Guid{});
    CHECK(game.world->GetEntityId(first) != game.world->GetEntityId(second));
    REQUIRE(game.StepUntil([&]() noexcept {
        return game.State(first) == LevelInstanceState::Loaded &&
               game.State(second) == LevelInstanceState::Loaded;
    }));
    auto firstGuid = game.world->GetLevelInstanceGuid(game.instances->GetLoadedLevel(first));
    auto secondGuid = game.world->GetLevelInstanceGuid(game.instances->GetLoadedLevel(second));
    REQUIRE(firstGuid);
    REQUIRE(secondGuid);
    CHECK(firstGuid.Value() != Guid{});
    CHECK(secondGuid.Value() != Guid{});
    CHECK(firstGuid.Value() != secondGuid.Value());
}

// 중첩 인스턴스의 levelInstanceGuid는 결정적이다: Outer를 같은 Guid로 읽은 World 둘(차례로)에서
// 안쪽 Level의 인스턴스 Guid와 그 Actor의 World 안 Entity ID가 같다.
TEST(LevelInstance_NestedInstanceIdsDeterministic) {
    PlacementScene scene("level-instance-deterministic");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    Guid levelGuids[2] = {};
    Guid placedIds[2] = {};
    for (uint32 run = 0; run < 2; ++run) {
        REQUIRE(game.StartWorld(5 + run));
        LoadedLevel outer;
        REQUIRE(game.LoadDirect(OuterId, OuterLoadGuid, outer));
        const ObjectHandle inner = game.FirstActor<LevelInstanceActor>(outer.Level());
        REQUIRE(!inner.IsNull());
        REQUIRE(game.StepUntil(
            [&]() noexcept { return game.State(inner) == LevelInstanceState::Loaded; }));
        const ObjectHandle innerLevel = game.instances->GetLoadedLevel(inner);
        auto guid = game.world->GetLevelInstanceGuid(innerLevel);
        REQUIRE(guid);
        levelGuids[run] = guid.Value();
        placedIds[run] = game.world->GetEntityId(game.FirstActor<SubobjectActor>(innerLevel));
        outer = LoadedLevel{};
        game.Stop();
    }

    CHECK(levelGuids[0] != Guid{});
    CHECK(levelGuids[0] != OuterLoadGuid);
    CHECK(levelGuids[0] == levelGuids[1]);
    CHECK(placedIds[0] != Guid{});
    CHECK(placedIds[0] == placedIds[1]);
}

// Actor를 파괴하면(정리 hook) 다음 처리에서 Level을 내린다. 상태는 None(줄에서 빠짐)이다.
TEST(LevelInstance_EndPlayUnloads) {
    PlacementScene scene("level-instance-endplay");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(7));
    const ObjectHandle actor = game.SpawnInstance(InnerId, At(0.0, RuntimeY, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(
        game.StepUntil([&]() noexcept { return game.State(actor) == LevelInstanceState::Loaded; }));
    const ObjectHandle level = game.instances->GetLoadedLevel(actor);
    REQUIRE(game.LevelAlive(level));
    REQUIRE(game.world->DestroyActor(actor));
    REQUIRE(game.StepUntil([&]() noexcept { return !game.LevelAlive(level); }));
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(game.instances->GetOwner(level).IsNull());
}

// 대기 중 파괴는 티켓을 놓아 취소한다(callback이 오지 않고 Level을 편입하지 않는다).
TEST(LevelInstance_DestroyWhileLoadingCancels) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-cancel");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(8));
    const ObjectHandle actor = game.SpawnInstance(InnerId, At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    // 로더를 진행하지 않고 Subsystem 줄만 처리한다(요청이 대기 중이다).
    game.instances->Advance();
    CHECK(game.State(actor) == LevelInstanceState::Loading);
    CHECK(game.loader->Stats().requests == 1);
    REQUIRE(game.world->DestroyActor(actor));
    REQUIRE(game.world->Settle());
    game.instances->Advance();
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(game.loader->Stats().cancelled == 1);
    REQUIRE(game.Steps(4));
    CHECK(game.loader->Stats().loaded == 0);
    CHECK(game.loader->Stats().live == 0);
    CHECK(logs.Count() == 0);
}

// 자기 레벨을 가리키는 인스턴스: 바깥 Self는 읽히고, 그 안 인스턴스(Self → Self)는 Error 한 줄과
// Failed다(소유 항목 계보 갈래). 로더로 직접 읽은 Self(맵 열기와 같은 경로) 안 인스턴스도 Level
// asset 갈래로 곧바로 거부된다(로더 요청은 직접 읽기 하나뿐이다).
TEST(LevelInstance_RejectsSelfLoop) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-self");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(9));
    const ObjectHandle actor = game.SpawnInstance(SelfId, At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(
        game.StepUntil([&]() noexcept { return game.State(actor) == LevelInstanceState::Loaded; }));
    const ObjectHandle inner =
        game.FirstActor<LevelInstanceActor>(game.instances->GetLoadedLevel(actor));
    REQUIRE(!inner.IsNull());
    REQUIRE(
        game.StepUntil([&]() noexcept { return game.State(inner) == LevelInstanceState::Failed; }));
    REQUIRE(game.Steps(3));
    CHECK(game.State(inner) == LevelInstanceState::Failed);
    CHECK(game.instances->GetLoadedLevel(inner).IsNull());
    CHECK(game.loader->Stats().requests == 1);
    CHECK(logs.Count() == 1);

    LoadedLevel direct;
    REQUIRE(game.LoadDirect(SelfId, OuterLoadGuid, direct));
    const ObjectHandle directInner = game.FirstActor<LevelInstanceActor>(direct.Level());
    REQUIRE(!directInner.IsNull());
    REQUIRE(game.StepUntil(
        [&]() noexcept { return game.State(directInner) == LevelInstanceState::Failed; }));
    REQUIRE(game.Steps(3));
    CHECK(game.instances->GetOwner(direct.Level()).IsNull());
    CHECK(game.loader->Stats().requests == 2);
    CHECK(logs.Count() == 2);
    // 자기 레벨 값은 의존 목록 밖 Soft 값으로 세지 않는다(LevelPackage 2.4절 자기 에셋).
    CHECK(game.loader->Stats().outsideSoftReferences == 0);
}

// 편입 안 등록으로 생기는 두 단계 고리 A → B → A: A·B는 읽히고 B 안 인스턴스는 Error 한 줄과
// Failed다(계보는 로더 callback이 적은 소유 연결로 잇는다).
TEST(LevelInstance_RejectsTwoStepLoopInsideAdoption) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-loop");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(10));
    const ObjectHandle first = game.SpawnInstance(LoopAId, At(0.0, 0.0, 0.0));
    REQUIRE(!first.IsNull());
    REQUIRE(
        game.StepUntil([&]() noexcept { return game.State(first) == LevelInstanceState::Loaded; }));
    const ObjectHandle second =
        game.FirstActor<LevelInstanceActor>(game.instances->GetLoadedLevel(first));
    REQUIRE(!second.IsNull());
    REQUIRE(game.StepUntil(
        [&]() noexcept { return game.State(second) == LevelInstanceState::Loaded; }));
    const ObjectHandle third =
        game.FirstActor<LevelInstanceActor>(game.instances->GetLoadedLevel(second));
    REQUIRE(!third.IsNull());
    REQUIRE(
        game.StepUntil([&]() noexcept { return game.State(third) == LevelInstanceState::Failed; }));
    REQUIRE(game.Steps(3));
    CHECK(game.world->GetLevelAsset(game.instances->GetLoadedLevel(second)).Value() ==
          FixedId(LoopBId));
    CHECK(game.loader->Stats().requests == 2);
    CHECK(game.loader->Stats().loaded == 2);
    CHECK(logs.Count() == 1);
}

// 매니페스트에 없는 레벨은 Failed와 Error 한 줄이다(다시 시도하지 않는다).
TEST(LevelInstance_MissingLevelFails) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-missing");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(11));
    const ObjectHandle actor = game.SpawnInstance(UncookedId, At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(
        game.StepUntil([&]() noexcept { return game.State(actor) == LevelInstanceState::Failed; }));
    REQUIRE(game.Steps(3));
    CHECK(game.State(actor) == LevelInstanceState::Failed);
    CHECK(game.instances->GetLoadedLevel(actor).IsNull());
    CHECK(logs.Count() == 1);
}

// 바깥 인스턴스를 내리면 그 Level의 안쪽 인스턴스 Actor가 정리되며 안쪽 Level도 내려간다.
TEST(LevelInstance_NestedUnloadsWithOuter) {
    PlacementScene scene("level-instance-nested-unload");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(12));
    InstanceScene::Nested nested;
    REQUIRE(game.LoadNested(At(0.0, RuntimeY, 0.0), nested));
    REQUIRE(game.world->DestroyActor(nested.outerActor));
    REQUIRE(game.StepUntil([&]() noexcept {
        return !game.LevelAlive(nested.outerLevel) && !game.LevelAlive(nested.innerLevel);
    }));
    CHECK(game.State(nested.outerActor) == LevelInstanceState::None);
    CHECK(game.State(nested.innerActor) == LevelInstanceState::None);
}

// Game·Tryout이 아닌 World(편집·Preview)에는 Subsystem이 없고 Actor는 조용히 건너뛴다(Error 없음 —
// I6). Subsystem 없는 Game World는 Error 한 줄이다(I2).
TEST(LevelInstance_EditorWorldDoesNotLoad) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-editor");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    const WorldKind quiet[] = {WorldKind::Editor, WorldKind::Preview};
    uint64 salt = 13;
    for (const WorldKind kind : quiet) {
        REQUIRE(game.StartWorld(salt++, true, kind));
        REQUIRE(!game.SpawnInstance(InnerId, At(0.0, 0.0, 0.0)).IsNull());
        REQUIRE(game.world->Settle());
        CHECK(logs.Count() == 0);
        game.Stop();
    }

    REQUIRE(game.StartWorld(salt, false));
    const ObjectHandle actor = game.SpawnInstance(InnerId, At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    CHECK(logs.Count() == 1);
}

// Deinitialize는 대기 티켓을 모두 놓는다(로더 취소 — callback이 오지 않는다). 뒤 처리는 무동작이다.
// 소유자(World)만 부르는 Deinitialize를 시험이 먼저 부르므로, World Shutdown이 다시 부르는 두 번째
// 호출(그 앞 Actor 정리의 Unregister 포함)이 안전한지도 함께 본다.
TEST(LevelInstance_DeinitializeReleasesPendingTickets) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-deinitialize");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(15));
    const ObjectHandle actor = game.SpawnInstance(InnerId, At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    game.instances->Advance();
    REQUIRE(game.State(actor) == LevelInstanceState::Loading);
    game.instances->Deinitialize(*game.world);
    CHECK(game.loader->Stats().cancelled == 1);
    CHECK(game.State(actor) == LevelInstanceState::None);
    REQUIRE(game.rig.Settle());
    game.loader->Advance();
    game.instances->Advance();
    CHECK(game.loader->Stats().loaded == 0);
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(logs.Count() == 0);
}

// 다른 경로로 Level이 지워지면(Level 파괴) Removing listener가 항목을 비운다. 그 뒤 Actor 정리는
// 내릴 것이 없다.
TEST(LevelInstance_LevelRemovedElsewhereClearsTable) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-removed");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(16));
    const ObjectHandle actor = game.SpawnInstance(InnerId, At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(
        game.StepUntil([&]() noexcept { return game.State(actor) == LevelInstanceState::Loaded; }));
    const ObjectHandle level = game.instances->GetLoadedLevel(actor);
    REQUIRE(game.world->DestroyLevel(level));
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(game.instances->GetLoadedLevel(actor).IsNull());
    CHECK(game.instances->GetOwner(level).IsNull());
    REQUIRE(game.StepUntil([&]() noexcept { return !game.LevelAlive(level); }));
    REQUIRE(game.world->DestroyActor(actor));
    REQUIRE(game.Steps(3));
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(logs.Count() == 0);
}

} // namespace rocks::level_instance_tests_file
