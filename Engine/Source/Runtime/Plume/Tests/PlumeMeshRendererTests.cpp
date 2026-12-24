#include <Base/Compiler.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeMeshLayout.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeRendererBoundsInput.h>
#include <Plume/PlumeRendererBoundsNames.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

#include "PlumeRendererTestScene.h"

// PU7a Mesh 렌더러 시험이다(Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md
// 10.14.9절): UE 기본값(binding 열여섯·메시 원소), enum 값 순서, 편집·쿠킹 왕복(비운 meshes·LOD
// 값·EditorOnly), 이름 모으기, layout(quat 회전·보이기 tag·메시 번호), 경계 서술(pivot 공간·음수
// scale·배열 binding·찾기 결과·오류).
namespace plume_mesh_renderer_tests_file {

using namespace rocks;
using namespace rocks::plume_renderer_test;
using plume_hand_test::BatchLogs;

namespace {

constexpr uint64 EditorPackageId = 0x9150;
constexpr uint64 CookedPackageId = 0x9151;
constexpr uint64 BoundsPackageId = 0x9152;
constexpr int32 ChangedLodLevel = 2;
constexpr int32 ChangedLodBias = 1;
constexpr const char* TypeWarning =
    "Plume mesh renderer {Renderer} binding {Binding} has a type the slot does not read; the "
    "renderer uses the default value";
constexpr const char* TagWarning =
    "Plume mesh renderer {Renderer} visibility tag binding {Binding} is not an int attribute; the "
    "renderer draws every particle";
// DynamicParam2 성분 넷의 mask 비트다(매개변수 n은 비트 4n–4n+3).
constexpr uint32 DynamicParam2Mask = 0xF00u;
constexpr const char* IndexWarning =
    "Plume mesh renderer {Renderer} mesh index binding {Binding} is not an int attribute; the "
    "renderer draws the first mesh";
constexpr const char* NoRenderDataWarning =
    "Plume mesh renderer {Renderer} mesh {Slot}:{Generation} has no render data; the mesh is left "
    "out of the emitter bounds";
constexpr const char* NotFoundWarning = "Plume mesh renderer {Renderer} mesh {Slot}:{Generation} "
                                        "was not found; the mesh is left out of the emitter bounds";
constexpr const char* LookupFailedError =
    "Plume mesh renderer {Renderer} mesh bounds lookup failed ({Error})";

ObjectHandle NewMesh(Scene& scene, ObjectHandle holder) noexcept {
    return scene.NewChild(holder, TypeIdOf<PlumeMeshRendererProperties>(), RendererName);
}

// 메시 handle마다 정한 결과를 돌려주는 찾기다(모르는 handle은 NotFound).
class FixedLookup final : public PlumeMeshBoundsLookup {
public:
    struct Entry {
        ObjectHandle mesh;
        PlumeMeshBoundsResult result;
    };

    explicit FixedLookup(Span<const Entry> entries) noexcept : entries_(entries) {
    }

    PlumeMeshBoundsResult Find(const ObjectRef<StaticMesh>& mesh) const noexcept override {
        ++calls;
        for (const Entry& entry : entries_) {
            if (entry.mesh == mesh.Handle()) {
                return entry.result;
            }
        }

        return PlumeMeshBoundsResult{};
    }

    mutable int32 calls = 0;

private:
    Span<const Entry> entries_;
};

PlumeMeshBoundsResult Found(const Vec3d& low, const Vec3d& high) noexcept {
    PlumeMeshBoundsResult result;
    result.status = PlumeMeshBoundsStatus::Found;
    result.box = Box<double>(low, high);
    return result;
}

// Mesh 렌더러와 정적 메시 객체가 있는 장면이다.
struct MeshScene {
    MeshScene() noexcept {
        ready = scene.ready;
        holder = scene.NewHolder(BoundsPackageId, PackageKind::Editor);
        handle = NewMesh(scene, holder);
        renderer = scene.Pointer<PlumeMeshRendererProperties>(handle);
        ready = ready && renderer != nullptr;
    }

    // 메시 원소를 하나 더하고 mesh(빈 handle이면 null)를 가리킨다. 원소 번호를 돌려준다. 컨테이너
    // live 변경이라 렌더러 Borrow를 쥔 채 한다. 더하기·가리키기 실패는 그 오류다.
    Result<usize> AddEntry(ObjectHandle mesh) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        auto held = scene.Hold<PlumeMeshRendererProperties>(handle);
        if (!held) {
            return Result<usize>::Failure(held.Error());
        }

