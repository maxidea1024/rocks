#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RenderView.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <TestSupport/Test.h>

// TLV1 시험이다(Docs/Design/Renderer 52.5절): cascade 경계(UE CalcTranslucencyLightingVolumeBounds
// — 기본 FOV, 원근 적응·snap, 반경 0, 위치 고정, 음수 좌표 snap), 상수 slot 값, history 갱신, 표본
// 식(UV·cascade lerp, SH 두 band NonDirectional·Directional — UE SHCommon 기저).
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

} // namespace translucency_lighting_volume_tests_file

using namespace translucency_lighting_volume_tests_file;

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

// inner 0이면 cascade 0의 꼭짓점이 모두 카메라라 반경 0 — 한 점 상자(크기 0)다. 위치 고정이면
// history 경계 그대로이고(history 없으면 계산한다), history 갱신은 min·크기·voxel 크기를 담는다.
TEST(Renderer_TranslucencyLightingVolumeBoundsDegenerateAndFrozen) {
    render::TranslucencyLightingVolumeSettings settings;
    settings.innerDistance = 0.0f;
    const Vec3d location(10.0, 20.0, 30.0);
    const render::RenderView view = MakeVolumeView(location, 0.0, 64, 64);
    render::TranslucencyLightingVolumeBounds bounds;
    render::ComputeTranslucencyLightingVolumeBounds(view, settings, nullptr, bounds);
    CHECK(VolumeNear(bounds.cascades[0].min, location));
    CHECK(bounds.cascades[0].size == Vec3d(0.0, 0.0, 0.0));
    CHECK(bounds.cascades[1].size.x > 0.0);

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
