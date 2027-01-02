#include "../../../Runtime/AssetRuntime/Tests/GateStreamedIoTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "PrefabLevelCookTestRig.h"
#include "PrefabPlacementTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssets/LevelLoader.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSaveSource.h>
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
// 알리지 않는 움직임이다(cm).
constexpr double SmallMove = 0.5;
// 단계를 끝까지 돌리는 횟수 상한이다.
constexpr uint32 MaxRounds = 32;
constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double PositionTolerance = 1.0e-6;
// sin(45도) = cos(45도)다(yaw 90도 quaternion 성분).
constexpr double HalfRightAngle = 0.70710678118654752440;
// 직접 읽는 Outer의 레벨 인스턴스 Guid다(중첩 결정성 시험).
constexpr Guid OuterLoadGuid{0x4f555445ull, 1};
// 서버가 정한 인스턴스 Guid다.
constexpr Guid ServerGuid{0x53525652ull, 1};
constexpr Guid OtherServerGuid{0x53525652ull, 2};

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

// "Level instance"로 시작하는 Error와 Warning 줄을 센다(Manual 모드 — 읽을 때 Pump한다).
class InstanceLineCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        constexpr char needle[] = "Level instance";
        const usize bytes = sizeof(needle) - 1;
        const StringView text = event.message;
        if (text.ByteCount() >= bytes && memcmp(text.Data(), needle, bytes) == 0) {
            errors += event.level == LogLevel::Error ? 1u : 0u;
            warnings += event.level == LogLevel::Warning ? 1u : 0u;
        }

        return Result<void>::Success();
    }

    uint32 errors = 0;
    uint32 warnings = 0;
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
        return counter.errors;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return counter.warnings;
    }

    InstanceLineCounter counter;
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

    // World를 띄운다. withInstances가 거짓이면 LevelInstanceSubsystem을 넣지 않는다. authority가
    // 거짓이면 클라이언트의 World다.
    bool StartWorld(uint64 salt, bool withInstances = true, WorldKind kind = WorldKind::Game,
                    bool authority = true) noexcept {
        subsystems[0] = LevelLoader::Type();
        subsystems[1] = LevelInstanceSubsystem::Type();
        WorldDesc desc;
        desc.name = "LevelInstanceGame";
        desc.kind = kind;
        desc.hasAuthority = authority;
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

    // 서버에서 받은 것처럼 만든다. 자기 level은 Outer지만 쓰이지 않아야 한다.
    ObjectHandle SpawnReceived(const Transform& at) noexcept {
        auto actor = world->SpawnActorDeferred<LevelInstanceActor>(SpawnParams::At(at));
        if (!actor || !world->MarkActorReceived(actor.Value()) ||
            !world->With<LevelInstanceActor>(actor.Value(),
                                             [](LevelInstanceActor& value) noexcept {
                                                 return value.level.TryAssign(FixedId(OuterId), "");
                                             }) ||
            !world->FinishSpawning(actor.Value())) {
            return ObjectHandle{};
        }

        return actor.Value();
    }

    // 서버의 값이 온 것처럼 필드에 쓰고 알린다(NetClientReplication이 쓰는 길이다).
    bool ReceiveSource(ObjectHandle actor, const LevelInstanceSource& source) noexcept {
        auto lease = scene.env.types.Acquire(ObjectTypeIdOf<LevelInstanceActor>());
        if (!lease) {
            return false;
        }

        const RuntimeFieldOps* ops = nullptr;
        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (StringView(field.toolName.Data(), field.toolName.Size()) == StringView("source")) {
                ops = lease.Value().FieldOps(lease.Value().FieldIndex(field.id));
            }
        }

        if (ops == nullptr || ops->storage == nullptr || ops->onReplicated == nullptr) {
            return false;
        }

        return world
            ->With<LevelInstanceActor>(actor,
                                       [&](LevelInstanceActor& value) noexcept {
                                           const auto bytes = ops->storage(value);
                                           CHECK(bytes.Size() == sizeof(source));
                                           *reinterpret_cast<LevelInstanceSource*>(
                                               const_cast<uint8*>(bytes.Data())) = source;
                                           ops->onReplicated->call(value, nullptr);
                                       })
            .IsOk();
    }

    LevelInstanceSource SourceOf(ObjectHandle actor) noexcept {
        auto source = world->With<LevelInstanceActor>(
            actor, [](LevelInstanceActor& value) noexcept { return value.Source(); });
        CHECK(source);
        return source ? source.Value() : LevelInstanceSource{};
    }

    Guid InstanceGuid(ObjectHandle level) noexcept {
        auto instance = world->GetLevelInstanceGuid(level);
        return instance ? instance.Value() : Guid{};
    }

    bool IsLevelOf(ObjectHandle level, uint64 id) noexcept {
        auto asset = world->GetLevelAsset(level);
        return asset && asset.Value() == FixedId(id);
    }

    // actor가 old가 아닌 Level을 읽을 때까지 진행한다. 새 Level이고, 실패하면 null이다.
    ObjectHandle StepUntilReplaced(ObjectHandle actor, ObjectHandle old) noexcept {
        const bool replaced = StepUntil([&]() noexcept {
            const ObjectHandle level = instances->GetLoadedLevel(actor);
            return !level.IsNull() && level != old;
        });
        return replaced && !LevelAlive(old) ? instances->GetLoadedLevel(actor) : ObjectHandle{};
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

// 읽은 뒤 Actor를 옮겨도 Level과 그 Actor는 그대로다(UE 게임 World와 같다 — I4). 조금 움직인 것은
// 넘기고, 넘게 움직이면 한 번만 알린다.
TEST(LevelInstance_MovingActorAfterLoadKeepsLevel) {
    InstanceLogs logs;
    REQUIRE(logs.started);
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
    const auto moveTo = [&](const Vec3d& to) noexcept {
        return game.world
            ->With<SceneComponent>(
                RootOf(*game.world, actor),
                [&](SceneComponent& value) noexcept { return value.SetRelativeLocation(to); })
            .IsOk();
    };
    REQUIRE(moveTo(Vec3d(0.0, RuntimeY + SmallMove, 0.0)) && game.Steps(3));
    CHECK(logs.Warnings() == 0);
    REQUIRE(moveTo(Vec3d(0.0, 0.0, MovedRuntimeZ)) && game.Steps(3));
    CHECK(logs.Warnings() == 1 && logs.Count() == 0);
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

// 안쪽 인스턴스까지 읽어야 World::IsLoadSettled가 참이다. 읽지 못한 것과 내려간 것은 기다리지
// 않는다.
TEST(LevelInstance_LoadSettlesAfterTheInnermost) {
    PlacementScene scene("level-instance-settled");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(40));
    const auto waitsFor = [&](StringView expected) noexcept {
        StringBuilder<128> text(scene.env.allocator);
        CHECK(game.world->DescribeUnsettledLoads(text));
        CHECK(text.IsEmpty() == game.world->IsLoadSettled());
        return text.View() == expected;
    };
    CHECK(waitsFor(""));
    const ObjectHandle outer = game.SpawnInstance(OuterId, At(0.0, RuntimeY, 0.0));
    const ObjectHandle missing = game.SpawnInstance(UncookedId, At(0.0, 0.0, 0.0));
    REQUIRE((!outer.IsNull() && !missing.IsNull()));
    CHECK(waitsFor("2 level instances"));
    REQUIRE(game.StepUntil([&]() noexcept { return game.world->IsLoadSettled(); }));
    CHECK(waitsFor(""));
    CHECK(game.State(outer) == LevelInstanceState::Loaded);
    CHECK(game.State(missing) == LevelInstanceState::Failed);
    const ObjectHandle inner =
        game.FirstActor<LevelInstanceActor>(game.instances->GetLoadedLevel(outer));
    REQUIRE(!inner.IsNull());
    CHECK(game.State(inner) == LevelInstanceState::Loaded);

    const ObjectHandle innerLevel = game.instances->GetLoadedLevel(inner);
    REQUIRE(game.world->RequestLevelReload(innerLevel));
    CHECK(waitsFor("1 level instance"));
    REQUIRE(!game.StepUntilReplaced(inner, innerLevel).IsNull());
    CHECK(waitsFor(""));

    REQUIRE(game.world->DestroyActor(outer));
    REQUIRE(game.StepUntil([&]() noexcept {
        return game.State(outer) == LevelInstanceState::None &&
               game.State(inner) == LevelInstanceState::None && game.world->IsLoadSettled();
    }));
}

// 서버가 아직 레벨을 정하지 않은 인스턴스는 읽을 것이 없다. 정하면 기다린다.
TEST(LevelInstance_ReceivedInstancesSettleWithoutASource) {
    PlacementScene scene("level-instance-settled-received");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(41, true, WorldKind::Game, false));
    const ObjectHandle actor = game.SpawnReceived(At(0.0, 0.0, 0.0));
    REQUIRE((!actor.IsNull() && game.Steps(2)));
    CHECK(game.world->IsLoadSettled());
    REQUIRE(game.ReceiveSource(actor, {ServerGuid, FixedId(InnerId), Transform{}}));
    CHECK(!game.world->IsLoadSettled());
    REQUIRE(!game.StepUntilReplaced(actor, ObjectHandle{}).IsNull());
    CHECK(game.world->IsLoadSettled());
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

// 부탁을 받으면 내렸다 다시 읽는다. 새 Level은 자리와 인스턴스 Guid가 같고, 안쪽 인스턴스도 새로
// 읽힌다.
TEST(LevelInstance_ReloadsOnRequest) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-reload");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(17));
    InstanceScene::Nested old;
    REQUIRE(game.LoadNested(At(0.0, RuntimeY, 0.0), old));
    const Guid outerGuid = game.InstanceGuid(old.outerLevel);
    const Guid innerGuid = game.InstanceGuid(old.innerLevel);
    REQUIRE(game.world->RequestLevelReload(old.outerLevel));
    // 부탁한 자리에서는 내리지 않는다.
    CHECK(game.State(old.outerActor) == LevelInstanceState::Loaded);
    const ObjectHandle outerLevel = game.StepUntilReplaced(old.outerActor, old.outerLevel);
    REQUIRE(!outerLevel.IsNull());
    const ObjectHandle innerActor = game.FirstActor<LevelInstanceActor>(outerLevel);
    REQUIRE(!innerActor.IsNull() && innerActor != old.innerActor);
    const ObjectHandle innerLevel = game.StepUntilReplaced(innerActor, old.innerLevel);
    REQUIRE(!innerLevel.IsNull());
    CHECK(game.InstanceGuid(outerLevel) == outerGuid);
    CHECK(game.InstanceGuid(innerLevel) == innerGuid);
    CHECK(NearTransform(game.LevelTransformOf(outerLevel), At(0.0, RuntimeY, 0.0)));
    const ObjectHandle placed = game.FirstActor<SubobjectActor>(innerLevel);
    REQUIRE(!placed.IsNull());
    CHECK(NearVector(game.RootLocation(placed), OuterInstanceX, RuntimeY + InnerActorX, 0.0));
    CHECK(game.loader->Stats().requests == 4);

    // 안쪽만 부탁하면 안쪽만 바뀐다.
    REQUIRE(game.world->RequestLevelReload(innerLevel));
    const ObjectHandle innerAgain = game.StepUntilReplaced(innerActor, innerLevel);
    REQUIRE(!innerAgain.IsNull());
    CHECK(game.InstanceGuid(innerAgain) == innerGuid);
    CHECK(game.instances->GetLoadedLevel(old.outerActor) == outerLevel);
    CHECK(game.loader->Stats().requests == 5);

    // 이 Subsystem이 읽지 않은 Level은 맡지 않는다.
    LoadedLevel direct;
    REQUIRE(game.LoadDirect(InnerId, OuterLoadGuid, direct));
    auto asked = game.world->RequestLevelReload(direct.Level());
    CHECK(!asked && asked.Error() == ErrorCode::NotFound);
    CHECK(logs.Count() == 0 && logs.Warnings() == 0);
}

