#include <Base/Compiler.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeLightGather.h>
#include <Plume/PlumeLightGatherInput.h>
#include <Plume/PlumeLightLayout.h>
#include <Plume/PlumeLightRendererProperties.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeRenderDefaults.h>
#include <Plume/PlumeRendererParameterValue.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PlumeParticleTestRows.h"
#include "PlumeRendererTestScene.h"

// PU7c Light 모으기 시험이다(Docs/Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md
// 10.16.3·10.16.4·10.16.7절 — UE GenerateDynamicData 식을 손으로 푼 값): 설정 복사·노출 혼합,
// 입자 모드(슬롯 값 우선순위·설정 기본값 슬롯·스칼라
// 열·걸러내기·배율·alpha·colorAdd·지수·LightId·half 열· 차례·sim → world·out 재사용·오류), Emitter
// 모드(매개변수만·UE 기본 광원·꺼짐·입자 열 안 읽음).
namespace plume_light_gather_tests_file {

using namespace rocks;
using plume_particle_rows_test::ParticleRows;
using plume_renderer_test::FireContext;
using plume_renderer_test::FireEmitter;

namespace {

constexpr StringView GatherLabel = "Hand.Fire";
constexpr int32 SourcePrimitive = 9;
constexpr float RadiusScale = 2.0f;
constexpr float DefaultExponent = 3.0f;
constexpr float SpecularScale = 0.5f;
constexpr float DiffuseScale = 0.25f;
constexpr float ExposureBlend = 0.75f;
constexpr float ProjectExposureBlend = 0.4f;
constexpr int32 Visibility = 3;
constexpr float UeDefaultRadius = 100.0f;
constexpr float ParameterRadius = 50.0f;
constexpr int32 FourRows = 4;
constexpr int32 OneRow = 1;
constexpr usize KeptLights = 2;
// bool 값 2는 0이 아니라 참이다.
constexpr int32 TrueNotOne = 2;
constexpr double OwnerScale = 2.0;
constexpr double OwnerX = 100.0;
constexpr float Exponents[] = {4.0f, 5.0f, 6.0f, 7.0f};
constexpr float Scatterings[] = {0.1f, 0.2f, 0.3f, 0.4f};
constexpr float Speculars[] = {0.6f, 0.7f, 0.8f, 0.9f};
constexpr float Diffuses[] = {1.5f, 1.25f, 1.125f, 1.0f};
constexpr float Radii[] = {10.0f, 0.0f, -5.0f, 20.0f};
constexpr float PositionX[] = {1.0f, 2.0f, 3.0f, 4.0f};
constexpr float PositionY[] = {10.0f, 20.0f, 30.0f, 40.0f};
constexpr float PositionZ[] = {-1.0f, -2.0f, -3.0f, -4.0f};
constexpr float Red[] = {1.0f, 0.5f, 0.5f, 0.2f};
constexpr float Green[] = {0.5f, 0.5f, 0.5f, 0.4f};
constexpr float Blue[] = {0.25f, 0.5f, 0.5f, 0.6f};
constexpr float Alpha[] = {0.5f, 1.0f, 1.0f, 0.25f};
constexpr int32 UniqueIds[] = {11, 12, 13, 14};
const Vec3 ColorAdd(0.1f, 0.2f, 0.3f);

// Particles 소스 Light 장면이다. 변수를 더한 뒤 Begin → 값 → Finish를 부르고 Build로 layout을 푼다.
struct GatherScene {
    GatherScene() noexcept
        : light(plume_hand_test::TestAllocator()), layout(plume_hand_test::TestAllocator()),
          parameters(plume_hand_test::TestAllocator()), lights(plume_hand_test::TestAllocator()) {
        light.radiusScale = RadiusScale;
        light.defaultExponent = DefaultExponent;
        light.specularScale = SpecularScale;
        light.diffuseScale = DiffuseScale;
        light.colorAdd = ColorAdd;
        light.overrideInverseExposureBlend = true;
        light.inverseExposureBlend = ExposureBlend;
        light.affectsTranslucency = true;
        light.allowMegaLights = true;
        light.megaLightsCastShadows = true;
    }

    // layout·설정을 풀고 매개변수 값을 모두 Default로 둔다.
    bool Build() noexcept {
        if (!rows.ready || !layout.Build(light, rows.layout, FireContext(), GatherLabel)) {
            return false;
        }

        settings = PlumeMakeLightGatherSettings(light, PlumeRenderDefaults());
        return static_cast<bool>(parameters.TryResize(layout.ParameterBindings().Size()));
    }

