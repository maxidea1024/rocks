#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/AmbientOcclusion.h>
#include <Renderer/GroundTruthOcclusion.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <TestSupport/Test.h>

// RS7c3a·RS7c3b Deferred GTAO 계획·상수·CPU 참조 시험이다(Docs/Design/Renderer 30.4절 — UE
// GetGTAOShaderParameters·GTAOCombinedCS·GTAOSpatialFilterCS·GTAOTemporalFilterCS·GTAOUpsamplePS).
// 기대값은 UE 식을 double로 따로 세우거나(무작위·rsqrtFast·acosFast만 float bit 식) 손으로
// 계산한다.
using namespace rocks;

namespace ground_truth_occlusion_tests_file {

namespace {

// 합성 장면의 근평면(cm — reversed-Z 무한 원근: device Z = near ÷ 깊이)·크기·HZB mip 0 크기다.
constexpr double NearPlane = 10.0;
constexpr int32 SceneSide = 16;
constexpr int32 HzbSide = 8;
constexpr int32 HzbLevels = 3;
constexpr usize SceneTexels = static_cast<usize>(SceneSide) * SceneSide;
// 좁은 FOV(1 ÷ tan(반 FOV) 8 — 500cm에서 픽셀 약 7.8cm)라 falloff 200cm 안의 단차가 여러 픽셀을
// 덮는다.
constexpr double SceneInvTanHalfFov = 8.0;

bool Near(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

// reversed-Z 무한 원근(UE FReversedZPerspectiveMatrix — M22 0, M23 1, M32 near, M33 0)이다.
Mat4d ReversedPerspective(double invTanHalfFov) noexcept {
    Mat4d matrix;
    for (int32 row = 0; row < 4; ++row) {
        for (int32 column = 0; column < 4; ++column) {
            matrix.At(row, column) = 0.0;
        }
    }

    matrix.At(0, 0) = invTanHalfFov;
    matrix.At(1, 1) = invTanHalfFov;
    matrix.At(2, 3) = 1.0;
    matrix.At(3, 2) = NearPlane;
    return matrix;
}

render::AmbientOcclusionViewInputs ViewInputs(IntVec2 rectMin, IntVec2 renderSize) noexcept {
    render::AmbientOcclusionViewInputs view;
    view.viewRectMin = rectMin;
    view.renderSize = renderSize;
    view.unscaledSize = renderSize;
    view.invTanHalfFov = SceneInvTanHalfFov;
    view.viewToClip = ReversedPerspective(SceneInvTanHalfFov);
    view.hzbSize = IntVec2(HzbSide, HzbSide);
    return view;
}

render::GtaoParameters SceneParameters(uint32 frame = 0) noexcept {
    const render::PostSettings post;
    return render::ComputeGtaoParameters(post,
                                         ViewInputs(IntVec2(0, 0), IntVec2(SceneSide, SceneSide)),
                                         2, IntVec2(SceneSide, SceneSide), frame);
}

// 깊이·HZB(furthest — reversed-Z라 2×2 최소 device Z)가 있는 합성 장면이다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : depth(allocator), hzb0(allocator), hzb1(allocator), hzb2(allocator) {
    }

    // 깊이 버퍼(width × SceneSide)와 장면 사각형 min x(사각형은 SceneSide × SceneSide)다.
    Array<float> depth;
    int32 width = SceneSide;
    int32 rectMinX = 0;
    Array<float> hzb0;
    Array<float> hzb1;
    Array<float> hzb2;
    render::AmbientOcclusionImage hzbImages[HzbLevels];
    render::AmbientOcclusionReferenceInputs inputs;
};

// 2×2 최소 축소다(source는 stride 폭 행, offsetX 열부터 sourceSide × sourceSide).
void Downsample(const Array<float>& source, int32 sourceSide, int32 stride, int32 offsetX,
                Array<float>& target) noexcept {
    const int32 side = sourceSide / 2;
    for (int32 y = 0; y < side; ++y) {
        for (int32 x = 0; x < side; ++x) {
            const auto at = [&](int32 dx, int32 dy) noexcept {
                return source[static_cast<usize>(2 * y + dy) * stride + offsetX + (2 * x + dx)];
            };
            const float a = math::Min(at(0, 0), at(1, 0));
            const float b = math::Min(at(0, 1), at(1, 1));
            target[static_cast<usize>(y) * side + x] = math::Min(a, b);
        }
    }
}

// 사각형 x < split은 nearDepth, 나머지는 farDepth(cm)인 장면이다(같으면 평평한 벽). rectMinX가 0이
// 아니면 버퍼 폭은 rectMinX + SceneSide이고 사각형 왼쪽 버퍼 열은 nearDepth다. HZB는 장면
// 사각형에서 만든다(Rocks HZB mip 0은 사각형 min에서 시작 — 22.9.1절).
bool BuildScene(Scene& scene, float nearDepth, float farDepth, int32 split,
                int32 rectMinX = 0) noexcept {
    scene.width = rectMinX + SceneSide;
    scene.rectMinX = rectMinX;
    if (!scene.depth.TryResize(static_cast<usize>(scene.width) * SceneSide) ||
        !scene.hzb0.TryResize(64) || !scene.hzb1.TryResize(16) || !scene.hzb2.TryResize(4)) {
        return false;
    }

    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < scene.width; ++x) {
            const float depth = x - rectMinX < split ? nearDepth : farDepth;
            scene.depth[static_cast<usize>(y) * scene.width + x] =
                static_cast<float>(NearPlane) / depth;
        }
    }

    Downsample(scene.depth, SceneSide, scene.width, rectMinX, scene.hzb0);
    Downsample(scene.hzb0, HzbSide, HzbSide, 0, scene.hzb1);
    Downsample(scene.hzb1, HzbSide / 2, HzbSide / 2, 0, scene.hzb2);
    scene.hzbImages[0] = {scene.hzb0.Data(), IntVec2(8, 8), 1};
    scene.hzbImages[1] = {scene.hzb1.Data(), IntVec2(4, 4), 1};
    scene.hzbImages[2] = {scene.hzb2.Data(), IntVec2(2, 2), 1};
    scene.inputs.sceneDepth = {scene.depth.Data(), IntVec2(scene.width, SceneSide), 1};
    scene.inputs.hzb = Span<const render::AmbientOcclusionImage>(scene.hzbImages);
    scene.inputs.invDeviceZToWorldZ =
        render::ComputeInvDeviceZToWorldZTransform(ReversedPerspective(SceneInvTanHalfFov));
    return true;
}

int32 PointTexel(double uv, int32 size) noexcept {
    const int32 texel = static_cast<int32>(platform::PlatformMath::Floor(uv * size));
    return texel < 0 ? 0 : (texel >= size ? size - 1 : texel);
}

double LinearDepth(double deviceZ) noexcept {
    return NearPlane / deviceZ;
}

