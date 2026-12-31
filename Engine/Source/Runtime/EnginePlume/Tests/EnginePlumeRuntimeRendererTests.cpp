#include <Base/Compiler.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <EnginePlume/PlumeRegistryMeshBoundsLookup.h>
#include <EnginePlume/PlumeRegistryMeshRenderInfoLookup.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialModule.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeLightRendererProperties.h>
#include <Plume/PlumeMaterialScalarParameter.h>
#include <Plume/PlumeMaterialStaticBoolParameter.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeMeshRendererSetup.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeRibbonGeneration.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeValidationRuleSet.generated.h>
#include <TestSupport/Test.h>

#include "EnginePlumeObjectScene.h"
#include "EnginePlumeTestSupport.h"

// PU7a 실행 설정 렌더러 풀기 시험이다(Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md
// 10.14.5·10.14.6·10.14.9절): 종류별 runtime 목록과 렌더러 번호, 경계 서술 차례, Light 열 이름이
// 실행 설정으로 옮겨진 뒤에도 살아 있음, Mesh 경계 찾기 없음 오류, 찾지 못한 메시 경고가 읽기
// 하나에 한 번, Ribbon·Mesh·Light만 있는 Dynamic 이미터의 tick 뒤 경계를 본다. PU7b(10.15-
// Pu7bRibbonVertexData.ko.md 10.15.8·10.15.11절): Ribbon 단면·설정 복사와 경고 둘. PU7c(10.16-
// Pu7cLightGather.ko.md 10.16.5·10.16.7절): Light 모으기 설정·매개변수 리더·enabled 리더, 네
// layout의 binding 타입. PU7d4(10.17-Pu7dMeshPrep.ko.md 10.17.5·10.17.6·10.17.8절): 메시 없는
// 렌더러는 목록에서 빠짐·경고·다른 렌더러 번호 유지, Mesh 설정 사본·매개변수 리더·User 객체 리더,
// Registry 메시 그리기 정보 찾기(LOD 수·minLod·섹션 슬롯·머티리얼 여부).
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
constexpr int32 RibbonTubeSubdivisions = 4;
constexpr int32 RibbonFactor = 5;
constexpr float RibbonTension = 0.25f;
// FU13b 사각형 상한(512)을 하나 넘는 Custom 정점 수다.
constexpr usize RibbonTooManyVertices = PlumeRibbonMaxSlicePairs + 1;
constexpr const char* RibbonCustomWarning =
    "Plume ribbon renderer {Renderer} has {Count} custom vertices, more than {Max}; the renderer "
    "draws a plane";
constexpr const char* RibbonTilingWarning =
    "Plume ribbon renderer {Renderer} UV{Channel} tiling length is 0; the channel uses a U scale "
    "of 1";
constexpr int32 RibbonLateHint = 4;
constexpr const char* RibbonParameterWarning =
    "Plume ribbon renderer {Index} of {Label} binds slot {Slot} to non-particle {Name}; ribbons "
    "read particle attributes only and the binding is ignored";
constexpr const char* StaticBoolWarning =
    "Plume {Kind} renderer {Renderer} has {Count} static bool material parameters; they need a "
    "cooked material instance and are not applied yet";
constexpr const char* NoMeshWarning =
    "Plume mesh renderer {Index} of {Label} has no mesh; it is not created";
constexpr const char* PortWarning =
    "Plume mesh renderer {Index} of {Label} mesh array port binding {Name} is not supported until "
    "PU15; it is ignored";
constexpr const char* NotExposedWarning =
    "Plume user parameter {Name} of type {Type} used by {Label} is not exposed by the system; the "
    "binding is ignored";