// 옛 Level의 Actor와 Entity ID가 같으므로 옛 Level이 정리된 뒤에 요청한다. 그사이 Actor가 없어지면
// 다시 읽지 않는다.
TEST(LevelInstance_ReloadWaitsForTheOldLevel) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-reload-waits");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(18));
    const ObjectHandle actor = game.SpawnInstance(InnerId, At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    const ObjectHandle first = game.StepUntilReplaced(actor, ObjectHandle{});
    REQUIRE(!first.IsNull());
    REQUIRE(game.world->RequestLevelReload(first));
    for (uint32 round = 0; round < 2; ++round) {
        game.instances->Advance();
        CHECK(game.State(actor) == LevelInstanceState::None);
        CHECK(game.loader->Stats().requests == 1);
    }

    REQUIRE(game.world->Settle());
    REQUIRE(!game.LevelAlive(first));
    game.instances->Advance();
    CHECK(game.State(actor) == LevelInstanceState::Loading);
    CHECK(game.loader->Stats().requests == 2);
    const ObjectHandle second = game.StepUntilReplaced(actor, first);
    REQUIRE(!second.IsNull());

    // 내리기를 기다리는 동안 없어진 것이다.
    REQUIRE(game.world->RequestLevelReload(second));
    game.instances->Advance();
    REQUIRE(game.world->DestroyActor(actor));
    REQUIRE(game.Steps(4));
    CHECK(!game.LevelAlive(second));
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(game.loader->Stats().requests == 2);
    CHECK(logs.Count() == 0);
}

