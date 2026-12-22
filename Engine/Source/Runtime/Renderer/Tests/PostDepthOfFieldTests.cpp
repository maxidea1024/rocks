#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldRecombine.h>
#include <Renderer/PostDepthOfFieldScatter.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

// DOF의 켜는 조건·렌즈 모델·조리개 모델·pass 계획 시험이다(Docs/Design/Renderer 51.5절 PP2 — UE
// DiaphragmDOF.cpp·DiaphragmDOFUtils.cpp).
using namespace rocks;

namespace post_depth_of_field_tests_file {

namespace {

constexpr double SmallFov = math::Pi<double> / 6.0;

bool Near(double actual, double expected, double tolerance = 1.0e-4) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

// 초점 2 m, f/1, 화각 30도의 얕은 심도 view다.
render::ViewDesc ShallowView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = SmallFov;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(1920, 1080);
    desc.bufferSize = IntVec2(1920, 1080);
    desc.post.cameraFstop = 1.0f;
    desc.post.depthOfField.focalDistance = 200.0f;
    return desc;
}

render::RenderView MakeView(const render::ViewDesc& desc) noexcept {
    return render::MakeRenderView(desc).Value();
}

render::DepthOfFieldPlan PlanOf(const render::ViewDesc& desc) noexcept {
    const render::RenderView view = MakeView(desc);
    return render::PlanDepthOfField(view, render::MakeDepthOfFieldCocModel(view));
}

// 조리개 모양의 넓이(외접·내접·날 원에서)다. 날 하나가 덮는 각을 잘게 나눠 더한다.
double BokehArea(const render::DepthOfFieldBokehModel& model) noexcept {
    constexpr int32 Steps = 4096;
    const double half = math::Pi<double> / model.bladeCount;
    double sum = 0.0;
    for (int32 step = 0; step < Steps; ++step) {
        const double angle = -half + (step + 0.5) * (2.0 * half / Steps);
        double radius = model.radiusToIncircle / math::Cos(angle);
        if (model.shape == render::DepthOfFieldBokehShape::RoundedBlades) {
            const double offset = model.bladeCenterOffset;
            const double sine = offset * math::Sin(angle);
            radius = math::Sqrt(double{model.bladeRadius} * model.bladeRadius - sine * sine) -
                     offset * math::Cos(angle);
        }

        sum += 0.5 * radius * radius * (2.0 * half / Steps);
    }

    return sum * model.bladeCount;
}

} // namespace

// DOF는 show flag·품질·설정이 켜지고 초점 거리나 거리 흐림이 있는 원근 view만 그린다.
TEST(Renderer_PostDepthOfFieldEnableRules) {
    CHECK(render::DepthOfFieldEnabled(MakeView(ShallowView())));
    CHECK(!render::DepthOfFieldEnabled(MakeView([]() noexcept {
        render::ViewDesc desc = ShallowView();
        desc.post = render::PostSettings{};
        return desc;
    }())));

    render::ViewDesc blurOnly = ShallowView();
    blurOnly.post.depthOfField.focalDistance = 0.0f;
    CHECK(!render::DepthOfFieldEnabled(MakeView(blurOnly)));
    blurOnly.post.depthOfField.depthBlurRadius = 4.0f;
    CHECK(render::DepthOfFieldEnabled(MakeView(blurOnly)));

    void (*const mutations[])(render::ViewDesc&) = {
        [](render::ViewDesc& d) noexcept { d.depthOfField = false; },
        [](render::ViewDesc& d) noexcept { d.visualizeDepthOfField = true; },
        [](render::ViewDesc& d) noexcept { d.depthOfFieldSettings.quality = 0; },
        [](render::ViewDesc& d) noexcept { d.post.depthOfField.enabled = false; },
        [](render::ViewDesc& d) noexcept { d.viewMode = render::RenderViewMode::Unlit; },
        [](render::ViewDesc& d) noexcept {
            d.projection = render::ViewProjection::Orthographic;
            d.orthoWidth = 1000.0;
            d.orthoFarPlane = 5000.0;
        }};
    for (const auto mutate : mutations) {
        render::ViewDesc desc = ShallowView();
        mutate(desc);
        auto view = render::MakeRenderView(desc);
        REQUIRE(view.IsOk());
        CHECK(!render::DepthOfFieldEnabled(view.Value()));
    }
}

// CoC 모델은 얇은 렌즈 식이다: 무한 배경 반경 = f² ÷ (N × (d − f)) ÷ 2 ÷ 센서 폭(가로 UV).
TEST(Renderer_PostDepthOfFieldCocModelFollowsThinLens) {
    const render::RenderView view = MakeView(ShallowView());
    const render::DepthOfFieldCocModel model = render::MakeDepthOfFieldCocModel(view);
    const double sensorWidth = 2.4576;
    const double focalLength = 0.5 * sensorWidth / math::Tan(SmallFov * 0.5);
    const double infinity =
        focalLength * focalLength / (1.0 * (200.0 - focalLength)) * 0.5 / sensorWidth;
    CHECK(Near(model.focalLength, focalLength));
    CHECK(Near(model.sensorHeight, sensorWidth * 1080.0 / 1920.0));
    CHECK(Near(model.infinityRadius, infinity, 1.0e-6));
    CHECK(model.depthBlurRadius == 0.0f && model.depthBlurExponent == 0.0f);

    // 초점은 0, 가까우면 음수, 멀면 양수이고 설정 한도(폭의 0.025)로 자른다.
    CHECK(render::DepthOfFieldCocRadius(model, 200.0f, 960.0f) == 0.0f);
    CHECK(Near(render::DepthOfFieldCocRadius(model, 100.0f, 960.0f), -infinity * 960.0));
    CHECK(Near(render::DepthOfFieldCocRadius(model, 400.0f, 960.0f), infinity * 480.0));
    CHECK(Near(render::DepthOfFieldCocRadius(model, 50.0f, 960.0f), -0.025 * 960.0));
    CHECK(Near(render::DepthOfFieldMaxBackgroundRadius(model, 960.0f), infinity * 960.0));
    CHECK(Near(render::DepthOfFieldMinForegroundRadius(model, 10.0f, 960.0f), -0.025 * 960.0));

    // 조리개가 좁아지면 f-stop에 반비례하고, 조리개 0은 초점 흐림이 없다.
    render::ViewDesc desc = ShallowView();
    desc.post.cameraFstop = 4.0f;
    CHECK(Near(render::MakeDepthOfFieldCocModel(MakeView(desc)).infinityRadius, infinity * 0.25,
               1.0e-6));
    // 렌즈 통은 조리개보다 크다.
    CHECK(model.barrelRadius == 5.0f);
    desc = ShallowView();
    desc.post.depthOfField.barrelRadius = 0.0f;
    CHECK(Near(render::MakeDepthOfFieldCocModel(MakeView(desc)).barrelRadius,
               focalLength * 0.5 + 0.5));
}

