#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/TemporalAA.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// RS6d TAA CPU 몫 시험이다(Docs/Design/Renderer 29.9절 — UE SceneVisibility.cpp jitter·
// IsLargeCameraMovement·자동 mip bias, SceneView.cpp ClipToPrevClip). 기대값은 UE 식에서 손으로
// (Gaussian 매핑은 독립 계산으로) 구한다.
using namespace rocks;

namespace temporal_aa_tests_file {

namespace {

constexpr double Tolerance = 1.0e-9;
constexpr render::RenderSceneId TemporalScene{5, 1, 0};

bool Near(double actual, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

render::ViewDesc TemporalView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(1920, 1080);
    desc.bufferSize = IntVec2(1920, 1080);
    desc.realtimeUpdate = true;
    desc.post.antiAliasing = render::AntiAliasingMethod::TemporalAA;
    return desc;
}

render::RenderView MakeView(const render::ViewDesc& desc) noexcept {
    auto made = render::MakeRenderView(desc);
    return made ? made.Value() : render::RenderView{};
}

// translated world 점의 clip을 w로 나눈 NDC다.
Vec3d Project(const Mat4d& translatedWorldToClip, const Vec3d& translated) noexcept {
    const Vec4d clip = translatedWorldToClip.TransformVector4(
        Vec4d(translated.x, translated.y, translated.z, 1.0));
    return Vec3d(clip.x / clip.w, clip.y / clip.w, clip.z / clip.w);
}

} // namespace

// 표본 수: upsampling이면 round(8 × max(1, 1 ÷ f²)), 아니면 8. 번호: 다음 ≥ 수 또는 reset이면 0.
TEST(Renderer_TemporalSampleCountAndIndex) {
    CHECK(render::TemporalSampleCount(true, 1.0) == 8);
    CHECK(render::TemporalSampleCount(true, 0.5) == 32);
    // 8 ÷ 0.49 = 16.33 → 16.
    CHECK(render::TemporalSampleCount(true, 0.7) == 16);
    CHECK(render::TemporalSampleCount(true, 1.5) == 8);
    CHECK(render::TemporalSampleCount(false, 0.5) == 8);

    CHECK(render::NextTemporalSampleIndex(3, 8, false) == 4);
    CHECK(render::NextTemporalSampleIndex(7, 8, false) == 0);
    CHECK(render::NextTemporalSampleIndex(3, 8, true) == 0);
    // 수가 줄면(표본 32 → 8) 넘친 번호는 0으로 돌아간다.
    CHECK(render::NextTemporalSampleIndex(20, 8, false) == 0);
}

// jitter: upsampling은 Halton − 0.5(번호 0 → (0.5, 1/3) − 0.5), Main 원근은 Gaussian, 직교는 0.
TEST(Renderer_TemporalJitterSequence) {
    const Vec2d first = render::TemporalJitterPixels(0, true, true);
    CHECK(Near(first.x, 0.0) && Near(first.y, 1.0 / 3.0 - 0.5));
    const Vec2d second = render::TemporalJitterPixels(1, true, false);
    CHECK(Near(second.x, -0.25) && Near(second.y, 2.0 / 3.0 - 0.5));

    const Vec2d gaussian0 = render::TemporalJitterPixels(0, false, true);
    CHECK(Near(gaussian0.x, -0.16397230804391397) && Near(gaussian0.y, 0.28400836856639405));
    const Vec2d gaussian1 = render::TemporalJitterPixels(1, false, true);
    CHECK(Near(gaussian1.x, -0.20800063814660266) && Near(gaussian1.y, -0.36026767327666454));
    const Vec2d ortho = render::TemporalJitterPixels(1, false, false);
    CHECK(ortho.x == 0.0 && ortho.y == 0.0);
}

// 투영 jitter: 원근은 [2][0]·[2][1], 직교는 [3][0]·[3][1]에 (2 jx ÷ 폭, −2 jy ÷ 높이). 투영한 점의
// NDC가 그만큼 옮겨지고 NoJitter 행렬은 그대로다.
TEST(Renderer_TemporalProjectionJitter) {
    render::RenderView view = MakeView(TemporalView());
    const Mat4d unjittered = view.viewToClip;
    REQUIRE(render::ApplyTemporalJitter(view, Vec2d(0.5, 0.25), 3, 8));
    CHECK(Near(view.viewToClip.At(2, 0) - unjittered.At(2, 0), 1.0 / 1920.0));
    CHECK(Near(view.viewToClip.At(2, 1) - unjittered.At(2, 1), -0.5 / 1080.0));
    CHECK(view.viewToClipNoJitter.At(2, 0) == unjittered.At(2, 0));
    CHECK(view.temporalSampleIndex == 3 && view.temporalSampleCount == 8);
    CHECK(view.temporalJitter.x == 0.5f && view.temporalJitter.y == 0.25f);

    // 점 하나: jitter 든 NDC = jitter 없는 NDC + (2 × 0.5 ÷ 1920, −2 × 0.25 ÷ 1080).
    const Vec3d point(30.0, -20.0, 400.0);
    const Vec3d plain = Project(view.translatedWorldToClipNoJitter, point);
    const Vec3d shifted = Project(view.translatedWorldToClip, point);
    CHECK(Near(shifted.x - plain.x, 1.0 / 1920.0, 1.0e-6));
    CHECK(Near(shifted.y - plain.y, -0.5 / 1080.0, 1.0e-6));
    CHECK(Near(shifted.z, plain.z, 1.0e-12));
    // 역행렬도 jitter를 따른다.
    const Mat4d round = view.viewToClip * view.clipToView;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            CHECK(Near(round.At(row, column), row == column ? 1.0 : 0.0, 1.0e-9));
        }
    }

    render::ViewDesc orthoDesc = TemporalView();
    orthoDesc.projection = render::ViewProjection::Orthographic;
    orthoDesc.orthoWidth = 1000.0;
    orthoDesc.orthoFarPlane = 5000.0;
    orthoDesc.renderSize = IntVec2(100, 100);
    orthoDesc.bufferSize = IntVec2(100, 100);
    render::RenderView ortho = MakeView(orthoDesc);
    const Mat4d orthoPlain = ortho.viewToClip;
    REQUIRE(render::ApplyTemporalJitter(ortho, Vec2d(-0.5, 0.5), 0, 8));
    CHECK(Near(ortho.viewToClip.At(3, 0) - orthoPlain.At(3, 0), -0.01));
    CHECK(Near(ortho.viewToClip.At(3, 1) - orthoPlain.At(3, 1), -0.01));
    CHECK(ortho.viewToClip.At(2, 0) == orthoPlain.At(2, 0));
}