// 머티리얼은 자산이라 자기 패키지의 대표 자산으로 둔다.
constexpr uint64 MaterialPackageId = 0x7A03;
constexpr int32 InfoMinLod = 1;
constexpr uint32 FarSlot = 2;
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
                                RegisterMaterialTypes(env.modules).IsOk() &&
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
        rendererHandle = handle;
        return linked;
    }

    // 머티리얼 자산 하나를 자기 패키지에 만든다(실패면 빈 handle).
    ObjectHandle NewMaterial() noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(MaterialPackageId), PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle outer = made.Value().Handle();
        materialPackageRoot = Move(made.Value());
        return asset_test::Make<Asset>(registry, TypeIdOf<Material>(), outer, "");
    }

    asset_test::AssetEnv env;
    RootRef<Package> packageRoot;
    RootRef<Package> meshPackageRoot;
    RootRef<Package> materialPackageRoot;
    ObjectHandle rendererHandle{};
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
    // 메시 원소가 없는 Mesh 렌더러는 만들지 않는다(경고). 다른 렌더러 번호는 자산 차례 그대로다.
    CHECK(data.meshRenderers.IsEmpty());
    CHECK(logs.Count(NoMeshWarning) == 1);
    CHECK(logs.Count(PortWarning) == 1);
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

// Ribbon 렌더러의 단면·나눔 설정·정점 자료 설정·UV 설정이 실행 설정으로 복사된다(Tube 자산 →
// Tube 단면). 경고는 없다.
TEST(EnginePlume_RuntimeDataRibbonSettings) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    HandOptions options;
    options.positions = true;
    RuntimeSource source(options);
    PlumeRibbonRendererProperties ribbon(TestAllocator());
    ribbon.shape = PlumeRibbonShapeMode::Tube;
    ribbon.tubeSubdivisions = RibbonTubeSubdivisions;
    ribbon.tessellationMode = PlumeRibbonTessellationMode::Custom;
    ribbon.tessellationFactor = RibbonFactor;
    ribbon.useConstantFactor = true;
    ribbon.curveTension = RibbonTension;
    ribbon.uv1Settings.distributionMode = PlumeRibbonUvDistributionMode::ScaledUniformly;
    const PlumeRendererProperties* renderers[] = {&ribbon};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = renderers;
    PlumeSystemRuntimeInput input = source.Input();
    input.emitterRenderers = slots;
    auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(made);
    REQUIRE(made.Value()->ribbonRenderers.Size() == 1);
    const PlumeRuntimeRibbonRenderer& runtime = made.Value()->ribbonRenderers[0];
    CHECK(runtime.shape.shape == PlumeRibbonShapeMode::Tube);
    CHECK(runtime.shape.sliceVertices.Size() == static_cast<usize>(RibbonTubeSubdivisions) + 1);
    CHECK(runtime.tessellation.mode == PlumeRibbonTessellationMode::Custom);
    CHECK(runtime.tessellation.customFactor == RibbonFactor);
    CHECK(runtime.tessellation.useConstantFactor);
    CHECK(runtime.generation.wantsConstantTessellation);
    CHECK(!runtime.generation.wantsAutomaticTessellation);
    CHECK(runtime.generation.curveTension == RibbonTension);
    CHECK(runtime.generation.ribbonIdKind == runtime.layout.RibbonIdKind());
    CHECK(runtime.uv0.distributionMode ==
          PlumeRibbonUvDistributionMode::ScaledUsingRibbonSegmentLength);
    CHECK(runtime.uv1.distributionMode == PlumeRibbonUvDistributionMode::ScaledUniformly);
    CHECK(logs.Count(RibbonCustomWarning) == 0 && logs.Count(RibbonTilingWarning) == 0);
}

