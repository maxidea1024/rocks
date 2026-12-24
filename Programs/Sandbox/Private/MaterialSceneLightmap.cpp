#include "MaterialSceneLightmap.h"

#include "MaterialSceneSpecifiedCapture.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>
#include <StaticLighting/Lightmap/LightmapDecodeInput.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

// M_LitConstant 원본의 값이다.
constexpr Vec3d BaseColor(0.8, 0.5, 0.3);
constexpr double Metallic = 0.25;
constexpr double Emissive = 0.01;
constexpr Vec3d SunColor(4.0, 3.0, 2.0);
constexpr double RelativeTolerance = 0.01;
// mask는 8 bit로 GBuffer를 지나고(반 칸 0.002), 태양이 장면 색 half에서 라이트맵과 더해진다.
constexpr double MaskTolerance = 0.01;

// 벽이 쓰는 계수다. 방향 절반의 a는 고품질에서 LogL 잔차, 저품질에서 SH 상수항이다.
constexpr Color ColorTexel(200, 150, 100, 180);
constexpr Color DirectionTexel(60, 128, 90, 77);
constexpr Color UnusedTexel(10, 250, 10, 250);
// 벽이 쓰는 자리는 가로 오른쪽 절반의 안쪽이다(필터가 바깥 texel을 읽지 않는다).
constexpr Vec4 CoordinateScaleBias(0.25f, 0.5f, 0.625f, 0.25f);

// 정적 그림자다. 태양의 채널만 중간 값이고 나머지는 다른 값이라 채널이 틀리면 밝기가 달라진다.
constexpr int32 SunShadowChannel = 2;
constexpr Color ShadowTexel(255, 0, 140, 30);
constexpr Color UnusedShadowTexel(0, 255, 255, 255);
constexpr float InvPenumbraSize = 2.0f;
constexpr uint32 AllShadowChannels = 0xF;

constexpr int32 FirstColumn = 9;
constexpr int32 LastColumn = 24;
constexpr int32 FirstRow = 12;
constexpr int32 LastRow = 52;

Vec3d PixelAt(const Array<uint8>& image, usize pixel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data()) + pixel * 4;
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(halves[0])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[2])));
}

// CPU 디코딩으로 구한 벽의 라이트맵 휘도다(벽 법선은 −X).
Vec3d ExpectedLightmap(uint32 side) noexcept {
    const render::RenderStaticLightingDesc lighting = LightmapSceneLighting(side);
    LightmapDecodeInput input;
    input.coefficient0 = ColorTexel;
    input.coefficient1 = DirectionTexel;
    for (uint32 index = 0; index < render::RenderLightmapCoefficientCount; ++index) {
        input.scale[index] = lighting.scaleVectors[index];
        input.add[index] = lighting.addVectors[index];
    }

    input.worldNormal = Vec3(-1.0f, 0.0f, 0.0f);
    const LightmapLighting decoded = side == 0 ? DecodeLightmapHq(input) : DecodeLightmapLq(input);
    const double diffuse = 1.0 - Metallic;
    return Vec3d(static_cast<double>(decoded.diffuse.x) * BaseColor.x * diffuse,
                 static_cast<double>(decoded.diffuse.y) * BaseColor.y * diffuse,
                 static_cast<double>(decoded.diffuse.z) * BaseColor.z * diffuse);
}

// CPU 디코딩으로 구한 벽의 태양 mask다.
double ExpectedMask(uint32 side) noexcept {
    const render::RenderStaticLightingDesc lighting = LightmapSceneLighting(side);
    constexpr float UnormScale = 1.0f / 255.0f;
    const Vec4 distance(static_cast<float>(ShadowTexel.r) * UnormScale,
                        static_cast<float>(ShadowTexel.g) * UnormScale,
                        static_cast<float>(ShadowTexel.b) * UnormScale,
                        static_cast<float>(ShadowTexel.a) * UnormScale);
    const Vec4 shadow = DecodeStaticShadow(distance, lighting.invUniformPenumbraSize,
                                           static_cast<uint8>(lighting.shadowChannelMask));
    static_assert(SunShadowChannel == 2, "the sun reads the blue channel");
    return static_cast<double>(shadow.z);
}

