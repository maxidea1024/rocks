#include "ExposureIlluminanceSelfTest.h"

#include "GBufferDTestDesc.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/MaterialEnums.h>
#include <RenderGraph/GraphResourcePool.h>
#include <Renderer/ExposureIlluminance.h>
#include <Renderer/ExposureIlluminanceGpu.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/PostExposure.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SkyLight.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <stdio.h>

#include "../../../Engine/Shaders/Shared/SubsurfaceProfileLayout.h"

namespace sandbox {

namespace {

using namespace rocks;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s exposure illuminance: %s\n", backendName, what);
    }
}

// 장면 텍스처 7 × 5, view 사각형 min (1, 1)·크기 6 × 4(축소 2의 사각형 min 내림·끝 올림을
// 가른다)다.
constexpr IntVec2 SceneExtent(7, 5);
constexpr IntVec2 ViewMin(1, 1);
constexpr IntVec2 ViewSize(6, 4);
constexpr uint32 ScenePixels = 7 * 5;
constexpr uint32 ViewPixels = 6 * 4;
constexpr float PreExposure = 2.0f;
constexpr float SurfaceDeviceZ = 0.5f;
// view 사각형 안 픽셀(행 우선)의 갈래 번호다.
constexpr uint32 SkyPixel = 0;
constexpr uint32 UnlitPixel = 1;
constexpr uint32 MetalPixel = 3;
constexpr uint32 DarkPixel = 5;
constexpr uint32 SubsurfacePixel = 6;
constexpr uint32 FoliagePixel = 7;
constexpr uint32 ClothPixel = 8;
constexpr uint32 EyePixel = 9;
constexpr uint32 ProfilePixel = 10;
constexpr uint32 ClearCoatPixel = 11;
constexpr uint32 DarkFoliagePixel = 12;
// 장면 색이 0이라 휘도 하한이 드러나는 픽셀과 emissive가 장면 색보다 밝은 픽셀이다.
constexpr uint32 BlackColorPixel = 13;
constexpr uint32 BrightEmissivePixel = 14;
// clip → translated world: x·y × 200 cm, z 80 cm다(픽셀 중심 |x| ≤ 167 — 볼륨 inner에서 lerp 1인
// 자리와 0–1 사이 전이 띠를 다 지난다).
constexpr double PositionScale = 200.0;
constexpr double PositionZ = 80.0;
// PreintegratedGF 상수(RGBA8Unorm r·g byte)다.
constexpr uint8 GfScaleByte = 204;
constexpr uint8 GfBiasByte = 26;
// 알려진 볼륨의 한 변과 대조 허용(볼륨 bilinear 8 bit 분수)이다.
constexpr int32 VolumeDim = 4;
constexpr double RelativeTolerance = 1.0e-2;
constexpr double AbsoluteTolerance = 1.0e-5;
constexpr double DielectricSpecularScale = 0.08;
constexpr double F90Scale = 50.0;
constexpr double Pi = 3.14159265358979323846;

bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <=
           AbsoluteTolerance + RelativeTolerance * math::Abs(expected);
}

// view 사각형 안 픽셀의 표면이다(하늘 픽셀은 쓰지 않는다).
render::GBufferSurface PixelSurface(uint32 pixel) noexcept {
    render::GBufferSurface surface;
    // 카메라 쪽(−Z)에서 픽셀마다 조금씩 기운 법선이다.
    const double tilt = 0.05 * static_cast<double>(pixel % 5);
    const Vec3d normal = Vec3d(tilt, -0.5 * tilt, -1.0).NormalizedOr(Vec3d(0.0, 0.0, -1.0));
    surface.normal = Vec3(static_cast<float>(normal.x), static_cast<float>(normal.y),
                          static_cast<float>(normal.z));
    const float step = static_cast<float>(pixel) / static_cast<float>(ViewPixels);
    surface.baseColor = Vec3(0.2f + 0.6f * step, 0.5f, 0.8f - 0.6f * step);
    surface.roughness = 0.25f + 0.5f * step;
    surface.subsurfaceColor = Vec3(0.6f, 0.3f, 0.1f);
    surface.opacity = 0.5f;
    switch (pixel) {
    case UnlitPixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::Unlit);
        break;
    case MetalPixel:
        surface.metallic = 1.0f;
        break;
    case DarkPixel:
        surface.baseColor = Vec3(0.004f, 0.004f, 0.004f);
        break;
    case SubsurfacePixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::Subsurface);
        break;
    case FoliagePixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::TwoSidedFoliage);
        break;
    case DarkFoliagePixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::TwoSidedFoliage);
        surface.baseColor = Vec3(0.004f, 0.004f, 0.004f);
        break;
    case ClothPixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::Cloth);
        surface.customData0 = 0.5f;
        break;
    case EyePixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::Eye);
        surface.customData0 = 0.75f;
        surface.irisPlaneNormalCode = Vec2(0.4f, 0.6f);
        break;
    case ProfilePixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::SubsurfaceProfile);
        surface.metallic = 0.25f;
        surface.opacity = 1.0f;
        break;
    case ClearCoatPixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::ClearCoat);
        surface.customData0 = 0.8f;
        surface.customData1 = 0.3f;
        break;
    default:
        break;
    }

    return surface;
}

