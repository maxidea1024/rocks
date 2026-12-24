#include <Base/Compiler.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <EnginePlume/PlumeRegistryMeshBoundsLookup.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeLightRendererProperties.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeValidationRuleSet.generated.h>
#include <TestSupport/Test.h>

#include "EnginePlumeTestSupport.h"

// PU7a 실행 설정 렌더러 풀기 시험이다(Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md
// 10.14.5·10.14.6·10.14.9절): 종류별 runtime 목록과 렌더러 번호, 경계 서술 차례, Light 열 이름이
// 실행 설정으로 옮겨진 뒤에도 살아 있음, Mesh 경계 찾기 없음 오류, 찾지 못한 메시 경고가 읽기
// 하나에 한 번, Ribbon·Mesh·Light만 있는 Dynamic 이미터의 tick 뒤 경계를 본다.
namespace engine_plume_runtime_renderer_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

// 손 조립 입자 layout(Age·EmitterAge·Noise 다음)의 Particles.Position float 열이다.
constexpr uint32 PositionColumn = 3;
constexpr uint64 RendererPackageId = 0x7A01;
// 정적 메시는 자산이라 자기 패키지의 대표 자산으로 둔다.
constexpr uint64 MeshPackageId = 0x7A02;
constexpr double LightRadiusScale = 2.0;
// Light 반경 열이 없을 때의 반경이다(LightRadius attribute 기본값 — UE RadiusAccessor 기본).
constexpr double LightDefaultRadius = 100.0;
constexpr double BoundsTolerance = 1.0e-3;
constexpr const char* MissingMeshWarning =
    "Plume mesh renderer {Renderer} mesh {Slot}:{Generation} was not found; the mesh is left out "
    "of the emitter bounds";

// 모든 메시를 찾지 못했다고 답하는 찾기다(부른 수를 센다).
class MissingLookup final : public PlumeMeshBoundsLookup {
public:
    PlumeMeshBoundsResult Find(const ObjectRef<StaticMesh>& mesh) const noexcept override {
        (void)mesh;
        ++calls;
        return PlumeMeshBoundsResult();
    }

    mutable uint32 calls = 0;
};

// registry에 Mesh 렌더러 하나를 만들고 원소 하나가 정적 메시를 가리키게 한다.
struct MeshRendererScene {
    // 단계마다 CHECK로 남겨 장면이 어느 단계에서 깨졌는지 실패 줄로 보인다.
    MeshRendererScene() noexcept {
        ready = Build();
    }

    bool Build() noexcept {
        const bool registered = env.Ready() && RegisterMeshTypes(env.modules).IsOk() &&
                                RegisterPlumeTypes(env.modules).IsOk();
        CHECK(registered);
        if (!registered) {
            return false;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(RendererPackageId), PackageKind::Editor);
        CHECK(made);
        if (!made) {
            return false;
        }

        const ObjectHandle package = made.Value().Handle();
        packageRoot = Move(made.Value());
        const ObjectHandle holder =
            asset_test::Make<Asset>(registry, TypeIdOf<PlumeValidationRuleSet>(), package, "");
        CHECK(!holder.IsNull());
        auto meshPackage = NewPackage(registry, registry.OwnerAccess(),
                                      asset_test::FixedId(MeshPackageId), PackageKind::Editor);
        CHECK(meshPackage);
        if (holder.IsNull() || !meshPackage) {
            return false;
        }

        const ObjectHandle meshOuter = meshPackage.Value().Handle();
        meshPackageRoot = Move(meshPackage.Value());
        mesh = asset_test::Make<Asset>(registry, TypeIdOf<StaticMesh>(), meshOuter, "");
        staticMesh = asset_test::Pointer<StaticMesh>(registry, mesh);
        CHECK(staticMesh != nullptr);
        const ObjectHandle handle = asset_test::Make<Object>(
            registry, TypeIdOf<PlumeMeshRendererProperties>(), holder, "Renderer");
        renderer = asset_test::Pointer<PlumeMeshRendererProperties>(registry, handle);
        CHECK(renderer != nullptr);
        if (staticMesh == nullptr || renderer == nullptr) {
            return false;
        }

        // 컨테이너 live 변경(AddElement·SetElementReference)은 owner Borrow를 쥔 채 한다.
        const bool linked = asset_test::WithBorrow<PlumeMeshRendererProperties>(
            registry, handle, [&](PlumeMeshRendererProperties& owner) {
                const bool defaults =
                    owner.InitNewRendererDefaults(registry, registry.OwnerAccess()).IsOk() &&
                    owner.meshes.Size() == 1;
                CHECK(defaults);
                return defaults &&
                       registry
                           .SetElementReference(registry.OwnerAccess(), handle, owner.meshes, 0,
                                                owner.meshes[0].mesh, mesh)
                           .IsOk();
            });
        CHECK(linked);
        return linked;
    }