// 거리 흐림은 절반 거리에서 반경의 반이고, 설정이 양수면 곱하고 음수면 바꾸고 0이면 끈다.
TEST(Renderer_PostDepthOfFieldDepthBlur) {
    render::ViewDesc desc = ShallowView();
    desc.post.depthOfField.focalDistance = 0.0f;
    desc.post.depthOfField.depthBlurAmount = 1.0f;
    desc.post.depthOfField.depthBlurRadius = 10.0f;
    render::DepthOfFieldCocModel model = render::MakeDepthOfFieldCocModel(MakeView(desc));
    CHECK(model.infinityRadius == 0.0f && model.minForegroundRadius == 0.0f);
    // 1920 폭에서 half 해상도 10픽셀 = 전체 20픽셀이고, 1 km에서 그 반이다.
    CHECK(Near(model.depthBlurRadius * 1920.0, 20.0));
    CHECK(Near(render::DepthOfFieldCocRadius(model, 100000.0f, 1920.0f), 10.0));

    desc.depthOfFieldSettings.depthBlurAmount = 2.0f;
    desc.depthOfFieldSettings.depthBlurScale = 0.5f;
    model = render::MakeDepthOfFieldCocModel(MakeView(desc));
    CHECK(Near(model.depthBlurExponent * 100000.0, 0.5));
    CHECK(Near(model.depthBlurRadius * 1920.0, 10.0));
    desc.depthOfFieldSettings.depthBlurAmount = -4.0f;
    desc.depthOfFieldSettings.depthBlurScale = -3.0f;
    model = render::MakeDepthOfFieldCocModel(MakeView(desc));
    CHECK(Near(model.depthBlurExponent * 100000.0, 0.25));
    CHECK(Near(model.depthBlurRadius * 1920.0, 6.0));
    desc.depthOfFieldSettings.depthBlurScale = 0.0f;
    model = render::MakeDepthOfFieldCocModel(MakeView(desc));
    CHECK(model.depthBlurRadius == 0.0f && model.depthBlurExponent == 0.0f);

    // 해상도 배율은 1920보다 넓은 출력에만 걸린다.
    desc.depthOfFieldSettings = render::ViewDepthOfFieldSettings{};
    desc.depthOfFieldSettings.depthBlurResolutionScale = 2.0f;
    model = render::MakeDepthOfFieldCocModel(MakeView(desc));
    CHECK(Near(model.depthBlurRadius * 1920.0, 20.0));
    desc.renderSize = IntVec2(3840, 2160);
    desc.bufferSize = IntVec2(3840, 2160);
    model = render::MakeDepthOfFieldCocModel(MakeView(desc));
    CHECK(Near(model.depthBlurRadius * 1920.0, 40.0));
}

// 초점이 맞은 배경(LED 벽)을 둔 view는 그 거리까지 흐림이 0이고, 멀어지면 원래 흐림으로 이어지며,
// 전경 흐림이 없다.
TEST(Renderer_PostDepthOfFieldInFocusDistance) {
    render::ViewDesc desc = ShallowView();
    const render::DepthOfFieldCocModel plain = render::MakeDepthOfFieldCocModel(MakeView(desc));
    CHECK(plain.inFocusRadius < 0.0f);
    desc.depthOfFieldInFocusDistance = 250.0f;
    const render::RenderView view = MakeView(desc);
    const render::DepthOfFieldCocModel model = render::MakeDepthOfFieldCocModel(view);
    CHECK(Near(model.inFocusRadius, model.infinityRadius * 0.2, 1.0e-6));
    const float inFocus = render::DepthOfFieldCocRadius(plain, 250.0f, 960.0f);
    const float depths[] = {20.0f, 150.0f, 200.0f, 225.0f, 248.0f};
    for (const float depth : depths) {
        CHECK(render::DepthOfFieldCocRadius(model, depth, 960.0f) == 0.0f);
    }

    // 경계에서는 원래 흐림의 1% 안쪽이 남고, 늘 늘어난다.
    const float atWall = render::DepthOfFieldCocRadius(model, 250.0f, 960.0f);
    CHECK(atWall > 0.0f && atWall < 0.01f * inFocus);
    float previous = atWall;
    for (float depth = 255.0f; depth < 600.0f; depth += 5.0f) {
        const float radius = render::DepthOfFieldCocRadius(model, depth, 960.0f);
        CHECK(radius > previous && radius <= render::DepthOfFieldCocRadius(plain, depth, 960.0f));
        previous = radius;
    }

    CHECK(Near(render::DepthOfFieldCocRadius(model, 400.0f, 960.0f),
               render::DepthOfFieldCocRadius(plain, 400.0f, 960.0f)));
    CHECK(
        Near(render::DepthOfFieldMaxBackgroundRadius(model, 960.0f), model.infinityRadius * 960.0));
    const render::DepthOfFieldPlan plan = render::PlanDepthOfField(view, model);
    CHECK(plan.enabled && plan.gatherBackground);
    CHECK(!plan.gatherForeground && !plan.scatterForeground && !plan.gatherHoleFilling);

    // 초점보다 가까운 벽은 배경을 그대로 둔다.
    desc.depthOfFieldInFocusDistance = 150.0f;
    const render::DepthOfFieldCocModel nearWall = render::MakeDepthOfFieldCocModel(MakeView(desc));
    CHECK(nearWall.inFocusRadius == 0.0f);
    CHECK(render::DepthOfFieldCocRadius(nearWall, 300.0f, 960.0f) ==
          render::DepthOfFieldCocRadius(plain, 300.0f, 960.0f));
    CHECK(render::DepthOfFieldCocRadius(nearWall, 100.0f, 960.0f) == 0.0f);

    desc.depthOfFieldInFocusDistance = -1.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc.depthOfFieldInFocusDistance = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
}