// Custom 정점 513개는 Plane 단면과 경고 한 번이다(PUD228). Tiled 채널의 tiling 길이 0은 채널마다
// 경고 한 번이고, U 덮어쓰기 열이 있는 채널은 U를 계산하지 않아 경고가 없다(PUD227).
TEST(EnginePlume_RuntimeDataRibbonWarnings) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    HandOptions options;
    options.positions = true;
    PlumeRibbonRendererProperties ribbon(TestAllocator());
    ribbon.shape = PlumeRibbonShapeMode::Custom;
    REQUIRE(ribbon.customVertices.TryResize(RibbonTooManyVertices));
    ribbon.uv0Settings.distributionMode = PlumeRibbonUvDistributionMode::TiledOverRibbonLength;
    ribbon.uv0Settings.tilingLength = 0.0f;
    ribbon.uv1Settings.distributionMode =
        PlumeRibbonUvDistributionMode::TiledFromStartOverRibbonLength;
    ribbon.uv1Settings.tilingLength = 0.0f;
    const PlumeRendererProperties* renderers[] = {&ribbon};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = renderers;
    {
        RuntimeSource source(options);
        PlumeSystemRuntimeInput input = source.Input();
        input.emitterRenderers = slots;
        auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
        REQUIRE(made);
        REQUIRE(made.Value()->ribbonRenderers.Size() == 1);
        CHECK(made.Value()->ribbonRenderers[0].shape.shape == PlumeRibbonShapeMode::Plane);
        CHECK(logs.Count(RibbonCustomWarning) == 1);
        CHECK(logs.Count(RibbonTilingWarning) == 2);
    }

    // UV0 덮어쓰기를 입자 float 열(Particles.Age)에 묶으면 UV1만 경고한다.
    ribbon.uv0Settings.enablePerParticleUOverride = true;
    REQUIRE(PlumeSetBindingName(ribbon.u0OverrideBinding, "Particles.Age",
                                PlumeRendererSourceMode::Particles, "A"));
    RuntimeSource source(options);
    PlumeSystemRuntimeInput input = source.Input();
    input.emitterRenderers = slots;
    auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(made);
    REQUIRE(made.Value()->ribbonRenderers.Size() == 1);
    CHECK(made.Value()->ribbonRenderers[0].generation.hasCustomU0);
    CHECK(logs.Count(RibbonCustomWarning) == 2);
    CHECK(logs.Count(RibbonTilingWarning) == 3);
}

// PU7e1b: Ribbon·Mesh 실행 설정은 그리기 설정·enabled 리더·머티리얼 덮어쓰기 사본을 가진다(Mesh는
// material·User binding 없음). Ribbon의 입자가 아닌 binding은 binding마다 경고 한 번이고(PUD466),
// static bool 목록은 렌더러마다 경고 한 번이다(PUD438). 그리기 순서 원소는 종류와 종류 목록 안
// 번호를 가진다(10.21.2절).
TEST(EnginePlume_RuntimeDataRibbonMeshCopies) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    HandOptions options;
    options.positions = true;
    RuntimeSource source(options);
    const StringView emitter = "A";
    PlumeRibbonRendererProperties ribbon(TestAllocator());
    ribbon.facingMode = PlumeRibbonFacingMode::CustomSideVector;
    ribbon.drawDirection = PlumeRibbonDrawDirection::BackToFront;
    ribbon.castShadows = false;
    ribbon.useGeometryNormals = false;
    ribbon.motionVectorSetting = PlumeRendererMotionVectorSetting::Disable;
#if ROCKS_WITH_EDITOR_DATA
    ribbon.includeInHitProxy = false;
#endif
    REQUIRE(PlumeSetBindingName(ribbon.colorBinding, "User.Tint",
                                PlumeRendererSourceMode::Particles, emitter));
    REQUIRE(PlumeSetBindingName(ribbon.enabledBinding, "User.State",
                                PlumeRendererSourceMode::Particles, emitter));
    PlumeMaterialScalarParameter scalar;
    scalar.value = 2.0f;
    REQUIRE(ribbon.materialParameters.scalarParameters.TryPushBack(scalar));
    REQUIRE(ribbon.materialParameters.staticBoolParameters.TryPushBack(
        PlumeMaterialStaticBoolParameter()));
    ribbon.sortOrderHint = RibbonLateHint;
    MeshRendererScene scene;
    REQUIRE(scene.ready);
    PlumeMeshRendererProperties& mesh = *scene.renderer;
    mesh.motionVectorSetting = PlumeRendererMotionVectorSetting::Precise;