// 서버는 올라와 있는 레벨만 source에 적는다. 레벨에 놓인 것에는 적지 않는다.
TEST(LevelInstance_ServerSourceFollowsTheLevel) {
    PlacementScene scene("level-instance-source");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(19));
    const Transform at = OuterInstanceTransform();
    const ObjectHandle actor = game.SpawnInstance(OuterId, at);
    REQUIRE(!actor.IsNull());
    game.instances->Advance();
    REQUIRE(game.State(actor) == LevelInstanceState::Loading);
    CHECK(game.SourceOf(actor).instance == Guid{});
    const ObjectHandle first = game.StepUntilReplaced(actor, ObjectHandle{});
    REQUIRE(!first.IsNull());
    const Guid instance = game.InstanceGuid(first);
    const auto matches = [&]() noexcept {
        const LevelInstanceSource source = game.SourceOf(actor);
        return source.instance == instance && source.level == FixedId(OuterId) &&
               NearTransform(source.transform, at);
    };
    CHECK(instance != Guid{} && matches());

    REQUIRE(game.world->RequestLevelReload(first));
    CHECK(matches());
    game.instances->Advance();
    CHECK(game.SourceOf(actor).instance == Guid{});
    CHECK(game.SourceOf(actor).level.IsNull());
    const ObjectHandle second = game.StepUntilReplaced(actor, first);
    REQUIRE(!second.IsNull());
    CHECK(matches());

    const ObjectHandle inner = game.FirstActor<LevelInstanceActor>(second);
    REQUIRE(!inner.IsNull());
    REQUIRE(!game.StepUntilReplaced(inner, ObjectHandle{}).IsNull());
    CHECK(game.SourceOf(inner).instance == Guid{});

    // 다른 길로 내려가도 비운다.
    REQUIRE(game.world->DestroyLevel(second));
    CHECK(game.SourceOf(actor).instance == Guid{});
}