// 소용돌이 bokeh 값은 범위로 자르고, 제외 사각형의 모서리 반경은 짧은 반 크기의 비율이다.
TEST(Renderer_PostDepthOfFieldPetzvalModel) {
    render::PostDepthOfFieldSettings lens;
    CHECK(!render::MakeDepthOfFieldPetzvalModel(lens).Active());
    lens.petzvalBokeh = -20.0f;
    lens.petzvalBokehFalloff = 200.0f;
    lens.petzvalExclusionBoxExtents[0] = 0.5f;
    lens.petzvalExclusionBoxExtents[1] = 0.25f;
    lens.petzvalExclusionBoxRadius = 0.5f;
    const render::DepthOfFieldPetzvalModel model = render::MakeDepthOfFieldPetzvalModel(lens);
    CHECK(model.Active() && model.strength == -10.0f && model.falloff == 100.0f);
    CHECK(model.boxExtents[0] == 0.5f && model.boxExtents[1] == 0.25f);
    CHECK(model.boxRadius == 0.125f);

    render::ViewDesc desc = ShallowView();
    CHECK(!PlanOf(desc).scatterLens);
    desc.post.depthOfField.petzvalBokeh = 1.0f;
    CHECK(PlanOf(desc).petzval.Active() && PlanOf(desc).scatterLens);
    // 낮은 품질은 흩뿌리는 점에 걸지 않는다.
    desc.depthOfFieldSettings.gatherAccumulatorQuality = 0;
    CHECK(PlanOf(desc).petzval.Active() && !PlanOf(desc).scatterLens);
    desc.depthOfFieldSettings.gatherAccumulatorQuality = 1;
    desc.depthOfFieldSettings.scatterMaxSpriteRatio = 0.0f;
    CHECK(!PlanOf(desc).scatterLens);
}

// 렌즈 통 끝에서 본 조리개는 점이 가까울수록 좁고, 가림판은 기울기와 길이만큼 다가온다.
TEST(Renderer_PostDepthOfFieldVignetteModel) {
    render::ViewDesc desc = ShallowView();
    render::PostDepthOfFieldSettings& lens = desc.post.depthOfField;
    const auto make = [&desc]() noexcept {
        const render::DepthOfFieldCocModel model = render::MakeDepthOfFieldCocModel(MakeView(desc));
        return render::MakeDepthOfFieldVignetteModel(desc.post.depthOfField, model, 960.0f);
    };
    render::DepthOfFieldVignetteModel vignette = make();
    CHECK(!vignette.active && !PlanOf(desc).scatterLens);
    // 끈 값은 아무것도 가리지 않는다.
    CHECK(vignette.barrelRadius > 100.0f && vignette.flags[0].limit > 0.0f &&
          vignette.flags[0].direction[0] == 0.0f);

    lens.barrelLength = 20.0f;
    vignette = make();
    CHECK(vignette.active && PlanOf(desc).scatterLens);
    CHECK(vignette.barrelRadius == 5.0f && vignette.barrelLength == 20.0f);
    const render::DepthOfFieldCocModel model = render::MakeDepthOfFieldCocModel(MakeView(desc));
    const double aperture = model.focalLength * 0.5;
    const float depths[] = {100.0f, 200.0f, 1000.0f};
    for (const float depth : depths) {
        const double coc = double{model.infinityRadius} * 960.0 * (1.0 - 200.0 / depth);
        CHECK(Near(vignette.apertureBase + vignette.apertureSlope * coc,
                   aperture * (1.0 - 20.0 / depth)));
    }

    // 초점 면에 맺히는 화면 끝의 시선이다(초점이 멀면 화각과 같다).
    CHECK(Near(vignette.slope[0], math::Tan(SmallFov * 0.5) * (200.0 - model.focalLength) / 200.0));
    CHECK(Near(vignette.slope[1], vignette.slope[0] * 1080.0 / 1920.0));

    lens.barrelLength = 0.0f;
    lens.matteBoxFlags[1] = render::PostMatteBoxFlag{-30.0f, 90.0f, 4.0f};
    vignette = make();
    CHECK(vignette.active && Near(vignette.apertureBase, aperture));
    CHECK(vignette.apertureSlope == 0.0f);
    const double lean = math::Cos(math::Pi<double> / 6.0);
    const render::DepthOfFieldVignetteModel::Flag& flag = vignette.flags[1];
    CHECK(Near(flag.direction[0], 0.0) && Near(flag.direction[1], lean));
    CHECK(Near(flag.limit, 3.0 * lean) && Near(flag.rise, 4.0 * lean));
    CHECK(vignette.flags[0].direction[0] == 0.0f && vignette.flags[0].limit > 0.0f);
}