// 재투영 행렬: 같은 view면 항등, 카메라가 움직이면 현재 clip의 점이 이전 clip의 같은 world 점으로
// 간다(jitter와 무관).
TEST(Renderer_TemporalClipToPrevClip) {
    render::ViewDesc desc = TemporalView();
    desc.cameraLocation = Vec3d(1000.0, -200.0, 50.0);
    render::RenderView previous = MakeView(desc);
    const Mat4d identity = render::ComputeClipToPrevClip(previous, previous);
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            CHECK(Near(identity.At(row, column), row == column ? 1.0 : 0.0, 1.0e-9));
        }
    }

    desc.cameraLocation = Vec3d(1040.0, -180.0, 55.0);
    desc.cameraRotation = Rotator<double>(2.0, 5.0, 0.0);
    render::RenderView current = MakeView(desc);
    REQUIRE(render::ApplyTemporalJitter(current, Vec2d(0.3, -0.2), 1, 8));
    const Mat4d clipToPrevClip = render::ComputeClipToPrevClip(current, previous);

    const Vec3d world(1600.0, 40.0, 120.0);
    const Vec3d now = world - current.cameraLocation;
    const Vec4d currentClip =
        current.translatedWorldToClipNoJitter.TransformVector4(Vec4d(now.x, now.y, now.z, 1.0));
    const Vec4d mapped = clipToPrevClip.TransformVector4(currentClip);
    const Vec3d expected =
        Project(previous.translatedWorldToClipNoJitter, world - previous.cameraLocation);
    CHECK(Near(mapped.x / mapped.w, expected.x, 1.0e-9));
    CHECK(Near(mapped.y / mapped.w, expected.y, 1.0e-9));
    CHECK(Near(mapped.z / mapped.w, expected.z, 1.0e-9));
}

// 큰 카메라 이동: 회전 75° 넘음 또는 이동 10000 cm 넘음.
TEST(Renderer_TemporalLargeCameraMovement) {
    render::ViewDesc desc = TemporalView();
    const render::RenderView start = MakeView(desc);
    desc.cameraRotation = Rotator<double>(0.0, 70.0, 0.0);
    CHECK(!render::IsLargeCameraMovement(MakeView(desc), start));
    desc.cameraRotation = Rotator<double>(0.0, 80.0, 0.0);
    CHECK(render::IsLargeCameraMovement(MakeView(desc), start));
    desc.cameraRotation = Rotator<double>(0.0, 0.0, 0.0);
    desc.cameraLocation = Vec3d(9999.0, 0.0, 0.0);
    CHECK(!render::IsLargeCameraMovement(MakeView(desc), start));
    desc.cameraLocation = Vec3d(0.0, 0.0, 10001.0);
    CHECK(render::IsLargeCameraMovement(MakeView(desc), start));
}

