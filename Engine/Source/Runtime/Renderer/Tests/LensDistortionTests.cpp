#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/LensDistortion.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

// 렌즈 왜곡(Panini 투영)의 식과 켜는 조건 시험이다(Docs/Design/Renderer 51.7.5절 PP4c — UE
// PostProcess/LensDistortion.cpp).
using namespace rocks;

namespace lens_distortion_tests_file {

namespace {

constexpr IntVec2 Output(1920, 1080);
constexpr double Aspect = 1080.0 / 1920.0;

bool Near(double actual, double expected, double tolerance = 1.0e-9) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

render::ViewLensSettings Panini(float distance) noexcept {
    render::ViewLensSettings settings;
    settings.paniniDistance = distance;
    return settings;
}

render::LensDistortionPlan PlanOf(const render::ViewLensSettings& settings, double tangent) {
    return render::MakeLensDistortionPlan(settings, tangent, tangent * Aspect, Output);
}

render::ViewDesc PaniniView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = Output;
    desc.bufferSize = Output;
    desc.outputSize = Output;
    desc.lensSettings.paniniDistance = 1.0f;
    return desc;
}

bool ViewDistorts(const render::ViewDesc& desc) noexcept {
    auto view = render::MakeRenderView(desc);
    return view && render::MakeLensDistortionPlan(view.Value()).enabled;
}

} // namespace

// 거리 1은 원통의 정반대 쪽에서 비춘 투영이라 화각 φ가 2·tan(φ ÷ 2)로 간다. 거리 0은 원근 그대로다.
TEST(Renderer_LensDistortionProjection) {
    const double edge = 2.0 * (platform::PlatformMath::Sqrt(2.0) - 1.0);
    render::PaniniPoint projected = render::PaniniProject({1.0, 0.5}, 1.0, 0.0);
    CHECK(Near(projected.x, edge));
    // 세로는 원통에 비춘 높이(y ÷ √2) × 배율이고, 세로선을 펴면 y × 배율이다.
    const double scale = 2.0 / (1.0 + 1.0 / platform::PlatformMath::Sqrt(2.0));
    CHECK(Near(projected.y, scale * 0.5 / platform::PlatformMath::Sqrt(2.0)));
    projected = render::PaniniProject({1.0, 0.5}, 1.0, 1.0);
    CHECK(Near(projected.x, edge) && Near(projected.y, scale * 0.5));
    projected = render::PaniniProject({-0.75, 0.25}, 0.0, 1.0);
    CHECK(Near(projected.x, -0.75) && Near(projected.y, 0.3125));
    projected = render::PaniniProject({-0.75, 0.25}, 0.0, 0.0);
    CHECK(Near(projected.x, -0.75) && Near(projected.y, 0.25));
}