// 서버에서 받은 Actor는 자기 level이 아니라 서버의 값으로 읽는다. 값이 비면 내리고, 바뀌면 바꾼다.
TEST(LevelInstance_ReceivedActorFollowsTheServer) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-received");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(20, true, WorldKind::Game, false));
    const ObjectHandle actor = game.SpawnReceived(At(0.0, RuntimeY, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(game.Steps(3));
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(game.loader->Stats().requests == 0);

    // 자리도 Actor의 자리가 아니라 서버의 값이다.
    const Transform at = OuterInstanceTransform();
    LevelInstanceSource source{ServerGuid, FixedId(InnerId), at};
    REQUIRE(game.ReceiveSource(actor, source));
    const ObjectHandle first = game.StepUntilReplaced(actor, ObjectHandle{});
    REQUIRE(!first.IsNull());
    CHECK(game.InstanceGuid(first) == ServerGuid && game.IsLevelOf(first, InnerId));
    CHECK(NearTransform(game.LevelTransformOf(first), at));

    // 부탁으로 다시 올려도 서버의 값은 그대로다.
    REQUIRE(game.world->RequestLevelReload(first));
    const ObjectHandle second = game.StepUntilReplaced(actor, first);
    REQUIRE(!second.IsNull());
    CHECK(game.InstanceGuid(second) == ServerGuid);
    CHECK(game.SourceOf(actor).instance == ServerGuid);

    // 서버가 내렸다.
    const uint32 requests = game.loader->Stats().requests;
    REQUIRE(game.ReceiveSource(actor, {}));
    REQUIRE(game.Steps(4));
    CHECK(!game.LevelAlive(second));
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(game.loader->Stats().requests == requests);

    // 빈 값을 거치지 않고 바뀌어도 새 값으로 간다. Guid가 같으면 옛 Level을 기다린다.
    REQUIRE(game.ReceiveSource(actor, source));
    const ObjectHandle third = game.StepUntilReplaced(actor, ObjectHandle{});
    REQUIRE(!third.IsNull());
    source.transform = At(0.0, SecondRuntimeY, 0.0);
    REQUIRE(game.ReceiveSource(actor, source));
    const ObjectHandle fourth = game.StepUntilReplaced(actor, third);
    REQUIRE(!fourth.IsNull());
    CHECK(game.InstanceGuid(fourth) == ServerGuid);
    CHECK(NearTransform(game.LevelTransformOf(fourth), source.transform));
    source = {OtherServerGuid, FixedId(OuterId), at};
    REQUIRE(game.ReceiveSource(actor, source));
    const ObjectHandle fifth = game.StepUntilReplaced(actor, fourth);
    REQUIRE(!fifth.IsNull());
    CHECK(game.InstanceGuid(fifth) == OtherServerGuid && game.IsLevelOf(fifth, OuterId));
    CHECK(logs.Count() == 0);
}

// 읽는 도중에 값이 바뀌면 앞의 요청을 버린다. 여러 번 바뀌면 마지막 값이다.
TEST(LevelInstance_ReceivedSourceChangesWhileLoading) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-received-late");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(21, true, WorldKind::Game, false));
    const ObjectHandle actor = game.SpawnReceived(At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    const LevelInstanceSource outer{ServerGuid, FixedId(OuterId), Transform{}};
    const LevelInstanceSource inner{OtherServerGuid, FixedId(InnerId), Transform{}};
    REQUIRE(game.ReceiveSource(actor, outer));
    game.instances->Advance();
    REQUIRE(game.State(actor) == LevelInstanceState::Loading);
    REQUIRE(game.ReceiveSource(actor, inner));
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(game.loader->Stats().cancelled == 1);
    ObjectHandle level = game.StepUntilReplaced(actor, ObjectHandle{});
    REQUIRE(!level.IsNull());
    CHECK(game.InstanceGuid(level) == OtherServerGuid && game.IsLevelOf(level, InnerId));
    CHECK(game.loader->Stats().loaded == 1);

    REQUIRE(game.ReceiveSource(actor, {}) && game.ReceiveSource(actor, inner) &&
            game.ReceiveSource(actor, outer));
    level = game.StepUntilReplaced(actor, level);
    REQUIRE(!level.IsNull());
    CHECK(game.InstanceGuid(level) == ServerGuid);
    CHECK(game.loader->Stats().loaded == 2);

    // 읽는 도중에 비면 읽지 않은 것이 된다.
    REQUIRE(game.ReceiveSource(actor, inner));
    REQUIRE(game.StepUntil(
        [&]() noexcept { return game.State(actor) == LevelInstanceState::Loading; }));
    REQUIRE(game.ReceiveSource(actor, {}) && game.Steps(4));
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(game.loader->Stats().cancelled == 2 && game.loader->Stats().live == 0);
    CHECK(logs.Count() == 0);
}

// 읽지 못한 뒤에도 서버의 새 값은 다시 읽는다.
TEST(LevelInstance_ReceivedSourceRetriesAfterFailure) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-received-retry");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(22, true, WorldKind::Game, false));
    const ObjectHandle actor = game.SpawnReceived(At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(game.ReceiveSource(actor, {ServerGuid, FixedId(UncookedId), Transform{}}));
    REQUIRE(
        game.StepUntil([&]() noexcept { return game.State(actor) == LevelInstanceState::Failed; }));
    CHECK(logs.Count() == 1);
    REQUIRE(game.ReceiveSource(actor, {OtherServerGuid, FixedId(InnerId), Transform{}}));
    REQUIRE(!game.StepUntilReplaced(actor, ObjectHandle{}).IsNull());
    CHECK(logs.Count() == 1);
}

// 클라이언트에서도 레벨에 놓인 것과 스스로 만든 것은 자기 값으로 읽는다.
TEST(LevelInstance_ClientLoadsItsOwnInstances) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-client-own");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(23, true, WorldKind::Game, false));
    const ObjectHandle outer = game.SpawnInstance(OuterId, At(0.0, RuntimeY, 0.0));
    REQUIRE(!outer.IsNull());
    const ObjectHandle outerLevel = game.StepUntilReplaced(outer, ObjectHandle{});
    REQUIRE(!outerLevel.IsNull());
    CHECK(game.SourceOf(outer).instance == Guid{});
    const ObjectHandle inner = game.FirstActor<LevelInstanceActor>(outerLevel);
    REQUIRE(!inner.IsNull());
    // 복제하는 레벨의 Actor는 편입 때 받은 것이 된다.
    REQUIRE(game.world->MarkActorReceived(inner));
    const ObjectHandle innerLevel = game.StepUntilReplaced(inner, ObjectHandle{});
    REQUIRE(!innerLevel.IsNull());
    CHECK(game.IsLevelOf(innerLevel, InnerId));
    REQUIRE(game.ReceiveSource(inner, {ServerGuid, FixedId(OuterId), Transform{}}));
    REQUIRE(game.Steps(4));
    CHECK(game.instances->GetLoadedLevel(inner) == innerLevel);
    CHECK(logs.Count() == 0);
}