        auto added = registry.AddElement(registry.OwnerAccess(), handle, renderer->meshes);
        if (!added || mesh.IsNull()) {
            return Move(added);
        }

        PlumeMeshRendererMesh& entry = renderer->meshes[added.Value()];
        auto set = registry.SetElementReference(registry.OwnerAccess(), handle, renderer->meshes,
                                                added.Value(), entry.mesh, mesh);
        if (!set) {
            return Result<usize>::Failure(set.Error());
        }

        return Move(added);
    }

    // 메시 원소를 모두 지운다(렌더러 Borrow를 쥔 채 — AddEntry와 같은 규칙).
    Result<void> Clear() noexcept {
        ObjectRegistry& registry = *scene.env.source;
        auto held = scene.Hold<PlumeMeshRendererProperties>(handle);
        if (!held) {
            return Result<void>::Failure(held.Error());
        }

        return registry.ClearElements(registry.OwnerAccess(), handle, renderer->meshes);
    }

    ObjectHandle NewStaticMesh(StringView name) noexcept {
        return scene.NewChild(holder, TypeIdOf<StaticMesh>(), name);
    }

    Scene scene;
    ObjectHandle holder{};
    ObjectHandle handle{};
    PlumeMeshRendererProperties* renderer = nullptr;
    bool ready = false;
};

Result<bool> MakeBounds(const PlumeMeshRendererProperties& renderer,
                        const PlumeMeshBoundsLookup* lookup, bool localSpace,
                        PlumeBoundsCalculator& out, Array<ObjectHandle>* warned = nullptr) {
    PlumeRendererBoundsInput input;
    input.context = FireContext();
    input.localSpace = localSpace;
    input.meshBounds = lookup;
    input.label = "Hand.Fire";
    input.warnedMeshes = warned;
    PlumeRendererBoundsNames names(plume_hand_test::TestAllocator());
    return renderer.MakeBoundsCalculator(input, out, names);
}

} // namespace