// 조리개 모양은 f-stop과 최소 f-stop이 정하고, 넓이는 늘 CoC 원과 같다.
TEST(Renderer_PostDepthOfFieldBokehKeepsTheArea) {
    render::PostDepthOfFieldSettings lens;
    lens.minFstop = 1.2f;
    CHECK(render::MakeDepthOfFieldBokehModel(lens, 1.2f) == render::DepthOfFieldBokehModel{});

    lens.minFstop = 0.0f;
    lens.bladeCount = 6;
    render::DepthOfFieldBokehModel model = render::MakeDepthOfFieldBokehModel(lens, 2.8f);
    CHECK(model.shape == render::DepthOfFieldBokehShape::StraightBlades);
    CHECK(model.bladeCount == 6 && model.radiusToCircumscribed > 1.0f);
    CHECK(model.radiusToIncircle < 1.0f && model.rotation == 0.0f);
    CHECK(Near(BokehArea(model), math::Pi<double>));

    lens.minFstop = 1.2f;
    const int32 bladeCounts[] = {4, 5, 9, 16};
    const float fstops[] = {1.3f, 2.8f, 16.0f};
    for (const int32 blades : bladeCounts) {
        for (const float fstop : fstops) {
            lens.bladeCount = blades;
            model = render::MakeDepthOfFieldBokehModel(lens, fstop);
            CHECK(model.shape == render::DepthOfFieldBokehShape::RoundedBlades);
            CHECK(model.radiusToCircumscribed >= 1.0f && model.radiusToIncircle <= 1.0f);
            CHECK(model.rotation > 0.0f);
            CHECK(Near(BokehArea(model), math::Pi<double>, 1.0e-3));
        }
    }

    // 날 수는 4–16으로 자른다.
    lens.bladeCount = 2;
    CHECK(render::MakeDepthOfFieldBokehModel(lens, 2.8f).bladeCount == 4);
    lens.bladeCount = 40;
    CHECK(render::MakeDepthOfFieldBokehModel(lens, 2.8f).bladeCount == 16);
}

// dilate 계획은 UE 반복과 같다(간격은 지금까지 넓힌 반경 + 1을 넘지 않는다).
TEST(Renderer_PostDepthOfFieldDilatePlan) {
    struct Case {
        float radius;
        int32 rings;
        render::DepthOfFieldDilatePlan expected;
    };

    const Case cases[] = {{1.0f, 5, {1, {1, 0, 0}, {1, 0, 0}}},
                          {12.0f, 5, {1, {2, 0, 0}, {1, 0, 0}}},
                          {24.0f, 5, {2, {3, 1, 0}, {1, 1, 0}}},
                          {48.0f, 5, {2, {3, 2, 0}, {1, 3, 0}}},
                          {100.0f, 3, {3, {3, 3, 1}, {1, 4, 1}}}};
    for (const Case& entry : cases) {
        const render::DepthOfFieldDilatePlan plan =
            render::PlanDepthOfFieldDilate(entry.radius, entry.rings);
        CHECK(plan.count == entry.expected.count);
        for (int32 pass = 0; pass < 3; ++pass) {
            CHECK(plan.radius[pass] == entry.expected.radius[pass]);
            CHECK(plan.multiplier[pass] == entry.expected.multiplier[pass]);
        }
    }
}

// pass 계획의 크기·기준 폭·갈래다.
TEST(Renderer_PostDepthOfFieldPlanSizesAndLayers) {
    const double infinity = [] {
        return double{render::MakeDepthOfFieldCocModel(MakeView(ShallowView())).infinityRadius};
    }();
    render::DepthOfFieldPlan plan = PlanOf(ShallowView());
    REQUIRE(plan.enabled);
    CHECK(plan.divisor == 2 && !plan.alpha);
    CHECK(plan.fullSize == IntVec2(1920, 1080));
    CHECK(plan.gatherSize == IntVec2(960, 540) && plan.preprocessSize == IntVec2(960, 540));
    CHECK(plan.EncodedToGather() == 1.0f);
    CHECK(!plan.temporal && !plan.temporalUpsampling);
    CHECK(plan.preprocessViewSize == IntVec2(1920, 1080));
    CHECK(plan.TileCount() == IntVec2(120, 68));
    CHECK(Near(plan.maxBackgroundRadius, infinity * 960.0));
    CHECK(Near(plan.maxForegroundRadius, 24.0));
    CHECK(plan.gatherForeground && plan.gatherBackground);
    CHECK(plan.scatterForeground && plan.scatterBackground);
    CHECK(plan.setupOutput == render::DepthOfFieldSetupOutput::FullAndHalf);
    // 고리 간격 24 ÷ 2 ÷ 5 = 2.4 → 밉 둘이고, 낮은 품질 누적은 하나 더다.
    CHECK(plan.mipCount == 2 && plan.ringCount == 5);
    CHECK(plan.ReducedSize() == IntVec2(960, 544));
    CHECK(plan.dilate.count == 2);

    render::ViewDesc desc = ShallowView();
    desc.depthOfFieldSettings.gatherAccumulatorQuality = 0;
    desc.depthOfFieldSettings.scatterMaxSpriteRatio = 0.0f;
    desc.depthOfFieldSettings.recombineQuality = 0;
    plan = PlanOf(desc);
    CHECK(plan.mipCount == 3);
    CHECK(!plan.scatterForeground && !plan.scatterBackground);
    CHECK(plan.setupOutput == render::DepthOfFieldSetupOutput::Half);
    desc.depthOfFieldSettings.gatherMaxMipCount = 1;
    CHECK(PlanOf(desc).mipCount == 1);

    desc = ShallowView();
    desc.depthOfFieldSettings.gatherResolutionDivisor = 1;
    plan = PlanOf(desc);
    CHECK(plan.gatherSize == IntVec2(1920, 1080) && plan.gatherBasis == 1920.0f);
    CHECK(plan.setupOutput == render::DepthOfFieldSetupOutput::Full);

    // 알파 view는 전체 해상도 setup을 쓰지 않는다. 홀수 크기는 올린다.
    desc = ShallowView();
    desc.post.propagateAlpha = true;
    desc.renderSize = IntVec2(1919, 1079);
    desc.bufferSize = IntVec2(1919, 1079);
    plan = PlanOf(desc);
    CHECK(plan.alpha && plan.setupOutput == render::DepthOfFieldSetupOutput::Half);
    CHECK(plan.gatherSize == IntVec2(960, 540));

    // 흐림이 작으면 pass가 없다: 최소 흐림 설정(전체 해상도 픽셀)보다 작은 조리개.
    desc = ShallowView();
    desc.post.cameraFstop = 10000.0f;
    CHECK(!PlanOf(desc).enabled);
    // 약한 흐림이 없는 품질은 gather가 보이는 반경 1부터 그린다.
    desc.post.cameraFstop = 60.0f;
    CHECK(PlanOf(desc).enabled && !PlanOf(desc).gatherBackground);
    desc.depthOfFieldSettings.recombineQuality = 0;
    desc.depthOfFieldSettings.maxForegroundRadius = 0.0f;
    CHECK(!PlanOf(desc).enabled);
}

