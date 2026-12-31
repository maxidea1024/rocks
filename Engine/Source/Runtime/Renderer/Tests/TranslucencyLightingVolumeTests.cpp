#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/AtmosphereTransmittance.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/LightFunctionAtlas.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <TestSupport/Test.h>

// TLV1 시험이다(Docs/Design/Renderer 52.5절): cascade 경계(UE CalcTranslucencyLightingVolumeBounds
// — 기본 FOV, 원근 적응·snap, 반경 0, 위치 고정, 음수 좌표 snap), 상수 slot 값, history 갱신, 표본
// 식(UV·cascade lerp, SH 두 band NonDirectional·Directional — UE SHCommon 기저). TLV2 시험(52.6절):
// 주입 후보 모으기, voxel 범위(UE CalculateLightVolumeBounds — trunc·clamp), 항목·dispatch(batch
// 묶음), voxel 하나의 CPU 주입 식.
using namespace rocks;

namespace translucency_lighting_volume_tests_file {

constexpr double VolumeTolerance = 1.0e-9;

bool VolumeNear(double value, double expected, double tolerance = VolumeTolerance) noexcept {
    return math::Abs(value - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

bool VolumeNear(const Vec3d& value, const Vec3d& expected,
                double tolerance = VolumeTolerance) noexcept {
    return VolumeNear(value.x, expected.x, tolerance) &&
           VolumeNear(value.y, expected.y, tolerance) && VolumeNear(value.z, expected.z, tolerance);
}

// 표본 식 시험의 여유다(상수가 float — 1 ÷ 200 float 오차).
constexpr double UvTolerance = 1.0e-6;

render::RenderView MakeVolumeView(const Vec3d& location, double yaw, int32 width,
                                  int32 height) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.cameraLocation = location;
    desc.cameraRotation = Rotator<double>(0.0, yaw, 0.0);
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(width, height);
    desc.bufferSize = IntVec2(width, height);
    return render::MakeRenderView(desc).Value();
}

// 시험 쪽에서 다시 쓴 UE 식이다(축은 forward·right·up 단위 벡터, tan 길이와 종횡비).
render::TranslucencyLightingVolumeCascade ExpectedCascade(const Vec3d& origin, const Vec3d& forward,
                                                          const Vec3d& right, const Vec3d& up,
                                                          double start, double end, double tanFov,
                                                          double aspect, double outer,
                                                          int32 dim) noexcept {
    const double cap = math::Sqrt(math::Max(1.0, 3.0 * outer * outer));
    const double startH = math::Min(cap, start * tanFov);
    const double endH = math::Min(cap, end * tanFov);
    Vec3d vertices[8];
    uint32 count = 0;
    for (const double distance : {start, end}) {
        const double horizontal = distance == start ? startH : endH;
        const double vertical = horizontal / aspect;
        for (const double sx : {1.0, -1.0}) {
            for (const double sy : {1.0, -1.0}) {
                vertices[count++] =
                    origin + forward * distance + right * (sx * horizontal) + up * (sy * vertical);
            }
        }
    }

    Vec3d center(0.0, 0.0, 0.0);
    for (uint32 index = 0; index < 8; ++index) {
        center = center + vertices[index] * (index > 3 ? 1.0 / 4.4 : 1.0 / 44.0);
    }

    double radiusSquared = 0.0;
    for (const Vec3d& vertex : vertices) {
        radiusSquared = math::Max(radiusSquared, (center - vertex).LengthSquared());
    }

    render::TranslucencyLightingVolumeCascade cascade;
    if (radiusSquared <= 0.0) {
        cascade.min = center;
        return cascade;
    }

    const double radius = math::Sqrt(radiusSquared);
    const double snap = 2.0 * radius / dim;
    const Vec3d snapped(center.x - math::Fmod(center.x, snap),
                        center.y - math::Fmod(center.y, snap),
                        center.z - math::Fmod(center.z, snap));
    cascade.min = snapped - Vec3d(radius, radius, radius);
    cascade.size = Vec3d(2.0 * radius, 2.0 * radius, 2.0 * radius);
    return cascade;
}

bool CascadeNear(const render::TranslucencyLightingVolumeCascade& value,
                 const render::TranslucencyLightingVolumeCascade& expected) noexcept {
    return VolumeNear(value.min, expected.min) && VolumeNear(value.size, expected.size);
}

// 기본(적응 끔): FOV π/4·종횡비 1, cascade 0 = 0–1500, 1 = 1500–5000. 카메라는 +X(yaw 0)·+Y(yaw
// 90)를 보고, 중심은 voxel 크기(2r ÷ Dim) 배수로 0 쪽 내림(음수 좌표 포함 — UE x − fmod(x, s))이다.
TEST(Renderer_TranslucencyLightingVolumeBoundsDefault) {
    const render::TranslucencyLightingVolumeSettings settings;
    const Vec3d location(-123456.75, 98765.5, -321.25);
    const render::RenderView front = MakeVolumeView(location, 0.0, 512, 256);
    render::TranslucencyLightingVolumeBounds bounds;
    render::ComputeTranslucencyLightingVolumeBounds(front, settings, nullptr, bounds);
    const Vec3d x(1.0, 0.0, 0.0);
    const Vec3d y(0.0, 1.0, 0.0);
    const Vec3d z(0.0, 0.0, 1.0);
    CHECK(CascadeNear(bounds.cascades[0],
                      ExpectedCascade(location, x, y, z, 0.0, 1500.0, 1.0, 1.0, 5000.0, 64)));
    CHECK(CascadeNear(bounds.cascades[1],
                      ExpectedCascade(location, x, y, z, 1500.0, 5000.0, 1.0, 1.0, 5000.0, 64)));
    // 중심은 카메라 앞(+X)에 있고 snap은 0 쪽이다(x 음수 → 올림).
    const double radius = bounds.cascades[0].size.x * 0.5;
    const double centerX = bounds.cascades[0].min.x + radius;
    const double snap = radius * 2.0 / 64.0;
    const double remainder = math::Abs(math::Fmod(centerX, snap));
    CHECK(centerX > location.x);
    CHECK(remainder < 1.0e-6 * snap || snap - remainder < 1.0e-6 * snap);

    const render::RenderView side = MakeVolumeView(location, 90.0, 512, 256);
    render::ComputeTranslucencyLightingVolumeBounds(side, settings, nullptr, bounds);
    CHECK(CascadeNear(bounds.cascades[1],
                      ExpectedCascade(location, y, -x, z, 1500.0, 5000.0, 1.0, 1.0, 5000.0, 64)));
    CHECK(bounds.cascades[1].min.y + bounds.cascades[1].size.y * 0.5 > location.y + 1500.0);
}

// 원근 적응: atan(1 ÷ P00) = 45°를 min FOV로 자르고 snap 10° 단위로 올린다(45 → 50°), 종횡비 =
// P11 ÷ P00(512 × 256 → 2). min FOV 55°면 55 → 60°이다(snap 배수 경계는 피한다 — fmod 반올림).
// Dim은 snap 크기를 바꾼다.
TEST(Renderer_TranslucencyLightingVolumeBoundsAdaptToPerspective) {
    render::TranslucencyLightingVolumeSettings settings;
    settings.adaptToPerspective = true;
    settings.dim = 32;
    const Vec3d location(1000.0, 2000.0, 300.0);
    const render::RenderView view = MakeVolumeView(location, 0.0, 512, 256);
    render::TranslucencyLightingVolumeBounds bounds;
    render::ComputeTranslucencyLightingVolumeBounds(view, settings, nullptr, bounds);
    const Vec3d x(1.0, 0.0, 0.0);
    const Vec3d y(0.0, 1.0, 0.0);
    const Vec3d z(0.0, 0.0, 1.0);
    const double tan50 = math::Tan(math::DegreesToRadians(50.0));
    CHECK(CascadeNear(bounds.cascades[0],
                      ExpectedCascade(location, x, y, z, 0.0, 1500.0, tan50, 2.0, 5000.0, 32)));
    CHECK(CascadeNear(bounds.cascades[1],
                      ExpectedCascade(location, x, y, z, 1500.0, 5000.0, tan50, 2.0, 5000.0, 32)));

    settings.minFov = 55.0f;
    render::ComputeTranslucencyLightingVolumeBounds(view, settings, nullptr, bounds);
    const double tan60 = math::Tan(math::DegreesToRadians(60.0));
    CHECK(CascadeNear(bounds.cascades[1],
                      ExpectedCascade(location, x, y, z, 1500.0, 5000.0, tan60, 2.0, 5000.0, 32)));

    // snap 0(UE Fmod 나눗수 0 → 0)이면 FOV에 0을 더해 그대로다(55°).
    settings.fovSnapFactor = 0.0f;
    render::ComputeTranslucencyLightingVolumeBounds(view, settings, nullptr, bounds);
    const double tan55 = math::Tan(math::DegreesToRadians(55.0));
    CHECK(CascadeNear(bounds.cascades[1],
                      ExpectedCascade(location, x, y, z, 1500.0, 5000.0, tan55, 2.0, 5000.0, 32)));
}

// inner 0이면 cascade 0의 꼭짓점이 모두 카메라라 반경 0 — 한 점 상자(크기 0)다(카메라가 원점이면
// 가중 중심이 정확히 0이다 — 다른 위치는 가중치 반올림으로 반경이 0이 아닐 수 있고 UE도 같다).
// 위치 고정이면 history 경계 그대로이고(history 없으면 계산한다), history 갱신은 min·크기·voxel
// 크기를 담는다.
TEST(Renderer_TranslucencyLightingVolumeBoundsDegenerateAndFrozen) {
    render::TranslucencyLightingVolumeSettings settings;
    settings.innerDistance = 0.0f;
    const Vec3d origin(0.0, 0.0, 0.0);
    const render::RenderView atOrigin = MakeVolumeView(origin, 0.0, 64, 64);
    render::TranslucencyLightingVolumeBounds bounds;
    render::ComputeTranslucencyLightingVolumeBounds(atOrigin, settings, nullptr, bounds);
    CHECK(bounds.cascades[0].min == origin);
    CHECK(bounds.cascades[0].size == Vec3d(0.0, 0.0, 0.0));
    CHECK(bounds.cascades[1].size.x > 0.0);
    // 크기 0 cascade의 1 ÷ 크기는 무한이고 voxel 크기는 0이다(52.5절 개정 558 — 셰이더는 그
    // cascade를 읽지 않게 lerp가 정한다).
    render::TranslucencyLightingVolumeConstants degenerate{};
    render::FillTranslucencyLightingVolumeConstants(atOrigin, bounds, settings, degenerate);
    CHECK(!math::IsFinite(degenerate.translucencyLightingVolumeInvSizeInner.x) &&
          degenerate.translucencyLightingVolumeInvSizeInner.w == 0.0f);

    // 직교 투영은 원근 적응을 켜도 기본 FOV다(UE IsPerspectiveProjection 거짓).
    render::ViewDesc orthoDesc;
    orthoDesc.id = render::ViewId{SlotHandle{0, 1}};
    orthoDesc.projection = render::ViewProjection::Orthographic;
    orthoDesc.orthoWidth = 2000.0;
    orthoDesc.nearPlane = 10.0;
    orthoDesc.renderSize = IntVec2(64, 32);
    orthoDesc.bufferSize = IntVec2(64, 32);
    const render::RenderView ortho = render::MakeRenderView(orthoDesc).Value();
    render::TranslucencyLightingVolumeSettings adapt;
    adapt.adaptToPerspective = true;
    render::TranslucencyLightingVolumeBounds adapted;
    render::TranslucencyLightingVolumeBounds plain;
    render::ComputeTranslucencyLightingVolumeBounds(ortho, adapt, nullptr, adapted);
    render::ComputeTranslucencyLightingVolumeBounds(
        ortho, render::TranslucencyLightingVolumeSettings{}, nullptr, plain);
    CHECK(adapted.cascades[1].min == plain.cascades[1].min &&
          adapted.cascades[1].size == plain.cascades[1].size);

    const Vec3d location(10.0, 20.0, 30.0);
    const render::RenderView view = MakeVolumeView(location, 0.0, 64, 64);
    render::ComputeTranslucencyLightingVolumeBounds(view, settings, nullptr, bounds);
    CHECK(VolumeNear(bounds.cascades[0].min, location));
    constexpr double RoundedRadiusTolerance = 1e-9;
    CHECK(bounds.cascades[0].size.x < RoundedRadiusTolerance);

    render::TranslucencyLightingVolumeHistory history;
    settings = render::TranslucencyLightingVolumeSettings{};
    render::ComputeTranslucencyLightingVolumeBounds(view, settings, &history, bounds);
    render::UpdateTranslucencyLightingVolumeHistory(bounds, settings.dim, history);
    for (uint32 cascade = 0; cascade < render::TranslucencyLightingVolumeCascadeCount; ++cascade) {
        CHECK(history.min[cascade] == bounds.cascades[cascade].min);
        CHECK(history.size[cascade] == bounds.cascades[cascade].size);
        CHECK(history.voxelSize[cascade] ==
              static_cast<double>(static_cast<float>(bounds.cascades[cascade].size.x / 64.0)));
    }

    settings.freezePosition = true;
    const render::RenderView moved = MakeVolumeView(Vec3d(5000.0, 0.0, 0.0), 45.0, 64, 64);
    render::TranslucencyLightingVolumeBounds frozen;
    render::ComputeTranslucencyLightingVolumeBounds(moved, settings, &history, frozen);
    CHECK(frozen.cascades[1].min == bounds.cascades[1].min);
    CHECK(frozen.cascades[1].size == bounds.cascades[1].size);
    render::ComputeTranslucencyLightingVolumeBounds(moved, settings, nullptr, frozen);
    CHECK(!(frozen.cascades[1].min == bounds.cascades[1].min));

    // 처음 history(0)면 원점 크기 0이다(UE view state 0 초기값).
    const render::TranslucencyLightingVolumeHistory empty;
    render::ComputeTranslucencyLightingVolumeBounds(moved, settings, &empty, frozen);
    CHECK(frozen.cascades[0].min == Vec3d(0.0, 0.0, 0.0) &&
          frozen.cascades[0].size == Vec3d(0.0, 0.0, 0.0));
}

// 상수 slot: min = (translated min, 1 ÷ Dim), invSize = (1 ÷ 크기, voxel 크기), parameters.x = 위치
// offset 반경. translated = world − 카메라 위치다.
TEST(Renderer_TranslucencyLightingVolumeConstants) {
    render::TranslucencyLightingVolumeSettings settings;
    settings.positionOffsetRadius = 7.5f;
    const Vec3d location(1.0e6 + 0.5, -2.0e5, 50.0);
    const render::RenderView view = MakeVolumeView(location, 30.0, 320, 180);
    render::TranslucencyLightingVolumeBounds bounds;
    render::ComputeTranslucencyLightingVolumeBounds(view, settings, nullptr, bounds);
    render::TranslucencyLightingVolumeConstants constants{};
    render::FillTranslucencyLightingVolumeConstants(view, bounds, settings, constants);
    const shader::ShaderFloat4 mins[2] = {constants.translucencyLightingVolumeMinInner,
                                          constants.translucencyLightingVolumeMinOuter};
    const shader::ShaderFloat4 invSizes[2] = {constants.translucencyLightingVolumeInvSizeInner,
                                              constants.translucencyLightingVolumeInvSizeOuter};
    for (uint32 cascade = 0; cascade < 2; ++cascade) {
        const Vec3d translated = bounds.cascades[cascade].min - location;
        CHECK(mins[cascade].x == static_cast<float>(translated.x) &&
              mins[cascade].y == static_cast<float>(translated.y) &&
              mins[cascade].z == static_cast<float>(translated.z));
        CHECK(mins[cascade].w == 1.0f / 64.0f);
        const float size = static_cast<float>(bounds.cascades[cascade].size.x);
        CHECK(invSizes[cascade].x == 1.0f / size && invSizes[cascade].z == 1.0f / size);
        CHECK(invSizes[cascade].w == static_cast<float>(bounds.cascades[cascade].size.x / 64.0));
    }

    CHECK(constants.translucencyLightingVolumeParameters.x == 7.5f &&
          constants.translucencyLightingVolumeParameters.y == 0.0f);
}

// UV·lerp(UE ComputeVolumeUVs): inner 중심은 UV 0.5·lerp 1, 경계 안 1/12 지점은 lerp 0.5, 밖은 0.
// offset은 voxel 크기 배다.
TEST(Renderer_TranslucencyLightingVolumeUvs) {
    render::TranslucencyLightingVolumeConstants space{};
    space.translucencyLightingVolumeMinInner =
        shader::ShaderFloat4{-100.0f, -100.0f, -100.0f, 0.0f};
    space.translucencyLightingVolumeInvSizeInner =
        shader::ShaderFloat4{1.0f / 200.0f, 1.0f / 200.0f, 1.0f / 200.0f, 10.0f};
    space.translucencyLightingVolumeMinOuter =
        shader::ShaderFloat4{-400.0f, -400.0f, -400.0f, 0.0f};
    space.translucencyLightingVolumeInvSizeOuter =
        shader::ShaderFloat4{1.0f / 800.0f, 1.0f / 800.0f, 1.0f / 800.0f, 40.0f};
    const Vec3d zero(0.0, 0.0, 0.0);
    const render::TranslucencyVolumeUvs center =
        render::ComputeTranslucencyVolumeUvs(space, zero, zero);
    CHECK(VolumeNear(center.inner, Vec3d(0.5, 0.5, 0.5), UvTolerance));
    CHECK(VolumeNear(center.outer, Vec3d(0.5, 0.5, 0.5), UvTolerance));
    CHECK(VolumeNear(center.lerpFactor, 1.0, UvTolerance));

    // inner UV x = 1/12(경계에서 1/12 안쪽 — saturate(1/12 × 6) = 0.5).
    const render::TranslucencyVolumeUvs edge =
        render::ComputeTranslucencyVolumeUvs(space, Vec3d(-100.0 + 200.0 / 12.0, 0.0, 0.0), zero);
    CHECK(VolumeNear(edge.lerpFactor, 0.5, UvTolerance));
    const render::TranslucencyVolumeUvs outside =
        render::ComputeTranslucencyVolumeUvs(space, Vec3d(150.0, 0.0, 0.0), zero);
    CHECK(outside.lerpFactor == 0.0);

    // offset (1, 0, −2) voxel = inner (10, 0, −20) cm, outer (40, 0, −80) cm.
    const render::TranslucencyVolumeUvs offset =
        render::ComputeTranslucencyVolumeUvs(space, zero, Vec3d(1.0, 0.0, -2.0));
    CHECK(VolumeNear(offset.inner, Vec3d(110.0 / 200.0, 0.5, 80.0 / 200.0), UvTolerance));
    CHECK(VolumeNear(offset.outer, Vec3d(440.0 / 800.0, 0.5, 320.0 / 800.0), UvTolerance));
}

// SH(UE SHCommon): 기저 (0.282095, −0.488603·y, 0.488603·z, −0.488603·x), NonDirectional = rgb ×
// 0.282095 × π, Directional = 채널마다 max(0, a·0.282095·π + (d × 정규화 색)·basis1 × 2π/3), a
// 그대로.
TEST(Renderer_TranslucencyLightingVolumeSphericalHarmonics) {
    const Vec4d basis = render::TranslucencyVolumeSHBasis(Vec3d(0.6, 0.0, 0.8));
    CHECK(VolumeNear(basis.x, 0.282095) && VolumeNear(basis.y, 0.0) &&
          VolumeNear(basis.z, 0.488603 * 0.8) && VolumeNear(basis.w, -0.488603 * 0.6));

    const Vec4d ambient(1.0, 2.0, 3.0, 0.25);
    const double pi = math::Pi<double>;
    const Vec4d nonDirectional = render::TranslucencyVolumeLightingNonDirectional(ambient);
    CHECK(VolumeNear(nonDirectional.x, 0.282095 * pi) &&
          VolumeNear(nonDirectional.z, 3.0 * 0.282095 * pi) && nonDirectional.w == 0.25);

    // directional 0이면 법선과 무관하게 SH1과 같다.
    const Vec4d flat = render::TranslucencyVolumeLightingDirectional(ambient, Vec3d(0.0, 0.0, 0.0),
                                                                     Vec3d(0.0, 0.0, 1.0), 1.0);
    CHECK(VolumeNear(flat.x, nonDirectional.x) && VolumeNear(flat.y, nonDirectional.y) &&
          flat.w == 0.25);

    const Vec3d directional(0.5, -0.25, 1.5);
    const Vec3d normal(0.0, 0.6, 0.8);
    const double intensity = 0.75;
    const Vec4d lit =
        render::TranslucencyVolumeLightingDirectional(ambient, directional, normal, intensity);
    const double luminance = 1.0 * 0.2126390059 + 2.0 * 0.7151686788 + 3.0 * 0.0721923154 + 0.00001;
    const Vec3d n = normal * intensity;
    const double band1 = -0.488603 * n.y * directional.x + 0.488603 * n.z * directional.y -
                         0.488603 * n.x * directional.z;
    const double channels[3] = {1.0, 2.0, 3.0};
    const double got[3] = {lit.x, lit.y, lit.z};
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double expected = channels[channel] * 0.282095 * pi +
                                channels[channel] / luminance * band1 * 2.0 * pi / 3.0;
        CHECK(VolumeNear(got[channel], math::Max(0.0, expected)));
    }

    // 음수는 0으로 자른다(ambient 작고 방향 반대).
    const Vec4d dark = render::TranslucencyVolumeLightingDirectional(
        Vec4d(0.01, 0.01, 0.01, 0.0), Vec3d(0.0, 0.0, 10.0), Vec3d(1.0, 0.0, 0.0), 1.0);
    CHECK(dark.x == 0.0 && dark.y == 0.0 && dark.z == 0.0);
}

// 주입 시험 cascade: inner (−200)³–(200)³, outer (−800)³–(800)³, Dim 8(voxel 50·200)이다.
constexpr int32 InjectDim = 8;

render::TranslucencyLightingVolumeBounds InjectBounds() noexcept {
    render::TranslucencyLightingVolumeBounds bounds;
    bounds.cascades[0].min = Vec3d(-200.0, -200.0, -200.0);
    bounds.cascades[0].size = Vec3d(400.0, 400.0, 400.0);
    bounds.cascades[1].min = Vec3d(-800.0, -800.0, -800.0);
    bounds.cascades[1].size = Vec3d(1600.0, 1600.0, 1600.0);
    return bounds;
}

render::TranslucencyLightingVolumeConstants InjectSpace() noexcept {
    render::TranslucencyLightingVolumeConstants space{};
    const float invDim = 1.0f / static_cast<float>(InjectDim);
    space.translucencyLightingVolumeMinInner =
        shader::ShaderFloat4{-200.0f, -200.0f, -200.0f, invDim};
    space.translucencyLightingVolumeMinOuter =
        shader::ShaderFloat4{-800.0f, -800.0f, -800.0f, invDim};
    space.translucencyLightingVolumeInvSizeInner =
        shader::ShaderFloat4{1.0f / 400.0f, 1.0f / 400.0f, 1.0f / 400.0f, 50.0f};
    space.translucencyLightingVolumeInvSizeOuter =
        shader::ShaderFloat4{1.0f / 1600.0f, 1.0f / 1600.0f, 1.0f / 1600.0f, 200.0f};
    return space;
}

render::TranslucencyLightingVolumeLight Candidate(uint32 index, const Vec3d& center, double radius,
                                                  bool directional = false,
                                                  bool rect = false) noexcept {
    render::TranslucencyLightingVolumeLight light;
    light.lightIndex = index;
    light.center = center;
    light.radius = radius;
    light.directional = directional;
    light.rect = rect;
    return light;
}

// 한 항목의 uint 일곱이 (번호, min, max)이고 그림자 선택이 0인가다.
bool EntryIs(const render::TranslucencyLightingVolumeInjection& injection, uint32 entry,
             uint32 index, const IntVec3& min, const IntVec3& max) noexcept {
    const uint32* values = injection.entries.Data() +
                           usize{entry} * render::TranslucencyLightingVolumeInjectEntryUints;
    return values[0] == index && values[1] == static_cast<uint32>(min.x) &&
           values[2] == static_cast<uint32>(min.y) && values[3] == static_cast<uint32>(min.z) &&
           values[4] == static_cast<uint32>(max.x) && values[5] == static_cast<uint32>(max.y) &&
           values[6] == static_cast<uint32>(max.z) &&
           (values[7] & render::TranslucencyLightingVolumeInjectEntryShadowMask) == 0u;
}

// 항목 하나가 batch 항목인가다(선택 bit 16 — 52.8절 TLV3b).
bool EntryBatched(const render::TranslucencyLightingVolumeInjection& injection,
                  uint32 entry) noexcept {
    return (injection
                .entries[usize{entry} * render::TranslucencyLightingVolumeInjectEntryUints + 7] &
            render::TranslucencyLightingVolumeInjectEntryBatched) != 0u;
}

render::TranslucencyVolumeInjectOptions Accurate() noexcept {
    return render::TranslucencyVolumeInjectOptions{};
}

render::TranslucencyVolumeInjectOptions RectAsSpot() noexcept {
    render::TranslucencyVolumeInjectOptions options;
    options.accurateRect = false;
    return options;
}

// 항목 하나의 그림자 선택(여덟째 uint의 아래 16 bit)이다.
uint32 EntryShadow(const render::TranslucencyLightingVolumeInjection& injection,
                   uint32 entry) noexcept {
    return injection
               .entries[usize{entry} * render::TranslucencyLightingVolumeInjectEntryUints + 7] &
           render::TranslucencyLightingVolumeInjectEntryShadowMask;
}

// 그림자 map 밖 그림자 항 표본 콜백의 기록이다(52.8절 TLV3b — 광원 함수 0.5, 구름 투과율 0.2,
// HV 투과율 0.25를 돌려주고 마지막 위치·번호를 남긴다).
struct InjectFactorProbe {
    mutable Vec3d lightFunctionAt;
    mutable Vec3d heterogeneousAt;
    mutable uint32 lightFunctionCalls = 0;
    mutable uint32 cloudCalls = 0;
    mutable uint32 atmosphere = 0;
    mutable uint32 heterogeneousCalls = 0;
    mutable uint32 record = 0;
    mutable Vec3d virtualShadowAt;
    mutable uint32 virtualShadowCalls = 0;
    mutable uint32 virtualShadowLight = 0;
};

constexpr double ProbeLightFunction = 0.5;
constexpr double ProbeCloud = 0.2;
constexpr double ProbeHeterogeneous = 0.25;
constexpr double ProbeVirtualShadow = 0.75;

render::TranslucencyVolumeInjectSamplers ProbeSamplers(const InjectFactorProbe& probe) noexcept {
    render::TranslucencyVolumeInjectSamplers samplers;
    samplers.context = &probe;
    samplers.lightFunction = [](const void* context, uint32, const Vec3d& position) noexcept {
        const auto* recorded = static_cast<const InjectFactorProbe*>(context);
        recorded->lightFunctionAt = position;
        ++recorded->lightFunctionCalls;
        return ProbeLightFunction;
    };
    samplers.cloudTransmittance = [](const void* context, uint32 atmosphere,
                                     const Vec3d&) noexcept {
        const auto* recorded = static_cast<const InjectFactorProbe*>(context);
        recorded->atmosphere = atmosphere;
        ++recorded->cloudCalls;
        return ProbeCloud;
    };
    samplers.heterogeneousVolume = [](const void* context, uint32 record,
                                      const Vec3d& position) noexcept {
        const auto* recorded = static_cast<const InjectFactorProbe*>(context);
        recorded->record = record;
        recorded->heterogeneousAt = position;
        ++recorded->heterogeneousCalls;
        return ProbeHeterogeneous;
    };
    samplers.virtualShadow = [](const void* context, uint32 lightIndex,
                                const Vec3d& position) noexcept {
        const auto* recorded = static_cast<const InjectFactorProbe*>(context);
        recorded->virtualShadowLight = lightIndex;
        recorded->virtualShadowAt = position;
        ++recorded->virtualShadowCalls;
        return ProbeVirtualShadow;
    };
    return samplers;
}

// 그림자 view 하나를 채운다(행렬 넷, 사상, bounds, 칸 6, 칸 7, atlas 4 — depth bias).
void SetShadowView(shader::ShaderFloat4* view, const shader::ShaderFloat4 (&matrix)[4],
                   const shader::ShaderFloat4& mapping, const shader::ShaderFloat4& parameters,
                   const shader::ShaderFloat4& seventh, float depthBias) noexcept {
    for (uint32 row = 0; row < 4; ++row) {
        view[row] = matrix[row];
    }

    view[4] = mapping;
    view[5] = shader::ShaderFloat4{0.0f, 0.0f, 1.0f, 1.0f};
    view[6] = parameters;
    view[7] = seventh;
    view[8] = shader::ShaderFloat4{4.0f, 0.25f, 0.0f, depthBias};
}

bool DispatchIs(const render::TranslucencyLightingVolumeInjectDispatch& dispatch, uint32 cascade,
                uint32 first, uint32 count) noexcept {
    return dispatch.cascade == cascade && dispatch.firstEntry == first &&
           dispatch.entryCount == count;
}

// voxel 범위: (중심 ± 반경 − min) ÷ voxel을 0 쪽으로 자르고(UE TruncToInt) max에 1을 더해
// [0, Dim]으로 자른다. 세 축 중 하나라도 비면 무효, directional은 볼륨 전체, voxel 크기 0이면
// 무효다.
TEST(Renderer_TranslucencyLightingVolumeLightVoxelRange) {
    const render::TranslucencyLightingVolumeBounds bounds = InjectBounds();
    IntVec3 min;
    IntVec3 max;
    CHECK(render::TranslucencyLightingVolumeLightVoxelRange(
        bounds.cascades[0], InjectDim, Candidate(0, Vec3d(10.0, -60.0, 120.0), 70.0), min, max));
    CHECK(min == IntVec3(2, 1, 5) && max == IntVec3(6, 5, 8));

    // 볼륨 왼쪽 밖이라도 −0.2는 0으로 잘려 첫 칸을 덮는다(UE와 같은 trunc).
    CHECK(render::TranslucencyLightingVolumeLightVoxelRange(
        bounds.cascades[0], InjectDim, Candidate(0, Vec3d(-260.0, 0.0, 0.0), 50.0), min, max));
    CHECK(min.x == 0 && max.x == 1);
    CHECK(!render::TranslucencyLightingVolumeLightVoxelRange(
        bounds.cascades[0], InjectDim, Candidate(0, Vec3d(-300.0, 0.0, 0.0), 50.0), min, max));

    CHECK(render::TranslucencyLightingVolumeLightVoxelRange(
        bounds.cascades[1], InjectDim, Candidate(0, Vec3d(), 0.0, true), min, max));
    CHECK(min == IntVec3(0, 0, 0) && max == IntVec3(InjectDim, InjectDim, InjectDim));

    render::TranslucencyLightingVolumeCascade empty;
    CHECK(!render::TranslucencyLightingVolumeLightVoxelRange(
        empty, InjectDim, Candidate(0, Vec3d(), 100.0), min, max));
}

// 항목·dispatch: cascade 0 먼저, cascade마다 batch 묶음(local ∧ (rect 아님 ∨ 정확한 rect)) 다음
// 따로 광원(후보 순서)이다. 두 cascade 밖 광원은 항목이 없다.
TEST(Renderer_TranslucencyLightingVolumeInjectionEntries) {
    SystemAllocator allocator;
    const render::TranslucencyLightingVolumeBounds bounds = InjectBounds();
    const render::TranslucencyLightingVolumeLight lights[] = {
        Candidate(0, Vec3d(), 0.0, true), Candidate(1, Vec3d(10.0, -60.0, 120.0), 70.0),
        Candidate(2, Vec3d(0.0, 0.0, 0.0), 100.0, false, true),
        Candidate(3, Vec3d(5000.0, 0.0, 0.0), 100.0)};
    render::TranslucencyLightingVolumeSettings settings;
    settings.dim = InjectDim;
    render::TranslucencyLightingVolumeInjection injection(allocator);
    REQUIRE(
        render::BuildTranslucencyLightingVolumeInjection(bounds, settings, lights, {}, injection));
    REQUIRE(injection.entries.Size() == 6 * render::TranslucencyLightingVolumeInjectEntryUints);
    REQUIRE(injection.dispatches.Size() == 4);
    CHECK(DispatchIs(injection.dispatches[0], 0, 0, 2));
    CHECK(DispatchIs(injection.dispatches[1], 0, 2, 1));
    CHECK(DispatchIs(injection.dispatches[2], 1, 3, 2));
    CHECK(DispatchIs(injection.dispatches[3], 1, 5, 1));
    CHECK(EntryIs(injection, 0, 1, IntVec3(2, 1, 5), IntVec3(6, 5, 8)));
    // rect: (±100 + 200) ÷ 50 = 2·6 → [2, 7)이다.
    CHECK(EntryIs(injection, 1, 2, IntVec3(2, 2, 2), IntVec3(7, 7, 7)));
    CHECK(EntryIs(injection, 2, 0, IntVec3(0, 0, 0), IntVec3(8, 8, 8)));
    // outer voxel 200: x (−60 + 800) ÷ 200 = 3.7 → 3·(80 + 800) ÷ 200 = 4.4 → 5, z 4.25 → 4·4.95 →
    // 5다.
    CHECK(EntryIs(injection, 3, 1, IntVec3(3, 3, 4), IntVec3(5, 5, 5)));
    // batch 묶음 항목만 batch 표지가 켜진다(52.8절 TLV3b).
    CHECK(EntryBatched(injection, 0) && EntryBatched(injection, 1) && !EntryBatched(injection, 2));
    CHECK(EntryBatched(injection, 3) && EntryBatched(injection, 4) && !EntryBatched(injection, 5));
    // dispatch batch 표지는 batch 묶음만이다(52.11절 TLV5b3 — 표지 갈래가 나눈다).
    CHECK(injection.dispatches[0].batched && !injection.dispatches[1].batched &&
          injection.dispatches[2].batched && !injection.dispatches[3].batched);

    // rect를 spot으로 읽으면 rect는 따로다.
    settings.accurateRectLights = false;
    REQUIRE(
        render::BuildTranslucencyLightingVolumeInjection(bounds, settings, lights, {}, injection));
    REQUIRE(injection.dispatches.Size() == 6);
    CHECK(DispatchIs(injection.dispatches[0], 0, 0, 1));
    CHECK(DispatchIs(injection.dispatches[1], 0, 1, 1) &&
          DispatchIs(injection.dispatches[2], 0, 2, 1));
    CHECK(EntryIs(injection, 0, 1, IntVec3(2, 1, 5), IntVec3(6, 5, 8)));
    CHECK(EntryIs(injection, 1, 0, IntVec3(0, 0, 0), IntVec3(8, 8, 8)));
    CHECK(EntryIs(injection, 2, 2, IntVec3(2, 2, 2), IntVec3(7, 7, 7)));

    // batch를 끄면 모두 따로(후보 순서)다.
    settings.batch = false;
    settings.accurateRectLights = true;
    REQUIRE(
        render::BuildTranslucencyLightingVolumeInjection(bounds, settings, lights, {}, injection));
    REQUIRE(injection.dispatches.Size() == 6);
    for (uint32 index = 0; index < 6; ++index) {
        CHECK(DispatchIs(injection.dispatches[index], index / 3, index, 1));
    }

    CHECK(EntryIs(injection, 0, 0, IntVec3(0, 0, 0), IntVec3(8, 8, 8)));
    CHECK(EntryIs(injection, 1, 1, IntVec3(2, 1, 5), IntVec3(6, 5, 8)));
    for (uint32 index = 0; index < 6; ++index) {
        CHECK(!EntryBatched(injection, index));
    }
}

// voxel 하나의 CPU 주입 식(UE InjectMainPS·InjectBatchMainCS —
// TranslucencyLightingVolumeInject.rsf와 같은 식): directional은 감쇠 1·방향 기여 1, 역제곱 point는
// voxel 반만 민 조명 위치의 창 × 1/(d² + 1), 범위 밖·원뿔 밖·rect 뒤는 0, outer 경계 voxel의 지역
// 광원은 0이다.
TEST(Renderer_TranslucencyLightingVolumeInjectVoxel) {
    const render::TranslucencyLightingVolumeConstants space = InjectSpace();
    render::RenderLightDesc lights[4];
    lights[0].kind = render::RenderLightKind::Directional;
    lights[0].direction = Vec3d(0.0, 0.6, 0.8);
    lights[0].color = Vec3d(2.0, 1.0, 0.5);
    lights[1].kind = render::RenderLightKind::Point;
    lights[1].position = Vec3d(10.0, 20.0, 30.0);
    lights[1].attenuationRadius = 1000.0;
    lights[1].color = Vec3d(1000.0, 500.0, 250.0);
    // spot은 +x로 비춘다(저장 방향은 −x).
    lights[2].kind = render::RenderLightKind::Spot;
    lights[2].position = Vec3d(0.0, 0.0, 0.0);
    lights[2].direction = Vec3d(-1.0, 0.0, 0.0);
    lights[2].attenuationRadius = 300.0;
    lights[2].cosOuterCone = 0.9f;
    lights[2].invCosConeDifference = 20.0f;
    lights[2].color = Vec3d(100.0, 100.0, 100.0);
    // rect는 +z로 비춘다(저장 방향은 −z).
    lights[3].kind = render::RenderLightKind::Rect;
    lights[3].position = Vec3d(0.0, 0.0, 0.0);
    lights[3].direction = Vec3d(0.0, 0.0, -1.0);
    lights[3].tangent = Vec3d(1.0, 0.0, 0.0);
    lights[3].attenuationRadius = 300.0;
    lights[3].sourceRadius = 20.0f;
    lights[3].sourceLength = 10.0f;
    lights[3].color = Vec3d(10.0, 10.0, 10.0);
    shader::ShaderFloat4 data[4 * render::ForwardLightFloat4Count] = {};
    for (uint32 index = 0; index < 4; ++index) {
        render::PackForwardLightData(lights[index], Vec3d(),
                                     data + index * render::ForwardLightFloat4Count, false);
    }

    const uint32 entries[] = {0, 0, 0, 0, 8, 8, 8, 0, //
                              1, 0, 0, 0, 8, 8, 8, 0, //
                              2, 0, 0, 0, 8, 8, 8, 0, //
                              3, 0, 0, 0, 8, 8, 8, 0, //
                              1, 0, 0, 0, 2, 2, 2, 0};
    const double pi = math::Pi<double>;
    const double band0 = 0.282095;
    const double band1 = 0.488603;
    const auto luminance = [](const Vec3d& c) noexcept {
        return c.x * 0.2126390059 + c.y * 0.7151686788 + c.z * 0.0721923154;
    };

    // directional: ambient = 색/π·SH₀, w = 1, directional = 휘도(색/π·SH₁).
    {
        const render::TranslucencyVolumeInjectSample sample =
            render::TranslucencyLightingVolumeInjectVoxel(
                data, entries, render::TranslucencyLightingVolumeInjectDispatch{1, 0, 1}, space,
                IntVec3(0, 0, 0), Accurate());
        const Vec3d lit = lights[0].color / pi;
        const Vec3d L = lights[0].direction;
        CHECK(VolumeNear(sample.ambient.x, lit.x * band0, 1e-5) &&
              VolumeNear(sample.ambient.z, lit.z * band0, 1e-5) && sample.ambient.w == 1.0);
        CHECK(VolumeNear(sample.directional.x, luminance(lit * (-band1 * L.y)), 1e-5));
        CHECK(VolumeNear(sample.directional.y, luminance(lit * (band1 * L.z)), 1e-5));
        CHECK(VolumeNear(sample.directional.z, luminance(lit * (-band1 * L.x)), 1e-5) &&
              sample.directional.w == 0.0);
    }

    // 화소별 대기 투과율 기록(칸 8.y — 53.6절)이 있는 directional은 조명 위치의 기록 색을 쓴다.
    {
        render::RenderSkyAtmosphereDesc atmosphere;
        atmosphere.present = true;
        atmosphere.rayleighScattering = Vec3d(0.01, 0.02, 0.03);
        atmosphere.rayleighDensityExpScale = 0.0f;
        atmosphere.planetCenterKm = Vec3d(0.0, 0.0, -6360.0);
        constexpr uint32 RecordAt = 4 * render::ForwardLightFloat4Count;
        shader::ShaderFloat4
            withRecord[RecordAt + render::AtmosphereTransmittanceRecordFloat4Count] = {};
        for (uint32 index = 0; index < RecordAt; ++index) {
            withRecord[index] = data[index];
        }

        const Vec3d outer(8.0, 4.0, 2.0);
        render::PackAtmosphereTransmittanceRecord(atmosphere, outer, Vec3d(),
                                                  withRecord + RecordAt);
        withRecord[render::AtmosphereTransmittanceRecordCell].y = static_cast<float>(RecordAt);
        const render::TranslucencyVolumeInjectSample sample =
            render::TranslucencyLightingVolumeInjectVoxel(
                withRecord, entries, render::TranslucencyLightingVolumeInjectDispatch{1, 0, 1},
                space, IntVec3(0, 0, 0), Accurate());
        const Vec3d expected = render::EvaluateAtmosphereTransmittanceRecord(
            withRecord + RecordAt, Vec3d(), lights[0].direction);
        CHECK(expected.x > 0.0 && expected.x < 8.0);
        CHECK(VolumeNear(sample.ambient.x, expected.x / pi * band0, 1e-4) &&
              VolumeNear(sample.ambient.z, expected.z / pi * band0, 1e-4) &&
              sample.ambient.w == 1.0);
    }

    // 역제곱 point: inner voxel (4, 4, 4) 중심 (25, 25, 25)다.
    {
        const render::TranslucencyVolumeInjectSample sample =
            render::TranslucencyLightingVolumeInjectVoxel(
                data, entries, render::TranslucencyLightingVolumeInjectDispatch{0, 1, 1}, space,
                IntVec3(4, 4, 4), Accurate());
        const Vec3d P(25.0, 25.0, 25.0);
        const Vec3d toVoxel = lights[1].position - P;
        const Vec3d L = toVoxel / toVoxel.Length();
        const Vec3d lighting = P - L * 25.0;
        const Vec3d toLight = lights[1].position - lighting;
        const double distSqr = toLight.LengthSquared();
        const double ratio = distSqr / (1000.0 * 1000.0);
        const double window = (1.0 - ratio * ratio) * (1.0 - ratio * ratio);
        const double attenuation = window / (distSqr + 1.0);
        const Vec3d lit = lights[1].color * (attenuation / pi);
        CHECK(VolumeNear(sample.ambient.x, lit.x * band0, 1e-5) && sample.ambient.w == 0.0);
        CHECK(VolumeNear(sample.directional.y, luminance(lit * (band1 * L.z)), 1e-5));
    }

    // 항목 범위 밖(번호 4 — [0, 2)³)은 0이다.
    {
        const render::TranslucencyVolumeInjectSample sample =
            render::TranslucencyLightingVolumeInjectVoxel(
                data, entries, render::TranslucencyLightingVolumeInjectDispatch{0, 4, 1}, space,
                IntVec3(4, 4, 4), Accurate());
        CHECK(sample.ambient.x == 0.0 && sample.directional.x == 0.0);
    }

    // outer 경계 voxel(0, 4, 4 — 반경 안)의 지역 광원은 0, 한 칸 안(1, 4, 4)은 빛, directional은
    // 그대로다.
    {
        const render::TranslucencyVolumeInjectSample local =
            render::TranslucencyLightingVolumeInjectVoxel(
                data, entries, render::TranslucencyLightingVolumeInjectDispatch{1, 1, 1}, space,
                IntVec3(0, 4, 4), Accurate());
        const render::TranslucencyVolumeInjectSample inner =
            render::TranslucencyLightingVolumeInjectVoxel(
                data, entries, render::TranslucencyLightingVolumeInjectDispatch{1, 1, 1}, space,
                IntVec3(1, 4, 4), Accurate());
        CHECK(local.ambient.x == 0.0 && inner.ambient.x > 0.0);
        const render::TranslucencyVolumeInjectSample sun =
            render::TranslucencyLightingVolumeInjectVoxel(
                data, entries, render::TranslucencyLightingVolumeInjectDispatch{1, 0, 1}, space,
                IntVec3(0, 4, 4), Accurate());
        CHECK(sun.ambient.x > 0.0);
    }

    // spot: +x voxel (5, 3, 3) 중심 (75, −25, −25)은 원뿔 안, (3, 5, 3)은 밖이다.
    {
        const render::TranslucencyVolumeInjectSample inside =
            render::TranslucencyLightingVolumeInjectVoxel(
                data, entries, render::TranslucencyLightingVolumeInjectDispatch{0, 2, 1}, space,
                IntVec3(5, 3, 3), Accurate());
        const render::TranslucencyVolumeInjectSample outside =
            render::TranslucencyLightingVolumeInjectVoxel(
                data, entries, render::TranslucencyLightingVolumeInjectDispatch{0, 2, 1}, space,
                IntVec3(3, 5, 3), Accurate());
        CHECK(inside.ambient.x > 0.0 && outside.ambient.x == 0.0);
    }

    // rect: 앞(+z voxel)은 빛, 뒤는 0, spot으로 읽으면(정확한 rect 끔) 다른 값이다.
    {
        const render::TranslucencyLightingVolumeInjectDispatch rect{0, 3, 1};
        const render::TranslucencyVolumeInjectSample front =
            render::TranslucencyLightingVolumeInjectVoxel(data, entries, rect, space,
                                                          IntVec3(4, 4, 5), Accurate());
        const render::TranslucencyVolumeInjectSample back =
            render::TranslucencyLightingVolumeInjectVoxel(data, entries, rect, space,
                                                          IntVec3(4, 4, 2), Accurate());
        const render::TranslucencyVolumeInjectSample asSpot =
            render::TranslucencyLightingVolumeInjectVoxel(data, entries, rect, space,
                                                          IntVec3(4, 4, 5), RectAsSpot());
        CHECK(front.ambient.x > 0.0 && back.ambient.x == 0.0);
        CHECK(asSpot.ambient.x > 0.0 && !VolumeNear(asSpot.ambient.x, front.ambient.x, 1e-3));
    }
}

// 주입 후보: 광원 데이터 순서(directional, light grid에 남은 local)의 번호를 쓰고
// affectTranslucentLighting이 거짓인 광원은 빼며, 경계 구는 UE GetBoundingSphere다.
TEST(Renderer_TranslucencyLightingVolumeGatherLights) {
    SystemAllocator allocator;
    render::RenderLightDesc descs[4];
    descs[0].kind = render::RenderLightKind::Directional;
    descs[0].color = Vec3d(1.0, 1.0, 1.0);
    descs[1].kind = render::RenderLightKind::Point;
    descs[1].position = Vec3d(100.0, 0.0, 0.0);
    descs[1].attenuationRadius = 200.0;
    descs[1].color = Vec3d(1.0, 1.0, 1.0);
    descs[1].affectTranslucentLighting = false;
    descs[2].kind = render::RenderLightKind::Rect;
    descs[2].position = Vec3d(0.0, 100.0, 0.0);
    descs[2].attenuationRadius = 150.0;
    descs[2].sourceRadius = 10.0f;
    descs[2].sourceLength = 10.0f;
    descs[2].color = Vec3d(1.0, 1.0, 1.0);
    descs[3].kind = render::RenderLightKind::Point;
    descs[3].position = Vec3d(0.0, 0.0, 100.0);
    descs[3].attenuationRadius = 120.0;
    descs[3].color = Vec3d(1.0, 1.0, 1.0);
    render::RenderLightAdd adds[4];
    for (uint32 index = 0; index < 4; ++index) {
        adds[index].id = render::RenderLightId{SlotHandle{index, 1}};
        adds[index].desc = descs[index];
    }

    render::RenderLightTable table(allocator);
    render::SceneChangeList changes;
    changes.lightAdds = adds;
    REQUIRE(table.Reserve(changes));
    table.Apply(changes);
    const render::RenderView view = MakeVolumeView(Vec3d(), 0.0, 64, 64);
    render::ViewLights visible(allocator);
    REQUIRE(table.GatherViewLights(view, visible));
    REQUIRE(visible.directional.Size() == 1 && visible.local.Size() == 3);
    render::ViewLightGrid grid(allocator);
    // light grid가 마지막 local을 잘랐다고 본다.
    grid.localCount = 2;
    Array<render::TranslucencyLightingVolumeLight> out(allocator);
    REQUIRE(render::GatherTranslucencyLightingVolumeLights(visible, grid, table, out));
    uint32 expectedCount = 1;
    for (uint32 index = 0; index < grid.localCount; ++index) {
        expectedCount += table.Desc(visible.local[index]).affectTranslucentLighting ? 1u : 0u;
    }

    REQUIRE(out.Size() == expectedCount);
    CHECK(out[0].lightIndex == 0 && out[0].directional && !out[0].rect);
    usize at = 1;
    for (uint32 index = 0; index < grid.localCount; ++index) {
        const render::RenderLightDesc& desc = table.Desc(visible.local[index]);
        if (!desc.affectTranslucentLighting) {
            continue;
        }

        // point·rect 경계 구는 (위치, 감쇠 반경)이다(UE GetBoundingSphere — 손값).
        CHECK(out[at].lightIndex == 1 + index && !out[at].directional);
        CHECK(out[at].rect == (desc.kind == render::RenderLightKind::Rect));
        if (out[at].rect) {
            CHECK(out[at].center == Vec3d(0.0, 100.0, 0.0) && out[at].radius == 150.0);
        } else {
            CHECK(out[at].center == Vec3d(0.0, 0.0, 100.0) && out[at].radius == 120.0);
        }

        ++at;
    }
}

TEST(Renderer_TranslucencyLightingVolumeClampSettings) {
    render::TranslucencyLightingVolumeSettings settings;
    CHECK(!render::ClampTranslucencyLightingVolumeSettings(settings));
    CHECK(settings.dim == render::TranslucencyLightingVolumeDefaultDim);

    settings.dim = 1024;
    settings.innerDistance = -5.0f;
    settings.minFov = 120.0f;
    CHECK(render::ClampTranslucencyLightingVolumeSettings(settings));
    CHECK(settings.dim == render::TranslucencyLightingVolumeMaxDim);
    CHECK(settings.innerDistance == 0.0f);
    CHECK(settings.minFov == render::TranslucencyLightingVolumeMaxFov);
    CHECK(settings.outerDistance == render::TranslucencyLightingVolumeDefaultOuterDistance);

    settings.dim = 1;
    CHECK(render::ClampTranslucencyLightingVolumeSettings(settings));
    CHECK(settings.dim == render::TranslucencyLightingVolumeMinDim);

    settings.historyWeight = 1.5f;
    CHECK(render::ClampTranslucencyLightingVolumeSettings(settings));
    CHECK(settings.historyWeight == 1.0f);
    settings.historyWeight = -0.5f;
    CHECK(render::ClampTranslucencyLightingVolumeSettings(settings));
    CHECK(settings.historyWeight == 0.0f);
    settings.historyWeight = platform::PlatformMath::QuietNaN<float>();
    CHECK(render::ClampTranslucencyLightingVolumeSettings(settings));
    CHECK(settings.historyWeight == 0.0f);

    settings.visualizeRadiusScale = -1.0f;
    CHECK(render::ClampTranslucencyLightingVolumeSettings(settings));
    CHECK(settings.visualizeRadiusScale == 0.0f);
    settings.visualizeCascadeIndex = 5;
    CHECK(render::ClampTranslucencyLightingVolumeSettings(settings));
    CHECK(settings.visualizeCascadeIndex == 1);
    settings.visualizeCascadeIndex = -7;
    CHECK(render::ClampTranslucencyLightingVolumeSettings(settings));
    CHECK(settings.visualizeCascadeIndex == render::TranslucencyLightingVolumeVisualizeAllCascades);
    CHECK(!render::ClampTranslucencyLightingVolumeSettings(settings));
}

// voxel 구 시각화(52.12절 TLV7a): −1은 두 cascade, 0·1은 그 cascade만 그린다. 반지름은 배율 ×
// (cascade + 1)이고, 구 중심은 볼륨 UV로 바꾸면 그 voxel texel 중심이다.
TEST(Renderer_TranslucencyLightingVolumeVisualize) {
    render::TranslucencyLightingVolumeSettings settings;
    CHECK(render::TranslucencyVolumeVisualizesCascade(settings, 0));
    CHECK(render::TranslucencyVolumeVisualizesCascade(settings, 1));
    CHECK(!render::TranslucencyVolumeVisualizesCascade(settings, 2));
    settings.visualizeCascadeIndex = 0;
    CHECK(render::TranslucencyVolumeVisualizesCascade(settings, 0));
    CHECK(!render::TranslucencyVolumeVisualizesCascade(settings, 1));
    settings.visualizeCascadeIndex = 1;
    CHECK(!render::TranslucencyVolumeVisualizesCascade(settings, 0));
    CHECK(render::TranslucencyVolumeVisualizesCascade(settings, 1));
    CHECK(render::TranslucencyVolumeProbeRadius(settings, 0) == 2.0f);
    CHECK(render::TranslucencyVolumeProbeRadius(settings, 1) == 4.0f);

    settings.dim = 32;
    const render::RenderView view = MakeVolumeView(Vec3d(500.0, -40.0, 90.0), 30.0, 320, 180);
    render::TranslucencyLightingVolumeBounds bounds;
    render::ComputeTranslucencyLightingVolumeBounds(view, settings, nullptr, bounds);
    render::TranslucencyLightingVolumeConstants space{};
    render::FillTranslucencyLightingVolumeConstants(view, bounds, settings, space);
    const IntVec3 coord(3, 17, 31);
    for (uint32 cascade = 0; cascade < render::TranslucencyLightingVolumeCascadeCount; ++cascade) {
        const Vec3d center = render::TranslucencyVolumeProbeCenter(space, cascade, coord);
        const render::TranslucencyVolumeUvs uvs =
            render::ComputeTranslucencyVolumeUvs(space, center, Vec3d(0.0, 0.0, 0.0));
        const Vec3d uv = cascade == 0 ? uvs.inner : uvs.outer;
        CHECK(math::Abs(uv.x * 32.0 - 3.5) < 1.0e-3);
        CHECK(math::Abs(uv.y * 32.0 - 17.5) < 1.0e-3);
        CHECK(math::Abs(uv.z * 32.0 - 31.5) < 1.0e-3);
    }
}

// 공간 blur(52.9절 TLV4a): 여덟 trilinear 표본 평균은 축마다 [¼, ½, ¼](clamp) 커널과 같다 — 안쪽
// 선형 값은 그대로, 경계는 clamp가 끌어당긴다. 크기가 맞지 않거나 볼륨 밖이면 0이다. history는
// blur가 켜진 프레임만 바꾼다(temporal은 TLV5).
TEST(Renderer_TranslucencyLightingVolumeSpatialFilter) {
    constexpr int32 Dim = 4;
    Vec4d values[Dim * Dim * Dim];
    const auto at = [](int32 x, int32 y, int32 z) noexcept {
        return static_cast<usize>(x + Dim * (y + Dim * z));
    };
    for (int32 z = 0; z < Dim; ++z) {
        for (int32 y = 0; y < Dim; ++y) {
            for (int32 x = 0; x < Dim; ++x) {
                values[at(x, y, z)] = Vec4d(static_cast<double>(x), 2.0 * y - z,
                                            static_cast<double>((x * 7 + y * 3 + z * 5) % 4), 1.5);
            }
        }
    }

    const Span<const Vec4d> view(values, Dim * Dim * Dim);
    // 안쪽 voxel: 선형 x·(2y − z)는 그대로, 상수 w도 그대로다.
    const Vec4d inner = render::TranslucencyVolumeSpatialFilterVoxel(view, Dim, IntVec3(1, 2, 1));
    CHECK(VolumeNear(inner.x, 1.0, 1e-12));
    CHECK(VolumeNear(inner.y, 3.0, 1e-12));
    CHECK(VolumeNear(inner.w, 1.5, 1e-12));
    // 경계 x = 0: ¼·0 + ½·0 + ¼·1 = 0.25, x = 3: ¼·2 + ½·3 + ¼·3 = 2.75다.
    CHECK(VolumeNear(render::TranslucencyVolumeSpatialFilterVoxel(view, Dim, IntVec3(0, 1, 1)).x,
                     0.25, 1e-12));
    CHECK(VolumeNear(render::TranslucencyVolumeSpatialFilterVoxel(view, Dim, IntVec3(3, 1, 1)).x,
                     2.75, 1e-12));
    // 모든 voxel의 z 채널(비선형)은 직접 쓴 [¼, ½, ¼]³ clamp 합과 같다.
    bool kernel = true;
    for (int32 z = 0; z < Dim; ++z) {
        for (int32 y = 0; y < Dim; ++y) {
            for (int32 x = 0; x < Dim; ++x) {
                double expected = 0.0;
                for (int32 dz = -1; dz <= 1; ++dz) {
                    for (int32 dy = -1; dy <= 1; ++dy) {
                        for (int32 dx = -1; dx <= 1; ++dx) {
                            const auto clamp = [](int32 value) noexcept {
                                return math::Clamp(value, 0, Dim - 1);
                            };
                            const auto weight = [](int32 d) noexcept {
                                return d == 0 ? 0.5 : 0.25;
                            };
                            expected += weight(dx) * weight(dy) * weight(dz) *
                                        values[at(clamp(x + dx), clamp(y + dy), clamp(z + dz))].z;
                        }
                    }
                }

                const Vec4d filtered =
                    render::TranslucencyVolumeSpatialFilterVoxel(view, Dim, IntVec3(x, y, z));
                kernel = kernel && VolumeNear(filtered.z, expected, 1e-12);
            }
        }
    }

    CHECK(kernel);
    // 한 voxel (1, 1, 1)만 1인 볼륨: 자기 1/8, 면 이웃 1/16, 모서리 이웃 1/32, 꼭짓점 이웃 1/64다.
    // 가장자리 voxel (0, 0, 0)만 1이면 clamp가 세 축 모두 ¾를 모아 27/64다.
    {
        Vec4d impulse[Dim * Dim * Dim];
        impulse[at(1, 1, 1)] = Vec4d(1.0, 1.0, 1.0, 1.0);
        const Span<const Vec4d> impulseView(impulse, Dim * Dim * Dim);
        const auto filteredAt = [&impulseView](int32 x, int32 y, int32 z) noexcept {
            return render::TranslucencyVolumeSpatialFilterVoxel(impulseView, Dim, IntVec3(x, y, z))
                .x;
        };
        CHECK(VolumeNear(filteredAt(1, 1, 1), 1.0 / 8.0, 1e-15));
        CHECK(VolumeNear(filteredAt(2, 1, 1), 1.0 / 16.0, 1e-15));
        CHECK(VolumeNear(filteredAt(2, 2, 1), 1.0 / 32.0, 1e-15));
        CHECK(VolumeNear(filteredAt(2, 2, 2), 1.0 / 64.0, 1e-15));
        CHECK(filteredAt(3, 1, 1) == 0.0);
        Vec4d corner[Dim * Dim * Dim];
        corner[at(0, 0, 0)] = Vec4d(1.0, 1.0, 1.0, 1.0);
        CHECK(VolumeNear(render::TranslucencyVolumeSpatialFilterVoxel(
                             Span<const Vec4d>(corner, Dim * Dim * Dim), Dim, IntVec3(0, 0, 0))
                             .x,
                         27.0 / 64.0, 1e-15));
    }

    // 크기가 맞지 않음·볼륨 밖은 0이다.
    const Vec4d wrongSize = render::TranslucencyVolumeSpatialFilterVoxel(
        Span<const Vec4d>(values, Dim * Dim), Dim, IntVec3(1, 1, 1));
    CHECK(wrongSize.x == 0.0 && wrongSize.w == 0.0);
    const Vec4d outside =
        render::TranslucencyVolumeSpatialFilterVoxel(view, Dim, IntVec3(Dim, 0, 0));
    CHECK(outside.x == 0.0 && outside.w == 0.0);

    render::TranslucencyLightingVolumeSettings settings;
    CHECK(settings.blur);
    CHECK(render::TranslucencyLightingVolumeUpdatesHistory(settings));
    settings.blur = false;
    CHECK(!render::TranslucencyLightingVolumeUpdatesHistory(settings));
}

// temporal 누적(52.10절 TLV5a): history 갱신은 blur ∨ temporal이다. 공간은 이번·직전 world min을
// 이번 카메라 기준 translated로 옮기고 가중을 [0, 1]로 자른다. 재투영은 voxel 중심의 직전 voxel
// 좌표를 0 쪽으로 자르고(음수 −0.5 → 0), 범위 밖은 blend 0(좌표는 자른다), cascade 1은 경계 fade를
// 곱한다.
TEST(Renderer_TranslucencyLightingVolumeTemporal) {
    render::TranslucencyLightingVolumeSettings settings;
    CHECK(!settings.temporal && settings.historyWeight == 0.9f);
    const bool combinations[4][3] = {
        {false, false, false}, {true, false, true}, {false, true, true}, {true, true, true}};
    for (const auto& combination : combinations) {
        settings.blur = combination[0];
        settings.temporal = combination[1];
        CHECK(render::TranslucencyLightingVolumeUpdatesHistory(settings) == combination[2]);
    }

    // 공간: 카메라 (100, 0, 0), 이번 cascade min (50, −10, 0)·크기 40(Dim 4 → voxel 10), 직전
    // min (60, −10, 0)·voxel 10이다.
    constexpr int32 Dim = 4;
    const render::RenderView view = MakeVolumeView(Vec3d(100.0, 0.0, 0.0), 0.0, 64, 64);
    render::TranslucencyLightingVolumeBounds bounds;
    render::TranslucencyLightingVolumeHistory previous;
    for (uint32 cascade = 0; cascade < render::TranslucencyLightingVolumeCascadeCount; ++cascade) {
        bounds.cascades[cascade].min = Vec3d(50.0, -10.0, 0.0);
        bounds.cascades[cascade].size = Vec3d(40.0, 40.0, 40.0);
        previous.min[cascade] = Vec3d(60.0, -10.0, 0.0);
        previous.voxelSize[cascade] = 10.0;
    }

    render::TranslucencyLightingVolumeTemporalSpace space;
    render::FillTranslucencyLightingVolumeTemporalSpace(view, bounds, previous, Dim, 1.5f, space);
    CHECK(VolumeNear(space.currentMin[0], Vec3d(-50.0, -10.0, 0.0)));
    CHECK(VolumeNear(space.previousMin[1], Vec3d(-40.0, -10.0, 0.0)));
    CHECK(VolumeNear(space.currentVoxelSize[0], 10.0) &&
          VolumeNear(space.previousVoxelSize[1], 10.0));
    CHECK(space.historyWeight == 1.0);

    // 같은 자리: history 좌표 = coord, blend = 가중이다.
    space.historyWeight = 0.9;
    space.previousMin[0] = space.currentMin[0];
    render::TranslucencyVolumeTemporalTap tap =
        render::TranslucencyVolumeTemporalReproject(space, 0, IntVec3(1, 2, 3), Dim);
    CHECK(tap.historyCoord == IntVec3(1, 2, 3) && VolumeNear(tap.blend, 0.9));
    // 직전 min이 +x로 한 voxel: x 0의 중심은 직전 −0.5 voxel → 0 쪽 자르기로 0(안 — blend 그대로),
    // x 3은 2.5 → 2다.
    space.previousMin[0] = space.currentMin[0] + Vec3d(10.0, 0.0, 0.0);
    tap = render::TranslucencyVolumeTemporalReproject(space, 0, IntVec3(0, 1, 1), Dim);
    CHECK(tap.historyCoord == IntVec3(0, 1, 1) && VolumeNear(tap.blend, 0.9));
    tap = render::TranslucencyVolumeTemporalReproject(space, 0, IntVec3(3, 1, 1), Dim);
    CHECK(tap.historyCoord == IntVec3(2, 1, 1) && VolumeNear(tap.blend, 0.9));
    // 직전 min이 −x로 한 voxel: x 3은 4.5 → 4(밖 — blend 0, 좌표는 3으로 자른다)다.
    space.previousMin[0] = space.currentMin[0] - Vec3d(10.0, 0.0, 0.0);
    tap = render::TranslucencyVolumeTemporalReproject(space, 0, IntVec3(3, 1, 1), Dim);
    CHECK(tap.historyCoord == IntVec3(3, 1, 1) && tap.blend == 0.0);
    tap = render::TranslucencyVolumeTemporalReproject(space, 0, IntVec3(2, 1, 1), Dim);
    CHECK(tap.historyCoord == IntVec3(3, 1, 1) && VolumeNear(tap.blend, 0.9));
    // 직전 voxel이 두 배면 좌표가 절반이다(cascade 크기 변화).
    space.previousMin[0] = space.currentMin[0];
    space.previousVoxelSize[0] = 20.0;
    tap = render::TranslucencyVolumeTemporalReproject(space, 0, IntVec3(3, 2, 1), Dim);
    CHECK(tap.historyCoord == IntVec3(1, 1, 0) && VolumeNear(tap.blend, 0.9));

    // 경계 fade(UE GetBorderLerpFactorFromVolumeUVs): Dim 64의 x 2는 uv 2.5/64 → fade uv
    // 0.01025390625 → ×10 = 0.1025390625, 가운데 축은 1이다. Dim 4의 가장자리 voxel은 0이다.
    constexpr double BorderExpected = 0.1025390625;
    CHECK(VolumeNear(render::TranslucencyVolumeBorderLerpFactor(IntVec3(2, 32, 32), 1.0 / 64.0),
                     BorderExpected, 1e-12));
    CHECK(render::TranslucencyVolumeBorderLerpFactor(IntVec3(0, 1, 1), 1.0 / Dim) == 0.0);
    CHECK(VolumeNear(render::TranslucencyVolumeBorderLerpFactor(IntVec3(1, 2, 1), 1.0 / Dim), 1.0));
    // cascade 1은 blend에 fade를 곱하고 cascade 0은 곱하지 않는다.
    constexpr int32 LargeDim = 64;
    render::TranslucencyLightingVolumeTemporalSpace large;
    large.historyWeight = 0.9;
    for (uint32 cascade = 0; cascade < render::TranslucencyLightingVolumeCascadeCount; ++cascade) {
        large.currentVoxelSize[cascade] = 10.0;
        large.previousVoxelSize[cascade] = 10.0;
    }

    tap = render::TranslucencyVolumeTemporalReproject(large, 1, IntVec3(2, 32, 32), LargeDim);
    CHECK(tap.historyCoord == IntVec3(2, 32, 32) &&
          VolumeNear(tap.blend, 0.9 * BorderExpected, 1e-12));
    tap = render::TranslucencyVolumeTemporalReproject(large, 0, IntVec3(2, 32, 32), LargeDim);
    CHECK(VolumeNear(tap.blend, 0.9));
    // 직전 voxel 크기 0(직전 경계 크기 0)은 history가 없다.
    render::TranslucencyLightingVolumeTemporalSpace degenerate = large;
    degenerate.previousVoxelSize[0] = 0.0;
    CHECK(render::TranslucencyVolumeTemporalReproject(degenerate, 0, IntVec3(1, 1, 1), LargeDim)
              .blend == 0.0);
    // 범위 밖 cascade·Dim 0은 blend 0이다.
    CHECK(render::TranslucencyVolumeTemporalReproject(large, 2, IntVec3(1, 1, 1), LargeDim).blend ==
          0.0);
    CHECK(render::TranslucencyVolumeTemporalReproject(large, 0, IntVec3(1, 1, 1), 0).blend == 0.0);
}

// 그림자 항목(52.7절 TLV3a): 배치된 그림자 view가 있는 광원은 batch 밖이고, directional은 배치된
// 단마다(빠진 단 없음), local은 하나다. 배치가 하나도 없으면 그림자 없는 광원이다.
TEST(Renderer_TranslucencyLightingVolumeShadowEntries) {
    SystemAllocator allocator;
    const render::TranslucencyLightingVolumeBounds bounds = InjectBounds();
    constexpr uint32 lightCount = 4;
    constexpr uint32 views = 3 + 1 + 1;
    shader::ShaderFloat4 data[lightCount * render::ForwardLightFloat4Count +
                              views * render::ShadowViewFloat4Count] = {};
    const uint32 first = lightCount * render::ForwardLightFloat4Count;
    // 광원 0 directional 단 셋(단 1 배치 안 됨), 1 spot 하나(배치), 2 point 하나(배치 안 됨), 3
    // 그림자 없음이다.
    const uint32 firsts[lightCount] = {first, first + 3 * render::ShadowViewFloat4Count,
                                       first + 4 * render::ShadowViewFloat4Count, 0};
    const uint32 counts[lightCount] = {3, 1, 1, 0};
    for (uint32 index = 0; index < lightCount; ++index) {
        data[index * render::ForwardLightFloat4Count + 6].x = static_cast<float>(firsts[index]);
        data[index * render::ForwardLightFloat4Count + 6].y = static_cast<float>(counts[index]);
        data[index * render::ForwardLightFloat4Count + 10].y =
            render::ForwardLightNoHeterogeneousVolumeShadow;
    }

    data[first + 6].w = 1.0f;
    data[first + 2 * render::ShadowViewFloat4Count + 6].w = 1.0f;
    data[first + 3 * render::ShadowViewFloat4Count + 6].w = 1.0f;
    const render::TranslucencyLightingVolumeLight lights[] = {
        Candidate(0, Vec3d(), 0.0, true), Candidate(1, Vec3d(10.0, -60.0, 120.0), 70.0),
        Candidate(2, Vec3d(0.0, 0.0, 0.0), 100.0), Candidate(3, Vec3d(0.0, 0.0, 0.0), 100.0)};
    render::TranslucencyLightingVolumeSettings settings;
    settings.dim = InjectDim;
    render::TranslucencyLightingVolumeInjection injection(allocator);
    REQUIRE(render::BuildTranslucencyLightingVolumeInjection(bounds, settings, lights, data,
                                                             injection));
    // cascade마다 batch 묶음(광원 2·3) 다음 따로 — directional 단 0·2, spot이다.
    REQUIRE(injection.dispatches.Size() == 8);
    REQUIRE(injection.entries.Size() == 10 * render::TranslucencyLightingVolumeInjectEntryUints);
    CHECK(DispatchIs(injection.dispatches[0], 0, 0, 2));
    CHECK(injection.entries[0] == 2 && EntryShadow(injection, 0) == 0);
    CHECK(injection.entries[render::TranslucencyLightingVolumeInjectEntryUints] == 3);
    CHECK(EntryBatched(injection, 0) && EntryBatched(injection, 1) && !EntryBatched(injection, 2) &&
          !EntryBatched(injection, 4));
    CHECK(DispatchIs(injection.dispatches[1], 0, 2, 1) &&
          DispatchIs(injection.dispatches[2], 0, 3, 1) &&
          DispatchIs(injection.dispatches[3], 0, 4, 1));
    CHECK(injection.entries[2 * render::TranslucencyLightingVolumeInjectEntryUints] == 0 &&
          EntryShadow(injection, 2) == 1);
    CHECK(injection.entries[3 * render::TranslucencyLightingVolumeInjectEntryUints] == 0 &&
          EntryShadow(injection, 3) == 3);
    CHECK(injection.entries[4 * render::TranslucencyLightingVolumeInjectEntryUints] == 1 &&
          EntryShadow(injection, 4) == 1);
    CHECK(DispatchIs(injection.dispatches[4], 1, 5, 2) &&
          DispatchIs(injection.dispatches[5], 1, 7, 1) &&
          DispatchIs(injection.dispatches[6], 1, 8, 1) &&
          DispatchIs(injection.dispatches[7], 1, 9, 1));
    CHECK(EntryShadow(injection, 5) == 0 && EntryShadow(injection, 6) == 0 &&
          EntryShadow(injection, 7) == 1 && EntryShadow(injection, 8) == 3 &&
          EntryShadow(injection, 9) == 1);
}

// 그림자 식(52.7절 TLV3a — UE InjectMainPS·ComputeVolumeShadowing·CubemapHardwarePCF): directional
// 단 clip·masking(이웃 단 합 1)·2D 1 tap(bounds 밖·저장 1은 빛, depth bias), CSM 끔, spot 2D, point
// cube 2×2 가중·배치 안 된 면, cascade 1 경계(directional lerp(1, 그림자, f), local 그림자 × f).
TEST(Renderer_TranslucencyLightingVolumeShadowVoxel) {
    const render::TranslucencyLightingVolumeConstants space = InjectSpace();
    render::RenderLightDesc lights[3];
    lights[0].kind = render::RenderLightKind::Directional;
    lights[0].direction = Vec3d(0.0, 0.0, 1.0);
    lights[0].color = Vec3d(2.0, 1.0, 0.5);
    lights[1].kind = render::RenderLightKind::Spot;
    lights[1].position = Vec3d(0.0, 0.0, 0.0);
    lights[1].direction = Vec3d(-1.0, 0.0, 0.0);
    lights[1].attenuationRadius = 300.0;
    lights[1].cosOuterCone = 0.5f;
    lights[1].invCosConeDifference = 2.0f;
    lights[1].color = Vec3d(100.0, 100.0, 100.0);
    // point 반경은 outer 경계 voxel(6 — 중심 500)까지 닿는다.
    lights[2].kind = render::RenderLightKind::Point;
    lights[2].position = Vec3d(0.0, 0.0, 0.0);
    lights[2].attenuationRadius = 1000.0;
    lights[2].color = Vec3d(100.0, 100.0, 100.0);
    constexpr uint32 first = 3 * render::ForwardLightFloat4Count;
    shader::ShaderFloat4 data[first + 9 * render::ShadowViewFloat4Count] = {};
    const uint32 firsts[3] = {first, first + 2 * render::ShadowViewFloat4Count,
                              first + 3 * render::ShadowViewFloat4Count};
    const uint32 counts[3] = {2, 1, 6};
    for (uint32 index = 0; index < 3; ++index) {
        shader::ShaderFloat4* row = data + index * render::ForwardLightFloat4Count;
        render::PackForwardLightData(lights[index], Vec3d(), row, false);
        row[6].x = static_cast<float>(firsts[index]);
        row[6].y = static_cast<float>(counts[index]);
    }

    // directional: clip = (x ÷ 400, y ÷ 400, 0.5 − z ÷ 1000, 1), 단 0 [−110, 40] fade 40, 단 1 [0,
    // …).
    const shader::ShaderFloat4 ortho[4] = {{1.0f / 400.0f, 0.0f, 0.0f, 0.0f},
                                           {0.0f, 1.0f / 400.0f, 0.0f, 0.0f},
                                           {0.0f, 0.0f, -1.0f / 1000.0f, 0.0f},
                                           {0.0f, 0.0f, 0.5f, 1.0f}};
    const shader::ShaderFloat4 mapping{0.5f, 0.5f, -0.5f, 0.5f};
    SetShadowView(data + firsts[0], ortho, mapping, {1.0f, 0.0f, 1.0f, 1.0f},
                  {-110.0f, 40.0f, 0.0f, 40.0f}, 0.01f);
    SetShadowView(data + firsts[0] + render::ShadowViewFloat4Count, ortho, mapping,
                  {1.0f, 0.0f, 1.0f, 1.0f}, {0.0f, 600.0f, 540.0f, 60.0f}, 0.01f);
    // spot(+x): clip = (y, z, 0, x), 깊이 (x − 1) ÷ 200.
    const shader::ShaderFloat4 spot[4] = {{0.0f, 0.0f, 0.0f, 1.0f},
                                          {1.0f, 0.0f, 0.0f, 0.0f},
                                          {0.0f, 1.0f, 0.0f, 0.0f},
                                          {0.0f, 0.0f, 0.0f, 0.0f}};
    SetShadowView(data + firsts[1], spot, mapping, {0.0f, 1.0f, 1.0f / 200.0f, 1.0f},
                  {1.0f / 256.0f, 0.0f, 0.0f, 0.0f}, 0.0f);
    // point: 면 여섯이 같은 행렬 clip = (y, z, 0, 3000 + x)(수신 ≈ 0.28–0.29), +Y 면(3)은 배치 안
    // 됨.
    const shader::ShaderFloat4 cube[4] = {{0.0f, 0.0f, 0.0f, 1.0f},
                                          {1.0f, 0.0f, 0.0f, 0.0f},
                                          {0.0f, 1.0f, 0.0f, 0.0f},
                                          {0.0f, 0.0f, 0.0f, 3000.0f}};
    for (uint32 face = 0; face < 6; ++face) {
        SetShadowView(data + firsts[2] + face * render::ShadowViewFloat4Count, cube, mapping,
                      {0.0f, 1.0f, 1.0f / 10000.0f, face == 3 ? 0.0f : 1.0f},
                      {1.0f / 256.0f, 0.0f, 0.0f, 1.0f}, 0.0f);
    }

    const uint32 entries[] = {0, 0, 0, 0, 8, 8, 8, 0, //
                              0, 0, 0, 0, 8, 8, 8, 1, //
                              0, 0, 0, 0, 8, 8, 8, 2, //
                              1, 0, 0, 0, 8, 8, 8, 0, //
                              1, 0, 0, 0, 8, 8, 8, 1, //
                              2, 0, 0, 0, 8, 8, 8, 0, //
                              2, 0, 0, 0, 8, 8, 8, 1};
    float lit[16];
    float dark[16];
    float split[16];
    for (uint32 index = 0; index < 16; ++index) {
        lit[index] = 0.9f;
        dark[index] = 0.1f;
        // 왼쪽 두 열 0.9(빛), 오른쪽 두 열 0.1(그림자)이다.
        split[index] = index % 4 < 2 ? 0.9f : 0.1f;
    }

    render::TranslucencyVolumeInjectOptions options;
    options.viewForward = Vec3d(1.0, 0.0, 0.0);
    options.atlasSize = 4;
    const auto sample = [&](uint32 firstEntry, uint32 count, const IntVec3& coord,
                            const float* atlas) noexcept {
        options.atlasDepths = Span<const float>(atlas, 16);
        return render::TranslucencyLightingVolumeInjectVoxel(
            data, entries, render::TranslucencyLightingVolumeInjectDispatch{0, firstEntry, count},
            space, coord, options);
    };
    const auto sampleOuter = [&](uint32 firstEntry, uint32 count, const IntVec3& coord,
                                 const float* atlas) noexcept {
        options.atlasDepths = Span<const float>(atlas, 16);
        return render::TranslucencyLightingVolumeInjectVoxel(
            data, entries, render::TranslucencyLightingVolumeInjectDispatch{1, firstEntry, count},
            space, coord, options);
    };

    // directional: voxel (5, 4, 4) 중심 (75, 25, 25)은 단 1만(단 0 far 40 밖), (4, 4, 4) x 25는 단
    // 0 (40 − 25) ÷ 40 = 0.375 + 단 1 25 ÷ 40 = 0.625, (3, 4, 4) x −25는 단 0만, (0, 4, 4) x −175는
    // 둘 다 밖이다. 조명 위치 z 0 → 깊이 0.5: 저장 0.9 − 0.01이면 빛, 0.1이면 그림자다.
    const render::TranslucencyVolumeInjectSample unshadowed = sample(0, 1, IntVec3(4, 4, 4), lit);
    {
        const render::TranslucencyVolumeInjectSample both = sample(1, 2, IntVec3(4, 4, 4), lit);
        CHECK(VolumeNear(both.ambient.x, unshadowed.ambient.x, 1e-9) &&
              VolumeNear(both.ambient.w, 1.0, 1e-9));
        const render::TranslucencyVolumeInjectSample near0 = sample(1, 1, IntVec3(4, 4, 4), lit);
        CHECK(VolumeNear(near0.ambient.w, 0.375, 1e-9));
        CHECK(VolumeNear(sample(2, 1, IntVec3(4, 4, 4), lit).ambient.w, 0.625, 1e-9));
        CHECK(VolumeNear(sample(1, 2, IntVec3(3, 4, 4), lit).ambient.w, 1.0, 1e-9));
        CHECK(VolumeNear(sample(1, 2, IntVec3(5, 4, 4), lit).ambient.w, 1.0, 1e-9));
        CHECK(sample(1, 2, IntVec3(0, 4, 4), lit).ambient.w == 0.0);
        CHECK(sample(1, 2, IntVec3(4, 4, 4), dark).ambient.w == 0.0);
        // x < 0은 왼쪽 열(빛), x > 0은 오른쪽 열(그림자)이다.
        CHECK(VolumeNear(sample(1, 2, IntVec3(3, 4, 4), split).ambient.w, 1.0, 1e-9));
        CHECK(sample(1, 2, IntVec3(5, 4, 4), split).ambient.w == 0.0);
        options.directionalCsm = false;
        CHECK(VolumeNear(sample(1, 2, IntVec3(5, 4, 4), dark).ambient.w, 1.0, 1e-9));
        options.directionalCsm = true;
        // 저장 1은 빛(UE TREAT_MAXDEPTH_UNSHADOWED), depth bias 경계: 저장 0.505 − 0.01 < 0.5면
        // 그림자.
        float maximum[16];
        float biased[16];
        for (uint32 index = 0; index < 16; ++index) {
            maximum[index] = 1.0f;
            biased[index] = 0.505f;
        }

        CHECK(VolumeNear(sample(1, 2, IntVec3(5, 4, 4), maximum).ambient.w, 1.0, 1e-9));
        CHECK(sample(1, 2, IntVec3(5, 4, 4), biased).ambient.w == 0.0);

        // outer(voxel 200): (6, 4, 4) 중심 (500, 100, 100)은 단 1만이고 u 1.125는 bounds 안(최대 1
        // + 경계 4 ÷ 4)이라 마지막 열 0.1 — 그림자 0. 경계 f = saturate((0.5 − |6.5 ÷ 8 × 1.5 −
        // 0.25 − 0.5|) × 10) = 0.3125(y·z 칸 4는 1)라 directional 그림자 항 = lerp(1, 0, f) =
        // 0.6875다.
        CHECK(VolumeNear(sampleOuter(1, 2, IntVec3(6, 4, 4), dark).ambient.w, 0.6875, 1e-9));
        // (4, 6, 4) 중심 (100, 500, 100)은 v = −0.125 — bounds 밖이라 그림자 1(f 0.3125여도 1)이다.
        CHECK(VolumeNear(sampleOuter(1, 2, IntVec3(4, 6, 4), dark).ambient.w, 1.0, 1e-9));
    }

    // 구운 그림자(30.7.4절 RS7e5b): 채널 0 directional은 view 깊이가 멀어질수록 볼륨의 가림으로
    // 넘어간다. 깊이 25에서 (25 × 0.02)² = 0.25다. 단이 없는 항목(0)도 받고, 다른 채널과 볼륨
    // 없음은 그대로다.
    {
        constexpr double Baked = 0.4;
        const float before[] = {data[5].z, data[7].x, data[7].y};
        const auto setChannel = [&](uint32 channel) noexcept {
            data[5].z =
                static_cast<float>(render::ForwardLightFlagShadows |
                                   (1u << (render::ForwardLightStaticShadowShift + channel)));
        };
        setChannel(0);
        data[7].x = 0.02f;
        data[7].y = 0.0f;
        CHECK(VolumeNear(sample(1, 2, IntVec3(4, 4, 4), dark).ambient.w, 0.25, 1e-6));
        options.samplers.sunVisibility = [](const void*, const Vec3d&) noexcept { return Baked; };
        const render::TranslucencyVolumeInjectSample faded = sample(1, 2, IntVec3(4, 4, 4), dark);
        CHECK(VolumeNear(faded.ambient.w, 0.25 * Baked, 1e-6));
        CHECK(VolumeNear(sample(1, 2, IntVec3(4, 4, 4), lit).ambient.w, 0.75 + 0.25 * Baked, 1e-6));
        CHECK(VolumeNear(sample(1, 2, IntVec3(5, 4, 4), dark).ambient.w, Baked, 1e-6));
        CHECK(VolumeNear(sample(0, 1, IntVec3(5, 4, 4), lit).ambient.w, Baked, 1e-6));
        setChannel(1);
        CHECK(sample(1, 2, IntVec3(5, 4, 4), dark).ambient.w == 0.0);
        options.samplers.sunVisibility = nullptr;
        data[5].z = before[0];
        data[7].x = before[1];
        data[7].y = before[2];
    }

    // spot(+x): voxel (5, 4, 4) 중심 (75, 25, 25), 조명 위치 x ≈ 97.6 — 깊이 ≈ 0.48: 저장 0.9면
    // 그림자 없는 값, 0.1이면 0.
    {
        const render::TranslucencyVolumeInjectSample plain = sample(3, 1, IntVec3(5, 4, 4), lit);
        CHECK(plain.ambient.x > 0.0);
        CHECK(VolumeNear(sample(4, 1, IntVec3(5, 4, 4), lit).ambient.x, plain.ambient.x, 1e-9));
        CHECK(sample(4, 1, IntVec3(5, 4, 4), dark).ambient.x == 0.0);
    }

    // point: +X 면 voxel (6, 4, 4)는 저장 0.9면 빛·0.1이면 그림자, 왼쪽·오른쪽 열로 나뉜 atlas는
    // u가 0.5 둘레라 2×2 가중이 0과 1 사이다. +Y 면 voxel (4, 6, 4)는 배치 안 됨이라 0.1에서도
    // 빛이다.
    {
        const render::TranslucencyVolumeInjectSample plain = sample(5, 1, IntVec3(6, 4, 4), lit);
        CHECK(plain.ambient.x > 0.0);
        CHECK(VolumeNear(sample(6, 1, IntVec3(6, 4, 4), lit).ambient.x, plain.ambient.x, 1e-9));
        CHECK(sample(6, 1, IntVec3(6, 4, 4), dark).ambient.x == 0.0);
        // 조명 위치 (149.06, 29.81, 29.81): u = 29.81 ÷ 3149.06 × 0.5 + 0.5 → 열 1과 2 사이 가중
        // fx = 0.518933, 두 행 같음 → 그림자 1 − fx다.
        const double partial = sample(6, 1, IntVec3(6, 4, 4), split).ambient.x;
        CHECK(VolumeNear(partial, 0.481067 * plain.ambient.x, 1e-5 * plain.ambient.x));
        const render::TranslucencyVolumeInjectSample up = sample(5, 1, IntVec3(4, 6, 4), lit);
        CHECK(up.ambient.x > 0.0);
        CHECK(VolumeNear(sample(6, 1, IntVec3(4, 6, 4), dark).ambient.x, up.ambient.x, 1e-9));
    }

    // cascade 1 경계 voxel (6, 4, 4)(f 0.3125): local 그림자는 lerp(1, ·)이 아니라 × f라 그림자
    // 0이면 0이고, 빛이면 그림자 없는 항목과 같다(둘 다 감쇠 × f).
    {
        const render::TranslucencyVolumeInjectSample plain =
            sampleOuter(5, 1, IntVec3(6, 4, 4), lit);
        CHECK(plain.ambient.x > 0.0);
        CHECK(
            VolumeNear(sampleOuter(6, 1, IntVec3(6, 4, 4), lit).ambient.x, plain.ambient.x, 1e-9));
        CHECK(sampleOuter(6, 1, IntVec3(6, 4, 4), dark).ambient.x == 0.0);
    }

    // 그림자 map 밖 그림자 항(52.8절 TLV3b)은 단 항목·그림자 local 항목에도 곱한다: 단 0 항목
    // (4, 4, 4)는 masking 0.375 × 구름 lerp(1, 0.2, 0.5) = 0.6, 그림자 spot(빛 atlas)은 × HV
    // 0.25다.
    {
        InjectFactorProbe probe;
        options.samplers = ProbeSamplers(probe);
        options.cloudShadowLights[0] = 0;
        options.cloudShadowStrength[0] = 0.5;
        CHECK(VolumeNear(sample(1, 1, IntVec3(4, 4, 4), lit).ambient.w, 0.375 * 0.6, 1e-9));
        CHECK(probe.cloudCalls == 1 && probe.atmosphere == 0);
        const double plainSpot = sample(4, 1, IntVec3(5, 4, 4), lit).ambient.x;
        REQUIRE(plainSpot > 0.0);
        data[render::ForwardLightFloat4Count + 10].y = 3.0f;
        CHECK(VolumeNear(sample(4, 1, IntVec3(5, 4, 4), lit).ambient.x,
                         plainSpot * ProbeHeterogeneous, 1e-9 * plainSpot));
        CHECK(probe.heterogeneousCalls == 1 && probe.record == 3);
        CHECK(sample(4, 1, IntVec3(5, 4, 4), dark).ambient.x == 0.0);
    }
}

// 그림자 map 밖 그림자 항(52.8절 TLV3b — UE InjectBatchMainCS·InjectMainPS): HV 기록 광원은 batch
// 밖, 광원 함수 광원은 batch 안이다. batch 항목은 voxel 중심의 광원 함수 × 카메라 거리 fade, 따로
// 항목은 조명 위치의 광원 함수(fade 없음) × HV, 구름은 대기 광원 directional만 lerp(1, T, 강도)이고
// 그림자 없는 directional의 그림자 항에도 곱하며 cascade 1 경계는 그림자 항 전체를 lerp(1, ·,
// f)한다.
TEST(Renderer_TranslucencyLightingVolumeShadowFactors) {
    SystemAllocator allocator;
    const render::TranslucencyLightingVolumeConstants space = InjectSpace();
    // 광원 0 directional, 1 point(광원 함수), 2 point(HV 기록 3), 3 point(둘 다 없음)이다.
    render::RenderLightDesc lights[4];
    lights[0].kind = render::RenderLightKind::Directional;
    lights[0].direction = Vec3d(0.0, 0.0, 1.0);
    lights[0].color = Vec3d(2.0, 1.0, 0.5);
    for (uint32 index = 1; index < 4; ++index) {
        lights[index].kind = render::RenderLightKind::Point;
        lights[index].position = Vec3d(0.0, 0.0, 0.0);
        lights[index].attenuationRadius = 1000.0;
        lights[index].color = Vec3d(100.0, 100.0, 100.0);
    }

    constexpr uint32 infoRow = 4 * render::ForwardLightFloat4Count;
    shader::ShaderFloat4 data[infoRow + render::LightFunctionInfoFloat4Count] = {};
    for (uint32 index = 0; index < 4; ++index) {
        render::PackForwardLightData(lights[index], Vec3d(),
                                     data + index * render::ForwardLightFloat4Count, false);
    }

    data[render::ForwardLightFloat4Count + 7].w = static_cast<float>(infoRow);
    data[2 * render::ForwardLightFloat4Count + 10].y = 3.0f;
    // 정보 칸 0: fade 거리 100, 끈 밝기 0.2다(표본은 콜백).
    data[infoRow] = shader::ShaderFloat4{100.0f, 0.2f, 0.0f, render::LightFunctionNoConeTan};
    // 끈 밝기는 float 칸 값 그대로다(0.2f ≠ 0.2).
    const double disabled = static_cast<double>(0.2f);

    // batch 조건: 광원 1·3은 batch, 2(HV)와 directional은 따로(후보 순서)다.
    {
        const render::TranslucencyLightingVolumeLight candidates[] = {
            Candidate(0, Vec3d(), 0.0, true), Candidate(1, Vec3d(), 100.0),
            Candidate(2, Vec3d(), 100.0), Candidate(3, Vec3d(), 100.0)};
        render::TranslucencyLightingVolumeSettings settings;
        settings.dim = InjectDim;
        render::TranslucencyLightingVolumeInjection injection(allocator);
        REQUIRE(render::BuildTranslucencyLightingVolumeInjection(InjectBounds(), settings,
                                                                 candidates, data, injection));
        REQUIRE(injection.dispatches.Size() == 6);
        CHECK(DispatchIs(injection.dispatches[0], 0, 0, 2) &&
              DispatchIs(injection.dispatches[1], 0, 2, 1) &&
              DispatchIs(injection.dispatches[2], 0, 3, 1));
        const uint32 stride = render::TranslucencyLightingVolumeInjectEntryUints;
        CHECK(injection.entries[0] == 1 && injection.entries[stride] == 3 &&
              injection.entries[2 * stride] == 0 && injection.entries[3 * stride] == 2);
        CHECK(EntryBatched(injection, 0) && EntryBatched(injection, 1) &&
              !EntryBatched(injection, 2) && !EntryBatched(injection, 3));
    }

    const uint32 batched = render::TranslucencyLightingVolumeInjectEntryBatched;
    const uint32 entries[] = {0, 0, 0, 0, 8, 8, 8, 0,       //
                              1, 0, 0, 0, 8, 8, 8, batched, //
                              1, 0, 0, 0, 8, 8, 8, 0,       //
                              2, 0, 0, 0, 8, 8, 8, 0,       //
                              2, 0, 0, 0, 8, 8, 8, batched, //
                              3, 0, 0, 0, 8, 8, 8, 0};
    InjectFactorProbe probe;
    render::TranslucencyVolumeInjectOptions options;
    options.samplers = ProbeSamplers(probe);
    // 대기 광원 0은 point 3(지역이라 구름 없음), 1은 directional(강도 0.5)이다.
    options.cloudShadowLights[0] = 3;
    options.cloudShadowStrength[0] = 1.0;
    options.cloudShadowLights[1] = 0;
    options.cloudShadowStrength[1] = 0.5;
    options.cameraPosition = Vec3d(0.0, 0.0, 0.0);
    const auto sample = [&](uint32 cascade, uint32 firstEntry, const IntVec3& coord) noexcept {
        return render::TranslucencyLightingVolumeInjectVoxel(
            data, entries, render::TranslucencyLightingVolumeInjectDispatch{cascade, firstEntry, 1},
            space, coord, options);
    };

    // voxel (5, 4, 4) 중심 P = (75, 25, 25)(카메라 거리 √6875 ≈ 82.9), 조명 위치 P′ = P + P̂ × 25다.
    const Vec3d P(75.0, 25.0, 25.0);
    const Vec3d lightingP = P + P * (25.0 / P.Length());
    const double plain = sample(0, 5, IntVec3(5, 4, 4)).ambient.x;
    REQUIRE(plain > 0.0);
    CHECK(probe.cloudCalls == 0 && probe.lightFunctionCalls == 0);

    // batch 광원 함수: P에서 표본, fade α = saturate((100 − 82.9) ÷ 20) → lerp(0.2, 0.5, α)다.
    {
        const double alpha = math::Clamp((100.0 - P.Length()) / 20.0, 0.0, 1.0);
        const double got = sample(0, 1, IntVec3(5, 4, 4)).ambient.x;
        CHECK(VolumeNear(got, plain * (disabled + (ProbeLightFunction - disabled) * alpha),
                         1e-9 * plain));
        CHECK(VolumeNear((probe.lightFunctionAt - P).Length(), 0.0, 1e-9));
        // 카메라가 멀면(fade 밖) 끈 밝기 0.2다.
        options.cameraPosition = Vec3d(1000.0, 0.0, 0.0);
        CHECK(VolumeNear(sample(0, 1, IntVec3(5, 4, 4)).ambient.x, plain * disabled, 1e-9 * plain));
        options.cameraPosition = Vec3d(0.0, 0.0, 0.0);
    }

    // 따로 광원 함수: P′에서 표본, fade 없음(카메라가 멀어도 0.5)이다.
    {
        options.cameraPosition = Vec3d(1000.0, 0.0, 0.0);
        const double got = sample(0, 2, IntVec3(5, 4, 4)).ambient.x;
        options.cameraPosition = Vec3d(0.0, 0.0, 0.0);
        CHECK(VolumeNear(got, plain * ProbeLightFunction, 1e-9 * plain));
        CHECK(VolumeNear((probe.lightFunctionAt - lightingP).Length(), 0.0, 1e-9));
    }

    // HV: 따로 항목은 기록 3을 P′에서 곱하고 batch 항목은 읽지 않는다.
    {
        const double got = sample(0, 3, IntVec3(5, 4, 4)).ambient.x;
        CHECK(VolumeNear(got, plain * ProbeHeterogeneous, 1e-9 * plain));
        CHECK(probe.heterogeneousCalls == 1 && probe.record == 3);
        CHECK(VolumeNear((probe.heterogeneousAt - lightingP).Length(), 0.0, 1e-9));
        CHECK(VolumeNear(sample(0, 4, IntVec3(5, 4, 4)).ambient.x, plain, 1e-9 * plain));
        CHECK(probe.heterogeneousCalls == 1);
    }

    // 구름: 그림자 없는 directional의 그림자 항 = lerp(1, 0.2, 0.5) = 0.6(대기 광원 1), 지역 광원
    // 3은 대기 광원 0 번호여도 구름이 없다.
    {
        CHECK(VolumeNear(sample(0, 0, IntVec3(4, 4, 4)).ambient.w, 0.6, 1e-9));
        CHECK(probe.cloudCalls == 1 && probe.atmosphere == 1);
        CHECK(VolumeNear(sample(0, 5, IntVec3(5, 4, 4)).ambient.x, plain, 1e-9 * plain));
        CHECK(probe.cloudCalls == 1);
        // cascade 1 경계 voxel (6, 4, 4)(f 0.3125): 그림자 항 = lerp(1, 0.6, f) = 0.875다.
        CHECK(VolumeNear(sample(1, 0, IntVec3(6, 4, 4)).ambient.w, 0.875, 1e-9));
    }

    // cascade 1 경계 voxel의 따로 지역 광원은 HV × 감쇠 × f × f라 HV 없는 값의 0.25배다.
    {
        const double outerPlain = sample(1, 5, IntVec3(6, 4, 4)).ambient.x;
        REQUIRE(outerPlain > 0.0);
        CHECK(VolumeNear(sample(1, 3, IntVec3(6, 4, 4)).ambient.x, outerPlain * ProbeHeterogeneous,
                         1e-9 * outerPlain));
    }
}

// 가상 그림자를 읽는 광원(칸 6.y가 음수)은 묶음에 들지 않고, 방향광도 단으로 나누지 않은 항목
// 하나다. 그 항목만 가시도를 조명 위치에서 곱한다. 방향광은 directionalCsm을 따른다.
TEST(Renderer_TranslucencyLightingVolumeVirtualShadows) {
    SystemAllocator allocator;
    render::RenderLightDesc lights[3];
    lights[0].kind = render::RenderLightKind::Directional;
    lights[0].direction = Vec3d(0.0, 0.0, 1.0);
    lights[0].color = Vec3d(2.0, 1.0, 0.5);
    for (uint32 index = 1; index < 3; ++index) {
        lights[index].kind = render::RenderLightKind::Point;
        lights[index].attenuationRadius = 1000.0;
        lights[index].color = Vec3d(100.0, 100.0, 100.0);
    }

    shader::ShaderFloat4 data[3 * render::ForwardLightFloat4Count] = {};
    for (uint32 index = 0; index < 3; ++index) {
        render::PackForwardLightData(lights[index], Vec3d(),
                                     data + index * render::ForwardLightFloat4Count, false);
    }

    // 해는 맵 0부터, 광원 1은 맵 20부터다. 광원 2는 그림자가 없다.
    data[render::ForwardLightShadowRow].y = render::ForwardLightVirtualShadowValue(0);
    data[render::ForwardLightFloat4Count + render::ForwardLightShadowRow].y =
        render::ForwardLightVirtualShadowValue(20);
    const render::TranslucencyLightingVolumeLight candidates[] = {Candidate(0, Vec3d(), 0.0, true),
                                                                  Candidate(1, Vec3d(), 100.0),
                                                                  Candidate(2, Vec3d(), 100.0)};
    render::TranslucencyLightingVolumeSettings settings;
    settings.dim = InjectDim;
    render::TranslucencyLightingVolumeInjection injection(allocator);
    REQUIRE(render::BuildTranslucencyLightingVolumeInjection(InjectBounds(), settings, candidates,
                                                             data, injection));
    REQUIRE(injection.dispatches.Size() == 6);
    constexpr uint32 Stride = render::TranslucencyLightingVolumeInjectEntryUints;
    constexpr uint32 Virtual = render::TranslucencyLightingVolumeInjectEntryVirtualShadow;
    CHECK(DispatchIs(injection.dispatches[0], 0, 0, 1) &&
          DispatchIs(injection.dispatches[1], 0, 1, 1) &&
          DispatchIs(injection.dispatches[2], 0, 2, 1));
    CHECK(injection.entries[0] == 2 && EntryBatched(injection, 0) &&
          (injection.entries[7] & Virtual) == 0);
    CHECK(injection.entries[Stride] == 0 && injection.entries[Stride + 7] == Virtual);
    CHECK(injection.entries[2 * Stride] == 1 && injection.entries[2 * Stride + 7] == Virtual);

    InjectFactorProbe probe;
    render::TranslucencyVolumeInjectOptions options;
    const auto sample = [&](uint32 dispatch) noexcept {
        return render::TranslucencyLightingVolumeInjectVoxel(
            data, injection.entries.View(), injection.dispatches[dispatch], InjectSpace(),
            IntVec3(5, 4, 4), options);
    };
    // 표본기가 없으면 빛이다.
    const double sun = sample(1).ambient.x;
    const double point = sample(2).ambient.x;
    const double unshadowed = sample(0).ambient.x;
    REQUIRE(sun > 0.0 && point > 0.0);
    CHECK(VolumeNear(point, unshadowed, 1e-9 * point));

    options.samplers = ProbeSamplers(probe);
    const Vec3d P(75.0, 25.0, 25.0);
    CHECK(VolumeNear(sample(2).ambient.x, point * ProbeVirtualShadow, 1e-9 * point));
    CHECK(probe.virtualShadowCalls == 1 && probe.virtualShadowLight == 1);
    CHECK(VolumeNear((probe.virtualShadowAt - (P + P * (25.0 / P.Length()))).Length(), 0.0, 1e-9));
    CHECK(VolumeNear(sample(1).ambient.x, sun * ProbeVirtualShadow, 1e-9 * sun));
    CHECK(probe.virtualShadowCalls == 2 && probe.virtualShadowLight == 0);
    CHECK(VolumeNear((probe.virtualShadowAt - (P - Vec3d(0.0, 0.0, 25.0))).Length(), 0.0, 1e-9));
    options.directionalCsm = false;
    CHECK(VolumeNear(sample(1).ambient.x, sun, 1e-9 * sun));
    CHECK(VolumeNear(sample(0).ambient.x, unshadowed, 1e-9 * unshadowed));
    CHECK(probe.virtualShadowCalls == 2);
}

// TLV5b2 표지(52.11절): 축소 rect(UE GetScaledRect — min 자르기, max 자르기의 1 이상), HZB 시험
// mip(max(⌊log₂ 4⌋ − 1, 0) = 1, mip 수로 자름), 상수(UV 배율 = renderSize ÷ 2·HZB, HZB 없으면 시험
// 끔), 표지 View(축소 rect·1표본, 버퍼 크기 그대로), 위치 표지(trilinear 모서리 여덟 중 볼륨 안,
// lerp > 0 inner·< 1 outer).
TEST(Renderer_TranslucencyLightingVolumeMark) {
    const render::TranslucencyVolumeMarkRect scaled =
        render::TranslucencyVolumeMarkScaledRect(IntVec2(5, 7), IntVec2(100, 60), 4);
    CHECK(scaled.min.x == 1 && scaled.min.y == 1 && scaled.size.x == 25 && scaled.size.y == 15);
    const render::TranslucencyVolumeMarkRect tiny =
        render::TranslucencyVolumeMarkScaledRect(IntVec2(0, 0), IntVec2(2, 2), 4);
    CHECK(tiny.min.x == 0 && tiny.size.x == 1 && tiny.size.y == 1);
    const render::TranslucencyVolumeMarkRect empty =
        render::TranslucencyVolumeMarkScaledRect(IntVec2(4, 4), IntVec2(1, 1), 4);
    CHECK(empty.min.x == 1 && empty.size.x == 0 && empty.size.y == 0);

    CHECK(render::TranslucencyVolumeMarkHzbMip(4, 8) == 1);
    CHECK(render::TranslucencyVolumeMarkHzbMip(8, 8) == 2);
    CHECK(render::TranslucencyVolumeMarkHzbMip(1, 8) == 0);
    CHECK(render::TranslucencyVolumeMarkHzbMip(4, 1) == 0);
    CHECK(render::TranslucencyVolumeMarkHzbMip(4, 0) == 0);

    render::TranslucencyVolumeMarkConstants constants;
    render::FillTranslucencyVolumeMarkConstants(IntVec2(100, 60), IntVec2(64, 32), 7, 64,
                                                constants);
    CHECK(constants.translucencyVolumeMarkHzbUvFactorAndSize.x == 100.0f / 128.0f &&
          constants.translucencyVolumeMarkHzbUvFactorAndSize.y == 60.0f / 64.0f);
    CHECK(constants.translucencyVolumeMarkHzbUvFactorAndSize.z == 32.0f &&
          constants.translucencyVolumeMarkHzbUvFactorAndSize.w == 16.0f);
    CHECK(constants.translucencyVolumeMarkParameters.x == 1u &&
          constants.translucencyVolumeMarkParameters.y == 1u &&
          constants.translucencyVolumeMarkParameters.z == 64u);
    render::FillTranslucencyVolumeMarkConstants(IntVec2(100, 60), IntVec2(0, 0), 0, 32, constants);
    CHECK(constants.translucencyVolumeMarkParameters.x == 0u &&
          constants.translucencyVolumeMarkParameters.y == 0u &&
          constants.translucencyVolumeMarkParameters.z == 32u);
    CHECK(constants.translucencyVolumeMarkHzbUvFactorAndSize.z == 1.0f);

    render::ViewConstants scene{};
    scene.renderSize = {100.0f, 60.0f};
    scene.invRenderSize = {0.01f, 1.0f / 60.0f};
    scene.viewRectMin = {5.0f, 7.0f};
    scene.invBufferSize = {1.0f / 128.0f, 1.0f / 64.0f};
    scene.msaaSampleCount = 4;
    render::ViewConstants markView{};
    render::MakeTranslucencyVolumeMarkViewConstants(scene, scaled, markView);
    CHECK(markView.renderSize.x == 25.0f && markView.renderSize.y == 15.0f);
    CHECK(markView.invRenderSize.x == 1.0f / 25.0f && markView.invRenderSize.y == 1.0f / 15.0f);
    CHECK(markView.viewRectMin.x == 1.0f && markView.viewRectMin.y == 1.0f);
    CHECK(markView.invBufferSize.x == 1.0f / 128.0f && markView.msaaSampleCount == 1);

    // inner −100–100 cm·outer −400–400 cm, Dim 20(voxel 10·40 cm).
    render::TranslucencyLightingVolumeConstants space{};
    space.translucencyLightingVolumeMinInner =
        shader::ShaderFloat4{-100.0f, -100.0f, -100.0f, 1.0f / 20.0f};
    space.translucencyLightingVolumeInvSizeInner =
        shader::ShaderFloat4{1.0f / 200.0f, 1.0f / 200.0f, 1.0f / 200.0f, 10.0f};
    space.translucencyLightingVolumeMinOuter =
        shader::ShaderFloat4{-400.0f, -400.0f, -400.0f, 1.0f / 20.0f};
    space.translucencyLightingVolumeInvSizeOuter =
        shader::ShaderFloat4{1.0f / 800.0f, 1.0f / 800.0f, 1.0f / 800.0f, 40.0f};
    const auto contains = [](const render::TranslucencyVolumeMarkVoxels& voxels, uint32 cascade,
                             const IntVec3& coord) noexcept {
        for (uint32 index = 0; index < voxels.counts[cascade]; ++index) {
            const IntVec3& corner = voxels.corners[cascade][index];
            if (corner.x == coord.x && corner.y == coord.y && corner.z == coord.z) {
                return true;
            }
        }

        return false;
    };

    // 중심: inner UV 0.5(coord 10 — 바닥 9), lerp 1이라 outer 없음.
    render::TranslucencyVolumeMarkVoxels voxels;
    render::TranslucencyVolumeMarkPosition(space, Vec3d(0.0, 0.0, 0.0), 20, voxels);
    CHECK(voxels.counts[0] == 8 && voxels.counts[1] == 0);
    CHECK(contains(voxels, 0, IntVec3(9, 9, 9)) && contains(voxels, 0, IntVec3(10, 10, 10)));

    // inner 밖(lerp 0): outer UV x 550/800(coord 13.75 — 바닥 13)만이다.
    render::TranslucencyVolumeMarkPosition(space, Vec3d(150.0, 0.0, 0.0), 20, voxels);
    CHECK(voxels.counts[0] == 0 && voxels.counts[1] == 8);
    CHECK(contains(voxels, 1, IntVec3(13, 9, 9)) && contains(voxels, 1, IntVec3(14, 10, 10)));

    // inner 경계 가까이(UV x 0.01 — coord 0.2, 바닥 −1): inner는 x 0 모서리 넷만, lerp 0.06이라
    // outer도 여덟이다.
    render::TranslucencyVolumeMarkPosition(space, Vec3d(-98.0, 0.0, 0.0), 20, voxels);
    CHECK(voxels.counts[0] == 4 && voxels.counts[1] == 8);
    CHECK(contains(voxels, 0, IntVec3(0, 9, 9)) && !contains(voxels, 0, IntVec3(-1, 9, 9)));
}

// 표지 소비 CPU 참조(52.11절 TLV5b3): 좌표 묶기(축 10 bit), 감은 간접 그룹 수(64 스레드 — Rocks
// 감기 65535), dilate(자기와 대각 여덟, 볼륨 밖 버림, 면 이웃은 표지하지 않는다).
TEST(Renderer_TranslucencyLightingVolumeMarkConsume) {
    const IntVec3 coords[] = {IntVec3(0, 0, 0), IntVec3(255, 0, 7), IntVec3(1, 2, 3),
                              IntVec3(1023, 1023, 1023)};
    for (const IntVec3& coord : coords) {
        CHECK(render::TranslucencyVolumeMarkUnpackVoxel(
                  render::TranslucencyVolumeMarkPackVoxel(coord)) == coord);
    }

    CHECK(render::TranslucencyVolumeMarkPackVoxel(IntVec3(1, 2, 3)) == (1u | 2u << 10 | 3u << 20));

    const auto groupsAre = [](uint32 count, uint32 x, uint32 y) noexcept {
        const render::ComputeGroupCount groups =
            render::TranslucencyVolumeMarkDispatchGroups(count);
        return groups.x == x && groups.y == y && groups.z == 1;
    };
    CHECK(groupsAre(0, 0, 1));
    CHECK(groupsAre(1, 1, 1));
    CHECK(groupsAre(64, 1, 1));
    CHECK(groupsAre(65, 2, 1));
    CHECK(groupsAre(65535u * 64u, 65535, 1));
    CHECK(groupsAre(65535u * 64u + 1u, 65535, 2));

    constexpr int32 Dim = 4;
    constexpr usize Count = static_cast<usize>(Dim) * Dim * Dim;
    const auto index = [](int32 x, int32 y, int32 z) noexcept {
        return static_cast<usize>(x + Dim * (y + Dim * z));
    };
    uint32 marks[Count] = {};
    uint32 dilated[Count] = {};
    marks[index(0, 0, 0)] = render::TranslucencyVolumeMarkValue;
    marks[index(2, 2, 2)] = 1;
    REQUIRE(render::TranslucencyVolumeMarkDilate(marks, Dim, dilated));
    // 구석 (0, 0, 0)은 자기와 (1, 1, 1)만 볼륨 안이다.
    CHECK(dilated[index(0, 0, 0)] == 255 && dilated[index(1, 1, 1)] == 255);
    // (2, 2, 2)의 대각 여덟은 모두 [0, 4) 안이다.
    for (int32 dz = -1; dz <= 1; dz += 2) {
        for (int32 dy = -1; dy <= 1; dy += 2) {
            for (int32 dx = -1; dx <= 1; dx += 2) {
                CHECK(dilated[index(2 + dx, 2 + dy, 2 + dz)] == 255);
            }
        }
    }

    CHECK(dilated[index(2, 2, 2)] == 255);
    // 면 이웃은 표지하지 않는다.
    CHECK(dilated[index(1, 0, 0)] == 0 && dilated[index(3, 2, 2)] == 0);
    uint32 total = 0;
    for (const uint32 value : dilated) {
        total += value != 0 ? 1u : 0u;
    }

    // (1, 1, 1)은 두 표지가 함께 덮는다: 2 + 9 − 1이다.
    CHECK(total == 10);
    uint32 wrong[Count - 1] = {};
    CHECK(!render::TranslucencyVolumeMarkDilate(marks, Dim, Span<uint32>(wrong, Count - 1)));
}

} // namespace translucency_lighting_volume_tests_file