TEST(Plume_MeshRendererUeDefaults) {
    MeshScene mesh;
    REQUIRE(mesh.ready);
    const PlumeMeshRendererProperties* renderer = mesh.renderer;
    // 생성자는 원소를 넣지 않는다. 새 렌더러는 InitNewRendererDefaults로 하나를 받는다.
    CHECK(renderer->meshes.IsEmpty());
    ObjectRegistry& registry = *mesh.scene.env.source;
    {
        // 컨테이너 live 변경은 렌더러 Borrow를 쥔 채 한다.
        auto held = mesh.scene.Hold<PlumeMeshRendererProperties>(mesh.handle);
        REQUIRE(held);
        REQUIRE(mesh.renderer->InitNewRendererDefaults(registry, registry.OwnerAccess()));
        REQUIRE(renderer->meshes.Size() == 1);
        REQUIRE(mesh.renderer->InitNewRendererDefaults(registry, registry.OwnerAccess()));
        CHECK(renderer->meshes.Size() == 1);
    }
    const PlumeMeshRendererMesh& entry = renderer->meshes[0];
    CHECK(entry.mesh.Handle().IsNull());
    CHECK(entry.scale == Vec3d(1.0, 1.0, 1.0) && entry.pivotOffset == Vec3d(0.0, 0.0, 0.0));
    CHECK(entry.rotation == Rotator<double>());
    CHECK(entry.pivotOffsetSpace == PlumeMeshPivotOffsetSpace::Mesh);
    CHECK(entry.meshParameterBinding.name.IsEmpty());
    CHECK(entry.lodMode == PlumeMeshLodMode::LodLevel);
    CHECK(entry.lodLevel == 0 && entry.lodBias == 0 && entry.lodDistanceFactor == 1.0f);
    CHECK(!entry.useLodRange &&
          entry.lodRange == IntVec2(0, static_cast<int32>(StaticMeshMaxLods)));
#if ROCKS_WITH_EDITOR_DATA
    for (const PlumeParameterBindingWithValue* binding :
         {&entry.lodLevelBinding, &entry.lodBiasBinding}) {
        CHECK(binding->binding.name.IsEmpty() && binding->binding.type.View() == "int");
        auto value = PlumeReadBindingInt(*binding);
        REQUIRE(value);
        CHECK(value.Value() == 0);
    }
#endif

    CHECK(renderer->meshesBinding.name.IsEmpty());
    CHECK(!renderer->enableMaterialOverrides && renderer->overrideMaterials.IsEmpty());
    CHECK(renderer->sourceMode == PlumeRendererSourceMode::Particles);
    CHECK(renderer->facingMode == PlumeMeshFacingMode::Default);
    CHECK(!renderer->lockedAxisEnable && renderer->lockedAxis == Vec3d(0.0, 0.0, 1.0));
    CHECK(renderer->lockedAxisSpace == PlumeMeshLockedAxisSpace::Simulation);
    CHECK(renderer->meshBoundsScale == Vec3d(1.0, 1.0, 1.0));
    CHECK(renderer->gpuTranslucentLatency == PlumeGpuTranslucentLatency::ProjectDefault);
    CHECK(renderer->castShadows);
    CHECK(renderer->sortMode == PlumeSortMode::None && renderer->sortOnlyWhenTranslucent);
    CHECK(renderer->sortPrecision == PlumeSortPrecision::Default);
    CHECK(renderer->subImageSize == Vec2d(1.0, 1.0) && renderer->subImageBlend);
    CHECK(!renderer->enableFrustumCulling && !renderer->enableCameraDistanceCulling);
    CHECK(renderer->minCameraDistance == 0.0f && renderer->maxCameraDistance == 1000.0f);
    CHECK(renderer->rendererVisibility == 0);
    CHECK(!renderer->enableMeshFlipbook);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(renderer->includeInHitProxy);
    CHECK(renderer->firstFlipbookFrame.Handle().IsNull());
    CHECK(renderer->flipbookSuffixFormat.View() == "_{frame_number}");
    CHECK(renderer->flipbookSuffixNumDigits == 1 && renderer->numFlipbookFrames == 1);
#endif

    struct Expected {
        const PlumeAttributeBinding* binding;
        StringView root;
        StringView type;
    };

    const Expected bindings[] = {
        {&renderer->positionBinding, "Position", "position"},
        {&renderer->colorBinding, "Color", "color"},
        {&renderer->velocityBinding, "Velocity", "vec3"},
        {&renderer->meshOrientationBinding, "MeshOrientation", "quat"},
        {&renderer->scaleBinding, "Scale", "vec3"},
        {&renderer->subImageIndexBinding, "SubImageIndex", "float"},
        {&renderer->dynamicMaterialBinding, "DynamicMaterialParameter", "vec4"},
        {&renderer->dynamicMaterial1Binding, "DynamicMaterialParameter1", "vec4"},
        {&renderer->dynamicMaterial2Binding, "DynamicMaterialParameter2", "vec4"},
        {&renderer->dynamicMaterial3Binding, "DynamicMaterialParameter3", "vec4"},
        {&renderer->materialRandomBinding, "MaterialRandom", "float"},
        {&renderer->customSortingBinding, "Age", "float"},
        {&renderer->normalizedAgeBinding, "NormalizedAge", "float"},
        {&renderer->cameraOffsetBinding, "CameraOffset", "float"},
        {&renderer->rendererVisibilityTagBinding, "VisibilityTag", "int"},
        {&renderer->meshIndexBinding, "MeshIndex", "int"}};
    for (const Expected& expected : bindings) {
        CHECK(BindingIs(*expected.binding, expected.root, expected.type));
    }

    CHECK(renderer->AsMesh() == renderer && renderer->AsRibbon() == nullptr);
}

TEST(Plume_MeshRendererEnumOrder) {
    CHECK(static_cast<uint8>(PlumeMeshFacingMode::CameraPlane) == 3);
    CHECK(static_cast<uint8>(PlumeMeshLockedAxisSpace::Local) == 2);
    CHECK(static_cast<uint8>(PlumeMeshPivotOffsetSpace::Local) == 3);
    CHECK(static_cast<uint8>(PlumeMeshLodMode::PerParticle) == 4);
}