// 사각형 UV → view 위치(ndc = (2u − 1, 1 − 2v), × 깊이 × tan(반 FOV))다.
Vec3d ViewPosition(double u, double v, double depth) noexcept {
    return Vec3d((2.0 * u - 1.0) * depth / SceneInvTanHalfFov,
                 (1.0 - 2.0 * v) * depth / SceneInvTanHalfFov, depth);
}

Vec3d NormalizeDouble(const Vec3d& value) noexcept {
    return value / platform::PlatformMath::Sqrt(Dot(value, value));
}

double LerpDouble(double a, double b, double t) noexcept {
    return a + t * (b - a);
}

double FracDouble(double value) noexcept {
    return value - platform::PlatformMath::Floor(value);
}

// UE ComputeInnerIntegral을 double로 세운 값이다(γ만 acosFast float).
double InnerIntegralDouble(double horizonX, double horizonY, double dirX, double dirY,
                           const Vec3d& viewDir, const Vec3d& normal) noexcept {
    const Vec3d planeNormal = NormalizeDouble(Cross(Vec3d(dirX, dirY, 0.0), viewDir));
    const Vec3d perpendicular = Cross(viewDir, planeNormal);
    const Vec3d projected = normal - planeNormal * Dot(normal, planeNormal);
    const double length = platform::PlatformMath::Sqrt(Dot(projected, projected)) + 1.0e-6;
    const double cosAngle = Dot(projected, perpendicular) / length;
    const double gamma = render::GtaoAcosFast(static_cast<float>(cosAngle)) - math::HalfPi<double>;
    const double cosGamma = Dot(projected, viewDir) / length;
    const double sinGamma = cosAngle * -2.0;
    const double angleX = gamma + math::Max(-horizonX - gamma, -math::HalfPi<double>);
    const double angleY = gamma + math::Min(horizonY - gamma, math::HalfPi<double>);
    return length * 0.25 *
           ((angleX * sinGamma + cosGamma - platform::PlatformMath::Cos(2.0 * angleX - gamma)) +
            (angleY * sinGamma + cosGamma - platform::PlatformMath::Cos(2.0 * angleY - gamma)));
}

// UE GTAOCombinedPSandCS를 double로 세운 값이다(품질 2 — 탭 8, 시작 mip 0, 방향 2, 기본 post).
// x·y는 버퍼 픽셀이다. 버퍼 UV u는 사각형 UV (u × 폭 − rectMinX) ÷ SceneSide로 view 위치와 HZB
// 표본에 쓴다.
double CombinedDouble(const Scene& scene, const render::GtaoParameters& parameters, int32 x,
                      int32 y) noexcept {
    const double inverseX = 1.0 / scene.width;
    const double inverse = 1.0 / SceneSide;
    const double u = (x + 0.5) * inverseX + inverseX * 0.125;
    const double v = (y + 0.5) * inverse + inverse * 0.125;
    const auto rectU = [&](double su) noexcept {
        return (su * scene.width - scene.rectMinX) / SceneSide;
    };
    const auto deviceAt = [&](double su, double sv) noexcept {
        return static_cast<double>(
            scene.depth[static_cast<usize>(PointTexel(sv, SceneSide)) * scene.width +
                        PointTexel(su, scene.width)]);
    };
    const double deviceZ = deviceAt(u, v);
    const double depth = LinearDepth(deviceZ);
    if (depth > render::PostSettings{}.ambientOcclusionFadeDistance) {
        return 1.0;
    }

    const Vec3d center = ViewPosition(rectU(u), v, depth);
    const auto smaller = [](double left, double mid, double right) noexcept {
        const double a = mid - left;
        const double b = right - mid;
        return math::Abs(a) < math::Abs(b) ? a : b;
    };
    const double ddx = smaller(deviceAt(u - inverseX, v), deviceZ, deviceAt(u + inverseX, v));
    const double ddy = smaller(deviceAt(u, v - inverse), deviceZ, deviceAt(u, v + inverse));
    const Vec3d right = ViewPosition(rectU(u + inverseX), v, LinearDepth(deviceZ + ddx)) - center;
    const Vec3d down = ViewPosition(rectU(u), v + inverse, LinearDepth(deviceZ + ddy)) - center;
    const Vec3d normal = NormalizeDouble(Cross(right, down));
    const Vec3d viewDir = NormalizeDouble(-center);

    constexpr double FalloffEnd = 200.0;
    constexpr int32 Taps = 8;
    const double pixelRadius =
        math::Max(math::Min(FalloffEnd * SceneSide * SceneInvTanHalfFov / depth, 256.0),
                  static_cast<double>(Taps));
    const double stepRadius = pixelRadius / (Taps + 1.0);
    const double atten = 2.0 / (FalloffEnd * FalloffEnd);
    const double thickness = 1.0 - 0.5 * 0.5;

    const Vec3 random =
        render::GtaoRandomVector(parameters, static_cast<uint32>(x), static_cast<uint32>(y));
    double dirX = random.x;
    double dirY = random.y;
    double offset = random.z;
    double sum = 0.0;
    for (int32 angle = 0; angle < 2; ++angle) {
        double best[2] = {-1.0, -1.0};
        for (int32 i = 1; i <= Taps; ++i) {
            const double scale = math::Max(stepRadius * (i + offset), i + 1.0);
            const double offsetU = dirX * inverseX * scale;
            const double offsetV = -dirY * inverse * scale;
            int32 level = (i == 2 ? 1 : 0) + (i > 3 ? 2 : 0);
            level = level < HzbLevels ? level : HzbLevels - 1;
            const render::AmbientOcclusionImage& image = scene.hzbImages[level];
            for (int32 side = 0; side < 2; ++side) {
                const double su = side == 0 ? u + offsetU : u - offsetU;
                const double sv = side == 0 ? v + offsetV : v - offsetV;
                // HZB는 사각형에서 만들었으므로 사각형 UV로 읽는다.
                const double hzbZ =
                    image.texels[static_cast<usize>(PointTexel(sv, image.size.y)) * image.size.x +
                                 PointTexel(rectU(su), image.size.x)];
                const Vec3d sample = ViewPosition(rectU(su), sv, LinearDepth(hzbZ)) - center;
                const double lengthSquared = Dot(sample, sample);
                const double inverseLength =
                    render::GtaoRsqrtFast(static_cast<float>(lengthSquared + 1.0e-4));
                const double falloff = math::Min(math::Max(lengthSquared * atten, 0.0), 1.0);
                if (falloff < 1.0) {
                    double cosine = Dot(sample, viewDir) * inverseLength;
                    cosine = LerpDouble(cosine, best[side], falloff);
                    best[side] =
                        cosine > best[side] ? cosine : LerpDouble(cosine, best[side], thickness);
                }
            }
        }

        const double horizonX =
            render::GtaoAcosFast(static_cast<float>(math::Min(math::Max(best[0], -1.0), 1.0)));
        const double horizonY =
            render::GtaoAcosFast(static_cast<float>(math::Min(math::Max(best[1], -1.0), 1.0)));
        sum += InnerIntegralDouble(horizonX, horizonY, dirX, dirY, viewDir, normal);
        const double previousX = dirX;
        dirX = previousX * platform::PlatformMath::Cos(math::HalfPi<double>) -
               dirY * platform::PlatformMath::Sin(math::HalfPi<double>);
        dirY = previousX * platform::PlatformMath::Sin(math::HalfPi<double>) +
               dirY * platform::PlatformMath::Cos(math::HalfPi<double>);
        offset = FracDouble(offset + 0.617);
    }

    return sum / 2.0 * (2.0 / math::Pi<double>);
}

} // namespace

