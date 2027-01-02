#pragma once

// 식생을 보이는 시험의 공용 틀이다(Docs/Design/Foliage 8.5절): 쿠킹한 메시와 식생 타입을 가진 에셋
// 관리자, 엔진이 싣는 충돌 profile과 식생 콘솔 변수를 읽은 설정, 그 둘을 쓰는 World. 에셋이
// 준비되는 때는 시험이 정한다(Settle).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../../../../../Source/Runtime/Ai/Tests/AiCookedSceneSupport.h"
#include "../../../../../../Source/Runtime/Collision/Tests/CollisionConfigTestSupport.h"
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageInstancedStaticMeshComponent.generated.h>
#include <Foliage/Display/FoliageInstancedStaticMeshComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageConsoleSettings.h>
#include <Foliage/FoliageModule.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ClassRef.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

namespace rocks::test::foliage_display {

// 에셋의 번호다(asset_test::FixedId).
inline constexpr uint64 PlantMesh = 0x7f20;
inline constexpr uint64 GrassType = 0x7f21;
inline constexpr uint64 TreeType = 0x7f22;
inline constexpr uint64 BushType = 0x7f23;
inline constexpr uint64 LeafMesh = 0x7f24;
inline constexpr uint64 PieceType = 0x7f25;
inline constexpr uint64 MissingType = 0x7f2f;

// 충돌 profile의 이름이다(Engine/Config/Engine.json5).
inline constexpr StringView TreeProfile = "BlockAll";

// 쿠킹한 메시 하나와 식생 타입들이다. 다시 저장하는 시험은 고친 판을 하나 더 만든다.
class PlantAssets {
public:
    explicit PlantAssets(uint64 contextHigh) noexcept : cooked(env, contextHigh) {
        cooked.refreshable = true;
        isReady = env.Ready() && RegisterWorldIntegrationTypes(env.modules) &&
                  RegisterFoliageTypes(env.modules) && AddPlantMesh();
    }

    ~PlantAssets() {
        if (cooked.manager) {
            CHECK(cooked.manager->Shutdown());
            cooked.manager.Reset();
        }
    }

    PlantAssets(const PlantAssets&) = delete;
    PlantAssets& operator=(const PlantAssets&) = delete;

    template <class Fill>
    bool AddType(uint64 id, Fill&& fill) noexcept {
        return AddMeshType(id, mesh_, fill);
    }

    // mesh를 놓는 타입을 더한다. null이면 메시가 없는 타입이다.
    template <class Fill>
    bool AddMeshType(uint64 id, ObjectHandle mesh, Fill&& fill) noexcept {
        ObjectRegistry& registry = *env.source;
        auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                                  PackageKind::Cooked);
        if (!isReady || !package) {
            return false;
        }

        const ObjectHandle type = asset_test::Make<FoliageTypeStaticMesh>(
            registry, GeneratedType<FoliageTypeStaticMesh>::Id(), package.Value().Handle(), "");
        const bool isFilled = asset_test::WithBorrow<FoliageTypeStaticMesh>(
            registry, type, [&](FoliageTypeStaticMesh& value) noexcept {
                fill(value);
                return registry.SetReference(registry.OwnerAccess(), type, value.mesh, mesh).IsOk();
            });
        return isFilled && cooked.Add(Move(package.Value()), id);
    }

    // actorClass를 놓는 타입을 더한다.
    bool AddActorType(uint64 id, ClassRef<Actor> actorClass) noexcept {
        ObjectRegistry& registry = *env.source;
        auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                                  PackageKind::Cooked);
        if (!isReady || !package) {
            return false;
        }