    asset_test::AssetEnv env;
    RootRef<Package> packageRoot;
    RootRef<Package> meshPackageRoot;
    PlumeMeshRendererProperties* renderer = nullptr;
    ObjectHandle mesh{};
    StaticMesh* staticMesh = nullptr;
    bool ready = false;
};

// 켜진 이미터의 렌더러가 종류별 목록에 이미터·렌더러 번호로 가고, 경계 서술은 렌더러 차례이며,
// Light 서술의 열 이름은 실행 설정의 boundsNames 문자열을 가리킨다(옮긴 뒤 다시 가리킴).
TEST(EnginePlume_RuntimeDataRendererKinds) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    HandOptions options;
    options.positions = true;
    RuntimeSource source(options);
    PlumeSpriteRendererProperties sprite(TestAllocator());
    PlumeRibbonRendererProperties ribbon(TestAllocator());
    ribbon.sortOrderHint = 4;
    PlumeMeshRendererProperties mesh(TestAllocator());
    REQUIRE(mesh.meshesBinding.name.TryAssign("User.Meshes"));
    PlumeLightRendererProperties off(TestAllocator());
    off.enabled = false;
    PlumeLightRendererProperties light(TestAllocator());
    light.radiusScale = 2.0f;
    const PlumeRendererProperties* renderers[] = {&sprite, &ribbon, &mesh, &off, &light};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = renderers;
    PlumeSystemRuntimeInput input = source.Input();
    input.emitterRenderers = slots;
    auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(made);
    const PlumeSystemRuntimeData& data = *made.Value();

    REQUIRE(data.spriteRenderers.Size() == 1);
    CHECK(data.spriteRenderers[0].renderer == 0);
    REQUIRE(data.ribbonRenderers.Size() == 1);
    CHECK(data.ribbonRenderers[0].emitter == 0 && data.ribbonRenderers[0].renderer == 1);
    CHECK(data.ribbonRenderers[0].sortOrderHint == 4);
    CHECK(data.ribbonRenderers[0].layout.Column(PlumeRibbonLayoutSlot::Position).column ==
          PositionColumn);
    REQUIRE(data.meshRenderers.Size() == 1);
    CHECK(data.meshRenderers[0].renderer == 2);
    CHECK(data.meshRenderers[0].layout.Column(PlumeMeshLayoutSlot::Position).column ==
          PositionColumn);
    REQUIRE(data.lightRenderers.Size() == 1);
    CHECK(data.lightRenderers[0].renderer == 4);
    CHECK(data.lightRenderers[0].layout.Column(PlumeLightLayoutSlot::Position).column ==
          PositionColumn);

    const Span<const PlumeBoundsCalculator> calculators =
        data.settings.emitters[0].boundsCalculators;
    REQUIRE(calculators.Size() == 4);
    CHECK(calculators[0].kind == PlumeBoundsCalculatorKind::Sprite);
    CHECK(calculators[1].kind == PlumeBoundsCalculatorKind::Ribbon);
    CHECK(calculators[2].kind == PlumeBoundsCalculatorKind::Mesh);
    CHECK(calculators[3].kind == PlumeBoundsCalculatorKind::Light);
    CHECK(calculators[2].meshExtents.x == 1.0 && calculators[2].meshExtents.z == 1.0);
    CHECK(calculators[3].radiusScale == 2.0f);
    REQUIRE(data.boundsNames.Size() == 1 && data.boundsNames[0].Size() == 4);
    const PlumeRendererBoundsNames& lightNames = data.boundsNames[0][3];
    CHECK(calculators[3].positionAttribute == "Particles.Position");
    CHECK(calculators[3].radiusAttribute == "Particles.LightRadius");
    CHECK(calculators[3].positionAttribute.Data() == lightNames.position.View().Data());
    CHECK(calculators[3].radiusAttribute.Data() == lightNames.radius.View().Data());
    CHECK(data.boundsNames[0][0].position.IsEmpty());
}