// 편집 왕복은 모든 필드를, 쿠킹 왕복은 EditorOnly(LOD binding·flipbook 넷·hit proxy)를 뺀
// 나머지를 지킨다. lodLevel·lodBias·enableMeshFlipbook은 쿠킹에도 남는다.
TEST(Plume_MeshRendererPackageRoundTrip) {
    for (const PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        Scene scene;
        REQUIRE(scene.ready);
        const bool cooked = kind == PackageKind::Cooked;
        const ObjectHandle holder =
            scene.NewHolder(cooked ? CookedPackageId : EditorPackageId, kind);
        REQUIRE(!holder.IsNull());
        const ObjectHandle handle = NewMesh(scene, holder);
        auto* renderer = scene.Pointer<PlumeMeshRendererProperties>(handle);
        REQUIRE(renderer != nullptr);
        ObjectRegistry& registry = *scene.env.source;
        {
            // 컨테이너 live 변경(원소 더하기)은 렌더러 Borrow를 쥔 채 한다. 쓰기 전에 놓는다.
            auto held = scene.Hold<PlumeMeshRendererProperties>(handle);
            REQUIRE(held);
            REQUIRE(renderer->InitNewRendererDefaults(registry, registry.OwnerAccess()));
            REQUIRE(registry.AddElement(registry.OwnerAccess(), handle, renderer->meshes));
            REQUIRE(
                registry.AddElement(registry.OwnerAccess(), handle, renderer->overrideMaterials));
        }

        PlumeMeshRendererMesh& second = renderer->meshes[1];
        second.scale = Vec3d(2.0, 3.0, 4.0);
        second.pivotOffsetSpace = PlumeMeshPivotOffsetSpace::World;
        second.lodMode = PlumeMeshLodMode::LodBias;
        second.lodLevel = ChangedLodLevel;
        second.lodBias = ChangedLodBias;
        second.useLodRange = true;
        second.lodRange = IntVec2(1, 3);
        REQUIRE(second.meshParameterBinding.name.TryAssign("User.Rock"));
#if ROCKS_WITH_EDITOR_DATA
        REQUIRE(second.lodLevelBinding.binding.name.TryAssign("Emitter.Lod"));
        REQUIRE(PlumeSetBindingInt(second.lodBiasBinding, 5));
        renderer->includeInHitProxy = false;
        REQUIRE(renderer->flipbookSuffixFormat.TryAssign("_F{frame_number}"));
        renderer->numFlipbookFrames = 4;
#endif
        renderer->enableMeshFlipbook = true;
        renderer->enableMaterialOverrides = true;
        renderer->overrideMaterials[0].userParamBinding.name = scene.Of("User.Glow");
        REQUIRE(renderer->meshesBinding.name.TryAssign("User.Meshes"));
        renderer->facingMode = PlumeMeshFacingMode::Velocity;
        renderer->lockedAxis = Vec3d(1.0, 0.0, 0.0);
        renderer->sourceMode = PlumeRendererSourceMode::Emitter;

        const auto* copy = scene.RoundTrip<PlumeMeshRendererProperties>(kind, RendererName);
        REQUIRE(copy != nullptr);
        REQUIRE(copy->meshes.Size() == 2);
        const PlumeMeshRendererMesh& copied = copy->meshes[1];
        CHECK(copied.scale == Vec3d(2.0, 3.0, 4.0));
        CHECK(copied.pivotOffsetSpace == PlumeMeshPivotOffsetSpace::World);
        CHECK(copied.lodMode == PlumeMeshLodMode::LodBias);
        CHECK(copied.lodLevel == ChangedLodLevel && copied.lodBias == ChangedLodBias);
        CHECK(copied.useLodRange && copied.lodRange == IntVec2(1, 3));
        CHECK(copied.meshParameterBinding.name.View() == "User.Rock");
        CHECK(copy->meshes[0].scale == Vec3d(1.0, 1.0, 1.0));
        CHECK(copy->enableMeshFlipbook && copy->enableMaterialOverrides);
        REQUIRE(copy->overrideMaterials.Size() == 1);
        CHECK(copy->overrideMaterials[0].userParamBinding.name == scene.Of("User.Glow"));
        CHECK(copy->meshesBinding.name.View() == "User.Meshes");
        CHECK(copy->facingMode == PlumeMeshFacingMode::Velocity);
        CHECK(copy->lockedAxis == Vec3d(1.0, 0.0, 0.0));
        CHECK(copy->sourceMode == PlumeRendererSourceMode::Emitter);
#if ROCKS_WITH_EDITOR_DATA
        // 쿠킹 패키지에는 EditorOnly 필드가 없다(읽으면 기본값).
        CHECK(copied.lodLevelBinding.binding.name.View() == (cooked ? "" : "Emitter.Lod"));
        auto bias = PlumeReadBindingInt(copied.lodBiasBinding);
        REQUIRE(bias);
        CHECK(bias.Value() == (cooked ? 0 : 5));
        CHECK(copy->includeInHitProxy == cooked);
        CHECK(copy->flipbookSuffixFormat.View() ==
              (cooked ? "_{frame_number}" : "_F{frame_number}"));
        CHECK(copy->numFlipbookFrames == (cooked ? 1u : 4u));
#endif
    }
}