// 조명이 끝난 장면 색(× preExposure — half로 정확한 값)이다.
Vec3d LitColor(uint32 pixel) noexcept {
    if (pixel == BlackColorPixel) {
        return Vec3d();
    }

    return Vec3d(0.5 + 0.0625 * pixel, 1.0 + 0.125 * (pixel % 7), 2.0 - 0.0625 * pixel);
}

// base pass 뒤 장면 색(emissive × preExposure)이다.
Vec3d EmissiveColor(uint32 pixel) noexcept {
    if (pixel == BrightEmissivePixel) {
        return Vec3d(8.0, 8.0, 8.0);
    }

    return pixel % 3 == 0 ? Vec3d(0.125, 0.25, 0.0625) : Vec3d();
}

struct IlluminanceScene {
    render::GBufferTexels texels[ScenePixels];
    render::GBufferSurface decoded[ScenePixels];
    float deviceZ[ScenePixels] = {};
    uint16 lit[ScenePixels * 4] = {};
    uint16 emissive[ScenePixels * 4] = {};
};

usize SceneIndex(IntVec2 at) noexcept {
    return static_cast<usize>(at.y) * static_cast<usize>(SceneExtent.x) + static_cast<usize>(at.x);
}

uint32 ViewPixelOf(IntVec2 at) noexcept {
    return static_cast<uint32>((at.y - ViewMin.y) * ViewSize.x + (at.x - ViewMin.x));
}

void StoreColor(uint16* target, const Vec3d& color) noexcept {
    target[0] = platform::PlatformMath::FloatToHalf(static_cast<float>(color.x));
    target[1] = platform::PlatformMath::FloatToHalf(static_cast<float>(color.y));
    target[2] = platform::PlatformMath::FloatToHalf(static_cast<float>(color.z));
    target[3] = platform::PlatformMath::FloatToHalf(1.0f);
}

void BuildScene(IlluminanceScene& scene) noexcept {
    // view 사각형 밖은 큰 색이라 잘못 읽으면 드러난다.
    for (uint32 index = 0; index < ScenePixels; ++index) {
        StoreColor(scene.lit + index * 4, Vec3d(1024.0, 1024.0, 1024.0));
        StoreColor(scene.emissive + index * 4, Vec3d(1024.0, 1024.0, 1024.0));
    }

    for (int32 y = ViewMin.y; y < ViewMin.y + ViewSize.y; ++y) {
        for (int32 x = ViewMin.x; x < ViewMin.x + ViewSize.x; ++x) {
            const IntVec2 at(x, y);
            const usize index = SceneIndex(at);
            const uint32 pixel = ViewPixelOf(at);
            const render::GBufferSurface surface =
                render::ApplyShadingModelSurfaceRules(PixelSurface(pixel));
            scene.texels[index] = render::EncodeGBuffer(surface, {});
            scene.decoded[index] = render::DecodeGBuffer(scene.texels[index], {});
            scene.deviceZ[index] = pixel == SkyPixel ? 0.0f : SurfaceDeviceZ;
            StoreColor(scene.lit + index * 4, LitColor(pixel));
            StoreColor(scene.emissive + index * 4, EmissiveColor(pixel));
        }
    }
}