        const ObjectHandle type = asset_test::Make<FoliageTypeActor>(
            registry, GeneratedType<FoliageTypeActor>::Id(), package.Value().Handle(), "");
        const bool isFilled = asset_test::WithBorrow<FoliageTypeActor>(
            registry, type, [&](FoliageTypeActor& value) noexcept {
                value.actorClass = actorClass;
                return true;
            });
        return isFilled && cooked.Add(Move(package.Value()), id);
    }

    // 정적 메시만 그리는 Actor 타입(staticMeshOnly)을 더한다. meshes마다 조각 하나이고 fill이
    // 자리와 값을 채운다.
    template <class Fill>
    bool AddPieceType(uint64 id, Span<const ObjectHandle> meshes, Fill&& fill) noexcept {
        ObjectRegistry& registry = *env.source;
        auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                                  PackageKind::Cooked);
        if (!isReady || !package) {
            return false;
        }

        const ObjectAccessContext access = registry.OwnerAccess();
        const ObjectHandle type = asset_test::Make<FoliageTypeActor>(
            registry, GeneratedType<FoliageTypeActor>::Id(), package.Value().Handle(), "");
        const bool isFilled = asset_test::WithBorrow<FoliageTypeActor>(
            registry, type, [&](FoliageTypeActor& value) noexcept {
                value.actorClass = ClassRef<Actor>::Of<Actor>();
                value.staticMeshOnly = true;
                for (const ObjectHandle mesh : meshes) {
                    auto index = registry.AddElement(access, type, value.pieces);
                    if (!index ||
                        !registry.SetElementReference(access, type, value.pieces, index.Value(),
                                                      value.pieces[index.Value()].mesh, mesh)) {
                        return false;
                    }
                }

                fill(value);
                return true;
            });
        return isFilled && cooked.Add(Move(package.Value()), id);
    }

    // 가로세로 20 cm, 높이 20 cm인 메시다. 충돌은 같은 크기의 상자다.
    ObjectHandle Plant() const noexcept {
        return mesh_;
    }

    // Plant와 같은 모양의 다른 메시를 더한다. 실패하면 null이다.
    ObjectHandle AddLeafMesh() noexcept {
        return AddMesh(LeafMesh, &FillPlantMesh);
    }

    // 식생이 아닌 메시를 하나 더한다. fill은 메시와 그 핸들을 받아 성공했는지를 돌려준다. bulk는
    // Publish가 끝날 때까지 살아야 한다. 메시를 돌려주고 실패하면 null이다.
    template <class Fill>
    ObjectHandle AddMesh(uint64 id, Fill&& fill, PackageBulkSource* bulk = nullptr) noexcept {
        ObjectRegistry& registry = *env.source;
        auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                                  PackageKind::Cooked);
        if (!package) {
            return {};
        }

        const ObjectHandle mesh = asset_test::Make<StaticMesh>(
            registry, GeneratedType<StaticMesh>::Id(), package.Value().Handle(), "");
        const bool isFilled = asset_test::WithBorrow<StaticMesh>(
            registry, mesh, [&](StaticMesh& value) noexcept { return fill(value, mesh); });
        return isFilled && cooked.Add(Move(package.Value()), id, bulk) ? mesh : ObjectHandle{};
    }

    asset_test::AssetEnv env;
    ai_cooked::AiCookedScene cooked;
    bool isReady = false;

private:
    static bool FillPlantMesh(StaticMesh& value, ObjectHandle) noexcept {
        value.renderData.box.min = Vec3d(-10.0, -10.0, 0.0);
        value.renderData.box.max = Vec3d(10.0, 10.0, 20.0);
        value.renderData.sphereRadius = 20.0;
        CollisionBox box;
        box.center = Vec3d(0.0, 0.0, 10.0);
        box.size = Vec3d(20.0, 20.0, 20.0);
        value.complexity = CollisionComplexity::SimpleAsComplex;
        return value.simpleCollision.boxes.TryPushBack(box).IsOk();
    }

    bool AddPlantMesh() noexcept {
        mesh_ = AddMesh(PlantMesh, &FillPlantMesh);
        return !mesh_.IsNull();
    }

    ObjectHandle mesh_;
};

// 한 범주의 Warning과 Error를 센다.
class FoliageLogCounter final : public RuntimeLogSink {
public:
    explicit FoliageLogCounter(StringView counted) noexcept : category(counted) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == category) {
            warnings += event.level == LogLevel::Warning ? 1 : 0;
            errors += event.level == LogLevel::Error ? 1 : 0;
        }

        return Result<void>::Success();
    }

    StringView category;
    uint32 warnings = 0;
    uint32 errors = 0;
};