// temporal AA view는 입력을 이력과 섞고, upsampling이면 출력 크기 기준으로 키운다. 크기를 바꾸지
// 않는 temporal AA view의 입력은 gather 크기 그대로다.
TEST(Renderer_PostDepthOfFieldPlanTemporal) {
    render::RenderView view = MakeView(ShallowView());
    const auto planOf = [&view]() noexcept {
        return render::PlanDepthOfField(view, render::MakeDepthOfFieldCocModel(view));
    };
    view.outputSize = IntVec2(2561, 1441);
    view.temporalAA = true;
    view.temporalUpsampling = true;
    render::DepthOfFieldPlan plan = planOf();
    CHECK(plan.temporal && plan.temporalUpsampling);
    CHECK(plan.preprocessViewSize == IntVec2(2561, 1441));
    CHECK(plan.preprocessSize == IntVec2(1281, 721) && plan.gatherSize == IntVec2(960, 540));
    CHECK(plan.encodedBasis == 1281.0f && plan.EncodedToGather() == 960.0f / 1281.0f);

    view.temporalUpsampling = false;
    plan = planOf();
    CHECK(plan.temporal && !plan.temporalUpsampling);
    CHECK(plan.preprocessViewSize == IntVec2(1920, 1080));
    CHECK(plan.preprocessSize == plan.gatherSize);

    // temporal AA가 꺼지면 upsampling 표시는 뜻이 없다.
    view.temporalAA = false;
    view.temporalUpsampling = true;
    plan = planOf();
    CHECK(!plan.temporal && !plan.temporalUpsampling && plan.preprocessSize == plan.gatherSize);
}

// 시간 필터 퍼뮤테이션 번호는 차원 순서(UPSAMPLE, QUALITY, ALPHA)와 같다.
TEST(Renderer_PostDepthOfFieldTemporalPermutation) {
    CHECK(render::DepthOfFieldTemporalPermutation(false, false, false) == 0u);
    CHECK(render::DepthOfFieldTemporalPermutation(true, false, false) == 1u);
    CHECK(render::DepthOfFieldTemporalPermutation(false, true, false) == 2u);
    CHECK(render::DepthOfFieldTemporalPermutation(false, false, true) == 4u);
    CHECK(render::DepthOfFieldTemporalPermutation(true, true, true) + 1u ==
          render::DepthOfFieldTemporalPermutationCount);
}

// gather 층과 품질 판은 설정이 정한다. 배경은 흩뿌리기가 가림을 비교할 때만 높은 품질이다.
TEST(Renderer_PostDepthOfFieldPlanGatherLayers) {
    using Kind = render::DepthOfFieldGatherKind;
    render::DepthOfFieldPlan plan = PlanOf(ShallowView());
    CHECK(plan.gatherHoleFilling && plan.gatherSlightOutOfFocus);
    CHECK(plan.foregroundKind == Kind::Foreground && plan.backgroundKind == Kind::Background);
    CHECK(plan.postfilter == render::DepthOfFieldPostfilter::Median);
    CHECK(plan.gatherBokeh && plan.scatterBokeh && plan.recombineBokeh);

    struct Rule {
        int32 accumulatorQuality;
        int32 backgroundCompositing;
        Kind foreground;
        Kind background;
    };

    const Rule rules[] = {{0, 2, Kind::ForegroundLow, Kind::Background},
                          {2, 2, Kind::Foreground, Kind::BackgroundCinematic},
                          {2, 1, Kind::Foreground, Kind::BackgroundLow},
                          {1, 0, Kind::Foreground, Kind::BackgroundLow}};
    for (const Rule& rule : rules) {
        render::ViewDesc desc = ShallowView();
        desc.depthOfFieldSettings.gatherAccumulatorQuality = rule.accumulatorQuality;
        desc.depthOfFieldSettings.scatterBackgroundCompositing = rule.backgroundCompositing;
        plan = PlanOf(desc);
        CHECK(plan.foregroundKind == rule.foreground && plan.backgroundKind == rule.background);
    }

    // recombine 품질 0은 약한 흐림과 구멍 메움이 없고, 전경이 없으면 메울 구멍도 없다.
    render::ViewDesc desc = ShallowView();
    desc.depthOfFieldSettings.recombineQuality = 0;
    desc.depthOfFieldSettings.gatherPostfilterMethod = 2;
    desc.depthOfFieldSettings.gatherBokeh = false;
    desc.depthOfFieldSettings.scatterBokeh = false;
    plan = PlanOf(desc);
    CHECK(!plan.gatherHoleFilling && !plan.gatherSlightOutOfFocus && !plan.recombineBokeh);
    CHECK(!plan.gatherBokeh && !plan.scatterBokeh);
    CHECK(plan.postfilter == render::DepthOfFieldPostfilter::Maximum);
    desc = ShallowView();
    desc.depthOfFieldSettings.maxForegroundRadius = 0.0f;
    desc.depthOfFieldSettings.gatherPostfilterMethod = 0;
    plan = PlanOf(desc);
    CHECK(!plan.gatherForeground && !plan.gatherHoleFilling && plan.gatherSlightOutOfFocus);
    CHECK(plan.gatherBackground && plan.gatherBokeh);
    CHECK(plan.postfilter == render::DepthOfFieldPostfilter::None);
}