// 볼륨 공간: inner (−200)³–(200)³, outer (−800)³–(800)³이다(TranslucencyLightingVolumeSelfTest의
// 알려진 볼륨과 같다).
render::TranslucencyLightingVolumeConstants VolumeSpace() noexcept {
    render::TranslucencyLightingVolumeConstants space{};
    const float invDim = 1.0f / static_cast<float>(VolumeDim);
    space.translucencyLightingVolumeMinInner =
        shader::ShaderFloat4{-200.0f, -200.0f, -200.0f, invDim};
    space.translucencyLightingVolumeMinOuter =
        shader::ShaderFloat4{-800.0f, -800.0f, -800.0f, invDim};
    space.translucencyLightingVolumeInvSizeInner =
        shader::ShaderFloat4{1.0f / 400.0f, 1.0f / 400.0f, 1.0f / 400.0f, 100.0f};
    space.translucencyLightingVolumeInvSizeOuter =
        shader::ShaderFloat4{1.0f / 1600.0f, 1.0f / 1600.0f, 1.0f / 1600.0f, 400.0f};
    return space;
}

// 볼륨 texel(ambient inner·outer, directional inner·outer — 축마다 선형)이다.
Vec4d VolumeTexel(uint32 volume, int32 x, int32 y, int32 z) noexcept {
    switch (volume) {
    case 0:
        return Vec4d(0.5 + 0.25 * x, 1.0 + 0.125 * y, 2.0 + 0.5 * z, 0.5);
    case 1:
        return Vec4d(3.0 - 0.5 * x, 0.25 + 0.5 * z, 1.0 + 0.25 * y, 0.5);
    case 2:
        return Vec4d(0.125 * x - 0.25, 0.0625 * y, -0.25 * z, 0.0);
    default:
        return Vec4d(0.25, -0.125 * x, 0.25 * y, 0.0);
    }
}

double Component(const Vec4d& value, uint32 channel) noexcept {
    return channel == 0 ? value.x : channel == 1 ? value.y : channel == 2 ? value.z : value.w;
}

Vec4d SampleVolume(uint32 volume, const Vec3d& uv) noexcept {
    const double coords[3] = {uv.x * VolumeDim - 0.5, uv.y * VolumeDim - 0.5,
                              uv.z * VolumeDim - 0.5};
    int32 low[3];
    int32 high[3];
    double fraction[3];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double floor = math::Floor(coords[axis]);
        fraction[axis] = coords[axis] - floor;
        low[axis] = math::Clamp(static_cast<int32>(floor), 0, VolumeDim - 1);
        high[axis] = math::Clamp(static_cast<int32>(floor) + 1, 0, VolumeDim - 1);
    }

    Vec4d sum(0.0, 0.0, 0.0, 0.0);
    for (uint32 corner = 0; corner < 8; ++corner) {
        double weight = 1.0;
        int32 at[3];
        for (uint32 axis = 0; axis < 3; ++axis) {
            const bool upper = ((corner >> axis) & 1u) != 0u;
            at[axis] = upper ? high[axis] : low[axis];
            weight *= upper ? fraction[axis] : 1.0 - fraction[axis];
        }

        sum = sum + VolumeTexel(volume, at[0], at[1], at[2]) * weight;
    }

    return sum;
}

double Weighted(const Vec3d& color, const render::EyeAdaptationParameters& exposure) noexcept {
    return color.x * exposure.luminanceWeights[0] + color.y * exposure.luminanceWeights[1] +
           color.z * exposure.luminanceWeights[2];
}

Vec3d StoredColor(const uint16* halves, usize index) noexcept {
    return Vec3d(platform::PlatformMath::HalfToFloat(halves[index * 4 + 0]),
                 platform::PlatformMath::HalfToFloat(halves[index * 4 + 1]),
                 platform::PlatformMath::HalfToFloat(halves[index * 4 + 2]));
}