struct FoliageLogs {
    explicit FoliageLogs(StringView category = "Foliage") noexcept
        : counter(category), logs(allocator, Config()), installed(logs) {
        CHECK(logs.Start() && logs.AddSink(counter));
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return counter.warnings;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return counter.errors;
    }

    FoliageLogCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
};

// 엔진의 충돌 profile과 식생 콘솔 변수가 있는 설정이다.
struct FoliageConfig {
    FoliageConfig() noexcept {
        config::ConfigContext& context = fixture.Context();
        StringBuilder<> text(allocator);
        isReady = RegisterCollisionTypes(fixture.registration) &&
                  context.RegisterSettings<CollisionSettings>() &&
                  foliage::RegisterFoliageConsoleSettings(context) &&
                  collision::ExtractCollisionSection(allocator, text) &&
                  context.AddLayerText(config::ConfigLayer::Engine, "Engine.json5", "Engine",
                                       "<engine>", text.View()) &&
                  context.Sync() && context.CompleteStartup();
    }

    bool Execute(StringView line) noexcept {
        return fixture.Context().ExecuteConsoleLine(line, nullptr) && fixture.Context().Sync();
    }

    SystemAllocator allocator;
    config::ConfigFixture fixture{config::DevelopmentRules()};
    bool isReady = false;
};

// 식생 Subsystem이 있는 World다. extra는 더 넣을 Subsystem이다(예: 물리). assets가 이 World보다
// 오래 산다.
struct FoliageWorldRig {
    // 타입, 메시, 메시가 부르는 것의 순으로 읽는다. 넉넉히 둔 상한이다.
    static constexpr uint32 MaxAssetRounds = 8;

    explicit FoliageWorldRig(PlantAssets& plants, WorldKind kind = WorldKind::Game,
                             Span<const WorldSubsystemType> extra = {},
                             bool isDedicatedServer = false) noexcept
        : assets(plants) {
        Array<WorldSubsystemType> subsystems(allocator);
        CHECK(subsystems.TryAppend(extra) && subsystems.TryPushBack(ComponentAssetLoader::Type()) &&
              subsystems.TryPushBack(FoliageWorldSubsystem::Type()));
        WorldDesc desc;
        desc.name = "Foliage";
        desc.context = {0x464f4c57ull, 1};
        desc.timeStep = {ai_cooked::FrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.isDedicatedServer = isDedicatedServer;
        desc.objects.names = assets.env.source->Names();
        desc.subsystems = subsystems.View();
        desc.settings = &config.fixture.Context();
        auto made = UniquePtr<World>::TryMake(allocator, allocator, assets.env.types, desc);
        if (!config.isReady || !assets.cooked.manager || !made) {
            return;
        }

        world = Move(made.Value());
        isReady =
            world->Initialize() &&
            world->GetSubsystem<ComponentAssetLoader>()->BindManager(*assets.cooked.manager) &&
            (kind == WorldKind::Editor || world->BeginPlay());
    }

    // 닫힌 World의 요청은 에셋 관리자가 다음 Pump에 놓는다.
    ~FoliageWorldRig() {
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
            CHECK(assets.cooked.manager->Pump());
        }
    }

    FoliageWorldRig(const FoliageWorldRig&) = delete;
    FoliageWorldRig& operator=(const FoliageWorldRig&) = delete;

    FoliageWorldSubsystem& Foliage() noexcept {
        return *world->GetSubsystem<FoliageWorldSubsystem>();
    }

    bool Tick() noexcept {
        return world->Tick(ai_cooked::FrameSeconds).IsOk();
    }

    // 새로 놓은 식생의 타입을 읽고 한 번 놓는다. 타입은 Tick이 요청하고, 읽은 에셋은 관리자의
    // Pump가 알린다. 다시 저장한 에셋은 게임처럼 프레임마다 다시 요청한다.
    bool LoadAndPlace() noexcept {
        world->GetSubsystem<ComponentAssetLoader>()->RequestChangedAssets();
        return Tick() && assets.cooked.Settle() && Tick();
    }