#if ROCKS_WITH_EDITOR_DATA
    mesh.includeInHitProxy = false;
#endif
    REQUIRE(PlumeSetBindingName(mesh.enabledBinding, "User.State",
                                PlumeRendererSourceMode::Particles, emitter));
    REQUIRE(mesh.materialParameters.scalarParameters.TryPushBack(scalar));
    REQUIRE(mesh.materialParameters.scalarParameters.TryPushBack(scalar));
    REQUIRE(mesh.materialParameters.staticBoolParameters.TryPushBack(
        PlumeMaterialStaticBoolParameter()));
    const PlumeRendererProperties* renderers[] = {&ribbon, &mesh};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = renderers;
    PlumeSystemRuntimeInput input = source.Input();
    input.emitterRenderers = slots;
    MissingLookup lookup;
    input.meshBounds = &lookup;
    auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(made);
    const PlumeSystemRuntimeData& data = *made.Value();
    REQUIRE(data.ribbonRenderers.Size() == 1);
    REQUIRE(data.meshRenderers.Size() == 1);

    const PlumeRuntimeRibbonRenderer& ribbonRuntime = data.ribbonRenderers[0];
    CHECK(ribbonRuntime.draw.facingMode == PlumeRibbonFacingMode::CustomSideVector);
    CHECK(ribbonRuntime.draw.drawDirection == PlumeRibbonDrawDirection::BackToFront);
    CHECK(!ribbonRuntime.draw.castShadows);
    CHECK(!ribbonRuntime.draw.useGeometryNormals);
    CHECK(ribbonRuntime.draw.motionVectorSetting == PlumeRendererMotionVectorSetting::Disable);
    CHECK(ribbonRuntime.draw.includeInHitProxy == !ROCKS_WITH_EDITOR_DATA);
    CHECK(ribbonRuntime.enabled.Count() == 1);
    REQUIRE(ribbonRuntime.material.entries.Size() == 1);
    CHECK(ribbonRuntime.material.entries[0].kind == PlumeSpriteMaterialValueKind::Scalar);
    CHECK(ribbonRuntime.material.entries[0].value.x == 2.0f);
    CHECK(ribbonRuntime.material.user.Count() == 1);
    CHECK(logs.Count(RibbonParameterWarning) == 1);

    const PlumeRuntimeMeshRenderer& meshRuntime = data.meshRenderers[0];
    CHECK(meshRuntime.settings.motionVectorSetting == PlumeRendererMotionVectorSetting::Precise);
    CHECK(meshRuntime.settings.includeInHitProxy == !ROCKS_WITH_EDITOR_DATA);
    CHECK(meshRuntime.enabled.Count() == 1);
    CHECK(meshRuntime.material.material.IsNull());
    CHECK(meshRuntime.material.userBinding.IsEmpty());
    CHECK(meshRuntime.material.entries.Size() == 2);
    CHECK(logs.Count(StaticBoolWarning) == 2);

    // 그리기 순서: Mesh(hint 0)가 Ribbon(RibbonLateHint)보다 앞이다.
    REQUIRE(data.rendererDrawOrder.Size() == 2);
    CHECK(data.rendererDrawOrder[0].kind == PlumeRendererKind::Mesh);
    CHECK(data.rendererDrawOrder[0].index == 0);
    CHECK(data.rendererDrawOrder[0].renderer == 1);
    CHECK(data.rendererDrawOrder[1].kind == PlumeRendererKind::Ribbon);
    CHECK(data.rendererDrawOrder[1].index == 0);
    CHECK(data.rendererDrawOrder[1].renderer == 0);
}