// 메시 목록을 비운 렌더러는 왕복 뒤에도 비어 있다(기본 원소는 새 렌더러에만 — 로드는 넣지 않는다).
TEST(Plume_MeshRendererEmptyMeshesRoundTrip) {
    for (const PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        Scene scene;
        REQUIRE(scene.ready);
        const ObjectHandle holder =
            scene.NewHolder(kind == PackageKind::Cooked ? CookedPackageId : EditorPackageId, kind);
        const ObjectHandle handle = NewMesh(scene, holder);
        auto* renderer = scene.Pointer<PlumeMeshRendererProperties>(handle);
        REQUIRE(renderer != nullptr);
        ObjectRegistry& registry = *scene.env.source;
        {
            // 컨테이너 live 변경은 렌더러 Borrow를 쥔 채 한다.
            auto held = scene.Hold<PlumeMeshRendererProperties>(handle);
            REQUIRE(held);
            REQUIRE(renderer->InitNewRendererDefaults(registry, registry.OwnerAccess()));
            REQUIRE(registry.RemoveElementAt(registry.OwnerAccess(), handle, renderer->meshes, 0));
        }
        const auto* copy = scene.RoundTrip<PlumeMeshRendererProperties>(kind, RendererName);
        REQUIRE(copy != nullptr);
        CHECK(copy->meshes.IsEmpty());
    }
}

// 이름 모으기: binding 열여섯(+ enabled), 정밀이면 이전 다섯, 머티리얼 이름. 메시·배열·덮어쓰기
// binding은 모으지 않는다. Emitter 소스 모드의 암시 binding은 이미터 이름이다.
TEST(Plume_MeshRendererCollectNames) {
    MeshScene mesh;
    REQUIRE(mesh.ready);
    PlumeMeshRendererProperties& renderer = *mesh.renderer;
    REQUIRE(renderer.meshesBinding.name.TryAssign("User.Meshes"));
    Array<String> names(plume_hand_test::TestAllocator());
    REQUIRE(renderer.CollectBoundAttributes(FireContext(false), names));
    REQUIRE(names.Size() == 16);
    CHECK(names[0].View() == "Particles.Position");
    CHECK(names[3].View() == "Particles.MeshOrientation");
    CHECK(names[15].View() == "Particles.MeshIndex");

    names.Clear();
    REQUIRE(renderer.CollectBoundAttributes(FireContext(true), names));
    REQUIRE(names.Size() == 21);
    CHECK(names[16].View() == "Particles.Previous.Position");
    CHECK(names[17].View() == "Particles.Previous.Scale");
    CHECK(names[18].View() == "Particles.Previous.MeshOrientation");
    CHECK(names[19].View() == "Particles.Previous.CameraOffset");
    CHECK(names[20].View() == "Particles.Previous.Velocity");
    Array<String> previous(plume_hand_test::TestAllocator());
    REQUIRE(renderer.CollectPreviousAttributes(FireContext(true), previous));
    CHECK(previous.Size() == 5);

    renderer.sourceMode = PlumeRendererSourceMode::Emitter;
    names.Clear();
    REQUIRE(renderer.CollectBoundAttributes(FireContext(false), names));
    REQUIRE(names.Size() == 16);
    CHECK(names[0].View() == "Fire.Position");
}