// 계획(UE GetGTAOPassType)이다: Deferred ∧ Gtao만 gtao이고 setup이 없다. SSAO·Forward+는 아니다.
TEST(Renderer_GtaoPlan) {
    render::PostSettings post;
    post.ambientOcclusionMethod = render::AmbientOcclusionMethod::Gtao;
    render::AmbientOcclusionPlan plan;
    REQUIRE(render::PlanAmbientOcclusion(post, IntVec2(1280, 720), IntVec2(0, 0),
                                         IntVec2(1280, 720), render::RenderPath::Deferred, plan));
    CHECK(plan.gtao && !plan.normalFromDepth && !plan.depthBounds);
    CHECK(plan.setup[0].extent.x == 0 && plan.setup[1].extent.x == 0);
    CHECK(plan.scene.extent.x == 1280 && plan.scene.rectMax.y == 720);
    CHECK(plan.config.shaderQuality == 2);

    REQUIRE(render::PlanAmbientOcclusion(post, IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64),
                                         render::RenderPath::ForwardPlus, plan));
    CHECK(!plan.gtao && plan.normalFromDepth);

    post.ambientOcclusionMethod = render::AmbientOcclusionMethod::Ssao;
    REQUIRE(render::PlanAmbientOcclusion(post, IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64),
                                         render::RenderPath::Deferred, plan));
    CHECK(!plan.gtao);

    // 꺼짐 조건(세기 0·level 0)은 GTAO도 같다.
    post.ambientOcclusionMethod = render::AmbientOcclusionMethod::Gtao;
    post.ambientOcclusionIntensity = 0.0f;
    CHECK(!render::PlanAmbientOcclusion(post, IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64),
                                        render::RenderPath::Deferred, plan));
    post.ambientOcclusionIntensity = 0.5f;
    post.ambientOcclusionLevels = 0;
    CHECK(!render::PlanAmbientOcclusion(post, IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64),
                                        render::RenderPath::Deferred, plan));
}

// GTAOParams(UE GetGTAOShaderParameters)다: 회전 표 6·offset 표 4의 프레임 순환, Thickness,
// falloff, 방향 회전, SSAO 상수 칸, 화면 → view, HZB 배율.
TEST(Renderer_GtaoParameters) {
    constexpr float Rotations[6] = {60.0f, 300.0f, 180.0f, 240.0f, 120.0f, 0.0f};
    constexpr float Offsets[4] = {0.1f, 0.6f, 0.35f, 0.85f};
    for (uint32 frame = 0; frame < 24; ++frame) {
        const render::GtaoParameters parameters = SceneParameters(frame);
        const double angle = Rotations[frame % 6] * math::Pi<double> / 360.0;
        CHECK(Near(parameters.temporalCos, platform::PlatformMath::Cos(angle), 1.0e-6));
        CHECK(Near(parameters.temporalSin, platform::PlatformMath::Sin(angle), 1.0e-6));
        CHECK(parameters.temporalOffset == Offsets[(frame / 6) % 4] * 0.25f);
        CHECK(parameters.frameTemporalOffset == Offsets[frame % 4]);
        CHECK(parameters.frame == static_cast<float>(frame));
    }

    const render::PostSettings post;
    const render::GtaoParameters parameters = SceneParameters();
    CHECK(parameters.thickness == 0.75f);
    CHECK(parameters.falloffStart == 100.0f && parameters.falloffEnd == 200.0f);
    CHECK(Near(parameters.falloffScale, 1.0 / 30000.0, 1.0e-12));
    CHECK(Near(parameters.falloffBias, -1.0 / 3.0, 1.0e-6));
    CHECK(parameters.angles == 2.0f);
    CHECK(Near(parameters.sinDeltaAngle, 1.0, 1.0e-7) &&
          Near(parameters.cosDeltaAngle, 0.0, 1.0e-7));
    CHECK(parameters.temporalBlendWeight == post.ambientOcclusionTemporalBlendWeight);
    CHECK(parameters.power == post.ambientOcclusionPower);
    CHECK(parameters.intensity == post.ambientOcclusionIntensity);
    CHECK(parameters.invTanHalfFov == static_cast<float>(SceneInvTanHalfFov));
    const double fadeRadius = math::Max(1.0, static_cast<double>(post.ambientOcclusionFadeRadius));
    CHECK(Near(parameters.fadeMul, 1.0 / fadeRadius, 1.0e-9));
    CHECK(Near(parameters.fadeAdd, -(post.ambientOcclusionFadeDistance - fadeRadius) / fadeRadius,
               1.0e-6));
    CHECK(parameters.fadeDistance == post.ambientOcclusionFadeDistance);
    CHECK(parameters.invBufferSize.x == 1.0f / 16.0f && parameters.bufferHeight == 16.0f);
    // HZB 배율 = 버퍼 ÷ (2 × HZB mip 0)(UE GTAO 갈래 — 더함 0)이다.
    CHECK(parameters.hzbScale.x == 1.0f && parameters.hzbScale.y == 1.0f);
    CHECK(parameters.rectMin.x == 0 && parameters.rectSize.y == SceneSide);
    CHECK(parameters.shaderQuality == 2);

    // 품질은 0–4로 자른다.
    const render::GtaoParameters clamped = render::ComputeGtaoParameters(
        post, ViewInputs(IntVec2(0, 0), IntVec2(8, 8)), 9, IntVec2(8, 8), 0);
    CHECK(clamped.shaderQuality == 4);
}