// PU7c: Light 렌더러는 모으기 설정(노출 혼합은 프로젝트 기본값)과 두 리더를 가진다. Emitter 소스
// 모드의 이미터 이름(Emitter.X → A.X)은 인스턴스 layout에 이름·타입이 있으면 인스턴스 속성, 없으면
// Default이고, System 속성·노출 User도 근원이다. enabled binding이 bool이 아니면 Zero 원소 하나,
// 입자 binding이면 원소 0개다. 네 layout의 매개변수 원소·enabled binding은 binding 타입을 가진다.
TEST(EnginePlume_RuntimeDataLightReaders) {
    constexpr float ProjectExposureBlend = 0.4f;
    HandOptions options;
    options.positions = true;
    RuntimeSource source(options);
    constexpr float GlowValue = 0.5f;
    source.AddUser(
        "User.Glow", PlumeTypeRegistry::Name(PlumeTypes::Float),
        Span<const uint8>(reinterpret_cast<const uint8*>(&GlowValue), sizeof(GlowValue)));
    PlumeLightRendererProperties light(TestAllocator());
    light.sourceMode = PlumeRendererSourceMode::Emitter;
    light.radiusScale = static_cast<float>(LightRadiusScale);
    const StringView emitter = "A";
    REQUIRE(PlumeSetBindingName(light.positionBinding, "System.Where",
                                PlumeRendererSourceMode::Emitter, emitter));
    REQUIRE(PlumeSetBindingName(light.radiusBinding, "System.Age", PlumeRendererSourceMode::Emitter,
                                emitter));
    REQUIRE(PlumeSetBindingName(light.rendererVisibilityTagBinding, "Emitter.ExecutionState",
                                PlumeRendererSourceMode::Emitter, emitter));
    REQUIRE(PlumeSetBindingName(light.specularScaleBinding, "User.Glow",
                                PlumeRendererSourceMode::Emitter, emitter));
    REQUIRE(PlumeSetBindingName(light.enabledBinding, "User.State",
                                PlumeRendererSourceMode::Emitter, emitter));
    PlumeLightRendererProperties particleEnabled(TestAllocator());
    REQUIRE(PlumeSetBindingName(particleEnabled.enabledBinding, "Particles.Age",
                                PlumeRendererSourceMode::Particles, emitter));
    PlumeSpriteRendererProperties sprite(TestAllocator());
    REQUIRE(PlumeSetBindingName(sprite.positionBinding, "System.Where",
                                PlumeRendererSourceMode::Particles, emitter));
    PlumeRibbonRendererProperties ribbon(TestAllocator());
    REQUIRE(PlumeSetBindingName(ribbon.colorBinding, "User.Tint",
                                PlumeRendererSourceMode::Particles, emitter));
    MeshRendererScene scene;
    REQUIRE(scene.ready);
    PlumeMeshRendererProperties& mesh = *scene.renderer;
    REQUIRE(PlumeSetBindingName(mesh.colorBinding, "System.Tint",
                                PlumeRendererSourceMode::Particles, emitter));
    PlumeRendererProperties* enabledByUser[] = {&sprite, &ribbon, &mesh};
    for (PlumeRendererProperties* renderer : enabledByUser) {
        REQUIRE(PlumeSetBindingName(renderer->enabledBinding, "User.State",
                                    PlumeRendererSourceMode::Particles, emitter));
    }

    const PlumeRendererProperties* renderers[] = {&light, &particleEnabled, &sprite, &ribbon,
                                                  &mesh};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = renderers;
    PlumeSystemRuntimeInput input = source.Input();
    input.emitterRenderers = slots;
    input.renderDefaults.lightInverseExposureBlend = ProjectExposureBlend;
    MissingLookup lookup;
    input.meshBounds = &lookup;
    auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(made);
    const PlumeSystemRuntimeData& data = *made.Value();
    REQUIRE(data.lightRenderers.Size() == 2);

    const PlumeRuntimeLightRenderer& runtime = data.lightRenderers[0];
    CHECK(runtime.gather.sourceMode == PlumeRendererSourceMode::Emitter);
    CHECK(runtime.gather.radiusScale == static_cast<float>(LightRadiusScale));
    CHECK(runtime.gather.inverseExposureBlend == ProjectExposureBlend);
    const Span<const PlumeRendererParameterBinding> bindings = runtime.layout.ParameterBindings();
    REQUIRE(bindings.Size() == 9);
    REQUIRE(runtime.parameters.Count() == bindings.Size());
    using Kind = PlumeRendererParameterSourceKind;
    for (usize index = 0; index < bindings.Size(); ++index) {
        const PlumeRendererParameterRead& read = runtime.parameters.Reads()[index];
        const auto slot = static_cast<PlumeLightLayoutSlot>(bindings[index].slot);
        Kind expected = Kind::Default;
        if (slot == PlumeLightLayoutSlot::Position || slot == PlumeLightLayoutSlot::Radius ||
            slot == PlumeLightLayoutSlot::VisibilityTag) {
            expected = Kind::InstanceAttribute;
        } else if (slot == PlumeLightLayoutSlot::SpecularScale) {
            expected = Kind::User;
        }

        CHECK(read.kind == expected);
        CHECK(read.slot == bindings[index].slot);
    }

    CHECK(bindings[0].name.View() == "System.Where");
    CHECK(bindings[0].type == PlumeTypes::Position);
    REQUIRE(runtime.layout.EnabledBinding().name.View() == "User.State");
    CHECK(runtime.layout.EnabledBinding().type == PlumeTypes::Bool);
    REQUIRE(runtime.enabled.Count() == 1);
    CHECK(runtime.enabled.Reads()[0].kind == Kind::Zero);
    CHECK(data.lightRenderers[1].layout.EnabledBinding().name.IsEmpty());
    CHECK(data.lightRenderers[1].enabled.Count() == 0);
    CHECK(data.lightRenderers[1].parameters.Count() == 0);

    REQUIRE(data.spriteRenderers.Size() == 1);
    // 정밀 motion vector(프로젝트 기본값)라 이전 위치 binding(System.Previous.Where)도 매개변수다.
    const Span<const PlumeRendererParameterBinding> spriteBindings =
        data.spriteRenderers[0].layout.ParameterBindings();
    REQUIRE(spriteBindings.Size() == 2);
    CHECK(spriteBindings[0].name.View() == "System.Where");
    CHECK(spriteBindings[1].name.View() == "System.Previous.Where");
    CHECK(spriteBindings[0].type == PlumeTypes::Position);
    CHECK(spriteBindings[1].type == PlumeTypes::Position);
    REQUIRE(data.ribbonRenderers.Size() == 1);
    REQUIRE(data.ribbonRenderers[0].layout.ParameterBindings().Size() == 1);
    CHECK(data.ribbonRenderers[0].layout.ParameterBindings()[0].type == PlumeTypes::Color);
    REQUIRE(data.meshRenderers.Size() == 1);
    REQUIRE(data.meshRenderers[0].layout.ParameterBindings().Size() == 1);
    CHECK(data.meshRenderers[0].layout.ParameterBindings()[0].type == PlumeTypes::Color);
    const PlumeRendererParameterBinding* enabledBindings[] = {
        &data.spriteRenderers[0].layout.EnabledBinding(),
        &data.ribbonRenderers[0].layout.EnabledBinding(),
        &data.meshRenderers[0].layout.EnabledBinding()};
    for (const PlumeRendererParameterBinding* enabled : enabledBindings) {
        CHECK(enabled->name.View() == "User.State");
        CHECK(enabled->type == PlumeTypes::Bool);
    }
}

