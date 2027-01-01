#pragma once

#include "../../../../../../Source/Runtime/WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "../Private/RenderTraceSettings.h"

#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Config/ConfigContext.h>
#include <Core/Text/NamePool.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <RenderData/RenderSurfaceMaterialTrace.h>
#include <RenderTrace/RenderTraceSubsystem.h>
#include <WorldIntegration/WorldIntegrationSettings.h>

// RenderTraceSubsystem의 시험이 함께 쓰는 World다(Docs/Design/MaterialSystem 21.11절 8번). 렌더러
// 대신 시험이 답을 게시하고, 표면 종류가 있는 물리 재질 하나를 쿠킹해 로드해 둔다.
namespace rocks::test::render_trace_fixture {

using namespace rocks::test::render_scene_test_support;

inline constexpr uint64 IceNumber = 1;
inline constexpr uint8 IceSurface = 7;
inline constexpr AssetId TracedMaterial{Guid{0x5254524143450000ull, 1}};
// 로드돼 있지 않은 물리 재질이다.
inline constexpr AssetId UnloadedMaterial{Guid{0x5254524143450000ull, 2}};
// 답의 출력 번호다(0은 재질 없음).
inline constexpr uint8 IceOutput = 1;
inline constexpr uint8 UnloadedOutput = 2;

// 콘솔 변수를 읽는 설정 문맥이다. 만든 스레드에 묶인다. 이 문맥이 있으면 WorldIntegration도 자기
// 변수를 여기에서 읽으므로 함께 등록한다.
struct TraceSettings {
    TraceSettings(Allocator& allocator, TypeRegistry& types) noexcept
        : names(allocator), objects(allocator, types, {0x52545345ull, 1}, NamedRegistry()) {
        config::ConfigContextOptions options;
        options.releaseRules = false;
        auto made =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        ready = names.Initialize(NamePoolConfig{}).IsOk() && made.IsOk();
        if (ready) {
            context = Move(made.Value());
            ready = context->Initialize().IsOk() &&
                    RegisterWorldIntegrationSettings(*context).IsOk() &&
                    RegisterRenderTraceSettings(*context).IsOk() && context->Sync().IsOk();
        }
    }

    ~TraceSettings() noexcept {
        context.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    RegistryOptions NamedRegistry() noexcept {
        RegistryOptions options;
        options.names = &names;
        return options;
    }

    bool Enable(bool enabled) noexcept {
        return context
                   ->AddAssignment(config::ConfigLayer::Session, "test", "render_trace.enabled",
                                   enabled ? "true" : "false")
                   .IsOk() &&
               context->Sync().IsOk();
    }

    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> context;
    bool ready = false;
};

// 답을 적는다.
struct TraceLog {
    RenderTraceDelegate Record() noexcept {
        return RenderTraceDelegate::CreateLambda([this](const RenderTraceResult& result) noexcept {
            ++calls;
            last = result;
        });
    }

    uint32 calls = 0;
    RenderTraceResult last;
};

struct TraceWorld {
    explicit TraceWorld(WorldKind kind = WorldKind::Game) noexcept
        : settings(rig.allocator, rig.types), assets(env) {
        ready = settings.ready && settings.Enable(true) && LoadIce() && rig.StartConnection() &&
                StartWorld(kind);
    }

    ~TraceWorld() noexcept {
        // World가 연결과 에셋을 먼저 놓는다.
        world.Reset();
        lease = AssetLease();
        if (assets.manager) {
            CHECK(assets.manager->Shutdown());
            assets.manager.Reset();
        }
    }

