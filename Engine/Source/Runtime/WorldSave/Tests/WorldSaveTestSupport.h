#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldSave/WorldSaveSubsystem.h>
#include <WorldTestFixtures/WorldSaveFixture.generated.h>
#include <WorldTestFixtures/WorldSaveFixture.h>

// World 상태 저장 시험의 공용 장면이다(Docs/Design/SaveGame.ko.md 7절): 편집 World에서 레벨 본문을
// 만들고 WorldSaveSubsystem이 있는 게임 World에 올리고 내린다.
namespace rocks::world_save_test {

using world_fixture::WorldSaveBattery;
using world_fixture::WorldSaveCrate;
using world_fixture::WorldSaveDrop;
using world_fixture::WorldSaveLinkActor;

// 레벨 Actor의 Entity ID다. 레벨을 고친 뒤에도 같은 Actor로 본다.
constexpr Guid FirstEntity{0x57535645ull, 1};
constexpr Guid SecondEntity{0x57535645ull, 2};
// 게임이 만든 물건의 Entity ID다.
constexpr Guid DropEntity{0x57535645ull, 10};
// 레벨 에셋의 ID다.
constexpr AssetId MapAsset{Guid{0x5753564dull, 1}};
constexpr double FrameSeconds = 1.0 / 60.0;

// 레벨이 준 값과 게임이 바꾼 값이다.
constexpr int32 LevelCoins = 5;
constexpr int32 ChangedCoins = 9;

// needle이 든 level 로그를 센다.
class LogCounter final : public RuntimeLogSink {
public:
    LogCounter(const char* needle, LogLevel level) noexcept : needle_(needle), level_(level) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == level_ && event.message.Contains(StringView(needle_))) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;

private:
    const char* needle_;
    LogLevel level_;
};

struct LogProbe {
    explicit LogProbe(const char* needle, LogLevel level = LogLevel::Warning) noexcept
        : counter(needle, level), logs(allocator, Config()), installed(logs) {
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

    LogCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// body를 world에 올릴 준비를 한다.
inline Result<PreparedLevel> PrepareBody(Allocator& allocator, World& world,
                                         const LevelBodyEncodeResult& body,
                                         LevelAdoptOptions options) noexcept {
    using Out = Result<PreparedLevel>;
    WorldBodyLoadOptions load;
    load.configuration = ClassDefaultsConfiguration::Editor;
    auto stage = BeginLevelBody(
        allocator, world.Objects(), world.Objects().Types(), world.Access(), body.bytes.View(),
        WorldBodyTables{body.description.types.View(), body.description.subobjects.View()}, load);
    if (!stage) {
        return Out::Failure(stage.Error());
    }

    if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
        return Out::Failure(valid.Error());
    }

    return PrepareLevelBody(allocator, world, *stage.Value(), Move(options));
}

// World fixture의 타입을 등록한다.
Result<void> RegisterFixtureTypes(ModuleRegistration& modules) noexcept;

struct SaveScene {
    // authority가 거짓이면 world는 클라이언트의 World다. extra는 world에만 더하는 Subsystem이다.
    explicit SaveScene(uint64 context, WorldKind kind = WorldKind::Game, bool authority = true,
                       const WorldSubsystemType* extra = nullptr) noexcept
        : types(allocator), modules(types, allocator), context_(context * 100) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterFixtureTypes(modules).IsOk();
        world = MakeWorld(kind, authority, extra);
        if (world.Get() != nullptr) {
            save = world->GetSubsystem<WorldSaveSubsystem>();
            ready = registered && (kind != WorldKind::Game || world->BeginPlay().IsOk());
        }
    }

    ~SaveScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister());
    }

    UniquePtr<World> MakeWorld(WorldKind kind, bool authority = true,
                               const WorldSubsystemType* extra = nullptr) noexcept {
        WorldSubsystemType subsystems[3] = {WorldSaveSubsystem::Type(),
                                            WorldSaveSubsystem::ClientGuardType()};
        usize count = 2;
        if (extra != nullptr) {
            subsystems[count++] = *extra;
        }

        WorldDesc desc;
        desc.name = "WorldSave";
        desc.context = {0x57535654ull, context_++};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.hasAuthority = authority;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, count);
        auto made = UniquePtr<World>::TryMake(allocator, failing, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return UniquePtr<World>();
        }

        return Move(made.Value());
    }

    // build(World&, ObjectHandle level) → bool이 채운 레벨의 본문을 만든다.
    template <class Build>
    bool Author(LevelBodyEncodeResult& body, Build&& build) noexcept {
        UniquePtr<World> source = MakeWorld(WorldKind::Editor);
        if (source.Get() == nullptr) {
            return false;
        }

        auto level = source->CreateLevel("Map");
        const bool encoded = level && build(*source, level.Value()) &&
                             EncodeLevelBody(allocator, source->Objects(), types, source->Access(),
                                             level.Value(), LevelSaveConfig::Editor, body)
                                 .IsOk();
        return source->Shutdown().IsOk() && encoded;
    }

    Result<PreparedLevel> Prepare(const LevelBodyEncodeResult& body,
                                  LevelAdoptOptions options = {}) noexcept {
        return PrepareBody(allocator, *world, body, Move(options));
    }

    // 본문을 게임 World에 올린다. 올리지 못하면 null이다.
    ObjectHandle Load(const LevelBodyEncodeResult& body, LevelAdoptOptions options = {}) noexcept {
        auto prepared = Prepare(body, Move(options));
        if (!prepared) {
            return {};
        }

        auto adopted = AdoptPreparedLevel(*world, Move(prepared.Value()));
        return adopted ? adopted.Value().level : ObjectHandle{};
    }

    // 레벨을 내리고 회수될 때까지 진행한다.
    bool Unload(ObjectHandle level) noexcept {
        return world->DestroyLevel(level).IsOk() && Frame() && !world->HasLevel(level);
    }

    bool Frame() noexcept {
        return world->Tick(FrameSeconds).IsOk();
    }

    ObjectHandle Find(const Guid& entity) const noexcept {
        return world->FindActorByEntityId(entity);
    }

    // entity의 T에 use(T&)를 부른다. 없으면 거짓이다.
    template <class T, class Use>
    bool Edit(const Guid& entity, Use&& use) noexcept {
        return world->With<T>(Find(entity), [&](T& value) noexcept { use(value); }).IsOk();
    }

    int32 Coins(const Guid& entity) noexcept {
        auto coins = world->With<WorldSaveCrate>(
            Find(entity), [](WorldSaveCrate& crate) noexcept { return crate.coins; });
        return coins ? coins.Value() : -1;
    }

    bool SetCoins(const Guid& entity, int32 coins) noexcept {
        return Edit<WorldSaveCrate>(
            entity, [coins](WorldSaveCrate& crate) noexcept { crate.coins = coins; });
    }

    SystemAllocator allocator;
    // World가 쓴다. 시험이 정하지 않으면 실패하지 않는다.
    test::NFailAllocator failing{allocator};
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    WorldSaveSubsystem* save = nullptr;
    bool registered = false;
    bool ready = false;

