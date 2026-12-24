#include <Base/Compiler.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeLightLayout.h>
#include <Plume/PlumeLightRendererProperties.generated.h>
#include <Plume/PlumeLightRendererProperties.h>
#include <Plume/PlumeRenderDefaults.h>
#include <Plume/PlumeRendererBoundsInput.h>
#include <Plume/PlumeRendererBoundsNames.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PlumeRendererTestScene.h"

// PU7a Light 렌더러 시험이다(Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md
// 10.14.9절): UE 기본값(binding 아홉), 편집·쿠킹 왕복, 이름 모으기(UniqueID 늘 — Emitter 소스
// 포함), layout(bool Enabled·LightId 고정·Emitter 소스 매개변수), 경계 서술(이름·반경 배율·입자
// 아닌 위치), 프로젝트 기본값.
namespace plume_light_renderer_tests_file {

using namespace rocks;
using namespace rocks::plume_renderer_test;
using plume_hand_test::BatchLogs;

namespace {

constexpr uint64 EditorPackageId = 0x9160;
constexpr uint64 CookedPackageId = 0x9161;
constexpr float ChangedRadiusScale = 2.5f;
constexpr int32 ChangedVisibility = -2;
constexpr const char* TypeWarning =
    "Plume light renderer {Renderer} binding {Binding} has a type the slot does not read; the "
    "renderer uses the default value";

} // namespace

TEST(Plume_LightRendererUeDefaults) {
    Scene scene;
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.NewHolder(EditorPackageId, PackageKind::Editor);
    const auto* light = scene.Pointer<PlumeLightRendererProperties>(
        scene.NewChild(holder, TypeIdOf<PlumeLightRendererProperties>(), RendererName));
    REQUIRE(light != nullptr);
    CHECK(light->sourceMode == PlumeRendererSourceMode::Particles);
    CHECK(light->useInverseSquaredFalloff && !light->affectsTranslucency);
    CHECK(!light->allowMegaLights && !light->megaLightsCastShadows);
    CHECK(!light->alphaScalesBrightness && !light->overrideInverseExposureBlend);
    CHECK(light->radiusScale == 1.0f && light->defaultExponent == 1.0f);
    CHECK(light->specularScale == 1.0f && light->diffuseScale == 1.0f);
    CHECK(light->colorAdd == Vec3(0.0f, 0.0f, 0.0f));
    CHECK(light->inverseExposureBlend == 0.0f && light->rendererVisibility == 0);

    struct Expected {
        const PlumeAttributeBinding* binding;
        StringView root;
        StringView type;
    };

    const Expected bindings[] = {
        {&light->lightRenderingEnabledBinding, "LightEnabled", "bool"},
        {&light->lightExponentBinding, "LightExponent", "float"},
        {&light->positionBinding, "Position", "position"},
        {&light->colorBinding, "Color", "color"},
        {&light->radiusBinding, "LightRadius", "float"},
        {&light->volumetricScatteringBinding, "LightVolumetricScattering", "float"},
        {&light->rendererVisibilityTagBinding, "VisibilityTag", "int"},
        {&light->specularScaleBinding, "LightSpecularScale", "float"},
        {&light->diffuseScaleBinding, "LightDiffuseScale", "float"}};
    for (const Expected& expected : bindings) {
        CHECK(BindingIs(*expected.binding, expected.root, expected.type));
    }

    CHECK(light->AsLight() == light && light->AsMesh() == nullptr);
    // 프로젝트 기본값 광원 노출 혼합은 0이다(UE DefaultLightInverseExposureBlend).
    CHECK(PlumeRenderDefaults().lightInverseExposureBlend == 0.0f);
}

TEST(Plume_LightRendererPackageRoundTrip) {
    for (const PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        Scene scene;
        REQUIRE(scene.ready);
        const ObjectHandle holder =
            scene.NewHolder(kind == PackageKind::Cooked ? CookedPackageId : EditorPackageId, kind);
        auto* light = scene.Pointer<PlumeLightRendererProperties>(
            scene.NewChild(holder, TypeIdOf<PlumeLightRendererProperties>(), RendererName));
        REQUIRE(light != nullptr);
        light->sourceMode = PlumeRendererSourceMode::Emitter;
        light->useInverseSquaredFalloff = false;
        light->allowMegaLights = true;
        light->overrideInverseExposureBlend = true;
        light->radiusScale = ChangedRadiusScale;
        light->colorAdd = Vec3(0.25f, 0.5f, 0.75f);
        light->inverseExposureBlend = 0.5f;
        light->rendererVisibility = ChangedVisibility;
        REQUIRE(PlumeSetBindingName(light->radiusBinding, "User.Radius",
                                    PlumeRendererSourceMode::Emitter, FireEmitter));

        const auto* copy = scene.RoundTrip<PlumeLightRendererProperties>(kind, RendererName);
        REQUIRE(copy != nullptr);
        CHECK(copy->sourceMode == PlumeRendererSourceMode::Emitter);
        CHECK(!copy->useInverseSquaredFalloff && copy->allowMegaLights);
        CHECK(copy->overrideInverseExposureBlend);
        CHECK(copy->radiusScale == ChangedRadiusScale);
        CHECK(copy->colorAdd == Vec3(0.25f, 0.5f, 0.75f));
        CHECK(copy->inverseExposureBlend == 0.5f);
        CHECK(copy->rendererVisibility == ChangedVisibility);
        CHECK(BindingIs(copy->radiusBinding, "User.Radius", "float",
                        PlumeBindingSource::ExplicitUser));
    }
}

// 이름 모으기: binding 아홉(+ enabled) + Particles.UniqueID(늘 — Emitter 소스에서도). 이전 값은
// 없다.
TEST(Plume_LightRendererCollectNames) {
    PlumeLightRendererProperties light(plume_hand_test::TestAllocator());
    Array<String> names(plume_hand_test::TestAllocator());
    REQUIRE(light.CollectBoundAttributes(FireContext(true), names));
    REQUIRE(names.Size() == 10);
    CHECK(names[0].View() == "Particles.LightEnabled");
    CHECK(names[8].View() == "Particles.LightDiffuseScale");
    CHECK(names[9].View() == "Particles.UniqueID");
    Array<String> previous(plume_hand_test::TestAllocator());
    REQUIRE(light.CollectPreviousAttributes(FireContext(true), previous));
    CHECK(previous.IsEmpty());

    light.sourceMode = PlumeRendererSourceMode::Emitter;
    names.Clear();
    REQUIRE(light.CollectBoundAttributes(FireContext(false), names));
    REQUIRE(names.Size() == 10);
    CHECK(names[2].View() == "Fire.Position");
    CHECK(names[9].View() == "Particles.UniqueID");
}

// layout: 열·half·bool Enabled·int 보이기 tag·LightId(Particles.UniqueID 고정)·허용 타입 경고,
// Emitter 소스 모드는 binding 아홉이 매개변수이고 LightId가 없다.
TEST(Plume_LightLayoutColumns) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeLightRendererProperties light(plume_hand_test::TestAllocator());
    PlumeDataSetLayout particles;
    REQUIRE(particles.AddVariable("Particles.Position", PlumeTypes::Position));  // float 0–2
    REQUIRE(particles.AddVariable("Particles.Color", PlumeTypes::Color));        // float 3–6
    REQUIRE(particles.AddVariable("Particles.LightRadius", PlumeTypes::Half));   // half 0
    REQUIRE(particles.AddVariable("Particles.LightEnabled", PlumeTypes::Bool));  // int 0
    REQUIRE(particles.AddVariable("Particles.VisibilityTag", PlumeTypes::Int));  // int 1
    REQUIRE(particles.AddVariable("Particles.UniqueID", PlumeTypes::Int));       // int 2
    REQUIRE(particles.AddVariable("Particles.LightExponent", PlumeTypes::Vec3)); // float 7–9