// UE rsqrtFast(bit 식)·acosFast(다항식)다.
TEST(Renderer_GtaoFastMath) {
    CHECK(platform::BitCast<uint32>(render::GtaoRsqrtFast(1.0f)) == 0x3f7759dfu);
    CHECK(platform::BitCast<uint32>(render::GtaoRsqrtFast(4.0f)) == 0x3ef759dfu);
    for (const float value : {0.01f, 0.5f, 2.0f, 300.0f, 40000.0f}) {
        const double exact = 1.0 / platform::PlatformMath::Sqrt(static_cast<double>(value));
        CHECK(math::Abs(render::GtaoRsqrtFast(value) - exact) <= 0.04 * exact);
    }

    CHECK(render::GtaoAcosFast(1.0f) == 0.0f);
    CHECK(render::GtaoAcosFast(0.0f) == math::HalfPi<float>);
    CHECK(Near(render::GtaoAcosFast(-1.0f), math::Pi<double>, 1.0e-6));
    const double half = (-0.156583 * 0.5 + math::HalfPi<double>)*platform::PlatformMath::Sqrt(0.5);
    CHECK(Near(render::GtaoAcosFast(0.5f), half, 1.0e-6));
    CHECK(Near(render::GtaoAcosFast(-0.5f), math::Pi<double> - half, 1.0e-6));
    for (const float value : {-0.9f, -0.3f, 0.2f, 0.7f}) {
        CHECK(Near(render::GtaoAcosFast(value), platform::PlatformMath::Acos(value), 0.01));
    }
}

// 무작위 벡터(UE GetRandomVector)다: y' = 16384 − y(uint wrap), offset = ((y' − x) & 3) ÷ 4 +
// [0].z, 방향은 IGN 각을 프레임 회전만큼 돌린 단위 벡터다.
TEST(Renderer_GtaoRandomVector) {
    const render::GtaoParameters parameters = SceneParameters();
    const auto expected = [&](uint32 x, uint32 y, double& dirX, double& dirY,
                              double& offset) noexcept {
        const uint32 flipped = 16384u - y;
        const double noise = FracDouble(
            52.9829189 * FracDouble(x * 0.06711056 + static_cast<double>(flipped) * 0.00583715));
        const double c = platform::PlatformMath::Cos(noise * math::Pi<double>);
        const double s = platform::PlatformMath::Sin(noise * math::Pi<double>);
        // 프레임 0: θ = 60° ÷ 2.
        const double rotation = math::Pi<double> / 6.0;
        dirX =
            c * platform::PlatformMath::Cos(rotation) - s * platform::PlatformMath::Sin(rotation);
        dirY =
            c * platform::PlatformMath::Sin(rotation) + s * platform::PlatformMath::Cos(rotation);
        offset = FracDouble(0.25 * ((flipped - x) & 3u) + 0.025);
    };
    struct Pixel {
        uint32 x;
        uint32 y;
        double offset;
    };
    // (0, 0): y' 16384, & 3 = 0 → 0.025. (1, 2): 16381 & 3 = 1 → 0.275. (2, 0): 16382 & 3 = 2 →
    // 0.525. (0, 1): 16383 & 3 = 3 → 0.775.
    const Pixel pixels[] = {{0, 0, 0.025}, {1, 2, 0.275}, {2, 0, 0.525}, {0, 1, 0.775}};
    for (const Pixel& pixel : pixels) {
        double dirX = 0.0;
        double dirY = 0.0;
        double offset = 0.0;
        expected(pixel.x, pixel.y, dirX, dirY, offset);
        const Vec3 random = render::GtaoRandomVector(parameters, pixel.x, pixel.y);
        // IGN의 큰 곱(y' × 0.0058 ≈ 95)은 float 반올림이 각을 1e-3 정도 바꾼다.
        CHECK(Near(random.x, dirX, 5.0e-3) && Near(random.y, dirY, 5.0e-3));
        CHECK(Near(random.z, pixel.offset, 1.0e-6) && Near(offset, pixel.offset, 1.0e-9));
        CHECK(Near(random.x * random.x + random.y * random.y, 1.0, 1.0e-5));
    }

    // y > 16384는 uint로 wrap한다: y' = 2³² − 3616 = 4294963680, (y' − 5) & 3 = 3 → 0.775. float
    // y' × 0.00583715 ≈ 2.5 × 10⁷은 소수 bit가 없어 IGN이 0이고 방향은 프레임 회전(30°)만이다(GPU
    // float도 같다).
    const Vec3 wrapped = render::GtaoRandomVector(parameters, 5, 20000);
    CHECK(Near(wrapped.z, 0.775, 1.0e-6));
    CHECK(Near(wrapped.x, platform::PlatformMath::Cos(math::Pi<double> / 6.0), 1.0e-6) &&
          Near(wrapped.y, 0.5, 1.0e-6));
}

// 화면 → view(UE ScreenToViewPos·ScreenToViewSpace)는 투영의 역과 같다(사각형이 버퍼 안쪽이어도).
TEST(Renderer_GtaoScreenToView) {
    const render::PostSettings post;
    const render::GtaoParameters full = SceneParameters();
    const Vec3 center = render::GtaoScreenToView(full, Vec2(0.5f, 0.5f), 500.0f);
    CHECK(Near(center.x, 0.0, 1.0e-4) && Near(center.y, 0.0, 1.0e-4) && center.z == 500.0f);
    const Vec3 corner = render::GtaoScreenToView(full, Vec2(1.0f, 0.0f), 200.0f);
    CHECK(Near(corner.x, 200.0 / SceneInvTanHalfFov, 1.0e-4) &&
          Near(corner.y, 200.0 / SceneInvTanHalfFov, 1.0e-4));

    // 사각형 min (4, 4), 크기 8, 버퍼 16: ndc = ((uv × 16 − 4) ÷ 8) × 2 − 1(y는 뒤집음). y 축
    // tan(반 FOV)은 x와 따로 [1][1]에서 읽는다.
    constexpr double InvTanHalfFov = 2.0;
    render::AmbientOcclusionViewInputs view = ViewInputs(IntVec2(4, 4), IntVec2(8, 8));
    view.invTanHalfFov = InvTanHalfFov;
    view.viewToClip = ReversedPerspective(InvTanHalfFov);
    view.viewToClip.At(1, 1) = 2.0 * InvTanHalfFov;
    const render::GtaoParameters offset =
        render::ComputeGtaoParameters(post, view, 2, IntVec2(SceneSide, SceneSide), 0);
    for (const float u : {0.25f, 0.4f, 0.75f}) {
        for (const float v : {0.25f, 0.6f, 0.75f}) {
            const double ndcX = ((u * 16.0 - 4.0) / 8.0) * 2.0 - 1.0;
            const double ndcY = 1.0 - ((v * 16.0 - 4.0) / 8.0) * 2.0;
            const Vec3 position = render::GtaoScreenToView(offset, Vec2(u, v), 300.0f);
            CHECK(Near(position.x, ndcX * 300.0 / InvTanHalfFov, 1.0e-3));
            CHECK(Near(position.y, ndcY * 300.0 / (2.0 * InvTanHalfFov), 1.0e-3));
        }
    }
}