// Main + 가중: 합 1, jitter 0이면 옆 넷이 같고 가운데가 e^2.29배, jitter 쪽 표본이 무겁다.
TEST(Renderer_TemporalPlusWeights) {
    double weights[render::TemporalPlusSampleCount];
    render::TemporalPlusWeights(Vec2d(0.0, 0.0), weights);
    double sum = 0.0;
    for (const double weight : weights) {
        sum += weight;
    }

    CHECK(Near(sum, 1.0));
    // 손 계산: 옆 e^−2.29, 가운데 1 → 가운데 = 1 ÷ (1 + 4 e^−2.29).
    const double side = platform::PlatformMath::Exp(-2.29);
    CHECK(Near(weights[2], 1.0 / (1.0 + 4.0 * side)));
    CHECK(Near(weights[0], weights[1]) && Near(weights[1], weights[3]) &&
          Near(weights[3], weights[4]));
    // jitter (0.25, −0.25): 오른쪽(1, 0)이 왼쪽보다, 위(0, −1)가 아래보다 무겁다. 9개 정규화와
    // 무관하게 + 다섯 비율은 exp 차이 그대로다.
    render::TemporalPlusWeights(Vec2d(0.25, -0.25), weights);
    CHECK(weights[3] > weights[1] && weights[0] > weights[4]);
    CHECK(Near(weights[3] / weights[1], platform::PlatformMath::Exp(-2.29 * (0.5625 - 1.5625))));
}

// 자동 mip bias: −max(−log₂ f, 0) − 0.3, 최소 −2, 8/1024 단계 올림.
TEST(Renderer_TemporalMaterialMipBias) {
    // −1.3 → ceil(−166.4) = −166 단계.
    CHECK(Near(render::TemporalMaterialMipBias(0.5), -166.0 / 128.0));
    // −0.3 → −38 단계(확대도 offset만).
    CHECK(Near(render::TemporalMaterialMipBias(1.0), -38.0 / 128.0));
    CHECK(Near(render::TemporalMaterialMipBias(2.0), -38.0 / 128.0));
    // −3.62 → 최소 −2.
    CHECK(Near(render::TemporalMaterialMipBias(0.1), -2.0));
}

// 렌더러: TAA view는 jitter·번호를 프레임마다 잇고, cut이면 0으로 돌아가고, View 상수에
// TemporalAAParams·NoJitter 행렬·mip bias가 들어간다. TAA가 아니면 jitter가 없다.
TEST(Renderer_TemporalJitterAcrossFrames) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});

    render::ViewDesc desc = TemporalView();
    desc.outputSize = IntVec2(3840, 2160);
    render::RendererFramePacket packet;
    packet.scene = TemporalScene;
    packet.views = Span<const render::ViewDesc>(&desc, 1);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 1);
    const render::RenderView& first = renderer.Views()[0].view;
    CHECK(first.temporalAA && first.temporalUpsampling);
    // 50% → 표본 32, 처음은 0번(jitter (0, −1/6)).
    CHECK(first.temporalSampleIndex == 0 && first.temporalSampleCount == 32);
    CHECK(Near(first.temporalJitter.y, -1.0 / 6.0, 1.0e-6));
    const render::ViewConstants& firstConstants = renderer.Views()[0].constants;
    CHECK(firstConstants.temporalAaParams.x == 0.0f && firstConstants.temporalAaParams.y == 32.0f);
    // 비율과 그 역수다(UE ResolutionFractionAndInv).
    CHECK(firstConstants.resolutionFraction.x == 0.5f);
    CHECK(firstConstants.resolutionFraction.y == 2.0f);
    CHECK(Near(firstConstants.materialTextureMipBias, -166.0 / 128.0, 1.0e-6));
    bool jitteredDiffers = false;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            jitteredDiffers =
                jitteredDiffers || firstConstants.translatedWorldToClip.m[row][column] !=
                                       firstConstants.translatedWorldToClipNoJitter.m[row][column];
        }
    }

    CHECK(jitteredDiffers);

    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.Views()[0].view.temporalSampleIndex == 1);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.Views()[0].view.temporalSampleIndex == 2);
    desc.cut = true;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.Views()[0].historyReset && renderer.Views()[0].view.temporalSampleIndex == 0);
    desc.cut = false;

    // 큰 회전은 reset이다.
    desc.cameraRotation = Rotator<double>(0.0, 90.0, 0.0);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.Views()[0].historyReset);

    // upsampling 거짓(Main — RS6d2): 표본 8, Gaussian jitter(TemporalJitterPixels와 같음), mip
    // bias 0이고 번호는 이어진다.
    desc.post.temporalUpsampling = false;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::RenderView& main = renderer.Views()[0].view;
    CHECK(main.temporalAA && !main.temporalUpsampling && main.temporalSampleCount == 8);
    // 직전(큰 회전 — reset) 0번에서 이어 1번이다.
    CHECK(main.temporalSampleIndex == 1);
    const Vec2d gaussian = render::TemporalJitterPixels(main.temporalSampleIndex, false, true);
    CHECK(Near(main.temporalJitter.x, gaussian.x, 1.0e-6) &&
          Near(main.temporalJitter.y, gaussian.y, 1.0e-6));
    CHECK(renderer.Views()[0].constants.materialTextureMipBias == 0.0f);
    desc.post.temporalUpsampling = true;

    desc.post.antiAliasing = render::AntiAliasingMethod::Fxaa;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::RenderView& plain = renderer.Views()[0].view;
    CHECK(!plain.temporalAA && plain.temporalSampleCount == 1);
    CHECK(plain.viewToClip.At(2, 0) == plain.viewToClipNoJitter.At(2, 0));
    CHECK(renderer.Views()[0].constants.materialTextureMipBias == 0.0f);
}

} // namespace temporal_aa_tests_file
