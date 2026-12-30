#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/SkyLight.h>
#include <TestSupport/Test.h>

// RS7a sky light CPU 몫 시험이다(Docs/Design/Renderer 30.2절 — UE SystemTextures.cpp
// PreintegratedGF, ReflectionEnvironmentShared.ush mip ↔ roughness·GetSkySHDiffuse,
// ReflectionEnvironmentShaders.usf GetCubemapVector·SH 계수). 기대값은 해석식(상수·cosine 환경)으로
// 구한다.
using namespace rocks;

namespace sky_light_tests_file {

namespace {

bool Near(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

// 구면 수치 적분(위도·경도 격자)으로 환경 radiance를 SH에 투영한다.
template <typename Radiance>
void ProjectEnvironment(Radiance radiance, double (&red)[render::SkyShCoefficientCount],
                        double (&green)[render::SkyShCoefficientCount],
                        double (&blue)[render::SkyShCoefficientCount]) noexcept {
    constexpr uint32 Rows = 256;
    constexpr uint32 Columns = 512;
    for (uint32 index = 0; index < render::SkyShCoefficientCount; ++index) {
        red[index] = green[index] = blue[index] = 0.0;
    }

    for (uint32 row = 0; row < Rows; ++row) {
        const double theta = (row + 0.5) * math::Pi<double> / Rows;
        const double sinTheta = platform::PlatformMath::Sin(theta);
        const double solid =
            sinTheta * (math::Pi<double> / Rows) * (2.0 * math::Pi<double> / Columns);
        for (uint32 column = 0; column < Columns; ++column) {
            const double phi = (column + 0.5) * 2.0 * math::Pi<double> / Columns;
            const Vec3d direction(sinTheta * platform::PlatformMath::Cos(phi),
                                  sinTheta * platform::PlatformMath::Sin(phi),
                                  platform::PlatformMath::Cos(theta));
            double basis[render::SkyShCoefficientCount];
            render::SkyShBasis(direction, basis);
            const Vec3d value = radiance(direction);
            for (uint32 index = 0; index < render::SkyShCoefficientCount; ++index) {
                red[index] += basis[index] * value.x * solid;
                green[index] += basis[index] * value.y * solid;
                blue[index] += basis[index] * value.z * solid;
            }
        }
    }
}

} // namespace

// PreintegratedGF: 거울에 가까운 roughness·정면이면 A ≈ 1·B ≈ 0, 스치는 각에서 B가 커진다. LUT는
// 텍셀 중심 표본을 unorm16(RG8Unorm이면 unorm8)으로 반올림한 값이다. 형식은 RG16Unorm 필터 능력이
// 정한다(UE SystemTextures.cpp:539–543).
TEST(Renderer_SkyLightPreintegratedGf) {
    const Vec2 mirror = render::PreintegratedGfSample(0.999f, 0.02f);
    CHECK(Near(mirror.x, 1.0, 0.02) && mirror.y < 0.01f);
    const Vec2 grazing = render::PreintegratedGfSample(0.05f, 0.5f);
    const Vec2 facing = render::PreintegratedGfSample(0.95f, 0.5f);
    CHECK(grazing.y > facing.y);

    using graphics::PixelFormat;
    using graphics::PixelFormatCaps;
    CHECK(render::PreintegratedGfFormat(PixelFormatCaps::Sampled | PixelFormatCaps::Filterable |
                                        PixelFormatCaps::RenderTarget) == PixelFormat::RG16Unorm);
    CHECK(render::PreintegratedGfFormat(PixelFormatCaps::Sampled) == PixelFormat::RG8Unorm);
    CHECK(render::PreintegratedGfFormat(PixelFormatCaps::None) == PixelFormat::RG8Unorm);

    constexpr usize Texels = usize{render::PreintegratedGfWidth} * render::PreintegratedGfHeight;
    uint8 wide[Texels * 4];
    REQUIRE(render::BuildPreintegratedGf(PixelFormat::RG16Unorm, Span<uint8>(wide)));
    const Vec2 corner = render::PreintegratedGfSample(0.5f / 128.0f, 0.5f / 32.0f);
    const float cornerA = math::Clamp(corner.x, 0.0f, 1.0f);
    const float cornerB = math::Clamp(corner.y, 0.0f, 1.0f);
    uint16 wideA = 0;
    uint16 wideB = 0;
    platform::MemoryCopy(&wideA, wide, sizeof(wideA));
    platform::MemoryCopy(&wideB, wide + sizeof(wideA), sizeof(wideB));
    CHECK(wideA == static_cast<uint16>(static_cast<int32>(cornerA * 65535.0f + 0.5f)));
    CHECK(wideB == static_cast<uint16>(static_cast<int32>(cornerB * 65535.0f + 0.5f)));

    uint8 narrow[Texels * 2];
    REQUIRE(render::BuildPreintegratedGf(PixelFormat::RG8Unorm, Span<uint8>(narrow)));
    CHECK(narrow[0] == static_cast<uint8>(static_cast<int32>(cornerA * 255.0f + 0.5f)));
    CHECK(narrow[1] == static_cast<uint8>(static_cast<int32>(cornerB * 255.0f + 0.5f)));

    // 크기가 형식과 맞지 않거나 다른 형식이면 만들지 않는다.
    CHECK(!render::BuildPreintegratedGf(PixelFormat::RG16Unorm, Span<uint8>(narrow)));
    CHECK(!render::BuildPreintegratedGf(PixelFormat::RG8Unorm, Span<uint8>(wide)));
    CHECK(!render::BuildPreintegratedGf(PixelFormat::RGBA8Unorm, Span<uint8>(wide)));
    uint8 small[4];
    CHECK(!render::BuildPreintegratedGf(PixelFormat::RG16Unorm, Span<uint8>(small)));
}

// mip ↔ roughness: 왕복, 최상위 mip(1×1에서 1단 위)의 roughness 1.
TEST(Renderer_SkyLightMipRoughness) {
    constexpr double MaxMip = 7.0;
    CHECK(Near(render::ReflectionCaptureRoughnessFromMip(MaxMip - 2.0, MaxMip), 1.0, 1.0e-12));
    for (const double roughness : {0.05, 0.25, 0.5, 0.9}) {
        const double mip = render::ReflectionCaptureMipFromRoughness(roughness, MaxMip);
        CHECK(Near(render::ReflectionCaptureRoughnessFromMip(mip, MaxMip), roughness, 1.0e-12));
    }
}

// cube face 방향: face 가운데가 +X·−X·+Y·−Y·+Z·−Z이고 UE 축 배치를 따른다.
TEST(Renderer_SkyLightCubemapVector) {
    const Vec3d centers[render::CubeFaceCount] = {Vec3d(1, 0, 0), Vec3d(-1, 0, 0),
                                                  Vec3d(0, 1, 0), Vec3d(0, -1, 0),
                                                  Vec3d(0, 0, 1), Vec3d(0, 0, -1)};
    for (uint32 face = 0; face < render::CubeFaceCount; ++face) {
        const Vec3d center = render::CubemapVector(Vec2d(0.0, 0.0), face);
        CHECK(center.x == centers[face].x && center.y == centers[face].y &&
              center.z == centers[face].z);
    }

    // +Z face의 오른쪽 가장자리는 +X 쪽, 아래쪽(v = 1)은 −Y 쪽이다.
    const Vec3d edge = render::CubemapVector(Vec2d(1.0, 1.0), 4);
    CHECK(edge.x == 1.0 && edge.y == -1.0 && edge.z == 1.0);
}

// SH: 상수 환경 L은 모든 법선에서 diffuse L(UE 규약 — DiffuseColor에 곱하는 radiance)이고 평균
// 밝기도 L이다. cosine 환경 max(0, z)는 +Z에서 2/3(∫cos² ÷ π), −Z에서 거의 0이다.
TEST(Renderer_SkyLightShDiffuse) {
    double red[render::SkyShCoefficientCount];
    double green[render::SkyShCoefficientCount];
    double blue[render::SkyShCoefficientCount];
    ProjectEnvironment([](const Vec3d&) noexcept { return Vec3d(0.5, 1.0, 2.0); }, red, green,
                       blue);
    Vec4d packed[render::SkyIrradianceElementCount];
    render::PackSkyIrradiance(red, green, blue, packed);
    for (const Vec3d normal : {Vec3d(0, 0, 1), Vec3d(1, 0, 0), Vec3d(0, -1, 0)}) {
        const Vec3d diffuse = render::SkyShDiffuse(packed, normal);
        CHECK(Near(diffuse.x, 0.5, 1.0e-3) && Near(diffuse.y, 1.0, 1.0e-3) &&
              Near(diffuse.z, 2.0, 2.0e-3));
    }

    CHECK(Near(packed[7].x, 3.5 / 3.0 * 0.9999, 2.0e-3) && packed[6].w == 1.0);

    ProjectEnvironment(
        [](const Vec3d& direction) noexcept {
            const double up = direction.z > 0.0 ? direction.z : 0.0;
            return Vec3d(up, up, up);
        },
        red, green, blue);
    render::PackSkyIrradiance(red, green, blue, packed);
    CHECK(Near(render::SkyShDiffuse(packed, Vec3d(0, 0, 1)).x, 2.0 / 3.0, 0.03));
    CHECK(render::SkyShDiffuse(packed, Vec3d(0, 0, -1)).x < 0.05);
}

} // namespace sky_light_tests_file