// gather·postfilter 퍼뮤테이션 번호는 차원 순서와 같고, 구멍 메움 × 조리개 모양만 컴파일하지
// 않는다.
TEST(Renderer_PostDepthOfFieldGatherPermutation) {
    using Kind = render::DepthOfFieldGatherKind;
    CHECK(render::DepthOfFieldGatherPermutation(Kind::ForegroundLow, false, false) == 0u);
    CHECK(render::DepthOfFieldGatherPermutation(Kind::BackgroundCinematic, false, false) == 6u);
    CHECK(render::DepthOfFieldGatherPermutation(Kind::ForegroundLow, true, false) == 7u);
    CHECK(render::DepthOfFieldGatherPermutation(Kind::ForegroundLow, false, true) == 14u);
    CHECK(render::DepthOfFieldGatherPermutation(Kind::BackgroundCinematic, true, true) + 1u ==
          render::DepthOfFieldGatherPermutationCount);
    uint32 compiled = 0;
    for (uint32 index = 0; index < render::DepthOfFieldGatherPermutationCount; ++index) {
        compiled += render::DepthOfFieldGatherPermutationCompiled(index) ? 1u : 0u;
    }

    CHECK(compiled == 26u);
    const Kind holes = Kind::ForegroundHoleFilling;
    CHECK(render::DepthOfFieldGatherPermutationCompiled(
        render::DepthOfFieldGatherPermutation(holes, false, true)));
    CHECK(!render::DepthOfFieldGatherPermutationCompiled(
        render::DepthOfFieldGatherPermutation(holes, true, false)));
    CHECK(!render::DepthOfFieldGatherPermutationCompiled(
        render::DepthOfFieldGatherPermutation(holes, true, true)));
    CHECK(
        !render::DepthOfFieldGatherPermutationCompiled(render::DepthOfFieldGatherPermutationCount));
    CHECK(render::DepthOfFieldPostfilterPermutation(true, false) == 1u);
    CHECK(render::DepthOfFieldPostfilterPermutation(false, true) == 2u);
    CHECK(render::DepthOfFieldPostfilterPermutation(true, true) + 1u ==
          render::DepthOfFieldPostfilterPermutationCount);
}

// 흩뿌릴 목록은 비율로 정한 묶음 수를 instance 단위로 올려 잡고, 장치 한도를 넘으면 줄인다.
TEST(Renderer_PostDepthOfFieldScatterLayout) {
    constexpr uint64 Plenty = uint64{1} << 27;
    render::DepthOfFieldPlan plan = PlanOf(ShallowView());
    CHECK(plan.scatterForeground && plan.scatterBackground);
    CHECK(plan.preprocessSize == IntVec2(960, 540));
    render::DepthOfFieldScatterLayout expected;
    expected.foregroundGroups = 12939;
    expected.backgroundGroups = 12939;
    expected.backgroundBase = 12944;
    expected.elementCount = 1 + 2 * 12944 * render::DepthOfFieldScatterGroupStride;
    CHECK(render::MakeDepthOfFieldScatterLayout(plan, 0.1f, Plenty) == expected);
    // 딱 맞는 한도는 줄이지 않는다.
    CHECK(render::MakeDepthOfFieldScatterLayout(plan, 0.1f, expected.elementCount) == expected);
    CHECK(render::MakeDepthOfFieldScatterLayout(plan, 0.1f, expected.elementCount - 1)
              .backgroundGroups == 12928);

    // 비율이 아주 작아도 최소 묶음 수는 있다.
    const render::DepthOfFieldScatterLayout least =
        render::MakeDepthOfFieldScatterLayout(plan, 1.0e-6f, Plenty);
    CHECK(least.foregroundGroups == render::MinDepthOfFieldScatterGroups);
    CHECK(least.backgroundGroups == render::MinDepthOfFieldScatterGroups);
    CHECK(least.backgroundBase == 32 && least.elementCount == 321);

    // 줄인 목록도 instance 단위이고 한도를 넘지 않는다.
    const render::DepthOfFieldScatterLayout reduced =
        render::MakeDepthOfFieldScatterLayout(plan, 0.1f, 500);
    CHECK(reduced.foregroundGroups == 48 && reduced.backgroundGroups == 48);
    CHECK(reduced.backgroundBase == 48 && reduced.elementCount == 481);
    CHECK(render::MakeDepthOfFieldScatterLayout(plan, 0.1f, 160).foregroundGroups == 0);

    plan.scatterForeground = false;
    const render::DepthOfFieldScatterLayout background =
        render::MakeDepthOfFieldScatterLayout(plan, 0.1f, Plenty);
    CHECK(background.foregroundGroups == 0 && background.backgroundGroups == 12939);
    CHECK(background.backgroundBase == 0 && background.elementCount == 64721);
    plan.scatterBackground = false;
    CHECK(render::MakeDepthOfFieldScatterLayout(plan, 0.1f, Plenty) ==
          render::DepthOfFieldScatterLayout{});

    CHECK(render::DepthOfFieldScatterPermutation(true, false, false) == 1u);
    CHECK(render::DepthOfFieldScatterPermutation(false, true, false) == 2u);
    CHECK(render::DepthOfFieldScatterPermutation(false, false, true) == 4u);
    CHECK(render::DepthOfFieldScatterPermutation(true, true, true) + 1u ==
          render::DepthOfFieldScatterPermutationCount);
    // VS는 렌즈 효과만 가른다.
    CHECK(render::DepthOfFieldScatterVertexPermutation(6u) == 0u);
    CHECK(render::DepthOfFieldScatterVertexPermutation(7u) == 1u);
}