// 장면 픽셀 하나의 계산 pass 결과(÷ preExposure)다 — 셰이더 ExposureIlluminanceCompute의 CPU
// 식이다.
double ExpectedLuminance(const IlluminanceScene& scene, IntVec2 at,
                         const render::EyeAdaptationParameters& exposure,
                         const render::ExposureIlluminanceOptions& options, bool& reconstructed,
                         bool& transition) noexcept {
    reconstructed = false;
    transition = false;
    const usize index = SceneIndex(at);
    const double luminance = math::Max(
        Weighted(StoredColor(scene.lit, index), exposure) / PreExposure, exposure.luminanceMin);
    const render::GBufferSurface& surface = scene.decoded[index];
    const uint32 model = surface.shadingModel;
    if (scene.deviceZ[index] == 0.0f || model == static_cast<uint32>(ShadingModel::Unlit)) {
        return luminance;
    }

    const Vec3d baseColor(surface.baseColor.x, surface.baseColor.y, surface.baseColor.z);
    // Eye의 B r은 홍채 거리이고 조명 metallic은 0이다(셰이더 MakeShadingParameters).
    const double metallic =
        model == static_cast<uint32>(ShadingModel::Eye) ? 0.0 : surface.metallic;
    const double dielectric = DielectricSpecularScale * surface.specular;
    const Vec3d f0 =
        Vec3d(dielectric, dielectric, dielectric) * (1.0 - metallic) + baseColor * metallic;
    // 시험 view는 산란 켬이라 profile을 쓰는 픽셀(Eye 포함 — ShadingModelUsesSubsurfaceProfile)은
    // base color 1이다.
    const bool scattering = model == static_cast<uint32>(ShadingModel::SubsurfaceProfile) ||
                            model == static_cast<uint32>(ShadingModel::Eye);
    const Vec3d diffuse = (scattering ? Vec3d(1.0, 1.0, 1.0) : baseColor) * (1.0 - metallic);
    const Vec3d normal(surface.normal.x, surface.normal.y, surface.normal.z);
    const double u = (at.x - ViewMin.x + 0.5) / ViewSize.x;
    const double v = (at.y - ViewMin.y + 0.5) / ViewSize.y;
    const Vec3d position((u * 2.0 - 1.0) * PositionScale, (1.0 - v * 2.0) * PositionScale,
                         PositionZ);
    const bool foliage = model == static_cast<uint32>(ShadingModel::TwoSidedFoliage);
    if (render::ExposureIlluminanceReconstructs(options, Weighted(diffuse, exposure))) {
        reconstructed = true;
        // 투과 색은 D rgb를 제곱한 값이다(UE ExtractSubsurfaceColor).
        Vec3d subsurface;
        if (foliage || model == static_cast<uint32>(ShadingModel::Subsurface) ||
            model == static_cast<uint32>(ShadingModel::Cloth) ||
            model == static_cast<uint32>(ShadingModel::Eye)) {
            const render::GBufferTexels& texels = scene.texels[index];
            const Vec3d encoded(texels.d[0] / 255.0, texels.d[1] / 255.0, texels.d[2] / 255.0);
            subsurface = Vec3d(encoded.x * encoded.x, encoded.y * encoded.y, encoded.z * encoded.z);
            subsurface = foliage ? subsurface * (1.0 / Pi) : subsurface;
        }

        const double f90 = math::Clamp(F90Scale * f0.y, 0.0, 1.0) * (GfBiasByte / 255.0);
        const Vec3d albedo =
            diffuse + subsurface + f0 * (GfScaleByte / 255.0) + Vec3d(f90, f90, f90);
        const double emissive = Weighted(StoredColor(scene.emissive, index), exposure);
        return render::ExposureIlluminanceToLuminance(
            options, render::ReconstructExposureIlluminance(
                         options, luminance, emissive / PreExposure, Weighted(albedo, exposure)));
    }

    const render::TranslucencyVolumeUvs uvs = render::ComputeTranslucencyVolumeUvs(
        VolumeSpace(), position + normal * static_cast<double>(options.evaluationPositionBias),
        Vec3d());
    transition = uvs.lerpFactor > 0.0 && uvs.lerpFactor < 1.0;
    const auto blended = [&uvs](uint32 inner, uint32 outer) noexcept {
        return SampleVolume(inner, uvs.inner) * uvs.lerpFactor +
               SampleVolume(outer, uvs.outer) * (1.0 - uvs.lerpFactor);
    };
    const Vec4d ambient = blended(0, 1);
    const Vec4d directional = blended(2, 3);
    const Vec3d direction(directional.x, directional.y, directional.z);
    Vec4d lighting = render::TranslucencyVolumeLightingDirectional(ambient, direction, normal, 1.0);
    if (foliage) {
        lighting = lighting + render::TranslucencyVolumeLightingDirectional(ambient, direction,
                                                                            normal * -1.0, 1.0);
    }

    return render::ExposureIlluminanceToLuminance(
        options, math::Max(Weighted(Vec3d(lighting.x, lighting.y, lighting.z), exposure),
                           exposure.luminanceMin));
}

graphics::TextureDesc SampledDesc(uint32 width, uint32 height,
                                  graphics::PixelFormat format) noexcept {
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Sampled;
    return desc;
}