bool FillTexels(Array<Color>& texels, const Color& upper, const Color& lower,
                const Color& unused) noexcept {
    if (!texels.TryResize(usize{LightmapSceneAtlasSize} * LightmapSceneAtlasSize)) {
        return false;
    }

    for (uint32 y = 0; y < LightmapSceneAtlasSize; ++y) {
        for (uint32 x = 0; x < LightmapSceneAtlasSize; ++x) {
            texels[usize{y} * LightmapSceneAtlasSize + x] = x < LightmapSceneAtlasSize / 2 ? unused
                                                            : y < LightmapSceneAtlasSize / 2
                                                                ? upper
                                                                : lower;
        }
    }

    return true;
}

double RelativeError(const Vec3d& value, const Vec3d& expected) noexcept {
    return math::Max(
        math::Abs(value.x / expected.x - 1.0),
        math::Max(math::Abs(value.y / expected.y - 1.0), math::Abs(value.z / expected.z - 1.0)));
}

} // namespace

bool FillLightmapSceneTexels(Array<Color>& texels) noexcept {
    return FillTexels(texels, ColorTexel, DirectionTexel, UnusedTexel);
}

bool FillLightmapSceneShadowTexels(Array<Color>& texels) noexcept {
    return FillTexels(texels, ShadowTexel, ShadowTexel, UnusedShadowTexel);
}

render::RenderStaticLightingDesc LightmapSceneLighting(uint32 side) noexcept {
    render::RenderStaticLightingDesc desc;
    desc.coordinateScaleBias = CoordinateScaleBias;
    desc.invUniformPenumbraSize =
        Vec4(InvPenumbraSize, InvPenumbraSize, InvPenumbraSize, InvPenumbraSize);
    // 오른쪽 벽은 태양의 채널이 없다.
    desc.shadowChannelMask =
        side == 0 ? AllShadowChannels : AllShadowChannels & ~(1u << SunShadowChannel);
    if (side == 0) {
        desc.scaleVectors[0] = Vec4(1.0f, 1.0f, 1.0f, 8.0f);
        desc.addVectors[0] = Vec4(0.0f, 0.0f, 0.0f, -4.0f);
        desc.scaleVectors[1] = Vec4(2.0f, 2.0f, 2.0f, 0.0f);
        desc.addVectors[1] = Vec4(-1.0f, -1.0f, -1.0f, 0.6f);
        return desc;
    }

    desc.scaleVectors[0] = Vec4(0.6f, 0.6f, 0.6f, 1.0f);
    desc.addVectors[0] = Vec4(0.1f, 0.1f, 0.1f, 0.0f);
    desc.scaleVectors[1] = Vec4(2.0f, 2.0f, 2.0f, 1.0f);
    desc.addVectors[1] = Vec4(-1.0f, -1.0f, -1.0f, 0.0f);
    return desc;
}

render::RenderLightDesc LightmapSceneSun(LightmapSceneFrame frame) noexcept {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.direction = Vec3d(-0.8, 0.0, 0.6);
    desc.tangent = Vec3d(0.0, 1.0, 0.0);
    desc.color = SunColor;
    desc.directLightingBaked = frame == LightmapSceneFrame::Baked;
    if (frame == LightmapSceneFrame::Masked) {
        desc.mobility = render::RenderLightMobility::Stationary;
        desc.castStaticShadows = true;
        desc.precomputedValid = true;
        desc.shadowMapChannel = SunShadowChannel;
    }

    return desc;
}