// 꺼진 이미터는 경계 서술만 남고 layout 목록에는 오지 않는다(Sprite와 같은 규칙).
TEST(EnginePlume_RuntimeDataRendererKindsDisabledEmitter) {
    HandOptions options;
    options.positions = true;
    options.firstEnabled = false;
    RuntimeSource source(options);
    PlumeRibbonRendererProperties ribbon(TestAllocator());
    PlumeLightRendererProperties light(TestAllocator());
    const PlumeRendererProperties* renderers[] = {&ribbon, &light};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = renderers;
    PlumeSystemRuntimeInput input = source.Input();
    input.emitterRenderers = slots;
    auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(made);
    CHECK(made.Value()->ribbonRenderers.IsEmpty());
    CHECK(made.Value()->lightRenderers.IsEmpty());
    CHECK(made.Value()->settings.emitters[0].boundsCalculators.Size() == 2);
}

// 메시를 가리키는 Mesh 렌더러는 경계 찾기가 없으면 실행 설정 만들기가 InvalidArgument다. 찾지
// 못한 메시 경고는 읽기 하나에 메시마다 한 번이다(이미터 둘이 같은 렌더러를 써도).
TEST(EnginePlume_RuntimeDataMeshBoundsLookup) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    MeshRendererScene scene;
    REQUIRE(scene.ready);
    HandOptions options;
    options.positions = true;
    options.secondEmitter = true;
    const PlumeRendererProperties* renderers[] = {scene.renderer};
    PlumeSlotRenderers slots[2];
    slots[0].renderers = renderers;
    slots[1].renderers = renderers;
    {
        RuntimeSource source(options);
        PlumeSystemRuntimeInput input = source.Input();
        input.emitterRenderers = slots;
        auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
    }

    for (uint32 read = 1; read <= 2; ++read) {
        RuntimeSource source(options);
        MissingLookup lookup;
        PlumeSystemRuntimeInput input = source.Input();
        input.emitterRenderers = slots;
        input.meshBounds = &lookup;
        auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
        REQUIRE(made);
        CHECK(lookup.calls == 2);
        CHECK(logs.Count(MissingMeshWarning) == read);
        // 찾은 메시가 없고 메시 binding도 없으면 서술이 없다.
        CHECK(made.Value()->settings.emitters[0].boundsCalculators.IsEmpty());
        CHECK(made.Value()->settings.emitters[1].boundsCalculators.IsEmpty());
        // 두 이미터가 같은 렌더러를 쓰므로 Mesh 목록에는 이미터마다 하나씩 있다.
        REQUIRE(made.Value()->meshRenderers.Size() == 2);
        CHECK(made.Value()->meshRenderers[0].emitter == 0);
        CHECK(made.Value()->meshRenderers[1].emitter == 1);
    }
}