    PlumeLightLayout layout(plume_hand_test::TestAllocator());
    REQUIRE(layout.Build(light, particles, FireContext(), "Hand.Fire"));
    CHECK(layout.Column(PlumeLightLayoutSlot::Position).column == 0);
    CHECK(layout.Column(PlumeLightLayoutSlot::Color).column == 3);
    const PlumeRendererColumn& radius = layout.Column(PlumeLightLayoutSlot::Radius);
    CHECK(radius.Found() && radius.half && radius.column == 0);
    CHECK(layout.Column(PlumeLightLayoutSlot::Enabled).column == 0);
    CHECK(layout.Column(PlumeLightLayoutSlot::VisibilityTag).column == 1);
    CHECK(layout.Column(PlumeLightLayoutSlot::LightId).column == 2);
    CHECK(!layout.Column(PlumeLightLayoutSlot::Exponent).Found());
    CHECK(logs.Count(TypeWarning) == 1);
    CHECK(!layout.Column(PlumeLightLayoutSlot::Scattering).Found());
    CHECK(layout.ParameterBindings().IsEmpty());

    light.sourceMode = PlumeRendererSourceMode::Emitter;
    REQUIRE(layout.Build(light, particles, FireContext(), "Hand.Fire"));
    CHECK(!layout.Column(PlumeLightLayoutSlot::Position).Found());
    CHECK(!layout.Column(PlumeLightLayoutSlot::LightId).Found());
    REQUIRE(layout.ParameterBindings().Size() == 9);
    CHECK(layout.ParameterBindings()[0].slot ==
          static_cast<uint32>(PlumeLightLayoutSlot::Position));
    CHECK(layout.ParameterBindings()[0].name.View() == "Fire.Position");
}