    // slot의 매개변수 값이다(없으면 nullptr).
    PlumeRendererParameterValue* Parameter(PlumeLightLayoutSlot slot) noexcept {
        const Span<const PlumeRendererParameterBinding> bindings = layout.ParameterBindings();
        for (usize index = 0; index < bindings.Size(); ++index) {
            if (bindings[index].slot == static_cast<uint32>(slot)) {
                return &parameters[index];
            }
        }

        return nullptr;
    }

    PlumeLightGatherInput Input() const noexcept {
        PlumeLightGatherInput input(settings, layout);
        input.particles = rows.Buffer();
        input.parameters = parameters.View();
        input.sourcePrimitive = SourcePrimitive;
        return input;
    }

    Result<void> Gather() noexcept {
        return PlumeGatherLights(Input(), lights);
    }

    PlumeLightRendererProperties light;
    ParticleRows rows;
    PlumeLightLayout layout;
    PlumeLightGatherSettings settings;
    Array<PlumeRendererParameterValue> parameters;
    Array<PlumeLightRecord> lights;
};

// 위치·색·반경(half)·고유 번호 네 행이다(반경 0·음수 행이 빠진다).
void MakeParticles(ParticleRows& rows) noexcept {
    rows.Add("Particles.Position", PlumeTypes::Position);
    rows.Add("Particles.Color", PlumeTypes::Color);
    rows.Add("Particles.LightRadius", PlumeTypes::Half);
    rows.Add("Particles.UniqueID", PlumeTypes::Int);
    rows.Begin(FourRows);
    rows.Floats("Particles.Position", 0, PositionX);
    rows.Floats("Particles.Position", 1, PositionY);
    rows.Floats("Particles.Position", 2, PositionZ);
    rows.Floats("Particles.Color", 0, Red);
    rows.Floats("Particles.Color", 1, Green);
    rows.Floats("Particles.Color", 2, Blue);
    rows.Floats("Particles.Color", 3, Alpha);
    rows.Halves("Particles.LightRadius", 0, Radii);
    rows.Ints("Particles.UniqueID", 0, UniqueIds);
    rows.Finish();
}

bool Same(const Vec3& left, const Vec3& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z;
}

bool SameD(const Vec3d& left, const Vec3d& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z;
}

} // namespace

// 설정 복사: 렌더러 값 그대로, 노출 혼합은 override면 렌더러 값, 아니면 프로젝트 기본값이다.
TEST(Plume_LightGatherSettings) {
    PlumeLightRendererProperties light(plume_hand_test::TestAllocator());
    light.sourceMode = PlumeRendererSourceMode::Emitter;
    light.useInverseSquaredFalloff = false;
    light.affectsTranslucency = true;
    light.allowMegaLights = true;
    light.megaLightsCastShadows = true;
    light.alphaScalesBrightness = true;
    light.radiusScale = RadiusScale;
    light.defaultExponent = DefaultExponent;
    light.specularScale = SpecularScale;
    light.diffuseScale = DiffuseScale;
    light.colorAdd = ColorAdd;
    light.inverseExposureBlend = ExposureBlend;
    light.rendererVisibility = Visibility;
    PlumeRenderDefaults defaults;
    defaults.lightInverseExposureBlend = ProjectExposureBlend;

    PlumeLightGatherSettings settings = PlumeMakeLightGatherSettings(light, defaults);
    CHECK(settings.sourceMode == PlumeRendererSourceMode::Emitter);
    CHECK(!settings.useInverseSquaredFalloff && settings.affectsTranslucency);
    CHECK(settings.allowMegaLights && settings.megaLightsCastShadows);
    CHECK(settings.alphaScalesBrightness);
    CHECK(settings.radiusScale == RadiusScale && settings.defaultExponent == DefaultExponent);
    CHECK(settings.specularScale == SpecularScale && settings.diffuseScale == DiffuseScale);
    CHECK(Same(settings.colorAdd, ColorAdd));
    CHECK(settings.rendererVisibility == Visibility);
    CHECK(settings.inverseExposureBlend == ProjectExposureBlend);

    light.overrideInverseExposureBlend = true;
    settings = PlumeMakeLightGatherSettings(light, defaults);
    CHECK(settings.inverseExposureBlend == ExposureBlend);
}

// 입자 모드: 반경 > 0인 입자만 입자 번호 차례로, 반경 배율·colorAdd·역제곱이면 지수 0·LightId 열·
// 설정 값(Specular·Diffuse·노출 혼합·MegaLights)과 sourcePrimitive가 실린다. alpha 밝기를 켜면 rgb
// × a, 역제곱을 끄면 지수는 defaultExponent(속성 기본값 10이 아님)다. out은 다시 채운다.
TEST(Plume_LightGatherParticles) {
    GatherScene scene;
    MakeParticles(scene.rows);
    REQUIRE(scene.Build());
    REQUIRE(scene.Gather());
    REQUIRE(scene.lights.Size() == KeptLights);
    const usize kept[KeptLights] = {0, 3};
    for (usize index = 0; index < KeptLights; ++index) {
        const PlumeLightRecord& record = scene.lights[index];
        const usize row = kept[index];
        CHECK(record.radius == Radii[row] * RadiusScale);
        CHECK(Same(record.color, Vec3(Red[row], Green[row], Blue[row]) + ColorAdd));
        CHECK(record.exponent == 0.0f);
        CHECK(record.lightId == UniqueIds[row]);
        CHECK(record.sourcePrimitive == SourcePrimitive);
        CHECK(record.specularScale == SpecularScale && record.diffuseScale == DiffuseScale);
        CHECK(record.volumetricScattering == 0.0f);
        CHECK(record.inverseExposureBlend == ExposureBlend);
        CHECK(record.affectTranslucency && record.allowMegaLights && record.megaLightsCastShadows);
        CHECK(SameD(record.position, Vec3d(PositionX[row], PositionY[row], PositionZ[row])));
    }

    scene.light.alphaScalesBrightness = true;
    scene.light.useInverseSquaredFalloff = false;
    REQUIRE(scene.Build());
    REQUIRE(scene.Gather());
    REQUIRE(scene.lights.Size() == KeptLights);
    CHECK(Same(scene.lights[1].color, Vec3(Red[3], Green[3], Blue[3]) * Alpha[3] + ColorAdd));
    CHECK(scene.lights[0].exponent == DefaultExponent);

    // 반경 배율 0이면 모두 빠지고 out은 비워진다.
    scene.light.radiusScale = 0.0f;
    REQUIRE(scene.Build());
    REQUIRE(scene.Gather());
    CHECK(scene.lights.IsEmpty());
}

// 걸러내기: enabled 0은 빠지고 0이 아닌 값(−1·2)은 켜짐, 보이기 tag가 rendererVisibility와 다르면
// 빠진다. tag 열이 없으면 tag는 rendererVisibility라 rendererVisibility가 3이어도 광원이 나온다.
TEST(Plume_LightGatherFiltering) {
    constexpr float FilterRadii[] = {1.0f, 1.0f, 1.0f, 1.0f};
    constexpr int32 Enabled[] = {-1, 0, TrueNotOne, 1};
    constexpr int32 Tags[] = {Visibility, Visibility, Visibility, Visibility + 1};
    GatherScene scene;
    scene.light.rendererVisibility = Visibility;
    scene.rows.Add("Particles.LightRadius", PlumeTypes::Float);
    scene.rows.Add("Particles.LightEnabled", PlumeTypes::Bool);
    scene.rows.Add("Particles.VisibilityTag", PlumeTypes::Int);
    scene.rows.Begin(FourRows);
    scene.rows.Floats("Particles.LightRadius", 0, FilterRadii);
    scene.rows.Ints("Particles.LightEnabled", 0, Enabled);
    scene.rows.Ints("Particles.VisibilityTag", 0, Tags);
    scene.rows.Finish();
    REQUIRE(scene.Build());
    REQUIRE(scene.Gather());
    REQUIRE(scene.lights.Size() == KeptLights);
    // UniqueID 열이 없으면 LightId는 −1이다(UE INDEX_NONE).
    CHECK(scene.lights[0].lightId == -1 && scene.lights[1].lightId == -1);

    ParticleRows untagged;
    untagged.Add("Particles.LightRadius", PlumeTypes::Float);
    untagged.Begin(FourRows);
    untagged.Floats("Particles.LightRadius", 0, FilterRadii);
    untagged.Finish();
    REQUIRE(untagged.ready);
    REQUIRE(scene.layout.Build(scene.light, untagged.layout, FireContext(), GatherLabel));
    PlumeLightGatherInput input(scene.settings, scene.layout);
    input.particles = untagged.Buffer();
    REQUIRE(PlumeGatherLights(input, scene.lights));
    CHECK(scene.lights.Size() == static_cast<usize>(FourRows));
    // 위치 열이 없으면 sim 위치 0이다.
    CHECK(SameD(scene.lights[0].position, Vec3d::Zero()));
}

// 슬롯 값 우선순위: 열 > 매개변수 Value·Zero·Default > 슬롯 기본값. 명시 System.Missing binding은
// Default라 슬롯 기본값이다.
TEST(Plume_LightGatherParameterPriority) {
    GatherScene scene;
    REQUIRE(PlumeSetBindingName(scene.light.radiusBinding, "System.LightRadius",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(PlumeSetBindingName(scene.light.colorBinding, "System.Tint",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(PlumeSetBindingName(scene.light.specularScaleBinding, "System.Missing",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(PlumeSetBindingName(scene.light.lightExponentBinding, "User.Exponent",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    scene.light.useInverseSquaredFalloff = false;
    MakeParticles(scene.rows);
    REQUIRE(scene.Build());
    REQUIRE(scene.layout.ParameterBindings().Size() == 4);

    PlumeRendererParameterValue* radius = scene.Parameter(PlumeLightLayoutSlot::Radius);
    PlumeRendererParameterValue* color = scene.Parameter(PlumeLightLayoutSlot::Color);
    PlumeRendererParameterValue* exponent = scene.Parameter(PlumeLightLayoutSlot::Exponent);
    REQUIRE(radius != nullptr && color != nullptr && exponent != nullptr);
    radius->state = PlumeRendererParameterState::Value;
    radius->floats[0] = ParameterRadius;
    color->state = PlumeRendererParameterState::Zero;
    exponent->state = PlumeRendererParameterState::Zero;

    REQUIRE(scene.Gather());
    REQUIRE(scene.lights.Size() == static_cast<usize>(FourRows));
    const PlumeLightRecord& record = scene.lights[0];
    CHECK(record.radius == ParameterRadius * RadiusScale);
    CHECK(Same(record.color, ColorAdd));
    CHECK(record.exponent == 0.0f);
    CHECK(record.specularScale == SpecularScale);
    // 위치는 입자 열을 그대로 읽는다(입자 binding이라 매개변수 원소가 없다).
    CHECK(SameD(record.position, Vec3d(PositionX[0], PositionY[0], PositionZ[0])));

    // Default면 슬롯 기본값(색 흰색·반경 100·지수 defaultExponent)이다.
    radius->state = PlumeRendererParameterState::Default;
    color->state = PlumeRendererParameterState::Default;
    exponent->state = PlumeRendererParameterState::Default;
    REQUIRE(scene.Gather());
    CHECK(scene.lights[0].radius == UeDefaultRadius * RadiusScale);
    CHECK(Same(scene.lights[0].color, Vec3(1.0f, 1.0f, 1.0f) + ColorAdd));
    CHECK(scene.lights[0].exponent == DefaultExponent);
}

// 스칼라 열(지수·산란·Specular·Diffuse)이 있으면 입자 값을 읽는다(역제곱을 끄면 지수 열). 그
// 열 번호가 버퍼 밖이면 InvalidArgument, int 열(LightId)이 버퍼 밖이어도 InvalidArgument다.
TEST(Plume_LightGatherScalarColumns) {
    GatherScene scene;
    scene.light.useInverseSquaredFalloff = false;
    scene.rows.Add("Particles.LightRadius", PlumeTypes::Float);
    scene.rows.Add("Particles.LightExponent", PlumeTypes::Float);
    scene.rows.Add("Particles.LightVolumetricScattering", PlumeTypes::Float);
    scene.rows.Add("Particles.LightSpecularScale", PlumeTypes::Float);
    scene.rows.Add("Particles.LightDiffuseScale", PlumeTypes::Half);
    scene.rows.Add("Particles.UniqueID", PlumeTypes::Int);
    scene.rows.Begin(FourRows);
    const float ones[] = {1.0f, 1.0f, 1.0f, 1.0f};
    scene.rows.Floats("Particles.LightRadius", 0, ones);
    scene.rows.Floats("Particles.LightExponent", 0, Exponents);
    scene.rows.Floats("Particles.LightVolumetricScattering", 0, Scatterings);
    scene.rows.Floats("Particles.LightSpecularScale", 0, Speculars);
    scene.rows.Halves("Particles.LightDiffuseScale", 0, Diffuses);
    scene.rows.Ints("Particles.UniqueID", 0, UniqueIds);
    scene.rows.Finish();
    REQUIRE(scene.Build());
    REQUIRE(scene.Gather());
    REQUIRE(scene.lights.Size() == static_cast<usize>(FourRows));
    for (usize row = 0; row < scene.lights.Size(); ++row) {
        const PlumeLightRecord& record = scene.lights[row];
        CHECK(record.exponent == Exponents[row]);
        CHECK(record.volumetricScattering == Scatterings[row]);
        CHECK(record.specularScale == Speculars[row]);
        CHECK(record.diffuseScale == Diffuses[row]);
        CHECK(record.lightId == UniqueIds[row]);
    }

    // float 열이 하나뿐인 버퍼: 지수 열(float 1) 이후가 밖이다.
    ParticleRows floatOnly;
    floatOnly.Add("Particles.LightRadius", PlumeTypes::Float);
    floatOnly.Begin(OneRow);
    floatOnly.Finish();
    REQUIRE(floatOnly.ready);
    PlumeLightGatherInput input = scene.Input();
    input.particles = floatOnly.Buffer();
    auto gathered = PlumeGatherLights(input, scene.lights);
    REQUIRE(!gathered);
    CHECK(gathered.Error() == ErrorCode::InvalidArgument);

    // float·half 열은 충분하고 int 열이 없는 버퍼: LightId 열이 밖이다.
    ParticleRows noInts;
    for (const StringView name :
         {"Particles.LightRadius", "Particles.LightExponent", "Particles.LightVolumetricScattering",
          "Particles.LightSpecularScale"}) {
        noInts.Add(name, PlumeTypes::Float);
    }

    noInts.Add("Particles.LightDiffuseScale", PlumeTypes::Half);
    noInts.Begin(OneRow);
    noInts.Finish();
    REQUIRE(noInts.ready);
    input.particles = noInts.Buffer();
    gathered = PlumeGatherLights(input, scene.lights);
    REQUIRE(!gathered);
    CHECK(gathered.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.lights.IsEmpty());
}

// 렌더러 꺼짐·입자 버퍼 없음은 0개, 다른 layout의 버퍼(열 번호가 버퍼 밖)는 InvalidArgument,
// 할당 실패는 OutOfMemory이고 out은 빈다.
TEST(Plume_LightGatherEmptyAndErrors) {
    GatherScene scene;
    MakeParticles(scene.rows);
    REQUIRE(scene.Build());
    REQUIRE(scene.Gather());
    REQUIRE(!scene.lights.IsEmpty());

    PlumeLightGatherInput input = scene.Input();
    input.rendererEnabled = false;
    REQUIRE(PlumeGatherLights(input, scene.lights));
    CHECK(scene.lights.IsEmpty());
    input.rendererEnabled = true;
    input.particles = nullptr;
    REQUIRE(PlumeGatherLights(input, scene.lights));
    CHECK(scene.lights.IsEmpty());

    ParticleRows smaller;
    smaller.Add("Particles.Position", PlumeTypes::Position);
    smaller.Begin(OneRow);
    smaller.Finish();
    REQUIRE(smaller.ready);
    input.particles = smaller.Buffer();
    REQUIRE(scene.Gather());
    auto gathered = PlumeGatherLights(input, scene.lights);
    REQUIRE(!gathered);
    CHECK(gathered.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.lights.IsEmpty());

    test::NFailAllocator failing(plume_hand_test::TestAllocator());
    Array<PlumeLightRecord> failingLights(failing);
    failing.FailOnAttempt(1);
    gathered = PlumeGatherLights(scene.Input(), failingLights);
    failing.DisableFailure();
    REQUIRE(!gathered);
    CHECK(gathered.Error() == ErrorCode::OutOfMemory);
    CHECK(failingLights.IsEmpty());
}

// sim → world: 로컬 공간이면 소유자 transform, 월드 공간이면 tile × 크기 이동이다. 모으기 위치는
// 그 변환을 거친 double이다.
TEST(Plume_LightGatherSimToWorld) {
    const Transform owner(Quatd::Identity(), Vec3d(OwnerX, 0.0, 0.0), Vec3d::Splat(OwnerScale));
    const Vec3 tile(1.0f, 0.0f, -1.0f);
    const Transform local = PlumeLightSimToWorld(true, owner, tile);
    CHECK(SameD(local.translation, owner.translation) && SameD(local.scale, owner.scale));
    const Transform world = PlumeLightSimToWorld(false, owner, tile);
    const double size = static_cast<double>(PlumeLwcTileSize);
    CHECK(SameD(world.translation, Vec3d(size, 0.0, -size)));
    CHECK(SameD(world.scale, Vec3d::One()));

    GatherScene scene;
    MakeParticles(scene.rows);
    REQUIRE(scene.Build());
    PlumeLightGatherInput input = scene.Input();
    input.simToWorld = local;
    REQUIRE(PlumeGatherLights(input, scene.lights));
    REQUIRE(!scene.lights.IsEmpty());
    CHECK(SameD(scene.lights[0].position,
                Vec3d(OwnerX + OwnerScale * PositionX[0], OwnerScale * PositionY[0],
                      OwnerScale * PositionZ[0])));
    input.simToWorld = world;
    REQUIRE(PlumeGatherLights(input, scene.lights));
    CHECK(SameD(scene.lights[0].position,
                Vec3d(size + PositionX[0], PositionY[0], PositionZ[0] - size)));
}

// Emitter 모드: binding이 모두 매개변수이고 입자 열을 읽지 않는다. 이미터가 아무것도 쓰지 않으면
// (모두 Default) 흰색·반경 100 × 배율 광원 하나(lightId 0 — UE), enabled Zero·렌더러 꺼짐·입자
// 버퍼 없음은 0개다. 매개변수 Value가 슬롯 값이다.
TEST(Plume_LightGatherEmitterMode) {
    GatherScene scene;
    scene.light.sourceMode = PlumeRendererSourceMode::Emitter;
    MakeParticles(scene.rows);
    REQUIRE(scene.Build());
    REQUIRE(scene.layout.ParameterBindings().Size() == 9);
    REQUIRE(scene.Gather());
    REQUIRE(scene.lights.Size() == 1);
    CHECK(scene.lights[0].lightId == 0);
    CHECK(scene.lights[0].radius == UeDefaultRadius * RadiusScale);
    CHECK(Same(scene.lights[0].color, Vec3(1.0f, 1.0f, 1.0f) + ColorAdd));
    CHECK(SameD(scene.lights[0].position, Vec3d::Zero()));
    CHECK(scene.lights[0].specularScale == SpecularScale);

    PlumeRendererParameterValue* position = scene.Parameter(PlumeLightLayoutSlot::Position);
    PlumeRendererParameterValue* enabled = scene.Parameter(PlumeLightLayoutSlot::Enabled);
    REQUIRE(position != nullptr && enabled != nullptr);
    position->state = PlumeRendererParameterState::Value;
    position->floats[0] = PositionX[1];
    position->floats[1] = PositionY[1];
    position->floats[2] = PositionZ[1];
    REQUIRE(scene.Gather());
    REQUIRE(scene.lights.Size() == 1);
    CHECK(SameD(scene.lights[0].position, Vec3d(PositionX[1], PositionY[1], PositionZ[1])));

    enabled->state = PlumeRendererParameterState::Zero;
    REQUIRE(scene.Gather());
    CHECK(scene.lights.IsEmpty());
    enabled->state = PlumeRendererParameterState::Value;
    enabled->integer = TrueNotOne;
    REQUIRE(scene.Gather());
    CHECK(scene.lights.Size() == 1);

    PlumeLightGatherInput input = scene.Input();
    input.rendererEnabled = false;
    REQUIRE(PlumeGatherLights(input, scene.lights));
    CHECK(scene.lights.IsEmpty());
    input.rendererEnabled = true;
    input.particles = nullptr;
    REQUIRE(PlumeGatherLights(input, scene.lights));
    CHECK(scene.lights.IsEmpty());

    // 입자 열을 읽지 않으므로 열이 하나뿐인 버퍼도 오류가 아니다.
    ParticleRows smaller;
    smaller.Add("Particles.Age", PlumeTypes::Float);
    smaller.Begin(OneRow);
    smaller.Finish();
    REQUIRE(smaller.ready);
    input.particles = smaller.Buffer();
    REQUIRE(PlumeGatherLights(input, scene.lights));
    CHECK(scene.lights.Size() == 1);
}

} // namespace plume_light_gather_tests_file