    // 놓은 컴포넌트가 요청한 메시까지 다 읽는다.
    bool Settle() noexcept {
        for (uint32 round = 0; round < MaxAssetRounds; ++round) {
            if (!LoadAndPlace()) {
                return false;
            }

            if (!world->GetSubsystem<ComponentAssetLoader>()->HasPendingAssets()) {
                return true;
            }
        }

        return false;
    }

    // place에 칸을 놓고 FoliageCellComponent를 돌려준다.
    ObjectHandle AddCell(IntVec2 number, const Vec3d& place = Vec3d::Zero(),
                         const Quatd& turn = Quatd::Identity()) noexcept {
        auto spawned = world->SpawnActor<FoliageCellActor>(
            SpawnParams::At(Transform(turn, place, Vec3d::One())));
        ObjectHandle component;
        CHECK(spawned &&
              world->With<FoliageCellActor>(spawned.Value(), [&](FoliageCellActor& actor) noexcept {
                  actor.cell = number;
                  component = actor.FoliageHandle();
              }));
        return component;
    }

    // type의 식생 count개를 cell에 더한다. x가 0, 10, 20, …이다. 묶음 번호를 돌려준다.
    uint32 AddPlants(ObjectHandle cell, uint64 type, usize count) noexcept {
        Array<FoliageInstance> plants(allocator);
        CHECK(plants.TryResize(count));
        for (usize index = 0; index < plants.Size(); ++index) {
            plants[index].position = Vector3<float>(static_cast<float>(index) * 10.0f, 0.0f, 0.0f);
        }

        SoftObjectRef<FoliageType> reference(allocator);
        Array<uint32> ids(allocator);
        uint32 block = 0;
        CHECK(reference.TryAssign(asset_test::FixedId(type), StringView()));
        CHECK(world->With<FoliageCellComponent>(
            cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
                auto found = component.FindOrAddType(reference);
                if (!found) {
                    return Result<void>::Failure(found.Error());
                }

                block = found.Value();
                return component.AddInstances(block, plants.View(), ids);
            }));
        return block;
    }

    // 묶음을 보이는 컴포넌트들이다.
    Array<ObjectHandle> Parts(ObjectHandle cell, uint32 block) noexcept {
        Array<ObjectHandle> parts(allocator);
        CHECK(Foliage().AppendComponents(cell, block, parts));
        return parts;
    }

    // 묶음을 보이는 하나뿐인 컴포넌트다. 하나가 아니면 null이다.
    ObjectHandle Part(ObjectHandle cell, uint32 block) noexcept {
        const Array<ObjectHandle> parts = Parts(cell, block);
        return parts.Size() == 1 ? parts[0] : ObjectHandle{};
    }

    template <class Read>
    void Look(ObjectHandle component, Read&& read) noexcept {
        CHECK(world->With<FoliageInstancedStaticMeshComponent>(
            component,
            [&](const FoliageInstancedStaticMeshComponent& value) noexcept { read(value); }));
    }

    int32 Count(ObjectHandle component) noexcept {
        int32 count = -1;
        Look(component, [&](const FoliageInstancedStaticMeshComponent& value) noexcept {
            count = value.GetInstanceCount();
        });
        return count;
    }

    // 보이는 인스턴스마다 그 식생의 묶음 안 번호다.
    Array<uint32> Shown(ObjectHandle component) noexcept {
        Array<uint32> shown(allocator);
        for (int32 index = 0; index < Count(component); ++index) {
            const auto place = Foliage().FindInstance(component, index);
            CHECK(place.HasValue() && shown.TryPushBack(place->index));
        }

        return shown;
    }

    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        ObjectHandle owner;
        CHECK(world->With<SceneComponent>(
            component, [&](SceneComponent& value) noexcept { owner = value.GetOwner(); }));
        return owner;
    }

    PlantAssets& assets;
    SystemAllocator allocator;
    FoliageConfig config;
    UniquePtr<World> world;
    bool isReady = false;
};

} // namespace rocks::test::foliage_display
#endif