TEST(Renderer_LensDistortionRoundTrip) {
    constexpr double Values[] = {-2.0, -0.6, -0.001, 0.0, 0.02, 0.9, 1.7};
    constexpr double Settings[][2] = {{0.25, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {2.0, 0.5}};
    bool matches = true;
    for (const auto& setting : Settings) {
        for (const double x : Values) {
            for (const double y : Values) {
                const render::PaniniPoint back = render::PaniniUnproject(
                    render::PaniniProject({x, y}, setting[0], setting[1]), setting[0], setting[1]);
                matches = matches && Near(back.x, x, 1.0e-7) && Near(back.y, y, 1.0e-7);
            }
        }
    }

    CHECK(matches);

    const render::LensDistortionPlan plan = PlanOf(Panini(1.0f), 1.0);
    const render::PaniniPoint uv =
        render::UndistortScreenUv(plan, render::DistortScreenUv(plan, {0.2, 0.7}));
    CHECK(Near(uv.x, 0.2, 1.0e-7) && Near(uv.y, 0.7, 1.0e-7));
}

// 화면 좌우 끝을 맞추면 끝은 제자리이고 가운데가 커진다.
TEST(Renderer_LensDistortionPlan) {
    const double edge = 2.0 * (platform::PlatformMath::Sqrt(2.0) - 1.0);
    render::ViewLensSettings settings = Panini(1.0f);
    const render::LensDistortionPlan plan = PlanOf(settings, 1.0);
    CHECK(plan.enabled && plan.problem == nullptr);
    CHECK(Near(plan.screenScale, 1.0 / edge));
    CHECK(Near(plan.centerMagnification, 1.0 / edge, 1.0e-4));
    CHECK(Near(render::UndistortScreenUv(plan, {0.0, 0.5}).x, 0.0));
    CHECK(Near(render::UndistortScreenUv(plan, {1.0, 0.5}).x, 1.0));
    CHECK(render::UndistortScreenUv(plan, {0.75, 0.5}).x < 0.75);
    const render::PaniniPoint center = render::UndistortScreenUv(plan, {0.5, 0.5});
    CHECK(Near(center.x, 0.5) && Near(center.y, 0.5));
    // LUT는 출력 크기의 256 ÷ 3840이다.
    CHECK(plan.lutSize == IntVec2(128, 72));
    settings.distortionLutPercentage = 100.0f;
    CHECK(PlanOf(settings, 1.0).lutSize == Output);
}

// 끈 것은 이유가 없고, 켰지만 못 하는 것은 이유가 있다.
TEST(Renderer_LensDistortionPlanDisabled) {
    CHECK(!PlanOf(Panini(0.0f), 1.0).enabled && PlanOf(Panini(0.0f), 1.0).problem == nullptr);
    CHECK(!PlanOf(Panini(render::MinPaniniDistance), 1.0).enabled);
    CHECK(!render::MakeLensDistortionPlan(Panini(1.0f), 1.0, 1.0, IntVec2(0, 10)).enabled);

    // 가운데 확대는 1 ÷ (1 − tan²(φ ÷ 2))라 tan φ가 2√2면 2배다.
    CHECK(PlanOf(Panini(1.0f), 2.7).enabled);
    const render::LensDistortionPlan wide = PlanOf(Panini(1.0f), 3.0);
    CHECK(!wide.enabled && wide.problem != nullptr);
    const render::LensDistortionPlan broken = PlanOf(Panini(1.0f), -1.0);
    CHECK(!broken.enabled && broken.problem != nullptr);

    // 화면 끝을 맞추지 않으면 확대가 없어 하지 않는다.
    render::ViewLensSettings unfit = Panini(1.0f);
    unfit.paniniScreenFit = 0.0f;
    CHECK(!PlanOf(unfit, 1.0).enabled && PlanOf(unfit, 1.0).problem == nullptr);
}

TEST(Renderer_LensDistortionResolutionScale) {
    render::ViewLensSettings settings = Panini(1.0f);
    const auto scale = [&settings](double tangent) noexcept {
        return render::LensDistortionResolutionScale(settings, tangent, tangent * Aspect, Output);
    };
    CHECK(scale(1.0) == 1.0f);
    settings.distortionAffectsScreenPercentage = 1.0f;
    const double magnification = PlanOf(settings, 1.0).centerMagnification;
    CHECK(Near(scale(1.0), magnification, 1.0e-6));
    settings.distortionAffectsScreenPercentage = 0.5f;
    CHECK(Near(scale(1.0), 1.0 + (magnification - 1.0) * 0.5, 1.0e-6));
    // 하지 않는 왜곡은 해상도를 바꾸지 않는다.
    CHECK(scale(3.0) == 1.0f);
    settings.paniniDistance = 0.0f;
    CHECK(scale(1.0) == 1.0f);
}

// 이력을 쓴 프레임의 왜곡과 비교한다. LUT 크기만 다르면 같은 왜곡이다.
TEST(Renderer_SameLensDistortion) {
    const render::LensDistortionPlan off;
    const render::LensDistortionPlan plan = PlanOf(Panini(1.0f), 1.0);
    render::ViewLensSettings fine = Panini(1.0f);
    fine.distortionLutPercentage = 100.0f;
    CHECK(render::SameLensDistortion(off, PlanOf(Panini(0.0f), 1.0)));
    CHECK(render::SameLensDistortion(plan, PlanOf(fine, 1.0)));
    CHECK(!render::SameLensDistortion(plan, off) && !render::SameLensDistortion(off, plan));
    CHECK(!render::SameLensDistortion(plan, PlanOf(Panini(0.75f), 1.0)));
    CHECK(!render::SameLensDistortion(plan, PlanOf(Panini(1.0f), 1.5)));
    render::ViewLensSettings vertical = Panini(1.0f);
    vertical.paniniVerticalCompression = 0.5f;
    CHECK(!render::SameLensDistortion(plan, PlanOf(vertical, 1.0)));
    render::ViewLensSettings unfit = Panini(1.0f);
    unfit.paniniScreenFit = 0.9f;
    CHECK(!render::SameLensDistortion(plan, PlanOf(unfit, 1.0)));
}

// 톤 매핑 뒤에 곧은 좌표로 그리는 것이 하나라도 있으면 마지막에 왜곡한다.
TEST(Renderer_DistortsLensInUpscaler) {
    render::LensDistortionUses uses;
    CHECK(!render::DistortsLensInUpscaler(uses));
    uses.upscalerDistorts = true;
    CHECK(render::DistortsLensInUpscaler(uses));
    bool render::LensDistortionUses::* const straight[] = {
        &render::LensDistortionUses::selectionOutline, &render::LensDistortionUses::simpleElements,
        &render::LensDistortionUses::sceneVisualization,
        &render::LensDistortionUses::sceneMaterials};
    for (const auto member : straight) {
        render::LensDistortionUses drawn = uses;
        drawn.*member = true;
        CHECK(!render::DistortsLensInUpscaler(drawn));
    }

    uses.setting = false;
    CHECK(!render::DistortsLensInUpscaler(uses));
}

TEST(Renderer_LensDistortionViewConditions) {
    render::ViewDesc desc = PaniniView();
    CHECK(ViewDistorts(desc));
    desc.lensDistortion = false;
    CHECK(!ViewDistorts(desc));
    desc = PaniniView();
    desc.lensSettings.paniniDistance = 0.0f;
    CHECK(!ViewDistorts(desc));
    desc = PaniniView();
    auto unlit = render::MakeRenderView(desc);
    CHECK(unlit.IsOk());
    if (unlit) {
        unlit.Value().postProcessing = false;
        CHECK(!render::MakeLensDistortionPlan(unlit.Value()).enabled);
    }

    desc = PaniniView();
    desc.projection = render::ViewProjection::Orthographic;
    desc.orthoWidth = 1000.0;
    CHECK(render::MakeRenderView(desc).IsOk() && !ViewDistorts(desc));
}

} // namespace lens_distortion_tests_file