namespace {

// 편입하는 도중에 그 Level을 없애는 게임 코드다. 레벨의 배치까지 만든 때에 돈다.
class LevelRemover final : public WorldSaveSource {
public:
    Result<void> OnMainLevelPreparing(World&, AssetId) noexcept override {
        return Result<void>::Success();
    }

    bool HasSavedValues() const noexcept override {
        return false;
    }

    bool IsRespawning() const noexcept override {
        return false;
    }

    Result<void> ApplySavedValues(ConstructionContext&,
                                  Span<const StagedSavedActor>) noexcept override {
        return Result<void>::Success();
    }

    SavedActorArrival OnActorArriving(World&, ObjectHandle, const Guid&) noexcept override {
        return {};
    }

    void OnLevelReady(World& world, ObjectHandle level) noexcept override {
        ++calls;
        CHECK(world.DestroyLevel(level));
    }

    void OnPrefabSpawned(World&, const SpawnedPrefabInstance&) noexcept override {
    }

    void OnActorDestroyed(World&, ObjectHandle, const Guid&, bool) noexcept override {
    }

    Result<void> ApplySavedChildValues(ConstructionContext&,
                                       const SavedChildActor&) noexcept override {
        return Result<void>::Success();
    }

    void OnChildActorArriving(World&, const SavedChildActor&) noexcept override {
    }