// inner integral(UE ComputeInnerIntegral)이다: 법선이 view 쪽이면 양쪽 지평 π/2(또는 π — 가림
// 없음)는 1, 한쪽 지평 h는 0.25 × ((1 − cos 2h) + 2)다.
TEST(Renderer_GtaoInnerIntegral) {
    const Vec3 viewDir(0.0f, 0.0f, -1.0f);
    const Vec3 normal(0.0f, 0.0f, -1.0f);
    const float half = math::HalfPi<float>;
    CHECK(Near(render::GtaoInnerIntegral(Vec2(half, half), Vec2(1.0f, 0.0f), viewDir, normal), 1.0,
               1.0e-5));
    CHECK(Near(render::GtaoInnerIntegral(Vec2(math::Pi<float>, math::Pi<float>), Vec2(1.0f, 0.0f),
                                         viewDir, normal),
               1.0, 1.0e-5));
    for (const float horizon : {0.0f, 0.3f, math::Pi<float> / 4.0f, 1.2f}) {
        const double expected =
            0.25 * ((1.0 - platform::PlatformMath::Cos(2.0 * static_cast<double>(horizon))) + 2.0);
        CHECK(
            Near(render::GtaoInnerIntegral(Vec2(horizon, half), Vec2(0.0f, 1.0f), viewDir, normal),
                 expected, 1.0e-5));
    }
}

// Combined(UE GTAOCombinedPSandCS)를 UE 식을 double로 세운 값과 대조한다: 평평한 벽은 가림이
// 없어 2/π 가까이(inner integral 1 × 2/π — 공간 필터가 π/2를 다시 곱한다), 단차의 먼 면 쪽은 가까운
// 면이 가려 더 어둡고, 하늘(fade 거리 밖)은 1이다. HZB point 표본이 texel 경계에 걸린 픽셀은 뺀다.
TEST(Renderer_GtaoCombinedReference) {
    SystemAllocator allocator;
    const render::GtaoParameters parameters = SceneParameters();
    float out[SceneTexels] = {};
    uint8 uncertain[SceneTexels] = {};

    Scene flat(allocator);
    REQUIRE(BuildScene(flat, 500.0f, 500.0f, 0));
    CHECK(!render::ComputeGtaoCombinedReference(flat.inputs, parameters,
                                                IntVec2(SceneSide, SceneSide), Span<float>(out, 4),
                                                Span<uint8>(uncertain)));
    REQUIRE(render::ComputeGtaoCombinedReference(flat.inputs, parameters,
                                                 IntVec2(SceneSide, SceneSide), Span<float>(out),
                                                 Span<uint8>(uncertain)));
    // 평평한 벽은 HZB 값이 어디나 같아 경계 표본도 결과가 같다(불확실 표지는 보지 않는다).
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            const usize index = static_cast<usize>(y) * SceneSide + x;
            CHECK(Near(out[index], CombinedDouble(flat, parameters, x, y), 1.0e-3));
            CHECK(out[index] > 0.55f && out[index] < 0.7f);
        }
    }

    const float flatCenter = out[8 * SceneSide + 10];

    // 왼쪽 절반 450cm, 오른쪽 500cm(falloff 200cm 안): 먼 면의 경계 옆 픽셀은 가려 평평한 벽보다
    // 어둡다.
    Scene step(allocator);
    REQUIRE(BuildScene(step, 450.0f, 500.0f, 8));
    REQUIRE(render::ComputeGtaoCombinedReference(step.inputs, parameters,
                                                 IntVec2(SceneSide, SceneSide), Span<float>(out),
                                                 Span<uint8>(uncertain)));
    uint32 compared = 0;
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            const usize index = static_cast<usize>(y) * SceneSide + x;
            if (uncertain[index] != 0) {
                continue;
            }

            ++compared;
            CHECK(Near(out[index], CombinedDouble(step, parameters, x, y), 1.0e-3));
        }
    }

    CHECK(compared > SceneTexels / 2);
    // 경계 바로 옆이 가장 어둡고 멀어질수록 평평한 벽 값에 가까워진다.
    const float* row = out + 8 * SceneSide;
    CHECK(row[8] < flatCenter - 0.02f && row[8] < row[9] && row[9] < row[10]);

    // 사각형 min (16, 0)의 32×16 버퍼(HZB 배율 x 2): HZB는 사각형에서 시작하므로 HZB UV는 사각형
    // min UV를 뺀 값이다(30.4절 개정 126 — UE GTAO 더함 0과 다르다). 같은 단차 장면이 사각형 안에
    // 있다.
    {
        constexpr int32 OffsetX = SceneSide;
        constexpr usize OffsetTexels = static_cast<usize>(2 * SceneSide) * SceneSide;
        Scene offsetStep(allocator);
        REQUIRE(BuildScene(offsetStep, 450.0f, 500.0f, 8, OffsetX));
        const render::GtaoParameters offsetParameters = render::ComputeGtaoParameters(
            render::PostSettings{}, ViewInputs(IntVec2(OffsetX, 0), IntVec2(SceneSide, SceneSide)),
            2, IntVec2(2 * SceneSide, SceneSide), 0);
        CHECK(offsetParameters.hzbScale.x == 2.0f && offsetParameters.hzbScale.y == 1.0f);
        Array<float> offsetOut(allocator);
        Array<uint8> offsetUncertain(allocator);
        REQUIRE(offsetOut.TryResize(OffsetTexels) && offsetUncertain.TryResize(OffsetTexels));
        REQUIRE(render::ComputeGtaoCombinedReference(
            offsetStep.inputs, offsetParameters, IntVec2(2 * SceneSide, SceneSide),
            Span<float>(offsetOut.Data(), OffsetTexels),
            Span<uint8>(offsetUncertain.Data(), OffsetTexels)));
        uint32 offsetCompared = 0;
        for (int32 y = 0; y < SceneSide; ++y) {
            for (int32 x = OffsetX; x < OffsetX + SceneSide; ++x) {
                const usize index = static_cast<usize>(y) * (2 * SceneSide) + x;
                if (offsetUncertain[index] != 0) {
                    continue;
                }

                ++offsetCompared;
                CHECK(Near(offsetOut[index], CombinedDouble(offsetStep, offsetParameters, x, y),
                           1.0e-3));
            }
        }

        CHECK(offsetCompared > SceneTexels / 2);
        // 경계 옆 먼 면이 가려진다(HZB를 사각형 밖으로 읽으면 단차를 보지 못한다).
        const float* offsetRow = offsetOut.Data() + 8 * (2 * SceneSide) + OffsetX;
        CHECK(offsetRow[8] < flatCenter - 0.02f && offsetRow[8] < offsetRow[10]);
    }

    // 하늘(device Z 0)은 fade 거리 밖이라 1이다.
    for (float& depth : step.depth) {
        depth = 0.0f;
    }

    REQUIRE(render::ComputeGtaoCombinedReference(step.inputs, parameters,
                                                 IntVec2(SceneSide, SceneSide), Span<float>(out),
                                                 Span<uint8>(uncertain)));
    for (const float value : out) {
        CHECK(value == 1.0f);
    }
}