// 합치기 퍼뮤테이션 번호는 차원 순서(QUALITY, FOREGROUND, BACKGROUND, BOKEH, ALPHA)와 같고, 품질
// 0은 얹을 층이 있고 조리개 모양이 없는 것만 컴파일한다.
TEST(Renderer_PostDepthOfFieldRecombinePermutation) {
    CHECK(render::DepthOfFieldRecombinePermutation(2, false, false, false, false) == 2u);
    CHECK(render::DepthOfFieldRecombinePermutation(0, true, false, false, false) == 3u);
    CHECK(render::DepthOfFieldRecombinePermutation(0, false, true, false, false) == 6u);
    CHECK(render::DepthOfFieldRecombinePermutation(0, false, false, true, false) == 12u);
    CHECK(render::DepthOfFieldRecombinePermutation(0, false, false, false, true) == 24u);
    CHECK(render::DepthOfFieldRecombinePermutation(2, true, true, true, true) + 1u ==
          render::DepthOfFieldRecombinePermutationCount);
    uint32 compiled = 0;
    for (uint32 index = 0; index < render::DepthOfFieldRecombinePermutationCount; ++index) {
        compiled += render::DepthOfFieldRecombinePermutationCompiled(index) ? 1u : 0u;
    }

    CHECK(compiled == 38u);
    CHECK(!render::DepthOfFieldRecombinePermutationCompiled(
        render::DepthOfFieldRecombinePermutation(0, false, false, false, true)));
    CHECK(!render::DepthOfFieldRecombinePermutationCompiled(
        render::DepthOfFieldRecombinePermutation(0, true, true, true, false)));
    CHECK(render::DepthOfFieldRecombinePermutationCompiled(
        render::DepthOfFieldRecombinePermutation(1, false, false, true, false)));
    CHECK(!render::DepthOfFieldRecombinePermutationCompiled(
        render::DepthOfFieldRecombinePermutationCount));
}

// 합치기 상수: view 픽셀이 jitter를 뺀 층 texel로 가고, 렌즈 값은 gather 픽셀 단위다.
TEST(Renderer_PostDepthOfFieldRecombineConstants) {
    render::ViewDesc desc = ShallowView();
    desc.renderSize = IntVec2(107, 75);
    desc.bufferSize = IntVec2(120, 88);
    desc.post.depthOfField.squeezeFactor = 2.0f;
    const render::RenderView view = MakeView(desc);
    const render::DepthOfFieldCocModel model = render::MakeDepthOfFieldCocModel(view);
    const render::DepthOfFieldBokehModel bokeh =
        render::MakeDepthOfFieldBokehModel(view.post.depthOfField, view.post.cameraFstop);
    render::DepthOfFieldPlan plan = render::PlanDepthOfField(view, model);
    REQUIRE(plan.enabled && plan.gatherSize == IntVec2(54, 38));
    render::DepthOfFieldRecombineInputs inputs;
    inputs.viewRectMin = IntVec2(5, 3);
    inputs.bufferSize = desc.bufferSize;
    inputs.depthTransform = render::ComputeInvDeviceZToWorldZTransform(view.viewToClipNoJitter);
    inputs.jitter = Vec2(0.25f, -0.5f);
    inputs.frameIndex = 13;
    inputs.historyRejectionBoost = 0.5f;
    inputs.plan = &plan;
    inputs.model = &model;
    inputs.bokeh = &bokeh;
    render::DepthOfFieldRecombineConstants constants =
        render::ComputeDepthOfFieldRecombineConstants(inputs);
    CHECK(constants.recombineRect.x == 5 && constants.recombineRect.y == 3 &&
          constants.recombineRect.z == 107 && constants.recombineRect.w == 75);
    // 올림한 half 층도 픽셀 둘이 texel 하나다.
    CHECK(Near(constants.recombineMapping.x, 0.5) && Near(constants.recombineMapping.y, 0.5));
    // temporal이 아닌 계획은 jitter를 쓰지 않는다.
    CHECK(constants.recombineMapping.z == 0.0f && constants.recombineMapping.w == 0.0f);
    CHECK(constants.recombineLayer.x == 54.0f && constants.recombineLayer.y == 38.0f &&
          constants.recombineLayer.z == 5.0f && Near(constants.recombineLayer.w, 0.5));
    CHECK(Near(constants.recombineCoc.x,
               render::MaxDepthOfFieldRecombineRadius * plan.EncodedToGather()));
    CHECK(constants.recombineCoc.z == 2.0f && constants.recombineCoc.w == 0.5f);
    CHECK(Near(constants.recombineFocus.x, model.infinityRadius * plan.gatherBasis));
    CHECK(Near(constants.recombineFocus.y, model.minForegroundRadius * plan.gatherBasis));
    CHECK(Near(constants.recombineFocus.z, model.maxBackgroundRadius * plan.gatherBasis));
    CHECK(constants.recombineFocus.w == model.focusDistance);
    CHECK(constants.recombineOffset.x < 0.0f);
    plan.temporal = true;
    constants = render::ComputeDepthOfFieldRecombineConstants(inputs);
    CHECK(Near(constants.recombineMapping.z, -0.125) && Near(constants.recombineMapping.w, 0.25));

    // 얹을 것이 없는 계획은 pass를 넣지 않는다.
    CHECK(render::DepthOfFieldRecombines(plan));
    plan.recombineQuality = 0;
    CHECK(render::DepthOfFieldRecombines(plan));
    plan.gatherForeground = false;
    CHECK(render::DepthOfFieldRecombines(plan));
    plan.gatherBackground = false;
    CHECK(!render::DepthOfFieldRecombines(plan));
    plan.gatherForeground = true;
    plan.enabled = false;
    CHECK(!render::DepthOfFieldRecombines(plan));
}

