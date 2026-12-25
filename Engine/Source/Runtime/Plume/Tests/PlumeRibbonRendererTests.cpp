#include <Base/Compiler.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeRendererBoundsInput.h>
#include <Plume/PlumeRendererBoundsNames.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRibbonLayout.h>
#include <Plume/PlumeRibbonRendererProperties.generated.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

#include "PlumeRendererTestScene.h"

// PU7a Ribbon 렌더러 시험이다(Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md
// 10.14.9절): UE 기본값(binding 열아홉·UV 설정), enum 값 순서, 편집·쿠킹 왕복, 이름 모으기(이전
// 넷·UniqueID), layout(Facing 조건·PrevRibbonFacing·잇기 순서 후보·리본 번호·…Bound·mask),
// 경계 서술.
namespace plume_ribbon_renderer_tests_file {

using namespace rocks;
using namespace rocks::plume_renderer_test;
using plume_hand_test::BatchLogs;

namespace {

constexpr uint64 EditorPackageId = 0x9140;
constexpr uint64 CookedPackageId = 0x9141;
constexpr int32 ChangedMaxRibbons = 12;
constexpr float ChangedTension = 0.5f;
constexpr uint32 DynamicParam1Mask = 0xF0u;
constexpr const char* TypeWarning =
    "Plume ribbon renderer {Renderer} binding {Binding} has a type the slot does not read; the "
    "renderer uses the default value";
constexpr const char* LinkWarning =
    "Plume ribbon renderer {Renderer} link order binding {Binding} is not a float attribute; the "
    "renderer uses the next link order";
constexpr const char* IdWarning =
    "Plume ribbon renderer {Renderer} ribbon id binding {Binding} is not an id or int attribute; "
    "the renderer draws one ribbon";

ObjectHandle NewRibbon(Scene& scene, ObjectHandle holder) noexcept {
    return scene.NewChild(holder, TypeIdOf<PlumeRibbonRendererProperties>(), RendererName);
}

bool UvDefaults(const PlumeRibbonUvSettings& uv) noexcept {
    return uv.distributionMode == PlumeRibbonUvDistributionMode::ScaledUsingRibbonSegmentLength &&
           uv.leadingEdgeMode == PlumeRibbonUvEdgeMode::Locked &&
           uv.trailingEdgeMode == PlumeRibbonUvEdgeMode::Locked && !uv.enablePerParticleUOverride &&
           !uv.enablePerParticleVRangeOverride && uv.tilingLength == 100.0f &&
           uv.offset == Vec2d(0.0, 0.0) && uv.scale == Vec2d(1.0, 1.0);
}

} // namespace

TEST(Plume_RibbonRendererUeDefaults) {
    Scene scene;
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.NewHolder(EditorPackageId, PackageKind::Editor);
    REQUIRE(!holder.IsNull());
    const auto* ribbon = scene.Pointer<PlumeRibbonRendererProperties>(NewRibbon(scene, holder));
    REQUIRE(ribbon != nullptr);
    CHECK(ribbon->SourceMode() == PlumeRendererSourceMode::Particles);
    CHECK(ribbon->material.Handle().IsNull() && ribbon->materialUserParamBinding.name.IsNone());
    CHECK(UvDefaults(ribbon->uv0Settings) && UvDefaults(ribbon->uv1Settings));
    CHECK(ribbon->facingMode == PlumeRibbonFacingMode::Screen);
    CHECK(ribbon->maxNumRibbons == 0);
    CHECK(ribbon->drawDirection == PlumeRibbonDrawDirection::FrontToBack);
    CHECK(!ribbon->useGpuInit && ribbon->linkOrderUseUniqueId && ribbon->castShadows);
    CHECK(ribbon->shape == PlumeRibbonShapeMode::Plane);
    CHECK(!ribbon->enableAccurateGeometry && !ribbon->useMaterialBackfaceCulling);
    CHECK(ribbon->useGeometryNormals);
    CHECK(ribbon->widthSegmentationCount == 1 && ribbon->multiPlaneCount == 2 &&
          ribbon->tubeSubdivisions == 3);
    CHECK(ribbon->customVertices.IsEmpty());
    CHECK(ribbon->tessellationMode == PlumeRibbonTessellationMode::Automatic);
    CHECK(ribbon->curveTension == 0.0f && ribbon->tessellationFactor == 16);
    CHECK(!ribbon->useConstantFactor && ribbon->tessellationAngle == 15.0f);
    CHECK(ribbon->screenSpaceTessellation);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(ribbon->includeInHitProxy);
#endif

    struct Expected {
        const PlumeAttributeBinding* binding;
        StringView root;
        StringView type;
    };

    const Expected bindings[] = {
        {&ribbon->positionBinding, "Position", "position"},
        {&ribbon->colorBinding, "Color", "color"},
        {&ribbon->velocityBinding, "Velocity", "vec3"},
        {&ribbon->normalizedAgeBinding, "NormalizedAge", "float"},
        {&ribbon->ribbonTwistBinding, "RibbonTwist", "float"},
        {&ribbon->ribbonWidthBinding, "RibbonWidth", "float"},
        {&ribbon->ribbonFacingBinding, "RibbonFacing", "vec3"},
        {&ribbon->ribbonIdBinding, "RibbonID", "id"},
        {&ribbon->ribbonLinkOrderBinding, "RibbonLinkOrder", "float"},
        {&ribbon->materialRandomBinding, "MaterialRandom", "float"},
        {&ribbon->dynamicMaterialBinding, "DynamicMaterialParameter", "vec4"},
        {&ribbon->dynamicMaterial1Binding, "DynamicMaterialParameter1", "vec4"},
        {&ribbon->dynamicMaterial2Binding, "DynamicMaterialParameter2", "vec4"},
        {&ribbon->dynamicMaterial3Binding, "DynamicMaterialParameter3", "vec4"},
        {&ribbon->ribbonUvDistanceBinding, "RibbonUVDistance", "float"},
        {&ribbon->u0OverrideBinding, "RibbonU0Override", "float"},
        {&ribbon->v0RangeOverrideBinding, "RibbonV0RangeOverride", "vec2"},
        {&ribbon->u1OverrideBinding, "RibbonU1Override", "float"},
        {&ribbon->v1RangeOverrideBinding, "RibbonV1RangeOverride", "vec2"}};
    for (const Expected& expected : bindings) {
        CHECK(BindingIs(*expected.binding, expected.root, expected.type));
    }

    CHECK(ribbon->AsRibbon() == ribbon && ribbon->AsSprite() == nullptr &&
          ribbon->AsMesh() == nullptr && ribbon->AsLight() == nullptr);
}

TEST(Plume_RibbonRendererEnumOrder) {
    CHECK(static_cast<uint8>(PlumeRibbonFacingMode::CustomSideVector) == 2);
    CHECK(static_cast<uint8>(PlumeRibbonDrawDirection::BackToFront) == 1);
    CHECK(static_cast<uint8>(PlumeRibbonShapeMode::Custom) == 3);
    CHECK(static_cast<uint8>(PlumeRibbonTessellationMode::Disabled) == 2);
    CHECK(static_cast<uint8>(PlumeRibbonUvEdgeMode::Locked) == 1);
    CHECK(static_cast<uint8>(PlumeRibbonUvDistributionMode::TiledFromStartOverRibbonLength) == 3);
}

// 너비 나눔 수는 쓸 때 [1, 16]으로 자른다(UE GetWidthSegmentationCount).
TEST(Plume_RibbonRendererWidthSegmentation) {
    PlumeRibbonRendererProperties ribbon(plume_hand_test::TestAllocator());
    for (const int32 stored : {-4, 0, 1, 7, 16, 40}) {
        ribbon.widthSegmentationCount = stored;
        constexpr int32 Low = PlumeRibbonRendererProperties::MinWidthSegmentationCount;
        constexpr int32 High = PlumeRibbonRendererProperties::MaxWidthSegmentationCount;
        const int32 expected = stored < Low ? Low : (stored > High ? High : stored);
        CHECK(ribbon.WidthSegmentationCountClamped() == expected);
    }
}

TEST(Plume_RibbonRendererPackageRoundTrip) {
    for (const PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        Scene scene;
        REQUIRE(scene.ready);
        const bool cooked = kind == PackageKind::Cooked;
        const ObjectHandle holder =
            scene.NewHolder(cooked ? CookedPackageId : EditorPackageId, kind);
        REQUIRE(!holder.IsNull());
        auto* ribbon = scene.Pointer<PlumeRibbonRendererProperties>(NewRibbon(scene, holder));
        REQUIRE(ribbon != nullptr);
        ribbon->uv1Settings.distributionMode = PlumeRibbonUvDistributionMode::TiledOverRibbonLength;
        ribbon->uv1Settings.offset = Vec2d(0.5, 0.25);
        ribbon->facingMode = PlumeRibbonFacingMode::Custom;
        ribbon->maxNumRibbons = ChangedMaxRibbons;
        ribbon->drawDirection = PlumeRibbonDrawDirection::BackToFront;
        ribbon->linkOrderUseUniqueId = false;
        ribbon->shape = PlumeRibbonShapeMode::Custom;
        PlumeRibbonShapeCustomVertex vertex;
        vertex.position = Vec2(1.0f, 2.0f);
        vertex.normal = Vec2(0.0f, 1.0f);
        vertex.textureV = 0.75f;
        REQUIRE(ribbon->customVertices.TryPushBack(vertex));
        ribbon->tessellationMode = PlumeRibbonTessellationMode::Custom;
        ribbon->curveTension = ChangedTension;
        REQUIRE(PlumeSetBindingName(ribbon->ribbonIdBinding, "Particles.Strand",
                                    PlumeRendererSourceMode::Particles, FireEmitter));
#if ROCKS_WITH_EDITOR_DATA
        ribbon->includeInHitProxy = false;
#endif

        const auto* copy = scene.RoundTrip<PlumeRibbonRendererProperties>(kind, RendererName);
        REQUIRE(copy != nullptr);
        CHECK(copy->uv1Settings.distributionMode ==
              PlumeRibbonUvDistributionMode::TiledOverRibbonLength);
        CHECK(copy->uv1Settings.offset == Vec2d(0.5, 0.25));
        CHECK(UvDefaults(copy->uv0Settings));
        CHECK(copy->facingMode == PlumeRibbonFacingMode::Custom);
        CHECK(copy->maxNumRibbons == ChangedMaxRibbons);
        CHECK(copy->drawDirection == PlumeRibbonDrawDirection::BackToFront);
        CHECK(!copy->linkOrderUseUniqueId);
        CHECK(copy->shape == PlumeRibbonShapeMode::Custom);
        REQUIRE(copy->customVertices.Size() == 1);
        CHECK(copy->customVertices[0].position == Vec2(1.0f, 2.0f) &&
              copy->customVertices[0].normal == Vec2(0.0f, 1.0f) &&
              copy->customVertices[0].textureV == 0.75f);
        CHECK(copy->tessellationMode == PlumeRibbonTessellationMode::Custom);
        CHECK(copy->curveTension == ChangedTension);
        CHECK(BindingIs(copy->ribbonIdBinding, "Strand", "id"));
#if ROCKS_WITH_EDITOR_DATA
        // 쿠킹 패키지에는 EditorOnly 필드가 없다(읽으면 기본값).
        CHECK(copy->includeInHitProxy == cooked);
#endif
    }
}

// 이름 모으기: binding 열아홉(+ enabled), 정밀이면 이전 넷, linkOrderUseUniqueId면 UniqueID,
// 머티리얼 이름. 이전 값 목록은 정밀일 때 넷이다.
TEST(Plume_RibbonRendererCollectNames) {
    PlumeRibbonRendererProperties ribbon(plume_hand_test::TestAllocator());
    Array<String> names(plume_hand_test::TestAllocator());
    REQUIRE(ribbon.CollectBoundAttributes(FireContext(false), names));
    REQUIRE(names.Size() == 20);
    CHECK(names[0].View() == "Particles.Position");
    CHECK(names[7].View() == "Particles.RibbonID");
    CHECK(names[18].View() == "Particles.RibbonV1RangeOverride");
    CHECK(names[19].View() == "Particles.UniqueID");

    ribbon.linkOrderUseUniqueId = false;
    names.Clear();
    REQUIRE(ribbon.CollectBoundAttributes(FireContext(false), names));
    CHECK(names.Size() == 19);

    names.Clear();
    REQUIRE(ribbon.CollectBoundAttributes(FireContext(true), names));
    REQUIRE(names.Size() == 23);
    CHECK(names[19].View() == "Particles.Previous.Position");
    CHECK(names[20].View() == "Particles.Previous.RibbonWidth");
    CHECK(names[21].View() == "Particles.Previous.RibbonFacing");
    CHECK(names[22].View() == "Particles.Previous.RibbonTwist");

    Array<String> previous(plume_hand_test::TestAllocator());
    REQUIRE(ribbon.CollectPreviousAttributes(FireContext(true), previous));
    REQUIRE(previous.Size() == 4);
    CHECK(previous[3].View() == "Particles.Previous.RibbonTwist");
    previous.Clear();
    REQUIRE(ribbon.CollectPreviousAttributes(FireContext(false), previous));
    CHECK(previous.IsEmpty());

    PlumeMaterialAttributeBinding heat(plume_hand_test::TestAllocator());
    REQUIRE(heat.variableName.TryAssign("Emitter.Heat"));
    REQUIRE(ribbon.materialParameters.attributeBindings.TryPushBack(Move(heat)));
    names.Clear();
    REQUIRE(ribbon.CollectBoundAttributes(FireContext(false), names));
    REQUIRE(names.Size() == 20);
    CHECK(names[19].View() == "Fire.Heat");
}

// layout: 열·half·허용 타입 경고·Facing은 Custom 계열만·PrevRibbonFacing은 facing 무관·잇기 순서
// 후보 넷·리본 번호(id·int·없음·다른 타입)·…Bound·mask·매개변수 목록.
TEST(Plume_RibbonLayoutColumns) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeRibbonRendererProperties ribbon(plume_hand_test::TestAllocator());
    PlumeDataSetLayout particles;
    REQUIRE(particles.AddVariable("Particles.Position", PlumeTypes::Position));      // float 0–2
    REQUIRE(particles.AddVariable("Particles.RibbonWidth", PlumeTypes::Half));       // half 0
    REQUIRE(particles.AddVariable("Particles.RibbonFacing", PlumeTypes::Vec3));      // float 3–5
    REQUIRE(particles.AddVariable("Particles.NormalizedAge", PlumeTypes::Float));    // float 6
    REQUIRE(particles.AddVariable("Particles.RibbonTwist", PlumeTypes::Vec2));       // float 7–8
    REQUIRE(particles.AddVariable("Particles.RibbonID", PlumeTypes::Id));            // int 0–1
    REQUIRE(particles.AddVariable("Particles.UniqueID", PlumeTypes::Int));           // int 2
    REQUIRE(particles.AddVariable("Particles.RibbonLinkOrder", PlumeTypes::Int));    // int 3
    REQUIRE(particles.AddVariable("Particles.RibbonUVDistance", PlumeTypes::Float)); // float 9
    REQUIRE(particles.AddVariable("Particles.RibbonU1Override", PlumeTypes::Float)); // float 10
    REQUIRE(particles.AddVariable("Particles.Previous.RibbonFacing", PlumeTypes::Vec3)); // 11–13
    REQUIRE(particles.AddVariable("Particles.DynamicMaterialParameter1", PlumeTypes::Vec4));
    REQUIRE(particles.AddVariable("Particles.Order", PlumeTypes::Float)); // float 18
    REQUIRE(PlumeSetBindingName(ribbon.colorBinding, "User.Tint",
                                PlumeRendererSourceMode::Particles, FireEmitter));