// 공간 필터(UE GTAOSpatialFilterCS)다: 균일 AO·평평한 깊이는 그 AO에 π/2·Power·세기만, 깊이 단차
// 너머 표본은 가중 0, 사각형 밖 이웃(AO·깊이 0)도 가중 0이다. 이웃의 uncertain을 옮긴다.
TEST(Renderer_GtaoSpatialFilterReference) {
    SystemAllocator allocator;
    const render::PostSettings post;
    const render::GtaoParameters parameters = SceneParameters();
    const auto adjust = [&](double ao) noexcept {
        const double scaled = ao * math::HalfPi<double>;
        const double value =
            1.0 - (1.0 - platform::PlatformMath::Pow(scaled, post.ambientOcclusionPower * 0.5)) *
                      post.ambientOcclusionIntensity;
        return math::Min(math::Max(value, 0.0), 1.0);
    };

    Scene flat(allocator);
    REQUIRE(BuildScene(flat, 500.0f, 500.0f, 0));
    float combined[SceneTexels] = {};
    uint8 combinedUncertain[SceneTexels] = {};
    float out[SceneTexels] = {};
    uint8 uncertain[SceneTexels] = {};
    for (float& value : combined) {
        value = 0.4f;
    }

    REQUIRE(render::ComputeGtaoSpatialFilterReference(
        flat.inputs, parameters, Span<const float>(combined), Span<const uint8>(), IntVec2(16, 16),
        Span<float>(out), Span<uint8>(uncertain)));
    for (const float value : out) {
        CHECK(Near(value, adjust(0.4), 1.0e-5));
    }

    // 왼쪽 300cm·AO 0.2, 오른쪽 600cm·AO 0.6: 경계 양쪽 픽셀은 자기 면만 섞는다.
    Scene step(allocator);
    REQUIRE(BuildScene(step, 300.0f, 600.0f, 8));
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            combined[static_cast<usize>(y) * SceneSide + x] = x < 8 ? 0.2f : 0.6f;
        }
    }

    combinedUncertain[5 * SceneSide + 3] = 1;
    REQUIRE(render::ComputeGtaoSpatialFilterReference(
        step.inputs, parameters, Span<const float>(combined), Span<const uint8>(combinedUncertain),
        IntVec2(16, 16), Span<float>(out), Span<uint8>(uncertain)));
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            const usize index = static_cast<usize>(y) * SceneSide + x;
            CHECK(Near(out[index], adjust(x < 8 ? 0.2 : 0.6), 1.0e-5));
            // (3, 5)의 5×5 창 안이면 uncertain이다.
            const bool window = math::Abs(static_cast<float>(x - 3)) <= 2.0f &&
                                math::Abs(static_cast<float>(y - 5)) <= 2.0f;
            CHECK((uncertain[index] != 0) == window);
        }
    }

    // 입력 크기 위반은 거짓이다.
    CHECK(!render::ComputeGtaoSpatialFilterReference(
        step.inputs, parameters, Span<const float>(combined, 8), Span<const uint8>(),
        IntVec2(16, 16), Span<float>(out), Span<uint8>(uncertain)));
}

// upsample(UE GTAOUpsamplePS)이다: 상수 AO는 그대로, AO 단차에서는 대각 bilinear(0.75·0.25) 넷의
// min, 표본 texel은 장면 사각형으로 자른다.
TEST(Renderer_GtaoUpsampleReference) {
    const render::GtaoParameters parameters = SceneParameters();
    float input[SceneTexels] = {};
    float out[SceneTexels] = {};
    uint8 uncertain[SceneTexels] = {};
    for (float& value : input) {
        value = 0.45f;
    }

    REQUIRE(render::ComputeGtaoUpsampleReference(parameters, Span<const float>(input),
                                                 Span<const uint8>(), IntVec2(16, 16),
                                                 Span<float>(out), Span<uint8>(uncertain)));
    for (const float value : out) {
        CHECK(Near(value, 0.45, 1.0e-6));
    }

    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            input[static_cast<usize>(y) * SceneSide + x] = x < 8 ? 0.2f : 0.8f;
        }
    }

    REQUIRE(render::ComputeGtaoUpsampleReference(parameters, Span<const float>(input),
                                                 Span<const uint8>(), IntVec2(16, 16),
                                                 Span<float>(out), Span<uint8>(uncertain)));
    CHECK(Near(out[4 * SceneSide + 6], 0.2, 1.0e-6));
    CHECK(Near(out[4 * SceneSide + 7], 0.2, 1.0e-6));
    CHECK(Near(out[4 * SceneSide + 8], 0.25 * 0.2 + 0.75 * 0.8, 1.0e-6));
    CHECK(Near(out[4 * SceneSide + 9], 0.8, 1.0e-6));

    // 사각형 min (4, 4), 크기 8: 사각형 밖 texel(0)은 읽지 않고 가장자리 texel로 자른다.
    const render::PostSettings post;
    const render::GtaoParameters inner = render::ComputeGtaoParameters(
        post, ViewInputs(IntVec2(4, 4), IntVec2(8, 8)), 2, IntVec2(SceneSide, SceneSide), 0);
    uint8 inputUncertain[SceneTexels] = {};
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            const bool inside = x >= 4 && x < 12 && y >= 4 && y < 12;
            input[static_cast<usize>(y) * SceneSide + x] = inside ? 0.5f : 0.0f;
        }
    }

    inputUncertain[11 * SceneSide + 11] = 1;
    for (float& value : out) {
        value = -1.0f;
    }

    REQUIRE(render::ComputeGtaoUpsampleReference(inner, Span<const float>(input),
                                                 Span<const uint8>(inputUncertain), IntVec2(16, 16),
                                                 Span<float>(out), Span<uint8>(uncertain)));
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            const usize index = static_cast<usize>(y) * SceneSide + x;
            const bool inside = x >= 4 && x < 12 && y >= 4 && y < 12;
            CHECK(out[index] == (inside ? 0.5f : -1.0f));
            if (inside) {
                CHECK((uncertain[index] != 0) == (x >= 10 && y >= 10));
            }
        }
    }
}

namespace {

// 시간 필터 합성 장면이다: 16×16 장면(사각형 = extent), 평평한 500cm 깊이, 입력 AO, velocity(비면
// 쓰지 않음), 이력(크기 historySize)과 출력.
struct TemporalFixture {
    explicit TemporalFixture(Allocator& allocator) noexcept
        : input(allocator), depth(allocator), velocity(allocator), history(allocator),
          out(allocator), uncertain(allocator) {
    }

    bool Build(float inputAo, IntVec2 historySize, float historyAo) noexcept {
        const usize historyTexels = static_cast<usize>(historySize.x) * historySize.y;
        if (!input.TryResize(SceneTexels) || !depth.TryResize(SceneTexels) ||
            !history.TryResize(historyTexels) || !out.TryResize(SceneTexels) ||
            !uncertain.TryResize(SceneTexels)) {
            return false;
        }

        for (usize index = 0; index < SceneTexels; ++index) {
            input[index] = inputAo;
            depth[index] = static_cast<float>(NearPlane / 500.0);
        }

        for (float& value : history) {
            value = historyAo;
        }

        return true;
    }