// 경계 서술: Particles는 위치·반경 입자 이름과 배율, 입자가 아닌 binding은 빈 이름(위치 없음 → 무효
// 상자, 반경 없음 → 기본 100), Emitter 소스 모드는 없음. 이름은 names가 가진다.
TEST(Plume_LightRendererBounds) {
    PlumeLightRendererProperties light(plume_hand_test::TestAllocator());
    light.radiusScale = ChangedRadiusScale;
    PlumeRendererBoundsInput input;
    input.context = FireContext();
    PlumeRendererBoundsNames names(plume_hand_test::TestAllocator());
    PlumeBoundsCalculator calculator;
    auto made = light.MakeBoundsCalculator(input, calculator, names);
    REQUIRE(made);
    CHECK(made.Value() && calculator.kind == PlumeBoundsCalculatorKind::Light);
    CHECK(calculator.radiusScale == ChangedRadiusScale);
    CHECK(calculator.positionAttribute == "Particles.Position");
    CHECK(calculator.radiusAttribute == "Particles.LightRadius");
    CHECK(calculator.positionAttribute.Data() == names.position.View().Data());
    CHECK(calculator.sizeAttribute.IsEmpty());

    // 옮긴 이름은 Apply로 다시 가리킨다.
    PlumeRendererBoundsNames moved = Move(names);
    moved.Apply(calculator);
    CHECK(calculator.radiusAttribute.Data() == moved.radius.View().Data());

    REQUIRE(PlumeSetBindingName(light.positionBinding, "User.Where",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(PlumeSetBindingName(light.radiusBinding, "System.Radius",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    PlumeRendererBoundsNames other(plume_hand_test::TestAllocator());
    REQUIRE(light.MakeBoundsCalculator(input, calculator, other));
    CHECK(calculator.positionAttribute.IsEmpty() && calculator.radiusAttribute.IsEmpty());

    // 이름 저장 할당 실패는 그 오류다(실행 설정 읽기 오류가 된다).
    REQUIRE(PlumeSetBindingName(light.positionBinding, "Particles.Position",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    test::NFailAllocator failing(plume_hand_test::TestAllocator());
    PlumeRendererBoundsNames failingNames(failing);
    failing.FailFromAttempt(1);
    made = light.MakeBoundsCalculator(input, calculator, failingNames);
    failing.DisableFailure();
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::OutOfMemory);

    light.sourceMode = PlumeRendererSourceMode::Emitter;
    made = light.MakeBoundsCalculator(input, calculator, other);
    REQUIRE(made);
    CHECK(!made.Value());
}

} // namespace plume_light_renderer_tests_file