// layout: quat 회전·half 크기·허용 타입 경고·보이기 tag·메시 번호(int만)·이전 자리·매개변수 목록.
TEST(Plume_MeshLayoutColumns) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeMeshRendererProperties renderer(plume_hand_test::TestAllocator());
    PlumeDataSetLayout particles;
    REQUIRE(particles.AddVariable("Particles.Position", PlumeTypes::Position));    // float 0–2
    REQUIRE(particles.AddVariable("Particles.MeshOrientation", PlumeTypes::Quat)); // float 3–6
    REQUIRE(particles.AddVariable("Particles.Scale", PlumeTypes::HalfVec3));       // half 0–2
    REQUIRE(particles.AddVariable("Particles.CameraOffset", PlumeTypes::Vec2));    // float 7–8
    REQUIRE(particles.AddVariable("Particles.VisibilityTag", PlumeTypes::Int));    // int 0
    REQUIRE(particles.AddVariable("Particles.MeshIndex", PlumeTypes::Float));      // float 9
    REQUIRE(particles.AddVariable("Particles.Previous.Position", PlumeTypes::Position)); // 10–12
    REQUIRE(particles.AddVariable("Particles.Shape", PlumeTypes::Int));                  // int 1
    REQUIRE(
        particles.AddVariable("Particles.DynamicMaterialParameter2", PlumeTypes::Vec4)); // 13–16
    REQUIRE(PlumeSetBindingName(renderer.colorBinding, "System.Tint",
                                PlumeRendererSourceMode::Particles, FireEmitter));

    PlumeMeshLayout layout(plume_hand_test::TestAllocator());
    REQUIRE(layout.Build(renderer, particles, FireContext(true), "Hand.Fire"));
    CHECK(layout.Column(PlumeMeshLayoutSlot::Rotation).column == 3);
    const PlumeRendererColumn& scale = layout.Column(PlumeMeshLayoutSlot::Scale);
    CHECK(scale.Found() && scale.half && scale.column == 0);
    CHECK(!layout.Column(PlumeMeshLayoutSlot::CameraOffset).Found());
    CHECK(logs.Count(TypeWarning) == 1);
    CHECK(layout.VisibilityTagColumn() == 0);
    CHECK(layout.MeshIndexColumn() == PlumeNoColumn);
    CHECK(logs.Count(IndexWarning) == 1);
    CHECK(layout.Column(PlumeMeshLayoutSlot::PrevPosition).column == 10);
    CHECK(!layout.Column(PlumeMeshLayoutSlot::PrevScale).Found());
    REQUIRE(layout.ParameterBindings().Size() == 1);
    CHECK(layout.ParameterBindings()[0].slot == static_cast<uint32>(PlumeMeshLayoutSlot::Color));
    CHECK(layout.ParameterBindings()[0].name.View() == "System.Tint");
    // 찾은 동적 머티리얼 매개변수만 mask 비트 넷이 켜진다(PUD201 — Sprite와 같음).
    CHECK(layout.Column(PlumeMeshLayoutSlot::DynamicParam2).column == 13);
    CHECK(layout.MaterialParamValidMask() == DynamicParam2Mask);

    // int 메시 번호는 열을 찾고, 입자가 아닌 보이기 tag·메시 번호는 매개변수 목록에 간다.
    REQUIRE(PlumeSetBindingName(renderer.meshIndexBinding, "Particles.Shape",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(layout.Build(renderer, particles, FireContext(false), "Hand.Fire"));
    CHECK(layout.MeshIndexColumn() == 1);
    CHECK(!layout.Column(PlumeMeshLayoutSlot::PrevPosition).Found());
    REQUIRE(PlumeSetBindingName(renderer.meshIndexBinding, "User.MeshIndex",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(PlumeSetBindingName(renderer.rendererVisibilityTagBinding, "Particles.MeshIndex",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(layout.Build(renderer, particles, FireContext(false), "Hand.Fire"));
    CHECK(layout.MeshIndexColumn() == PlumeNoColumn);
    CHECK(layout.VisibilityTagColumn() == PlumeNoColumn);
    CHECK(logs.Count(TagWarning) == 1);
    REQUIRE(layout.ParameterBindings().Size() == 2);
    CHECK(layout.ParameterBindings()[1].slot == PlumeMeshLayout::MeshIndexParameterSlot);
    CHECK(layout.ParameterBindings()[1].name.View() == "User.MeshIndex");
}

// 경계 서술(UE CreateBoundsCalculator): pivot 공간 넷 × localSpace, 음수 scale 메시 + 정상 메시
// 합치기(PUD221), 메시 binding만 있는 원소 무시, 배열 binding 단위 상자, 서술 없음, Emitter 소스.
TEST(Plume_MeshRendererBounds) {
    MeshScene mesh;
    REQUIRE(mesh.ready);
    const ObjectHandle rock = mesh.NewStaticMesh("Rock");
    const ObjectHandle pebble = mesh.NewStaticMesh("Pebble");
    REQUIRE(!rock.IsNull() && !pebble.IsNull());
    const FixedLookup::Entry entries[] = {
        {rock, Found(Vec3d(-1.0, -2.0, -3.0), Vec3d(1.0, 2.0, 3.0))},
        {pebble, Found(Vec3d(0.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0))}};
    const FixedLookup lookup(entries);
    PlumeMeshRendererProperties& renderer = *mesh.renderer;
    PlumeBoundsCalculator calculator;

    // Mesh 공간 pivot은 상자를 옮긴다: x [−2, 2] + 10 → [8, 12].
    auto added = mesh.AddEntry(rock);
    REQUIRE(added);
    const usize first = added.Value();
    renderer.meshes[first].scale = Vec3d(2.0, 1.0, 1.0);
    renderer.meshes[first].pivotOffset = Vec3d(10.0, 0.0, 0.0);
    auto made = MakeBounds(renderer, &lookup, false, calculator);
    REQUIRE(made);
    CHECK(made.Value() && calculator.kind == PlumeBoundsCalculatorKind::Mesh);
    CHECK(calculator.meshExtents == Vec3d(12.0, 2.0, 3.0));
    CHECK(calculator.maxLocalMeshOffset == Vec3d::Zero() &&
          calculator.maxWorldMeshOffset == Vec3d::Zero());

    // World·Local은 옮기지 않고 offset 절댓값 최대를 둔다. Simulation은 localSpace를 따른다.
    renderer.meshes[first].pivotOffsetSpace = PlumeMeshPivotOffsetSpace::World;
    renderer.meshes[first].pivotOffset = Vec3d(-5.0, 1.0, 0.0);
    REQUIRE(MakeBounds(renderer, &lookup, false, calculator));
    CHECK(calculator.meshExtents == Vec3d(2.0, 2.0, 3.0));
    CHECK(calculator.maxWorldMeshOffset == Vec3d(5.0, 1.0, 0.0));
    CHECK(calculator.maxLocalMeshOffset == Vec3d::Zero());
    renderer.meshes[first].pivotOffsetSpace = PlumeMeshPivotOffsetSpace::Local;
    REQUIRE(MakeBounds(renderer, &lookup, false, calculator));
    CHECK(calculator.maxLocalMeshOffset == Vec3d(5.0, 1.0, 0.0));
    CHECK(calculator.maxWorldMeshOffset == Vec3d::Zero());
    renderer.meshes[first].pivotOffsetSpace = PlumeMeshPivotOffsetSpace::Simulation;
    REQUIRE(MakeBounds(renderer, &lookup, true, calculator));
    CHECK(calculator.maxLocalMeshOffset == Vec3d(5.0, 1.0, 0.0));
    REQUIRE(MakeBounds(renderer, &lookup, false, calculator));
    CHECK(calculator.maxWorldMeshOffset == Vec3d(5.0, 1.0, 0.0));
    CHECK(calculator.maxLocalMeshOffset == Vec3d::Zero());

    // 음수 scale 메시 + 정상 메시: pebble x [0, 2] × −1 → [−2, 0], rock x [−1, 1]. 바른 합은
    // [−2, 1](extent 2)이다(UE는 뒤집힌 상자를 합쳐 [−1, 1] — PUD221).
    renderer.meshes[first].pivotOffsetSpace = PlumeMeshPivotOffsetSpace::Mesh;
    renderer.meshes[first].pivotOffset = Vec3d::Zero();
    renderer.meshes[first].scale = Vec3d(1.0, 1.0, 1.0);
    added = mesh.AddEntry(pebble);
    REQUIRE(added);
    const usize second = added.Value();
    renderer.meshes[second].scale = Vec3d(-1.0, 1.0, 1.0);
    REQUIRE(MakeBounds(renderer, &lookup, false, calculator));
    CHECK(calculator.meshExtents == Vec3d(2.0, 2.0, 3.0));

    // 메시 binding만 있는 원소는 경계에 넣지 않는다(찾기를 부르지 않고, 찾기가 없어도 오류가
    // 아니다).
    REQUIRE(mesh.Clear());
    added = mesh.AddEntry(ObjectHandle{});
    REQUIRE(added);
    const usize bound = added.Value();
    REQUIRE(renderer.meshes[bound].meshParameterBinding.name.TryAssign("User.Rock"));
    lookup.calls = 0;
    made = MakeBounds(renderer, &lookup, false, calculator);
    REQUIRE(made);
    CHECK(!made.Value() && lookup.calls == 0);
    made = MakeBounds(renderer, nullptr, false, calculator);
    REQUIRE(made);
    CHECK(!made.Value());

    // 유효한 메시가 없고 배열 binding이 있으면 단위 상자다(UE TODO 그대로).
    REQUIRE(renderer.meshesBinding.name.TryAssign("User.Meshes"));
    made = MakeBounds(renderer, nullptr, false, calculator);
    REQUIRE(made);
    CHECK(made.Value() && calculator.meshExtents == Vec3d(1.0, 1.0, 1.0));

    // Emitter 소스 모드는 서술이 없다.
    renderer.sourceMode = PlumeRendererSourceMode::Emitter;
    made = MakeBounds(renderer, nullptr, false, calculator);
    REQUIRE(made);
    CHECK(!made.Value());
}

// 찾지 못한 메시(render data 없음·로드 안 됨)는 경계에서 빠지고 경고는 메시마다 한 번이다
// (PUD220). 메시 원소가 있는데 찾기가 없으면 InvalidArgument다.
TEST(Plume_MeshRendererBoundsLookupResults) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    MeshScene mesh;
    REQUIRE(mesh.ready);
    const ObjectHandle bare = mesh.NewStaticMesh("Bare");
    const ObjectHandle missing = mesh.NewStaticMesh("Missing");
    const ObjectHandle rock = mesh.NewStaticMesh("Rock");
    PlumeMeshBoundsResult noRenderData;
    noRenderData.status = PlumeMeshBoundsStatus::NoRenderData;
    const FixedLookup::Entry entries[] = {
        {bare, noRenderData}, {rock, Found(Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, 1.0, 1.0))}};
    const FixedLookup lookup(entries);
    PlumeMeshRendererProperties& renderer = *mesh.renderer;
    REQUIRE(mesh.AddEntry(bare));
    REQUIRE(mesh.AddEntry(bare));
    REQUIRE(mesh.AddEntry(missing));
    Array<ObjectHandle> warned(plume_hand_test::TestAllocator());
    PlumeBoundsCalculator calculator;
    auto made = MakeBounds(renderer, &lookup, false, calculator, &warned);
    REQUIRE(made);
    CHECK(!made.Value());
    CHECK(logs.Count(NoRenderDataWarning) == 1);
    CHECK(logs.Count(NotFoundWarning) == 1);
    CHECK(warned.Size() == 2);
    // 같은 읽기(같은 warned)에서 다시 만들면 경고하지 않는다. warned가 없으면 원소마다다.
    REQUIRE(MakeBounds(renderer, &lookup, false, calculator, &warned));
    CHECK(logs.Count(NoRenderDataWarning) == 1);
    REQUIRE(MakeBounds(renderer, &lookup, false, calculator));
    CHECK(logs.Count(NoRenderDataWarning) == 3);
    CHECK(logs.Count(NotFoundWarning) == 2);

    // 찾은 메시만 경계가 된다.
    REQUIRE(mesh.AddEntry(rock));
    made = MakeBounds(renderer, &lookup, false, calculator, &warned);
    REQUIRE(made);
    CHECK(made.Value() && calculator.meshExtents == Vec3d(1.0, 1.0, 1.0));

    made = MakeBounds(renderer, nullptr, false, calculator, &warned);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);

    // 찾기 오류(Failed)는 경고로 넘기지 않고 그 오류를 돌려준다.
    PlumeMeshBoundsResult failed;
    failed.status = PlumeMeshBoundsStatus::Failed;
    failed.error = ErrorCode::OutOfMemory;
    const FixedLookup::Entry failing[] = {{rock, failed}};
    const FixedLookup failingLookup(failing);
    REQUIRE(mesh.Clear());
    REQUIRE(mesh.AddEntry(rock));
    made = MakeBounds(renderer, &failingLookup, false, calculator, &warned);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::OutOfMemory);
    (void)logs.logs.Pump();
    CHECK(logs.capture.Count(LogLevel::Error, LookupFailedError) == 1);
}

} // namespace plume_mesh_renderer_tests_file