// 머티리얼 노드 DepthOfFieldFunction이 읽는 View 상수다. 초점 값은 DOF를 꺼도 있고 흐림 반경은
// 0이 된다.
TEST(Renderer_PostDepthOfFieldViewConstants) {
    render::ViewDesc desc = ShallowView();
    render::PostDepthOfFieldSettings& lens = desc.post.depthOfField;
    lens.focalRegion = 30.0f;
    lens.nearTransitionRegion = 40.0f;
    lens.farTransitionRegion = 0.0f;
    lens.depthBlurAmount = 2.0f;
    lens.depthBlurRadius = 4.0f;
    const render::RenderView view = MakeView(desc);
    // 무한 배경 반경은 얇은 렌즈 모델의 half 해상도 값과 같다.
    const double infinity = render::MakeDepthOfFieldCocModel(view).infinityRadius * 960.0;
    const render::CircleDepthOfField circle = render::MakeCircleDepthOfField(view);
    CHECK(circle.radius > 0.0f && Near(circle.radius, infinity));
    CHECK(circle.blurExponent == 1.0f / 200000.0f);
    CHECK(Near(circle.blurRadius, 4.0));
    render::ViewConstants constants;
    render::FillViewConstants(view, view, 0, constants);
    CHECK(constants.depthOfFieldFocalDistance == 200.0f);
    CHECK(platform::BitCast<float>(constants.depthOfFieldFocalRegionBits) == 30.0f);
    CHECK(platform::BitCast<float>(constants.depthOfFieldNearTransitionBits) == 40.0f);
    CHECK(constants.indirectLightingColorScale.w == render::MinDepthOfFieldTransition);
    CHECK(constants.precomputedIndirectLightingColorScale.w == circle.radius);
    CHECK(constants.precomputedIndirectSpecularColorScale.w == circle.blurExponent);
    CHECK(constants.lightGridZParams.w == circle.blurRadius);

    void (*const disabled[])(render::ViewDesc&) = {
        [](render::ViewDesc& d) noexcept { d.depthOfField = false; },
        [](render::ViewDesc& d) noexcept { d.depthOfFieldSettings.quality = 0; },
        [](render::ViewDesc& d) noexcept { d.post.depthOfField.enabled = false; }};
    for (const auto disable : disabled) {
        render::ViewDesc off = desc;
        disable(off);
        const render::RenderView offView = MakeView(off);
        CHECK(render::MakeCircleDepthOfField(offView).radius == 0.0f);
        render::FillViewConstants(offView, offView, 0, constants);
        CHECK(constants.depthOfFieldFocalDistance == 200.0f);
        CHECK(constants.precomputedIndirectLightingColorScale.w == 0.0f);
        CHECK(constants.precomputedIndirectSpecularColorScale.w == 1.0f);
        CHECK(constants.lightGridZParams.w == 0.0f);
    }

    // 초점 거리가 0이면 원 값이 없다.
    render::ViewDesc unfocused = desc;
    unfocused.post.depthOfField.focalDistance = 0.0f;
    CHECK(render::MakeCircleDepthOfField(MakeView(unfocused)).radius == 0.0f);

    desc.translucencyAutoBeforeDepthOfField = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc.translucencyAutoBeforeDepthOfField = -1.0f;
    CHECK(render::ValidateViewDesc(desc) == nullptr);
}

// 설정·렌즈 값의 범위 검사다.
TEST(Renderer_PostDepthOfFieldValidation) {
    const render::PostDepthOfFieldSettings lens;
    CHECK(render::ValidateDepthOfFieldSettings({}, lens) == nullptr);
    const float infinite = NumericLimits<float>::Max() * 2.0f;
    using Settings = render::ViewDepthOfFieldSettings;
    void (*const badSettings[])(Settings&) = {
        [](Settings& s) noexcept { s.quality = 5; },
        [](Settings& s) noexcept { s.gatherResolutionDivisor = 0; },
        [](Settings& s) noexcept { s.gatherResolutionDivisor = 3; },
        [](Settings& s) noexcept { s.gatherRingCount = 2; },
        [](Settings& s) noexcept { s.gatherMaxMipCount = 5; },
        [](Settings& s) noexcept { s.scatterMinCocRadius = 2.0f; },
        [](Settings& s) noexcept { s.scatterMaxSpriteRatio = 1.5f; },
        [](Settings& s) noexcept { s.recombineQuality = -1; },
        [](Settings& s) noexcept { s.temporalAAQuality = 2; },
        [](Settings& s) noexcept { s.maxBackgroundRadius = -0.1f; }};
    for (const auto mutate : badSettings) {
        Settings settings;
        mutate(settings);
        CHECK(render::ValidateDepthOfFieldSettings(settings, lens) != nullptr);
        render::ViewDesc desc = ShallowView();
        desc.depthOfFieldSettings = settings;
        CHECK(render::ValidateViewDesc(desc) != nullptr);
    }

    render::PostDepthOfFieldSettings bad = lens;
    bad.sensorWidth = 0.0f;
    CHECK(render::ValidateDepthOfFieldSettings({}, bad) != nullptr);
    bad = lens;
    bad.focalDistance = infinite;
    CHECK(render::ValidateDepthOfFieldSettings({}, bad) != nullptr);
    bad = lens;
    bad.petzvalExclusionBoxExtents[1] = infinite;
    CHECK(render::ValidateDepthOfFieldSettings({}, bad) != nullptr);
    bad = lens;
    bad.matteBoxFlags[2].roll = infinite;
    CHECK(render::ValidateDepthOfFieldSettings({}, bad) != nullptr);
    bad = lens;
    bad.aspectRatioScalar = -1.0f;
    CHECK(render::ValidateDepthOfFieldSettings({}, bad) != nullptr);
}

} // namespace post_depth_of_field_tests_file