    void OnChildActorEnded(const Guid&, bool) noexcept override {
    }

    uint32 calls = 0;
};

// 편입이 끝났다는 알림 안에서 한 번 다시 올리라고 부탁한다.
struct ReloadOnce {
    static void OnLevel(void* owner, World& world, ObjectHandle level,
                        LevelChange change) noexcept {
        auto& self = *static_cast<ReloadOnce*>(owner);
        if (change == LevelChange::AdoptionFinished && self.first.IsNull()) {
            self.first = level;
            self.asked = world.RequestLevelReload(level).IsOk();
        }
    }

    ObjectHandle first;
    bool asked = false;
};

} // namespace

// 편입하는 동안 게임이 그 레벨을 없앴으면 올린 것이 아니다. 서버의 값도 채우지 않고, 스스로 다시
// 읽지 않는다.
TEST(LevelInstance_LevelRemovedWhileAdopting) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-removed-adopting");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(24));
    LevelRemover remover;
    REQUIRE(game.world->SetSaveSource(&remover));
    const ObjectHandle actor = game.SpawnInstance(InnerId, At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(game.StepUntil([&]() noexcept { return remover.calls != 0; }));
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(game.SourceOf(actor).instance == Guid{});
    CHECK(game.instances->GetLoadedLevel(actor).IsNull());
    REQUIRE(game.Steps(4));
    CHECK(remover.calls == 1 && game.State(actor) == LevelInstanceState::None);
    REQUIRE(game.world->SetSaveSource(nullptr));
    REQUIRE(game.world->DestroyActor(actor));
    REQUIRE(game.Steps(2));
    CHECK(logs.Count() == 0);
}