// Ribbon·Mesh(메시 binding만)·Light 렌더러 하나만 있는 Dynamic 이미터도 실행 설정으로 묶음을 돌리면
// 경계가 유효하고 입자 점을 포함한다.
TEST(EnginePlume_RuntimeDataRendererKindsBoundsValid) {
    constexpr int32 SpawnCount = 3;
    constexpr float FrameSeconds = 0.25f;
    HandOptions options;
    options.spawnInfo = true;
    options.positions = true;
    options.lifetime = 100.0f;
    PlumeRibbonRendererProperties ribbon(TestAllocator());
    PlumeMeshRendererProperties mesh(TestAllocator());
    REQUIRE(mesh.meshesBinding.name.TryAssign("User.Meshes"));
    PlumeLightRendererProperties light(TestAllocator());
    const PlumeRendererProperties* kinds[] = {&ribbon, &mesh, &light};
    for (const PlumeRendererProperties* renderer : kinds) {
        const PlumeRendererProperties* only[] = {renderer};
        PlumeSlotRenderers slots[1];
        slots[0].renderers = only;
        RuntimeSource source(options);
        PlumeSystemRuntimeInput input = source.Input();
        input.emitterRenderers = slots;
        auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
        REQUIRE(made);
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(made.Value()->settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        REQUIRE(static_cast<bool>(instance->Users().SetInt("User.SpawnCount", SpawnCount)));
        float time = 0.0f;
        Tick(*batch, FrameSeconds, time);
        REQUIRE(instance->Emitter(0).NumParticles() == SpawnCount);
        const PlumeBounds& bounds = instance->Emitter(0).Bounds();
        CHECK(bounds.valid);
        CHECK(instance->Emitter(0).BoundsDynamic());
        for (usize axis = 0; axis < HandPositionComponents; ++axis) {
            const double point = static_cast<double>(HandPosition[axis]);
            CHECK(bounds.min[axis] <= point);
            CHECK(bounds.max[axis] >= point);
        }
    }
}

// 실행 설정 읽기의 Registry 메시 경계 찾기: null handle은 NotFound, render data LOD가 없으면
// NoRenderData, 있으면 확장 경계(StaticMeshExtendedBounds — 양의 확장 반영)다.
TEST(EnginePlume_RegistryMeshBoundsLookup) {
    MeshRendererScene scene;
    REQUIRE(scene.ready);
    PlumeRegistryMeshBoundsLookup lookup(*scene.env.source);
    const ObjectRef<StaticMesh> none;
    CHECK(lookup.Find(none).status == PlumeMeshBoundsStatus::NotFound);
    const ObjectRef<StaticMesh>& rock = scene.renderer->meshes[0].mesh;
    CHECK(lookup.Find(rock).status == PlumeMeshBoundsStatus::NoRenderData);

    StaticMesh& mesh = *scene.staticMesh;
    REQUIRE(mesh.renderData.lods.TryEmplaceBack(scene.env.allocator));
    mesh.renderData.box = Box<double>(Vec3d(-1.0, -2.0, -3.0), Vec3d(1.0, 2.0, 3.0));
    mesh.positiveBoundsExtension = Vec3d(4.0, 0.0, 0.0);
    const PlumeMeshBoundsResult found = lookup.Find(rock);
    REQUIRE(found.status == PlumeMeshBoundsStatus::Found);
    CHECK(found.box.min == Vec3d(-1.0, -2.0, -3.0));
    CHECK(found.box.max == Vec3d(5.0, 2.0, 3.0));
    CHECK(found.error == ErrorCode::None);
}

// Light 하나만 있는 Dynamic 이미터: 반경 열이 없으면 상자가 입자 점에서 100 × radiusScale만큼
// 넓다. 위치 binding이 입자가 아니면 서술의 위치 열이 없어 경계가 무효다.
TEST(EnginePlume_RuntimeDataLightBoundsValues) {
    constexpr int32 SpawnCount = 3;
    constexpr float FrameSeconds = 0.25f;
    HandOptions options;
    options.spawnInfo = true;
    options.positions = true;
    options.lifetime = 100.0f;
    PlumeLightRendererProperties light(TestAllocator());
    light.radiusScale = static_cast<float>(LightRadiusScale);
    for (const bool particlePosition : {true, false}) {
        if (!particlePosition) {
            REQUIRE(PlumeSetBindingName(light.positionBinding, "User.Where",
                                        PlumeRendererSourceMode::Particles, "A"));
        }

        const PlumeRendererProperties* only[] = {&light};
        PlumeSlotRenderers slots[1];
        slots[0].renderers = only;
        RuntimeSource source(options);
        PlumeSystemRuntimeInput input = source.Input();
        input.emitterRenderers = slots;
        auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
        REQUIRE(made);
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(made.Value()->settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        REQUIRE(static_cast<bool>(instance->Users().SetInt("User.SpawnCount", SpawnCount)));
        float time = 0.0f;
        Tick(*batch, FrameSeconds, time);
        REQUIRE(instance->Emitter(0).NumParticles() == SpawnCount);
        const PlumeBounds& bounds = instance->Emitter(0).Bounds();
        CHECK(bounds.valid == particlePosition);
        if (!particlePosition) {
            continue;
        }

        const double reach = LightDefaultRadius * LightRadiusScale;
        for (usize axis = 0; axis < HandPositionComponents; ++axis) {
            const double point = static_cast<double>(HandPosition[axis]);
            CHECK(math::Abs(bounds.min[axis] - (point - reach)) < BoundsTolerance);
            CHECK(math::Abs(bounds.max[axis] - (point + reach)) < BoundsTolerance);
        }
    }
}

} // namespace engine_plume_runtime_renderer_tests_file