    PlumeRibbonLayout layout(plume_hand_test::TestAllocator());
    REQUIRE(layout.Build(ribbon, particles, FireContext(true), "Hand.Fire"));
    CHECK(layout.Column(PlumeRibbonLayoutSlot::Position).column == 0);
    const PlumeRendererColumn& width = layout.Column(PlumeRibbonLayoutSlot::Width);
    CHECK(width.Found() && width.half && width.column == 0);
    // Screen 모드는 Facing을 읽지 않는다. 이전 자리 PrevRibbonFacing은 정밀이면 채운다.
    CHECK(!layout.Column(PlumeRibbonLayoutSlot::Facing).Found());
    CHECK(layout.Column(PlumeRibbonLayoutSlot::PrevRibbonFacing).column == 11);
    CHECK(!layout.Column(PlumeRibbonLayoutSlot::PrevPosition).Found());
    // Twist는 vec2라 받지 않는다.
    CHECK(!layout.Column(PlumeRibbonLayoutSlot::Twist).Found());
    CHECK(logs.Count(TypeWarning) == 1);
    CHECK(layout.Column(PlumeRibbonLayoutSlot::NormalizedAge).column == 6);
    // 잇기 binding 열이 int라 경고 뒤 UniqueID(int)로 간다.
    CHECK(logs.Count(LinkWarning) == 1);
    CHECK(layout.LinkOrderKind() == PlumeRibbonLinkOrderKind::Int);
    CHECK(layout.LinkOrder().column == 2);
    CHECK(layout.RibbonIdKind() == PlumeRibbonIdKind::FullId && layout.RibbonIdColumn() == 0);
    CHECK(layout.DistanceFromStartBound() && !layout.U0OverrideBound() && layout.U1OverrideBound());
    CHECK(layout.MaterialParamValidMask() == DynamicParam1Mask);
    REQUIRE(layout.ParameterBindings().Size() == 1);
    CHECK(layout.ParameterBindings()[0].slot == static_cast<uint32>(PlumeRibbonLayoutSlot::Color));
    CHECK(layout.ParameterBindings()[0].name.View() == "User.Tint");