// Mesh 렌더러 실행 설정: 설정 사본(메시 handle·User 이름·고정 축), 매개변수 리더(layout 매개변수
// 차례), User 객체 리더(메시 다음 덮어쓰기 — 노출된 User만 이름, 아니면 경고).
TEST(EnginePlume_RuntimeDataMeshSettings) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    // 시스템이 노출하는 User 객체 선언(User.Mesh staticMesh 등)은 ObjectScene 시스템 자산 것이다.
    ObjectScene objects;
    REQUIRE(objects.ready);
    MeshRendererScene scene;
    REQUIRE(scene.ready);
    PlumeMeshRendererProperties& mesh = *scene.renderer;
    ObjectRegistry& registry = *scene.env.source;
    const bool added = asset_test::WithBorrow<PlumeMeshRendererProperties>(
        registry, scene.rendererHandle, [&](PlumeMeshRendererProperties& owner) {
            return registry.AddElement(registry.OwnerAccess(), scene.rendererHandle, owner.meshes)
                       .IsOk() &&
                   registry
                       .AddElement(registry.OwnerAccess(), scene.rendererHandle,
                                   owner.overrideMaterials)
                       .IsOk();
        });
    REQUIRE(added);
    REQUIRE(mesh.meshes[1].meshParameterBinding.name.TryAssign(ObjectMeshName));
    // 실행 데이터는 입력 이름 풀(input.names)로 binding 이름을 바꾼다. 엔진에선 한 풀이지만 이
    // 시험은 장면이 둘이라 입력 쪽 풀에 넣는다.
    auto glow = objects.source.names.TryIntern("User.Glow");
    REQUIRE(glow);
    mesh.overrideMaterials[0].userParamBinding.name = glow.Value();
    mesh.lockedAxis = Vec3d(2.0, 0.0, 0.0);
    REQUIRE(PlumeSetBindingName(mesh.rendererVisibilityTagBinding, "System.Tag",
                                PlumeRendererSourceMode::Particles, "A"));
    const PlumeRendererProperties* renderers[] = {&mesh};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = renderers;
    PlumeSystemRuntimeInput input = objects.source.Input();
    input.system = asset_test::Pointer<PlumeSystem>(*objects.env.source, objects.system);
    input.emitterRenderers = slots;
    MissingLookup lookup;
    input.meshBounds = &lookup;
    auto made = MakePlumeSystemRuntimeData(objects.source.Compiled(), input, TestAllocator());
    REQUIRE(made);
    const PlumeSystemRuntimeData& data = *made.Value();
    REQUIRE(data.meshRenderers.Size() == 1);
    const PlumeRuntimeMeshRenderer& runtime = data.meshRenderers[0];
    REQUIRE(runtime.settings.meshes.Size() == 2);
    CHECK(runtime.settings.meshes[0].mesh == scene.mesh);
    CHECK(runtime.settings.meshes[1].meshUser.View() == ObjectMeshName);
    CHECK(runtime.settings.lockedAxis == Vec3(1.0f, 0.0f, 0.0f));
    REQUIRE(runtime.settings.overrides.Size() == 1);
    CHECK(runtime.settings.overrides[0].materialUser.View() == "User.Glow");
    CHECK(runtime.parameters.Count() == runtime.layout.ParameterBindings().Size());
    CHECK(runtime.parameters.Count() == 1);
    REQUIRE(runtime.userObjects.Count() == 3);
    CHECK(runtime.userObjects.NameAt(0).IsEmpty());
    CHECK(runtime.userObjects.NameAt(1) == ObjectMeshName);
    // User.Glow는 시스템이 노출하지 않는다.
    CHECK(runtime.userObjects.NameAt(2).IsEmpty());
    CHECK(logs.Count(NotExposedWarning) == 1);
    CHECK(logs.Count(NoMeshWarning) == 0);
}