    render::GtaoTemporalReferenceInputs Inputs() const noexcept {
        render::GtaoTemporalReferenceInputs inputs;
        inputs.input = input.View();
        inputs.sceneDepth = depth.View();
        inputs.velocity = velocity.View();
        inputs.history = history.View();
        return inputs;
    }

    bool Run(const render::GtaoTemporalParameters& parameters) noexcept {
        return render::ComputeGtaoTemporalReference(
            parameters, Inputs(), IntVec2(SceneSide, SceneSide), out.View(), uncertain.View());
    }

    float At(int32 x, int32 y) const noexcept {
        return out[static_cast<usize>(y) * SceneSide + x];
    }

    Array<float> input;
    Array<float> depth;
    Array<Vec2> velocity;
    Array<float> history;
    Array<float> out;
    Array<uint8> uncertain;
};

// 장면과 같은 사각형의 이력 상수다(clip 이동 x만 — 화면 단위).
render::GtaoTemporalParameters TemporalParameters(double screenShiftX, IntVec2 historyExtent,
                                                  IntVec2 historyRectMin,
                                                  IntVec2 historyRectSize) noexcept {
    Mat4d clipToPrevClip = Mat4d::Identity();
    clipToPrevClip.At(3, 0) = screenShiftX;
    return render::ComputeGtaoTemporalParameters(SceneParameters(), clipToPrevClip, false,
                                                 historyExtent, historyRectMin, historyRectSize);
}

render::GtaoTemporalParameters StaticParameters() noexcept {
    return TemporalParameters(0.0, IntVec2(SceneSide, SceneSide), IntVec2(0, 0),
                              IntVec2(SceneSide, SceneSide));
}

} // namespace

// 시간 필터 상수(UE AddGTAOTemporalPass)다: 행렬 float 복사, 사각형·extent, 이력 viewport의
// PrevScreenPositionScaleBias, 흰 1×1, blend weight(자르지 않은 설정값), velocity 없음 표지.
TEST(Renderer_GtaoTemporalParameters) {
    Mat4d matrix = Mat4d::Identity();
    matrix.At(3, 0) = 0.25;
    matrix.At(1, 2) = -2.0;
    const render::GtaoParameters gtao = SceneParameters();
    render::GtaoTemporalParameters parameters = render::ComputeGtaoTemporalParameters(
        gtao, matrix, false, IntVec2(1, 1), IntVec2(0, 0), IntVec2(1, 1));
    CHECK(parameters.clipToPrevClip[3][0] == 0.25f && parameters.clipToPrevClip[1][2] == -2.0f);
    CHECK(parameters.clipToPrevClip[0][0] == 1.0f && parameters.clipToPrevClip[0][3] == 0.0f);
    CHECK(parameters.rectMin.x == 0 && parameters.rectSize.y == SceneSide);
    CHECK(parameters.invBufferSize.x == gtao.invBufferSize.x);
    CHECK(parameters.prevScaleBias.x == 0.5f && parameters.prevScaleBias.y == -0.5f);
    CHECK(parameters.prevScaleBias.z == 0.5f && parameters.prevScaleBias.w == 0.5f);
    CHECK(parameters.historySize.x == 1 && parameters.historySize.y == 1);
    CHECK(parameters.blendWeight ==
          render::PostSettings::DefaultAmbientOcclusionTemporalBlendWeight);
    CHECK(!parameters.velocityMissing);

    // 사각형 min (16, 0)·크기 16×16, extent 32×16 이력이다.
    parameters = render::ComputeGtaoTemporalParameters(gtao, matrix, true, IntVec2(32, 16),
                                                       IntVec2(16, 0), IntVec2(16, 16));
    CHECK(parameters.prevScaleBias.x == 0.25f && parameters.prevScaleBias.y == -0.5f);
    CHECK(parameters.prevScaleBias.z == 0.75f && parameters.prevScaleBias.w == 0.5f);
    CHECK(parameters.historySize.x == 32 && parameters.velocityMissing);

    // 크기 0 이하는 1로 본다.
    parameters = render::ComputeGtaoTemporalParameters(gtao, matrix, false, IntVec2(0, -3),
                                                       IntVec2(0, 0), IntVec2(1, 1));
    CHECK(parameters.historySize.x == 1 && parameters.historySize.y == 1);
}

// 정지 카메라(범위 0.1): 흰 1×1 이력은 새 AO + 0.1로 잘리고, 같은 크기 이력은 범위 안이면 그대로,
// 밖이면 경계로 잘린다(결과 = lerp(이력, 새 AO, 0.1)). 마지막 열·행은 수동 bilinear의 다음 texel이
// 이력 밖(흰색 — 0.7로 잘림)이라 가중 0.125만큼 섞인다(UE 그대로).
TEST(Renderer_GtaoTemporalStatic) {
    SystemAllocator allocator;
    TemporalFixture scene(allocator);
    REQUIRE(scene.Build(0.6f, IntVec2(1, 1), 1.0f));
    const render::GtaoTemporalParameters white =
        TemporalParameters(0.0, IntVec2(1, 1), IntVec2(0, 0), IntVec2(1, 1));
    CHECK(!render::ComputeGtaoTemporalReference(
        white, scene.Inputs(), IntVec2(SceneSide, SceneSide), Span<float>(scene.out.Data(), 4),
        scene.uncertain.View()));
    REQUIRE(scene.Run(white));
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            CHECK(Near(scene.At(x, y), 0.69, 1.0e-5));
            CHECK(scene.uncertain[static_cast<usize>(y) * SceneSide + x] == 0);
        }
    }

    constexpr int32 Last = SceneSide - 1;
    REQUIRE(scene.Build(0.6f, IntVec2(SceneSide, SceneSide), 0.62f));
    REQUIRE(scene.Run(StaticParameters()));
    for (int32 y = 0; y < Last; ++y) {
        for (int32 x = 0; x < Last; ++x) {
            CHECK(Near(scene.At(x, y), 0.618, 1.0e-5));
        }
    }

    // 마지막 열: 0.875 × 0.62 + 0.125 × 0.7 = 0.63 → lerp(0.63, 0.6, 0.1)이다.
    CHECK(Near(scene.At(Last, 5), LerpDouble(0.875 * 0.62 + 0.125 * 0.7, 0.6, 0.1), 1.0e-5));
    // 구석: 셋이 밖이다(가중 0.875² 만 이력).
    const double corner = 0.875 * 0.875 * 0.62 + (1.0 - 0.875 * 0.875) * 0.7;
    CHECK(Near(scene.At(Last, Last), LerpDouble(corner, 0.6, 0.1), 1.0e-5));

    REQUIRE(scene.Build(0.6f, IntVec2(SceneSide, SceneSide), 0.3f));
    REQUIRE(scene.Run(StaticParameters()));
    for (int32 y = 0; y < Last; ++y) {
        for (int32 x = 0; x < Last; ++x) {
            CHECK(Near(scene.At(x, y), 0.51, 1.0e-5));
        }
    }
}