private:
    uint64 context_;
};

inline ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

inline Vec3d RootLocation(World& world, ObjectHandle actor) noexcept {
    auto at = world.With<SceneComponent>(RootOf(world, actor),
                                         [](SceneComponent& scene) noexcept -> Result<Transform> {
                                             return scene.TryWorldTransform();
                                         });
    return at ? at.Value().translation : Vec3d(-1.0, -1.0, -1.0);
}

inline bool MoveRoot(World& world, ObjectHandle actor, const Vec3d& to) noexcept {
    return world
        .With<SceneComponent>(RootOf(world, actor),
                              [&](SceneComponent& scene) noexcept {
                                  Transform at = scene.RelativeTransform();
                                  at.translation = to;
                                  return scene.SetRelativeTransform(at);
                              })
        .IsOk();
}

template <class T>
ObjectHandle SpawnAs(World& world, ObjectHandle level, const Guid& entity) noexcept {
    SpawnParams params;
    params.level = level;
    params.entityGuid = entity;
    auto actor = world.SpawnActor<T>(params);
    return actor ? actor.Value() : ObjectHandle{};
}

// 루트가 없는 상자다.
inline ObjectHandle SpawnCrate(World& world, ObjectHandle level, const Guid& entity,
                               int32 coins = LevelCoins) noexcept {
    const ObjectHandle actor = SpawnAs<WorldSaveCrate>(world, level, entity);
    (void)world.With<WorldSaveCrate>(
        actor, [coins](WorldSaveCrate& crate) noexcept { crate.coins = coins; });
    return actor;
}

// actor에 전지 Component를 붙이고 루트로 삼는다. 충전량이 charge이고 자리가 at이다.
inline ObjectHandle AddBatteryRoot(World& world, ObjectHandle actor, int32 charge,
                                   const Vec3d& at = {}) noexcept {
    auto battery = world.AddComponent<WorldSaveBattery>(actor);
    if (!battery ||
        !world.With<WorldSaveBattery>(
            battery.Value(),
            [charge](WorldSaveBattery& value) noexcept { value.charge = charge; }) ||
        !world.With<Actor>(
            actor,
            [&](Actor& value) noexcept { return value.SetRootComponent(battery.Value()); }) ||
        !MoveRoot(world, actor, at)) {
        return {};
    }

    return battery.Value();
}

// World와 함께 저장할 물건을 level에 만든다. 루트의 World 위치는 at에 기본 자리를 더한 것이다.
inline ObjectHandle SpawnDrop(World& world, ObjectHandle level, const Guid& entity, int32 coins,
                              const Vec3d& at = {}) noexcept {
    SpawnParams params = SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One()), level);
    params.entityGuid = entity;
    auto drop = world.SpawnActor<WorldSaveDrop>(params);
    if (!drop) {
        return {};
    }

    (void)world.With<WorldSaveDrop>(drop.Value(), [coins](WorldSaveDrop& value) noexcept {
        value.coins = coins;
        value.SetSavesWithWorld(true);
    });
    return drop.Value();
}

struct DropView {
    int32 coins = -1;
    int32 coinsAtAwake = -1;
    int32 charge = -1;
    bool saves = false;
};

inline DropView ReadDrop(World& world, const Guid& entity) noexcept {
    const ObjectHandle actor = world.FindActorByEntityId(entity);
    auto read = world.With<WorldSaveDrop>(actor, [](WorldSaveDrop& value) noexcept {
        return DropView{value.coins, value.coinsAtAwake, -1, value.SavesWithWorld()};
    });
    if (!read) {
        return {};
    }

    DropView view = read.Value();
    (void)world.With<WorldSaveBattery>(
        RootOf(world, actor),
        [&](WorldSaveBattery& battery) noexcept { view.charge = battery.charge; });
    return view;
}

} // namespace rocks::world_save_test