bool Upload(render::RenderGraph& graph, const graphics::TextureDesc& desc, const char* name,
            const void* data, usize bytes, render::GraphTexture& out) noexcept {
    auto texture = graph.CreateTexture(desc, name);
    if (!texture || !graph
                         .UploadTexture(texture.Value(), 0,
                                        Span<const uint8>(static_cast<const uint8*>(data), bytes))
                         .IsOk()) {
        return false;
    }

    out = texture.Value();
    return true;
}

struct IlluminanceGraphInputs {
    render::GraphTexture lit;
    render::GraphTexture emissive;
    render::ExposureIlluminanceSurface surface;
};

bool UploadScene(render::RenderGraph& graph, const IlluminanceScene& scene,
                 IlluminanceGraphInputs& out) noexcept {
    const uint32 width = static_cast<uint32>(SceneExtent.x);
    const uint32 height = static_cast<uint32>(SceneExtent.y);
    uint32 gbufferA[ScenePixels] = {};
    uint8 gbufferB[ScenePixels * 4] = {};
    uint8 gbufferC[ScenePixels * 4] = {};
    uint8 gbufferD[ScenePixels * 4] = {};
    for (uint32 pixel = 0; pixel < ScenePixels; ++pixel) {
        gbufferA[pixel] = scene.texels[pixel].a;
        for (uint32 channel = 0; channel < 4; ++channel) {
            gbufferB[pixel * 4 + channel] = scene.texels[pixel].b[channel];
            gbufferC[pixel * 4 + channel] = scene.texels[pixel].c[channel];
            gbufferD[pixel * 4 + channel] = scene.texels[pixel].d[channel];
        }
    }

    // 셰이더(PreintegratedGf.rsh)가 고정 크기로 Load하므로 표 전체를 같은 값으로 채운다.
    constexpr usize GfTexels =
        usize{render::PreintegratedGfWidth} * usize{render::PreintegratedGfHeight};
    uint8 gf[GfTexels * 4] = {};
    for (usize texel = 0; texel < GfTexels; ++texel) {
        gf[texel * 4 + 0] = GfScaleByte;
        gf[texel * 4 + 1] = GfBiasByte;
        gf[texel * 4 + 3] = 255;
    }

    render::ExposureIlluminanceSurface& surface = out.surface;
    bool ok =
        Upload(graph, SampledDesc(width, height, graphics::PixelFormat::RGBA16Float),
               "IlluminanceTestLit", scene.lit, sizeof(scene.lit), out.lit) &&
        Upload(graph, SampledDesc(width, height, graphics::PixelFormat::RGBA16Float),
               "IlluminanceTestEmissive", scene.emissive, sizeof(scene.emissive), out.emissive) &&
        Upload(graph, SampledDesc(width, height, graphics::PixelFormat::R32Float),
               "IlluminanceTestDepth", scene.deviceZ, sizeof(scene.deviceZ), surface.depth) &&
        Upload(graph, SampledDesc(width, height, render::RendererGBufferAFormat),
               "IlluminanceTestGBufferA", gbufferA, sizeof(gbufferA), surface.gbufferA) &&
        Upload(graph, SampledDesc(width, height, render::RendererGBufferBFormat),
               "IlluminanceTestGBufferB", gbufferB, sizeof(gbufferB), surface.gbufferB) &&
        Upload(graph, SampledDesc(width, height, render::RendererGBufferCFormat),
               "IlluminanceTestGBufferC", gbufferC, sizeof(gbufferC), surface.gbufferC) &&
        Upload(
            graph,
            sandbox::GBufferDTestDesc(SampledDesc(width, height, render::RendererGBufferDFormat)),
            "IlluminanceTestGBufferD", gbufferD, sizeof(gbufferD), surface.gbufferD) &&
        Upload(graph,
               SampledDesc(render::PreintegratedGfWidth, render::PreintegratedGfHeight,
                           graphics::PixelFormat::RGBA8Unorm),
               "IlluminanceTestGf", gf, sizeof(gf), surface.preintegratedGf);
    graphics::TextureDesc volumeDesc =
        SampledDesc(static_cast<uint32>(VolumeDim), static_cast<uint32>(VolumeDim),
                    render::TranslucencyLightingVolumeFormat);
    volumeDesc.dimension = graphics::TextureDimension::Texture3D;
    volumeDesc.depth = static_cast<uint32>(VolumeDim);
    render::GraphTexture* const volumes[4] = {
        &surface.volume.ambient[0], &surface.volume.ambient[1], &surface.volume.directional[0],
        &surface.volume.directional[1]};
    for (uint32 volume = 0; ok && volume < 4; ++volume) {
        uint16 texels[VolumeDim * VolumeDim * VolumeDim * 4];
        for (int32 z = 0; z < VolumeDim; ++z) {
            for (int32 y = 0; y < VolumeDim; ++y) {
                for (int32 x = 0; x < VolumeDim; ++x) {
                    const Vec4d value = VolumeTexel(volume, x, y, z);
                    const usize base =
                        ((static_cast<usize>(z) * VolumeDim + y) * VolumeDim + x) * 4;
                    for (uint32 channel = 0; channel < 4; ++channel) {
                        texels[base + channel] = platform::PlatformMath::FloatToHalf(
                            static_cast<float>(Component(value, channel)));
                    }
                }
            }
        }

        ok = Upload(graph, volumeDesc, "IlluminanceTestVolume", texels, sizeof(texels),
                    *volumes[volume]);
    }

    return ok;
}