// 이력 텍스처 밖 texel은 1(UE border 흰색)이다: 1×1 이력 0.3은 수동 bilinear 4점 중 (0, 0)만 0.3
// (→ 범위 아래 0.5)이고 나머지는 1(→ 0.7)이다.
TEST(Renderer_GtaoTemporalHistoryBorder) {
    SystemAllocator allocator;
    TemporalFixture scene(allocator);
    REQUIRE(scene.Build(0.6f, IntVec2(1, 1), 0.3f));
    REQUIRE(scene.Run(TemporalParameters(0.0, IntVec2(1, 1), IntVec2(0, 0), IntVec2(1, 1))));
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            const double u = (x + 0.625) / SceneSide - 0.5;
            const double v = (y + 0.625) / SceneSide - 0.5;
            const double fu = u - platform::PlatformMath::Floor(u);
            const double fv = v - platform::PlatformMath::Floor(v);
            const int32 tu = static_cast<int32>(platform::PlatformMath::Floor(u));
            const int32 tv = static_cast<int32>(platform::PlatformMath::Floor(v));
            const auto tap = [](int32 a, int32 b) noexcept { return a == 0 && b == 0 ? 0.5 : 0.7; };
            const double history =
                (1.0 - fu) * (1.0 - fv) * tap(tu, tv) + fu * (1.0 - fv) * tap(tu + 1, tv) +
                (1.0 - fu) * fv * tap(tu, tv + 1) + fu * fv * tap(tu + 1, tv + 1);
            CHECK(Near(scene.At(x, y), LerpDouble(history, 0.6, 0.1), 1.0e-5));
        }
    }
}

// 카메라 이동: 2 texel(화면 0.25)은 속도 크기 1이라 범위 0 — 결과는 새 AO다. 0.0005 UV(화면
// 0.001)는 속도 크기 0.05라 범위 lerp(0.1, 0, 0.05) = 0.095다(목적지 velocity가 같아 비교 1).
TEST(Renderer_GtaoTemporalCameraMotion) {
    SystemAllocator allocator;
    TemporalFixture scene(allocator);
    REQUIRE(scene.Build(0.6f, IntVec2(SceneSide, SceneSide), 0.3f));
    REQUIRE(scene.Run(TemporalParameters(0.25, IntVec2(SceneSide, SceneSide), IntVec2(0, 0),
                                         IntVec2(SceneSide, SceneSide))));
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            CHECK(Near(scene.At(x, y), 0.6, 1.0e-6));
        }
    }

    // 마지막 열·행은 이력 밖 흰 texel을 섞으므로 뺀다(정지 시험이 본다).
    REQUIRE(scene.Run(TemporalParameters(0.001, IntVec2(SceneSide, SceneSide), IntVec2(0, 0),
                                         IntVec2(SceneSide, SceneSide))));
    for (int32 y = 0; y < SceneSide - 1; ++y) {
        for (int32 x = 0; x < SceneSide - 1; ++x) {
            CHECK(Near(scene.At(x, y), LerpDouble(0.505, 0.6, 0.1), 1.0e-4));
        }
    }
}

// velocity: 쓴 표본(x < 표지)은 카메라 이동을 덮는다((0.125, 0) — 이전 UV 2 texel 옆, 범위 0 → 새
// AO). 표지 값이거나 velocity 없음 표지면 카메라 이동만이다(정지 — 0.51).
TEST(Renderer_GtaoTemporalVelocity) {
    SystemAllocator allocator;
    TemporalFixture scene(allocator);
    REQUIRE(scene.Build(0.6f, IntVec2(SceneSide, SceneSide), 0.3f));
    REQUIRE(scene.velocity.TryResize(SceneTexels));
    for (Vec2& value : scene.velocity) {
        value = Vec2(0.125f, 0.0f);
    }

    render::GtaoTemporalParameters parameters = StaticParameters();
    REQUIRE(scene.Run(parameters));
    CHECK(Near(scene.At(5, 5), 0.6, 1.0e-6));

    parameters.velocityMissing = true;
    REQUIRE(scene.Run(parameters));
    CHECK(Near(scene.At(5, 5), 0.51, 1.0e-5));

    parameters.velocityMissing = false;
    for (Vec2& value : scene.velocity) {
        value = Vec2(render::RendererVelocityNotWrittenMarker, 0.0f);
    }

    REQUIRE(scene.Run(parameters));
    CHECK(Near(scene.At(5, 5), 0.51, 1.0e-5));
}

// 새 AO는 texel 좌표 p + 0.625의 bilinear(축마다 0.875·0.125, 사각형으로 자름)다(blend 1 — 결과 =
// 새 AO). 사각형 밖은 쓰지 않는다.
TEST(Renderer_GtaoTemporalInputBilinear) {
    SystemAllocator allocator;
    TemporalFixture scene(allocator);
    REQUIRE(scene.Build(0.0f, IntVec2(SceneSide, SceneSide), 0.5f));
    const auto pattern = [](int32 x, int32 y) noexcept {
        return static_cast<float>(x) / 32.0f + static_cast<float>(y) / 64.0f;
    };
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            scene.input[static_cast<usize>(y) * SceneSide + x] = pattern(x, y);
        }
    }

    const render::PostSettings post;
    const render::GtaoParameters inner = render::ComputeGtaoParameters(
        post, ViewInputs(IntVec2(4, 4), IntVec2(8, 8)), 2, IntVec2(SceneSide, SceneSide), 0);
    render::GtaoTemporalParameters parameters = render::ComputeGtaoTemporalParameters(
        inner, Mat4d::Identity(), false, IntVec2(SceneSide, SceneSide), IntVec2(4, 4),
        IntVec2(8, 8));
    parameters.blendWeight = 1.0f;
    for (float& value : scene.out) {
        value = -1.0f;
    }

    REQUIRE(scene.Run(parameters));
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            const bool inside = x >= 4 && x < 12 && y >= 4 && y < 12;
            if (!inside) {
                CHECK(scene.At(x, y) == -1.0f);
                continue;
            }

            const int32 x1 = x + 1 < 12 ? x + 1 : 11;
            const int32 y1 = y + 1 < 12 ? y + 1 : 11;
            const double top = LerpDouble(pattern(x, y), pattern(x1, y), 0.125);
            const double bottom = LerpDouble(pattern(x, y1), pattern(x1, y1), 0.125);
            CHECK(Near(scene.At(x, y), LerpDouble(top, bottom, 0.125), 1.0e-6));
        }
    }
}

} // namespace ground_truth_occlusion_tests_file