// Registry 메시 그리기 정보 찾기: null·StaticMesh 아님은 NotFound, LOD 없음은 NoRenderData, 있으면
// LOD 수·minLod·섹션이 쓰는 슬롯(슬롯 밖 번호는 빈 머티리얼)·LOD마다 화면 크기(10.21.5절)다.
// IsMaterial은 머티리얼만, IsLiveMesh는 정적 메시만 참이다.
TEST(EnginePlume_RegistryMeshRenderInfoLookup) {
    MeshRendererScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle material = scene.NewMaterial();
    REQUIRE(!material.IsNull());
    ObjectRegistry& registry = *scene.env.source;
    PlumeRegistryMeshRenderInfoLookup lookup(registry);
    PlumeMeshRenderInfo info(TestAllocator());
    auto found = lookup.Find(ObjectHandle{}, info);
    REQUIRE(found);
    CHECK(found.Value() == PlumeMeshRenderInfoStatus::NotFound);
    found = lookup.Find(scene.rendererHandle, info);
    REQUIRE(found);
    CHECK(found.Value() == PlumeMeshRenderInfoStatus::NotFound);
    found = lookup.Find(scene.mesh, info);
    REQUIRE(found);
    CHECK(found.Value() == PlumeMeshRenderInfoStatus::NoRenderData);

    StaticMesh& mesh = *scene.staticMesh;
    REQUIRE(mesh.renderData.lods.TryEmplaceBack(scene.env.allocator));
    REQUIRE(mesh.renderData.lods.TryEmplaceBack(scene.env.allocator));
    MeshRenderSection section;
    section.materialIndex = 0;
    REQUIRE(mesh.renderData.lods[0].sections.TryPushBack(section));
    section.materialIndex = FarSlot;
    REQUIRE(mesh.renderData.lods[1].sections.TryPushBack(section));
    mesh.renderData.lods[0].screenSize = 1.0f;
    mesh.renderData.lods[1].screenSize = 0.25f;
    mesh.minLod.defaultValue = InfoMinLod;
    const bool slotted =
        asset_test::WithBorrow<StaticMesh>(registry, scene.mesh, [&](StaticMesh& owner) {
            auto first =
                registry.AddElement(registry.OwnerAccess(), scene.mesh, owner.materialSlots);
            auto second =
                registry.AddElement(registry.OwnerAccess(), scene.mesh, owner.materialSlots);
            return first && second &&
                   registry
                       .SetElementReference(registry.OwnerAccess(), scene.mesh, owner.materialSlots,
                                            first.Value(),
                                            owner.materialSlots[first.Value()].material, material)
                       .IsOk();
        });
    REQUIRE(slotted);
    found = lookup.Find(scene.mesh, info);
    REQUIRE(found);
    REQUIRE(found.Value() == PlumeMeshRenderInfoStatus::Found);
    CHECK(info.lodCount == 2);
    CHECK(info.minLod == InfoMinLod);
    REQUIRE(info.lodScreenSizes.Size() == 2);
    CHECK(info.lodScreenSizes[0] == 1.0f);
    CHECK(info.lodScreenSizes[1] == 0.25f);
    REQUIRE(info.slots.Size() == FarSlot + 1);
    CHECK(info.slots[0].used && info.slots[0].material == material);
    CHECK(!info.slots[1].used && info.slots[1].material.IsNull());
    // 번호 2는 메시 슬롯(두 개) 밖이라 기본 머티리얼(빈 handle)이다.
    CHECK(info.slots[FarSlot].used && info.slots[FarSlot].material.IsNull());

    // 찾지 못하면 앞 값을 지운다.
    found = lookup.Find(ObjectHandle{}, info);
    REQUIRE(found);
    CHECK(info.lodCount == 0);
    CHECK(info.slots.IsEmpty());
    CHECK(info.lodScreenSizes.IsEmpty());

    CHECK(lookup.IsMaterial(material));
    CHECK(!lookup.IsMaterial(scene.mesh));
    CHECK(lookup.IsLiveMesh(scene.mesh));
    CHECK(!lookup.IsLiveMesh(material));
    CHECK(!lookup.IsLiveMesh(ObjectHandle{}));
    CHECK(!lookup.IsMaterial(ObjectHandle{}));
}

} // namespace engine_plume_runtime_renderer_tests_file