    // Custom 계열은 Facing을 읽는다. UniqueID를 끄면 NormalizedAge로 잇는다. 정밀이 아니면 이전
    // 자리가 빈다.
    ribbon.facingMode = PlumeRibbonFacingMode::CustomSideVector;
    ribbon.linkOrderUseUniqueId = false;
    REQUIRE(layout.Build(ribbon, particles, FireContext(false), "Hand.Fire"));
    CHECK(layout.Column(PlumeRibbonLayoutSlot::Facing).column == 3);
    CHECK(!layout.Column(PlumeRibbonLayoutSlot::PrevRibbonFacing).Found());
    CHECK(layout.LinkOrderKind() == PlumeRibbonLinkOrderKind::Float);
    CHECK(layout.LinkOrder().column == 6);

    // float 잇기 열이 먼저다. 리본 번호 int 열은 Int, float 열은 경고 뒤 없음이다.
    REQUIRE(PlumeSetBindingName(ribbon.ribbonLinkOrderBinding, "Particles.Order",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(PlumeSetBindingName(ribbon.ribbonIdBinding, "Particles.UniqueID",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(layout.Build(ribbon, particles, FireContext(false), "Hand.Fire"));
    CHECK(layout.LinkOrderKind() == PlumeRibbonLinkOrderKind::Float);
    CHECK(layout.LinkOrder().column == 18);
    CHECK(layout.RibbonIdKind() == PlumeRibbonIdKind::Int && layout.RibbonIdColumn() == 2);
    REQUIRE(PlumeSetBindingName(ribbon.ribbonIdBinding, "Particles.NormalizedAge",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(layout.Build(ribbon, particles, FireContext(false), "Hand.Fire"));
    CHECK(layout.RibbonIdKind() == PlumeRibbonIdKind::None);
    CHECK(layout.RibbonIdColumn() == PlumeNoColumn);
    CHECK(logs.Count(IdWarning) == 1);

    // 열이 하나도 없으면 잇기 순서·리본 번호 모두 없다.
    PlumeDataSetLayout bare;
    REQUIRE(bare.AddVariable("Particles.Position", PlumeTypes::Position));
    PlumeRibbonRendererProperties plain(plume_hand_test::TestAllocator());
    REQUIRE(layout.Build(plain, bare, FireContext(false), "Hand.Fire"));
    CHECK(layout.LinkOrderKind() == PlumeRibbonLinkOrderKind::None);
    CHECK(!layout.LinkOrder().Found());
    CHECK(layout.RibbonIdKind() == PlumeRibbonIdKind::None);
}

// 경계 서술은 늘 Ribbon이다(소스 모드 없음 — UE helper<false, false, true>).
TEST(Plume_RibbonRendererBounds) {
    PlumeRibbonRendererProperties ribbon(plume_hand_test::TestAllocator());
    PlumeRendererBoundsInput input;
    input.context = FireContext();
    PlumeRendererBoundsNames names(plume_hand_test::TestAllocator());
    PlumeBoundsCalculator calculator;
    calculator.kind = PlumeBoundsCalculatorKind::Mesh;
    auto made = ribbon.MakeBoundsCalculator(input, calculator, names);
    REQUIRE(made);
    CHECK(made.Value() && calculator.kind == PlumeBoundsCalculatorKind::Ribbon);
}

} // namespace plume_ribbon_renderer_tests_file