// 편입 알림 안의 부탁은 다 읽은 뒤에 한다.
TEST(LevelInstance_ReloadAskedWhileAdopting) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-reload-adopting");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(25));
    ReloadOnce asker;
    REQUIRE(game.world->AddLevelListener(&ReloadOnce::OnLevel, &asker));
    const ObjectHandle actor = game.SpawnInstance(InnerId, At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(game.StepUntil([&]() noexcept { return !asker.first.IsNull(); }));
    CHECK(asker.asked);
    const ObjectHandle second = game.StepUntilReplaced(actor, asker.first);
    REQUIRE(!second.IsNull());
    CHECK(game.SourceOf(actor).instance == game.InstanceGuid(second));
    REQUIRE(game.Steps(4));
    CHECK(game.instances->GetLoadedLevel(actor) == second);
    CHECK(game.loader->Stats().requests == 2);
    REQUIRE(game.world->RemoveLevelListener(&ReloadOnce::OnLevel, &asker));
    CHECK(logs.Count() == 0);
}

// 서버의 새 값을 기다리던 옛 Level이 먼저 없어져도 새 값으로 읽는다. 부탁만 있었으면 게임이 없앤
// 대로 둔다.
TEST(LevelInstance_ReceivedSourceSurvivesTheOldLevel) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-received-removed");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(26, true, WorldKind::Game, false));
    const ObjectHandle actor = game.SpawnReceived(At(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(game.ReceiveSource(actor, {ServerGuid, FixedId(InnerId), Transform{}}));
    const ObjectHandle first = game.StepUntilReplaced(actor, ObjectHandle{});
    REQUIRE(!first.IsNull());
    REQUIRE(game.ReceiveSource(actor, {OtherServerGuid, FixedId(InnerId), Transform{}}));
    REQUIRE(game.world->DestroyLevel(first));
    CHECK(game.State(actor) == LevelInstanceState::None);
    const ObjectHandle second = game.StepUntilReplaced(actor, first);
    REQUIRE(!second.IsNull());
    CHECK(game.InstanceGuid(second) == OtherServerGuid);

    REQUIRE(game.world->RequestLevelReload(second));
    REQUIRE(game.world->DestroyLevel(second));
    REQUIRE(game.Steps(4));
    CHECK(game.State(actor) == LevelInstanceState::None);
    CHECK(game.loader->Stats().requests == 2);
    CHECK(logs.Count() == 0);
}

// 클라이언트에서 관심 밖으로 나갔다 바로 돌아온 Actor다. 앞의 Actor가 정리될 때까지 기다린다. 살아
// 있는 둘이 같은 Guid를 가리키면 기다리지 않고 실패를 알린다.
TEST(LevelInstance_ReceivedActorReplacesADyingOne) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-received-twice");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(27, true, WorldKind::Game, false));
    const LevelInstanceSource source{ServerGuid, FixedId(InnerId), Transform{}};
    const ObjectHandle gone = game.SpawnReceived(At(0.0, 0.0, 0.0));
    REQUIRE(!gone.IsNull() && game.ReceiveSource(gone, source));
    const ObjectHandle first = game.StepUntilReplaced(gone, ObjectHandle{});
    REQUIRE(!first.IsNull());
    REQUIRE(game.world->DestroyActor(gone));
    const ObjectHandle back = game.SpawnReceived(At(0.0, 0.0, 0.0));
    REQUIRE(!back.IsNull() && game.ReceiveSource(back, source));
    // 앞의 Actor는 아직 정리되지 않았다.
    game.instances->Advance();
    CHECK(game.State(back) == LevelInstanceState::None);
    CHECK(game.loader->Stats().requests == 1);
    const ObjectHandle second = game.StepUntilReplaced(back, first);
    REQUIRE(!second.IsNull());
    CHECK(game.InstanceGuid(second) == ServerGuid && logs.Count() == 0);

    const ObjectHandle twin = game.SpawnReceived(At(0.0, 0.0, 0.0));
    REQUIRE(!twin.IsNull() && game.ReceiveSource(twin, source));
    REQUIRE(
        game.StepUntil([&]() noexcept { return game.State(twin) == LevelInstanceState::Failed; }));
    CHECK(game.instances->GetLoadedLevel(back) == second);
    CHECK(logs.Count() == 1);
}