void CheckLightmapScene(const Array<Array<uint8>>& frames, bool readsMasks,
                        DecalCheck check) noexcept {
    const Array<uint8>& bakedImage = frames[static_cast<usize>(LightmapSceneFrame::Baked)];
    const Array<uint8>& maskedImage = frames[static_cast<usize>(LightmapSceneFrame::Masked)];
    const Array<uint8>& litImage = frames[static_cast<usize>(LightmapSceneFrame::Unbaked)];
    const Vec3d expected[LightmapSceneSideCount] = {ExpectedLightmap(0), ExpectedLightmap(1)};
    const Vec3d emissive(Emissive, Emissive, Emissive);
    // 태양 확산만의 휘도다(정반사가 있어 화소는 이보다 밝다).
    const double weight = -LightmapSceneSun(LightmapSceneFrame::Unbaked).direction.x *
                          (1.0 - Metallic) / math::Pi<double>;
    const Vec3d sun(BaseColor.x * SunColor.x * weight, BaseColor.y * SunColor.y * weight,
                    BaseColor.z * SunColor.z * weight);
    double errors[LightmapSceneSideCount] = {};
    // 둘째 프레임에 더해진 태양 ÷ 가려지지 않은 태양과 CPU mask의 차이다.
    const double masks[LightmapSceneSideCount] = {readsMasks ? ExpectedMask(0) : 1.0,
                                                  readsMasks ? ExpectedMask(1) : 1.0};
    double maskErrors[LightmapSceneSideCount] = {};
    double maskSample[LightmapSceneSideCount] = {};
    double weakest = 1.0e9;
    Vec3d sample[LightmapSceneSideCount];
    for (int32 y = FirstRow; y < LastRow; ++y) {
        for (int32 x = FirstColumn; x < LastColumn; ++x) {
            const usize row =
                static_cast<usize>(y) * static_cast<usize>(SpecifiedCaptureSceneSize.x);
            const usize pixels[LightmapSceneSideCount] = {
                row + static_cast<usize>(x),
                row + static_cast<usize>(SpecifiedCaptureSceneSize.x - 1 - x)};
            for (uint32 side = 0; side < LightmapSceneSideCount; ++side) {
                sample[side] = PixelAt(bakedImage, pixels[side]) - emissive;
                errors[side] = math::Max(errors[side], RelativeError(sample[side], expected[side]));
                const Vec3d lit = PixelAt(litImage, pixels[side]) - emissive;
                weakest = math::Min(
                    weakest, math::Min(lit.x / sun.x, math::Min(lit.y / sun.y, lit.z / sun.z)));
                const Vec3d added = PixelAt(maskedImage, pixels[side]) - emissive - sample[side];
                maskSample[side] = added.x / lit.x;
                maskErrors[side] =
                    math::Max(maskErrors[side],
                              math::Max(math::Abs(maskSample[side] - masks[side]),
                                        math::Max(math::Abs(added.y / lit.y - masks[side]),
                                                  math::Abs(added.z / lit.z - masks[side]))));
            }
        }
    }

    for (uint32 side = 0; side < LightmapSceneSideCount; ++side) {
        printf("    scene LM %s quality: (%.4f, %.4f, %.4f), reference (%.4f, %.4f, %.4f), error "
               "%.5f\n",
               side == 0 ? "high" : "low", sample[side].x, sample[side].y, sample[side].z,
               expected[side].x, expected[side].y, expected[side].z, errors[side]);
        printf("    scene LM %s quality sun mask: %.4f, reference %.4f, error %.5f\n",
               side == 0 ? "high" : "low", maskSample[side], masks[side], maskErrors[side]);
    }

    printf("    scene LM without lightmaps: at least %.4f of the sun diffuse\n", weakest);
    check(errors[0] <= RelativeTolerance,
          "scene LM high quality lightmap matches the CPU decoding and the baked sun adds nothing");
    check(errors[1] <= RelativeTolerance,
          "scene LM low quality lightmap matches the CPU decoding and the baked sun adds nothing");
    check(maskErrors[0] <= MaskTolerance,
          "scene LM stationary sun is multiplied by its baked shadow channel");
    check(maskErrors[1] <= MaskTolerance,
          "scene LM stationary sun is shadowed where the lightmap has no channel for it");
    check(weakest >= 1.0 - RelativeTolerance,
          "scene LM walls without lightmaps are lit by the sun again");
}

} // namespace sandbox