    // 표면 종류가 IceSurface인 물리 재질을 쿠킹해 로드한다.
    bool LoadIce() noexcept {
        if (!env.Ready() || !author.Ready() || !RegisterPhysicsAssetsTypes(env.modules) ||
            !RegisterPhysicsAssetsTypes(author.modules)) {
            return false;
        }

        ObjectRegistry& source = *author.source;
        auto package = NewPackage(source, source.OwnerAccess(), asset_test::FixedId(IceNumber),
                                  PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle ice = asset_test::Make<PhysicalMaterial>(
            source, GeneratedType<PhysicalMaterial>::Id(), package.Value().Handle(), "");
        const bool isFilled =
            asset_test::WithBorrow<PhysicalMaterial>(source, ice, [](PhysicalMaterial& value) {
                value.surfaceType = IceSurface;
                return true;
            });
        cooked = asset_test::Write(rig.allocator, source, package.Value().Handle(),
                                   asset_test::CookedOptions());
        if (!isFilled || cooked.IsEmpty()) {
            return false;
        }

        assets.scene.Add(IceNumber).cookedPackage = cooked.View();
        if (!assets.Cook() || !assets.Start()) {
            return false;
        }

        LoadTicket ticket = assets.Request(IceNumber);
        if (!assets.Settle()) {
            return false;
        }

        auto resident = assets.manager->AcquireResidentLease(asset_test::FixedId(IceNumber));
        if (resident) {
            lease = Move(resident.Value());
        }

        return resident.IsOk();
    }

    bool StartWorld(WorldKind kind) noexcept {
        types[0] = RenderSceneSubsystem::Type();
        types[1] = LineBatchSubsystem::Type();
        types[2] = ComponentAssetLoader::Type();
        types[3] = RenderTraceSubsystem::Type();
        WorldDesc desc;
        desc.name = "RenderTrace";
        desc.context = {0x52545243ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(types);
        auto created = UniquePtr<World>::TryMake(rig.allocator, rig.allocator, rig.types, desc);
        if (!created || !created.Value()->Initialize()) {
            return false;
        }

        world = Move(created.Value());
        scene = world->GetSubsystem<RenderSceneSubsystem>();
        traces = world->GetSubsystem<RenderTraceSubsystem>();
        auto* loader = world->GetSubsystem<ComponentAssetLoader>();
        if (scene == nullptr || loader == nullptr || !loader->BindManager(*assets.manager) ||
            !scene->AttachConnection(rig.connection.Get())) {
            return false;
        }

        if (kind != WorldKind::Game) {
            return true;
        }

        FakeResources::Entry& material = rig.resources.Ensure(TracedMaterial);
        material.state = MaterialRenderState::Ready;
        material.physicalOutputs = outputs;
        ObjectHandle actor;
        component = rig.AddMeshTo(*world, actor, TracedMaterial);
        return !component.IsNull() && world->BeginPlay();
    }

    SceneSurfaceMaterialTrace Wanted() const noexcept {
        SceneSurfaceMaterialTrace wanted;
        wanted.components = Span<const ObjectHandle>(&component, 1);
        wanted.direction = Vec3d(0.0, 0.0, -1.0);
        return wanted;
    }

    // RenderTraceSubsystem만 있는 World다. 전용 서버처럼 렌더 장면이 없다. 이 fixture의 콘솔
    // 변수를 함께 쓰므로 fixture보다 먼저 없앤다. 실패하면 null이다.
    UniquePtr<World> MakeBareWorld(WorldKind kind) noexcept {
        const WorldSubsystemType only[] = {RenderTraceSubsystem::Type()};
        WorldDesc desc;
        desc.name = "RenderTraceBare";
        desc.context = {0x52545243ull, ++bareWorlds_ + 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(only);
        auto created = UniquePtr<World>::TryMake(rig.allocator, rig.allocator, rig.types, desc);
        if (!created || !created.Value()->Initialize()) {
            return {};
        }

        return Move(created.Value());
    }

    // 한 프레임이다. 실린 요청 수를 돌려준다.
    usize Frame() noexcept {
        RenderSceneFrame frame;
        (void)rig.arena.Reset();
        const bool isTicked = world->Tick(1.0 / 60.0).IsOk();
        rig.connection->Update();
        const bool isBuilt = rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame).IsOk();
        CHECK(isTicked && isBuilt && frame.packets.Size() == 1);
        if (!isTicked || !isBuilt || frame.packets.Size() != 1) {
            return 0;
        }

        const usize count = frame.packets[0].surfaceMaterialTraces.Size();
        rig.connection->Commit(true);
        return count;
    }

    // 렌더 lane처럼 답을 게시하고 호스트처럼 통지를 넘긴다.
    bool Answer(uint32 request, uint8 output) noexcept {
        constexpr uint8 Hit = 255;
        const uint8 pixel[] = {0, 0, output, Hit};
        auto blob = render::RenderBlob::TryCopy(rig.allocator, Span<const uint8>(pixel));
        Array<render::RenderNotice> notices(rig.allocator);
        if (!blob ||
            !rig.lane.PostReadbackResult(Move(blob.Value()), render::EncodeSurfaceMaterialTraceTag(
                                                                 {request, ErrorCode::None})) ||
            !rig.lane.Notices().TakeAll(notices)) {
            return false;
        }

        rig.connection->DeliverResults(notices.View());
        return true;
    }

    SceneRig rig;
    TraceSettings settings;
    asset_test::AssetEnv author;
    asset_test::AssetEnv env;
    asset_test::ManagerRig assets;
    Array<uint8> cooked{rig.allocator};
    AssetLease lease;
    const AssetId outputs[2] = {asset_test::FixedId(IceNumber), UnloadedMaterial};
    WorldSubsystemType types[4];
    UniquePtr<World> world;
    RenderSceneSubsystem* scene = nullptr;
    RenderTraceSubsystem* traces = nullptr;
    ObjectHandle component;
    bool ready = false;

private:
    uint64 bareWorlds_ = 0;
};

} // namespace rocks::test::render_trace_fixture