// key가 없는 레벨에 놓인 것은 실행 중에 만든 것처럼 서버의 값을 채운다.
TEST(LevelInstance_KeylessLevelsReportTheirSource) {
    InstanceLogs logs;
    REQUIRE(logs.started);
    PlacementScene scene("level-instance-keyless");
    REQUIRE(scene.ready);
    InstanceScene game(scene);
    REQUIRE(game.Prepare());
    REQUIRE(game.StartWorld(28));
    Allocator& allocator = scene.env.allocator;
    Array<uint8> bytes(allocator);
    {
        WorldDesc desc;
        desc.name = "LevelInstanceAuthor";
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c564c49ull, 29};
        desc.objects.names = &scene.names;
        desc.timeStep = {FrameSeconds, 0.25, 8};
        auto author = UniquePtr<World>::TryMake(allocator, allocator, scene.env.types, desc);
        REQUIRE(author && author.Value()->Initialize());
        World& source = *author.Value();
        auto level = source.CreateLevel("Keyless");
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        auto actor = source.SpawnActor<LevelInstanceActor>(params);
        REQUIRE(actor);
        REQUIRE(
            source.With<LevelInstanceActor>(actor.Value(), [](LevelInstanceActor& value) noexcept {
                return value.level.TryAssign(FixedId(InnerId), "");
            }));
        auto saved = SaveObjectGraph(allocator, source.Objects(), source.Access(), level.Value());
        REQUIRE(saved);
        bytes = Move(saved.Value());
        REQUIRE(source.Shutdown());
    }

    for (const bool keyed : {false, true}) {
        auto permit = game.world->BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions load;
        load.worldOnlyCreationKey = permit.Value().CreationKey();
        auto root = LoadObjectGraph(allocator, game.world->Objects(), scene.env.types,
                                    game.world->Access(), bytes.View(), load);
        REQUIRE(root);
        LevelAdoptOptions options;
        options.levelInstanceGuid = keyed ? OuterLoadGuid : Guid{};
        auto adopted = game.world->AdoptLevel(Move(root.Value()), Move(options));
        REQUIRE(adopted);
        const ObjectHandle placed = game.FirstActor<LevelInstanceActor>(adopted.Value().level);
        REQUIRE(!placed.IsNull() && game.world->IsActorFromLevel(placed));
        const ObjectHandle level = game.StepUntilReplaced(placed, ObjectHandle{});
        REQUIRE(!level.IsNull());
        CHECK(game.SourceOf(placed).instance == (keyed ? Guid{} : game.InstanceGuid(level)));
    }

    CHECK(logs.Count() == 0);
}

} // namespace rocks::level_instance_tests_file