// 한 판의 결과 셋(emissive, 계산, Forward+)이다.
constexpr uint32 OutputCount = 3;
constexpr uint32 EmissiveOutput = 0;
constexpr uint32 DeferredOutput = 1;
constexpr uint32 ForwardOutput = 2;

struct IlluminanceRun {
    IntVec2 extent;
    float values[OutputCount][ScenePixels] = {};
    bool present = false;
};

void RunPasses(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
               const render::ExposureIlluminanceShaders& opened,
               const render::SharedConstantBindings& bindings, const IlluminanceScene& scene,
               const render::EyeAdaptationParameters& exposure,
               const render::ExposureIlluminanceOptions& options, IlluminanceRun& out) noexcept {
    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    render::RenderHandle exported[OutputCount];
    bool ok = false;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        IlluminanceGraphInputs uploaded;
        ok = UploadScene(graph, scene, uploaded);
        Check(ok, "the illuminance inputs are uploaded");
        render::ExposureIlluminanceInputs inputs;
        inputs.sceneColor = uploaded.emissive;
        inputs.sceneExtent = SceneExtent;
        inputs.viewRectMin = ViewMin;
        inputs.renderSize = ViewSize;
        inputs.preExposure = PreExposure;
        inputs.options = options;
        inputs.exposure = &exposure;
        if (ok) {
            // 빈 장면 색·표면은 InvalidArgument다(pass를 넣지 않는다).
            render::ExposureIlluminanceInputs invalid = inputs;
            invalid.sceneColor = render::GraphTexture{};
            auto rejected =
                render::AddExposureIlluminanceForwardPass(graph, cache, set, opened, invalid);
            auto rejectedSurface = render::AddExposureIlluminancePass(
                graph, cache, set, opened, inputs, render::ExposureIlluminanceSurface{});
            Check(!rejected && rejected.Error() == ErrorCode::InvalidArgument && !rejectedSurface &&
                      rejectedSurface.Error() == ErrorCode::InvalidArgument,
                  "incomplete inputs are rejected with InvalidArgument");
        }

        const auto failed = []() noexcept {
            return Result<render::GraphTexture>::Failure(ErrorCode::InvalidArgument);
        };
        auto emissive =
            ok ? render::AddExposureIlluminanceEmissivePass(graph, cache, set, opened, inputs)
               : failed();
        inputs.sceneColor = uploaded.lit;
        uploaded.surface.emissive = emissive ? emissive.Value() : render::GraphTexture{};
        uploaded.surface.bindings = &bindings;
        auto deferred = emissive ? render::AddExposureIlluminancePass(graph, cache, set, opened,
                                                                      inputs, uploaded.surface)
                                 : failed();
        auto forward =
            deferred ? render::AddExposureIlluminanceForwardPass(graph, cache, set, opened, inputs)
                     : failed();
        Check(forward.IsOk(), "the three exposure illuminance passes are added");
        ok = forward.IsOk();
        const render::GraphTexture textures[OutputCount] = {
            ok ? emissive.Value() : render::GraphTexture{},
            ok ? deferred.Value() : render::GraphTexture{},
            ok ? forward.Value() : render::GraphTexture{}};
        for (uint32 index = 0; ok && index < OutputCount; ++index) {
            auto handle = graph.ExportTexture(textures[index]);
            ok = handle.IsOk();
            exported[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the illuminance graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the illuminance graph");
    out.extent = render::ExposureIlluminanceExtent(SceneExtent, options.downscaleFactor);
    const usize bytes =
        static_cast<usize>(out.extent.x) * static_cast<usize>(out.extent.y) * sizeof(float);
    for (uint32 index = 0; index < OutputCount; ++index) {
        if (ok) {
            auto texture = handles.Texture(exported[index]);
            ok = texture &&
                 device
                     .ReadTexture(texture.Value(), 0, 0,
                                  Span<uint8>(reinterpret_cast<uint8*>(out.values[index]), bytes))
                     .IsOk();
        }
    }

    Check(ok, "the illuminance textures read back");
    out.present = ok;
    for (const render::RenderHandle handle : exported) {
        if (handle.IsNull()) {
            continue;
        }

        if (auto begun = handles.BeginRetire(handle)) {
            render::ReleaseRetiredResource(device, handle, begun.Value());
            Check(device.WaitIdle().IsOk(), "the device finishes the illuminance cleanup");
            Check(handles.Remove(handle).IsOk(), "the exported illuminance texture is removed");
        }
    }

    Check(handles.Count() == 0, "the handle table is empty after the illuminance graph");
}

void CheckRun(const IlluminanceScene& scene, const IlluminanceRun& run,
              const render::EyeAdaptationParameters& exposure,
              const render::ExposureIlluminanceOptions& options, const char* label) noexcept {
    if (!run.present) {
        return;
    }

    const render::ExposureIlluminanceRect rect =
        render::ExposureIlluminanceViewRect(ViewMin, ViewSize, options.downscaleFactor);
    uint32 mismatches[OutputCount] = {};
    uint32 reconstructed = 0;
    uint32 sampled = 0;
    uint32 transitions = 0;
    for (int32 y = 0; y < rect.size.y; ++y) {
        for (int32 x = 0; x < rect.size.x; ++x) {
            const IntVec2 texel(x, y);
            const IntVec2 at =
                render::ExposureIlluminanceSceneTexel(texel, rect.size, ViewMin, ViewSize);
            const usize index = SceneIndex(at);
            bool fromColor = false;
            bool transition = false;
            double expected[OutputCount];
            expected[EmissiveOutput] = Weighted(StoredColor(scene.emissive, index), exposure);
            expected[DeferredOutput] =
                ExpectedLuminance(scene, at, exposure, options, fromColor, transition) *
                PreExposure;
            expected[ForwardOutput] =
                math::Max(Weighted(StoredColor(scene.lit, index), exposure) / PreExposure,
                          exposure.luminanceMin) *
                PreExposure;
            const uint32 pixel = ViewPixelOf(at);
            reconstructed += fromColor ? 1u : 0u;
            transitions += transition ? 1u : 0u;
            sampled += !fromColor && pixel != SkyPixel && pixel != UnlitPixel ? 1u : 0u;
            const usize stored =
                static_cast<usize>(rect.min.y + y) * static_cast<usize>(run.extent.x) +
                static_cast<usize>(rect.min.x + x);
            for (uint32 output = 0; output < OutputCount; ++output) {
                const double actual = run.values[output][stored];
                if (Near(actual, expected[output])) {
                    continue;
                }

                ++mismatches[output];
                printf("    %s output %u texel (%d, %d) pixel %u: GPU %.6g CPU %.6g\n", label,
                       output, x, y, pixel, actual, expected[output]);
            }
        }
    }

    Check(mismatches[EmissiveOutput] == 0, "the emissive luminance equals the CPU reference");
    Check(mismatches[DeferredOutput] == 0, "the Deferred illuminance equals the CPU reference");
    Check(mismatches[ForwardOutput] == 0, "the Forward+ luminance equals the CPU reference");
    // 대조가 두 갈래를 다 지난다(재구성을 끄면 모두 볼륨 표본이다).
    Check((reconstructed > 0) == options.reconstructFromSceneColor && sampled > 0,
          "the scene covers the reconstruction and the volume branches");
    // 재구성을 끈 판은 볼륨을 두루 표본하므로 두 cascade를 섞는 자리도 지난다.
    Check(options.reconstructFromSceneColor || transitions > 0,
          "the volume samples blend the inner and outer cascades");
}

} // namespace

uint32 RunExposureIlluminanceChecks(const char* name, graphics::Device& device,
                                    Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    const render::SharedConstantSlotTable& slots = shaders::Host().SharedConstantSlots();
    render::ExposureIlluminanceShaders opened;
    auto open = render::OpenExposureIlluminance(allocator, *set, slots, false, false, opened);
    Check(open.IsOk(), "the exposure illuminance shaders open");
    if (!open) {
        return failures;
    }

    if (!opened.HasCalculate()) {
        printf("  [NOT RUN] %s exposure illuminance: the engine shader set has no Deferred types\n",
               name);
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    IlluminanceScene scene;
    BuildScene(scene);
    render::ViewConstants viewConstants{};
    viewConstants.translatedWorldToView.m[0][0] = 1.0f;
    viewConstants.translatedWorldToView.m[1][1] = 1.0f;
    viewConstants.translatedWorldToView.m[2][2] = 1.0f;
    viewConstants.translatedWorldToView.m[3][3] = 1.0f;
    viewConstants.viewToClip = viewConstants.translatedWorldToView;
    viewConstants.clipToTranslatedWorld.m[0][0] = static_cast<float>(PositionScale);
    viewConstants.clipToTranslatedWorld.m[1][1] = static_cast<float>(PositionScale);
    viewConstants.clipToTranslatedWorld.m[3][2] = static_cast<float>(PositionZ);
    viewConstants.clipToTranslatedWorld.m[3][3] = 1.0f;
    viewConstants.invRenderSize = {1.0f / static_cast<float>(ViewSize.x),
                                   1.0f / static_cast<float>(ViewSize.y)};
    viewConstants.preExposure = PreExposure;
    viewConstants.viewFlags = render::SubsurfaceViewScattering;
    const render::TranslucencyLightingVolumeConstants volumeConstants = VolumeSpace();
    render::ConstantBlock viewBlock(allocator,
                                    shader::ShaderParameterLayoutOf<render::ViewConstants>(),
                                    render::ConstantBlockLifetime::PerFrame);
    render::ConstantBlock volumeBlock(
        allocator, shader::ShaderParameterLayoutOf<render::TranslucencyLightingVolumeConstants>(),
        render::ConstantBlockLifetime::PerFrame);
    render::SharedConstantBindings bindings(slots);
    const bool bound = viewBlock.Initialize().IsOk() && viewBlock.SetStruct(viewConstants).IsOk() &&
                       viewBlock.Commit(device).IsOk() && volumeBlock.Initialize().IsOk() &&
                       volumeBlock.SetStruct(volumeConstants).IsOk() &&
                       volumeBlock.Commit(device).IsOk() &&
                       bindings.Bind("View", &viewBlock).IsOk() &&
                       bindings.Bind("TranslucencyLightingVolume", &volumeBlock).IsOk();
    Check(bound, "the view and volume constants are bound");
    // 채널마다 다른 가중(NTSC)이라 채널 순서가 틀리면 값이 달라진다.
    render::EyeAdaptationOptions exposureOptions;
    exposureOptions.luminanceMethod = render::ExposureLuminanceMethodNtsc;
    const render::EyeAdaptationParameters exposure =
        render::ComputeEyeAdaptationParameters(render::PostSettings{}, exposureOptions);
    struct Case {
        const char* label;
        bool reconstruct;
        int32 factor;
        float bias;
        float scale;
    };

    const Case cases[] = {{"reconstruct", true, 1, 10.0f, 0.18f},
                          {"volume", false, 1, 40.0f, 0.5f},
                          {"half resolution", true, 2, 10.0f, 0.18f}};
    for (const Case& entry : cases) {
        if (!bound) {
            break;
        }

        render::ExposureIlluminanceOptions options;
        options.ignoreMaterials = true;
        options.reconstructFromSceneColor = entry.reconstruct;
        options.downscaleFactor = entry.factor;
        options.evaluationPositionBias = entry.bias;
        options.luminanceScale = entry.scale;
        IlluminanceRun run;
        RunPasses(device, allocator, *set, opened, bindings, scene, exposure, options, run);
        CheckRun(scene, run, exposure, options, entry.label);
    }

    Check(device.WaitIdle().IsOk(), "the device idles after the exposure illuminance test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the exposure illuminance test leaves no validation errors");
    printf("  [%s] %s exposure illuminance\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox
