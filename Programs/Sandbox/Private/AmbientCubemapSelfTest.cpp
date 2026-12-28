#include "AmbientCubemapSelfTest.h"

#include "ForwardLightingReference.h"
#include "GBufferDTestDesc.h"
#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/MaterialEnums.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/GraphResourcePool.h>
#include <Renderer/AmbientCubemap.h>
#include <Renderer/AmbientCubemapGpu.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SkyLight.h>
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
        printf("  [FAIL] %s ambient cubemap: %s\n", backendName, what);
    }
}

// 합성 장면(4×3 픽셀)이다.
constexpr IntVec2 SceneSize(4, 3);
constexpr uint32 ScenePixels = 12;
// 하늘 픽셀(깊이 0)과 Unlit 픽셀의 번호다.
constexpr uint32 SkyPixel = 0;
constexpr uint32 UnlitPixel = 1;
// SubsurfaceProfile 픽셀(산란 켬 view면 base color 1·알파 휘도)의 번호다.
constexpr uint32 ProfilePixel = 7;
// ClearCoat(법선 V 쪽·기운 법선), Subsurface, Hair 픽셀의 번호다.
constexpr uint32 ClearCoatPixel = 8;
constexpr uint32 SubsurfacePixel = 9;
constexpr uint32 HairPixel = 10;
constexpr uint32 TiltedClearCoatPixel = 11;
// 기운 법선(V = −Z와 NoV 0.8 — Hair FakeN이 정의된다)이다.
constexpr float TiltedNormal[3] = {0.6f, 0.0f, -0.8f};
// 기운 ClearCoat 법선(NoV 약 0.31 — 위층 Fresnel Fc = (1 − NoV)⁵ 약 0.16이 허용보다 크게
// 드러난다)이다.
constexpr float GrazingNormal[3] = {0.95f, 0.0f, -0.31f};
// 표면 픽셀의 device Z(직교 — 값은 0보다 크기만 하면 된다)다.
constexpr float SurfaceDeviceZ = 0.5f;
// 합성 전 장면 색(clear — half로 정확한 값)이다.
constexpr double ClearColor[4] = {0.125, 0.25, 0.5, 0.75};
// 화면 AO(1×1 RGBA8Unorm byte)다.
constexpr uint8 ScreenAoByte = 204;

// PreintegratedGF 시험 표(RGBA8Unorm r·g byte)다: 두 축 모두 기울기가 다르고 g는 x에 비선형이라 축
// 순서·표 크기·texel 중심이 틀리면 값이 달라진다(CPU는 같은 bilinear clamp 식으로 읽는다). 최댓값은
// r 219·g 229다.
constexpr uint32 PreintegratedGfValue(uint32 x, uint32 y, uint32 channel) noexcept {
    return channel == 0 ? 30u + x + 2u * y : 10u + ((x * x) >> 7) + 3u * y;
}

static_assert(PreintegratedGfValue(render::PreintegratedGfWidth - 1,
                                   render::PreintegratedGfHeight - 1, 0) <= 255u &&
                  PreintegratedGfValue(render::PreintegratedGfWidth - 1,
                                       render::PreintegratedGfHeight - 1, 1) <= 255u,
              "the PreintegratedGF test table fits in bytes");

uint8 PreintegratedGfByte(uint32 x, uint32 y, uint32 channel) noexcept {
    return static_cast<uint8>(PreintegratedGfValue(x, y, channel));
}

// 셰이더 Shading/PreintegratedGf.rsh PreintegratedGfLookup의 CPU 식(x = NoV, y = roughness)이다.
Vec2d PreintegratedGfLookup(double noV, double roughness) noexcept {
    const double px = noV * render::PreintegratedGfWidth - 0.5;
    const double py = roughness * render::PreintegratedGfHeight - 0.5;
    const double fx = px - math::Floor(px);
    const double fy = py - math::Floor(py);
    const int32 x0 = static_cast<int32>(math::Floor(px));
    const int32 y0 = static_cast<int32>(math::Floor(py));
    const auto at = [](int32 x, int32 y, uint32 channel) noexcept {
        const uint32 cx = static_cast<uint32>(
            math::Clamp(x, 0, static_cast<int32>(render::PreintegratedGfWidth) - 1));
        const uint32 cy = static_cast<uint32>(
            math::Clamp(y, 0, static_cast<int32>(render::PreintegratedGfHeight) - 1));
        return PreintegratedGfByte(cx, cy, channel) / 255.0;
    };
    double result[2];
    for (uint32 channel = 0; channel < 2; ++channel) {
        const double top = at(x0, y0, channel) * (1.0 - fx) + at(x0 + 1, y0, channel) * fx;
        const double bottom =
            at(x0, y0 + 1, channel) * (1.0 - fx) + at(x0 + 1, y0 + 1, channel) * fx;
        result[channel] = top * (1.0 - fy) + bottom * fy;
    }

    return Vec2d(result[0], result[1]);
}
// 항목 둘의 색 배율과 시험 cube 배율이다.
constexpr double FirstTint[3] = {1.0, 0.5, 0.25};
constexpr double SecondTint[3] = {0.5, 0.75, 1.5};
constexpr double FirstCubeScale = 1.0;
constexpr double SecondCubeScale = 2.0;
// 대조 허용(장면 색 half 저장·mip 분수 가중 정밀도 — D3D 8 bit 분수)이다.
constexpr double AbsoluteTolerance = 2.0e-3;
constexpr double RelativeTolerance = 1.0e-2;
// UE DielectricSpecularToF0(0.08 × specular)과 EnvBRDF F90 배율(saturate(50 F0.g))이다.
constexpr double DielectricSpecularScale = 0.08;
constexpr double F90Scale = 50.0;
// 셰이더 AmbientCubemapComposite.rsf 상수다(UE MainPS — ClearCoat 위층 F0, Subsurface 나눔·mip
// 흐림, Hair lobe 폭).
constexpr double ClearCoatF0 = 0.04;
constexpr double SubsurfaceSplit = 0.5;
constexpr double SubsurfaceMipBias = 2.5;
constexpr double HairArea = 0.2;
constexpr double Pi = 3.14159265358979323846;

double Quantized(double value) noexcept {
    return static_cast<double>(platform::PlatformMath::HalfToFloat(
        platform::PlatformMath::FloatToHalf(static_cast<float>(value))));
}

Vec3d Quantized(const Vec3d& value) noexcept {
    return Vec3d(Quantized(value.x), Quantized(value.y), Quantized(value.z));
}

Vec3d Mul(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x * b.x, a.y * b.y, a.z * b.z);
}

// 픽셀마다의 표면이다(하늘 픽셀은 쓰지 않는다).
render::GBufferSurface PixelSurface(uint32 pixel) noexcept {
    render::GBufferSurface surface;
    surface.normal = Vec3(0.0f, 0.0f, -1.0f);
    surface.baseColor = Vec3(0.8f, 0.5f, 0.2f);
    switch (pixel) {
    case UnlitPixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::Unlit);
        break;
    case 2:
        surface.roughness = 1.0f;
        break;
    case 3:
        surface.baseColor = Vec3(0.9f, 0.6f, 0.3f);
        surface.metallic = 1.0f;
        surface.ambientOcclusion = 0.5f;
        break;
    case 4:
        surface.normal = Vec3(TiltedNormal[0], TiltedNormal[1], TiltedNormal[2]);
        surface.metallic = 0.3f;
        surface.specular = 0.8f;
        surface.roughness = 0.25f;
        break;
    case 5:
        // 거칠기 0: specular mip이 음수라 mip 0으로 잘린다.
        surface.roughness = 0.0f;
        break;
    case 6:
        // F0 0(F90도 0): specular가 없다.
        surface.specular = 0.0f;
        surface.roughness = 0.75f;
        break;
    case ProfilePixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::SubsurfaceProfile);
        surface.metallic = 0.2f;
        surface.opacity = 1.0f;
        surface.roughness = 0.6f;
        break;
    case ClearCoatPixel:
    case TiltedClearCoatPixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::ClearCoat);
        surface.roughness = 0.7f;
        surface.customData0 = 0.8f;
        surface.customData1 = 0.3f;
        if (pixel == TiltedClearCoatPixel) {
            surface.normal = Vec3(GrazingNormal[0], GrazingNormal[1], GrazingNormal[2]);
            surface.metallic = 0.5f;
        }
        break;
    case SubsurfacePixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::Subsurface);
        surface.subsurfaceColor = Vec3(0.6f, 0.3f, 0.1f);
        surface.opacity = 0.5f;
        surface.roughness = 0.4f;
        break;
    case HairPixel:
        surface.shadingModel = static_cast<uint32>(ShadingModel::Hair);
        surface.normal = Vec3(TiltedNormal[0], TiltedNormal[1], TiltedNormal[2]);
        surface.roughness = 0.35f;
        surface.customData0 = 0.4f;
        break;
    default:
        break;
    }

    return surface;
}

struct CompositeScene {
    render::GBufferTexels texels[ScenePixels];
    render::GBufferSurface decoded[ScenePixels];
    float deviceZ[ScenePixels] = {};
};

void BuildScene(CompositeScene& scene) noexcept {
    for (uint32 pixel = 0; pixel < ScenePixels; ++pixel) {
        const render::GBufferSurface surface =
            render::ApplyShadingModelSurfaceRules(PixelSurface(pixel));
        scene.texels[pixel] = render::EncodeGBuffer(surface, {});
        scene.decoded[pixel] = render::DecodeGBuffer(scene.texels[pixel], {});
        scene.deviceZ[pixel] = pixel == SkyPixel ? 0.0f : SurfaceDeviceZ;
    }
}

// 시험 cube의 mip 색(half 값 — 마지막 mip 앞까지)이다.
Vec3d MipColor(const AmbientTestCube& cube, int32 mip) noexcept {
    const int32 last = static_cast<int32>(AmbientTestCubeMips) - 2;
    return Quantized(cube.mipColors[math::Clamp(mip, 0, last)]);
}

// 고른 mip 사이 trilinear 표본(음수 mip은 0 — SampleLevel clamp)이다.
Vec3d SampleMip(const AmbientTestCube& cube, double mip) noexcept {
    const double clamped = math::Max(mip, 0.0);
    const double floor = math::Floor(clamped);
    const double fraction = clamped - floor;
    const int32 base = static_cast<int32>(floor);
    return MipColor(cube, base) * (1.0 - fraction) + MipColor(cube, base + 1) * fraction;
}

// 항목 하나의 픽셀 기여(rgb·산란 알파)다 — 셰이더 AmbientCubemapCompositePixel의 CPU 식(mip마다
// 고른 색이라 조회 방향과 무관하다 — 방향은 Hair BSDF·ClearCoat NoV에만 든다). V = −Z다.
Vec4d ExpectedContribution(const CompositeScene& scene, uint32 pixel, const AmbientTestCube& cube,
                           const double (&tint)[3], bool scatteringView) noexcept {
    const render::GBufferSurface& surface = scene.decoded[pixel];
    const uint32 model = surface.shadingModel;
    if (pixel == SkyPixel || model == static_cast<uint32>(ShadingModel::Unlit)) {
        return Vec4d(0.0, 0.0, 0.0, 0.0);
    }

    const Vec3d V(0.0, 0.0, -1.0);
    const Vec3d N(surface.normal.x, surface.normal.y, surface.normal.z);
    const double noV = math::Clamp(Dot(N, V), 0.0, 1.0);
    const Vec3d baseColor(surface.baseColor.x, surface.baseColor.y, surface.baseColor.z);
    const double metallic = math::Clamp(static_cast<double>(surface.metallic), 0.0, 1.0);
    const double dielectricF0 =
        DielectricSpecularScale * math::Clamp(static_cast<double>(surface.specular), 0.0, 1.0);
    const Vec3d f0 =
        Vec3d(dielectricF0, dielectricF0, dielectricF0) * (1.0 - metallic) + baseColor * metallic;
    const bool scattering =
        scatteringView && model == static_cast<uint32>(ShadingModel::SubsurfaceProfile);
    const Vec3d diffuseColor =
        scattering ? Vec3d(1.0, 1.0, 1.0) * (1.0 - metallic) : baseColor * (1.0 - metallic);

    const double mipCount = render::AmbientCubemapMipCount(AmbientTestCubeWidth);
    const double diffuseMip = render::AmbientCubemapDiffuseMip(mipCount);
    const double roughness = math::Clamp(static_cast<double>(surface.roughness), 0.0, 1.0);
    const Vec3d diffuseLookup = SampleMip(cube, diffuseMip);
    const Vec3d specularLookup =
        SampleMip(cube, render::AmbientCubemapSpecularMip(roughness, mipCount));
    const Vec2d ab = PreintegratedGfLookup(noV, roughness);
    const double a = ab.x;
    const double b = ab.y;
    Vec3d nonSpecular = Mul(diffuseColor, diffuseLookup);
    Vec3d specular;
    if (model == static_cast<uint32>(ShadingModel::ClearCoat)) {
        const double coat = surface.customData0;
        specular = Mul(specularLookup, f0 * a + Vec3d(b, b, b) * (1.0 - coat));
        const double coatMip =
            render::AmbientCubemapSpecularMip(static_cast<double>(surface.customData1), mipCount);
        const double edge = 1.0 - noV;
        const double fc = edge * edge * edge * edge * edge;
        const double F = (fc + (1.0 - fc) * ClearCoatF0) * coat;
        nonSpecular = nonSpecular * (1.0 - F);
        specular = specular * (1.0 - F) + SampleMip(cube, coatMip) * F;
    } else {
        const double f90 = math::Clamp(F90Scale * f0.y, 0.0, 1.0);
        specular = Mul(specularLookup, f0 * a + Vec3d(f90, f90, f90) * b);
    }

    if (model == static_cast<uint32>(ShadingModel::Hair)) {
        ReferenceSurface hair;
        hair.baseColor = baseColor;
        hair.metallic = surface.metallic;
        hair.specular = surface.specular;
        hair.roughness = surface.roughness;
        hair.shadingModel = ShadingModel::Hair;
        hair.opacity = surface.opacity;
        hair.customData0 = surface.customData0;
        hair.customData1 = surface.customData1;
        const Vec3d fakeNormal = (V - N * Dot(V, N)).NormalizedOr(V);
        specular = Mul(SampleMip(cube, diffuseMip),
                       ReferenceHairShading(hair, fakeNormal, V, N, 1.0, 0.0, HairArea) * Pi);
        nonSpecular = Vec3d();
    }

    const double ambientOcclusion =
        static_cast<double>(surface.ambientOcclusion) * (ScreenAoByte / 255.0);
    if (model == static_cast<uint32>(ShadingModel::Subsurface)) {
        const Vec3d subsurfaceColor(surface.subsurfaceColor.x, surface.subsurfaceColor.y,
                                    surface.subsurfaceColor.z);
        nonSpecular = nonSpecular + Mul(diffuseLookup, subsurfaceColor) * SubsurfaceSplit;
        specular =
            specular + Mul(SampleMip(cube, diffuseMip - SubsurfaceMipBias), subsurfaceColor) *
                           (ambientOcclusion * (1.0 - SubsurfaceSplit));
    }
    const Vec3d tintColor(tint[0], tint[1], tint[2]);
    const Vec3d rgb = Mul(nonSpecular + specular, tintColor) * ambientOcclusion;
    const double scatter =
        scattering ? ReferenceLuminance(Mul(nonSpecular, tintColor)) * ambientOcclusion : 0.0;
    return Vec4d(rgb.x, rgb.y, rgb.z, scatter);
}

bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <=
           AbsoluteTolerance + RelativeTolerance * math::Abs(expected);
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

Result<render::GraphTexture> UploadSampled(render::RenderGraph& graph,
                                           const graphics::TextureDesc& desc, const char* name,
                                           Span<const uint8> bytes) noexcept {
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, bytes); !uploaded) {
        return Result<render::GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

// 장면 입력 GBuffer·깊이·화면 AO·GF를 그래프에 올린다.
bool UploadSceneInputs(render::RenderGraph& graph, Allocator& allocator,
                       const CompositeScene& scene,
                       render::DeferredLightingInputs& inputs) noexcept {
    const uint32 width = static_cast<uint32>(SceneSize.x);
    const uint32 height = static_cast<uint32>(SceneSize.y);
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

    const uint8 screenAo[4] = {ScreenAoByte, ScreenAoByte, ScreenAoByte, 255};
    Array<uint8> gf(allocator);
    const usize gfTexels = usize{render::PreintegratedGfWidth} * render::PreintegratedGfHeight;
    if (!gf.TryResize(gfTexels * 4)) {
        return false;
    }

    for (uint32 y = 0; y < render::PreintegratedGfHeight; ++y) {
        for (uint32 x = 0; x < render::PreintegratedGfWidth; ++x) {
            const usize texel = usize{y} * render::PreintegratedGfWidth + x;
            gf[texel * 4 + 0] = PreintegratedGfByte(x, y, 0);
            gf[texel * 4 + 1] = PreintegratedGfByte(x, y, 1);
            gf[texel * 4 + 2] = 0;
            gf[texel * 4 + 3] = 255;
        }
    }

    auto depth = UploadSampled(
        graph, SampledDesc(width, height, graphics::PixelFormat::R32Float), "AmbientTestDepth",
        Span<const uint8>(reinterpret_cast<const uint8*>(scene.deviceZ), sizeof(scene.deviceZ)));
    auto a = UploadSampled(
        graph, SampledDesc(width, height, render::RendererGBufferAFormat), "AmbientTestGBufferA",
        Span<const uint8>(reinterpret_cast<const uint8*>(gbufferA), sizeof(gbufferA)));
    auto b = UploadSampled(graph, SampledDesc(width, height, render::RendererGBufferBFormat),
                           "AmbientTestGBufferB", Span<const uint8>(gbufferB, sizeof(gbufferB)));
    auto c = UploadSampled(graph, SampledDesc(width, height, render::RendererGBufferCFormat),
                           "AmbientTestGBufferC", Span<const uint8>(gbufferC, sizeof(gbufferC)));
    auto d = UploadSampled(
        graph,
        sandbox::GBufferDTestDesc(SampledDesc(width, height, render::RendererGBufferDFormat)),
        "AmbientTestGBufferD", Span<const uint8>(gbufferD, sizeof(gbufferD)));
    auto ao = UploadSampled(graph, SampledDesc(1, 1, graphics::PixelFormat::RGBA8Unorm),
                            "AmbientTestScreenAo", Span<const uint8>(screenAo, sizeof(screenAo)));
    auto gfTexture =
        UploadSampled(graph,
                      SampledDesc(render::PreintegratedGfWidth, render::PreintegratedGfHeight,
                                  graphics::PixelFormat::RGBA8Unorm),
                      "AmbientTestPreintegratedGf", Span<const uint8>(gf.Data(), gf.Size()));
    if (!depth || !a || !b || !c || !d || !ao || !gfTexture) {
        return false;
    }

    inputs.depth = depth.Value();
    inputs.gbufferA = a.Value();
    inputs.gbufferB = b.Value();
    inputs.gbufferC = c.Value();
    inputs.gbufferD = d.Value();
    inputs.screenAmbientOcclusion = ao.Value();
    inputs.preintegratedGf = gfTexture.Value();
    inputs.viewRectMin = IntVec2(0, 0);
    inputs.renderSize = SceneSize;
    return true;
}

TraceScopeName AmbientTestClearPassName("Sandbox.AmbientCubemapTestClear");

// 합성 그래프 한 번: 장면 색을 지우고 항목 둘을 합성해 readback한다. invalidCube면 빈 cube 항목이
// InvalidArgument인가만 본다.
void RunComposite(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                  const render::AmbientCubemapCompositeShaders& opened,
                  const render::SharedConstantBindings& bindings, const CompositeScene& scene,
                  Vec4d (&out)[ScenePixels], bool& ok) noexcept {
    ok = false;
    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    render::RenderHandle exported;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        render::DeferredLightingInputs inputs;
        inputs.bindings = &bindings;
        bool built = UploadSceneInputs(graph, allocator, scene, inputs);
        graphics::TextureDesc colorDesc;
        colorDesc.width = static_cast<uint32>(SceneSize.x);
        colorDesc.height = static_cast<uint32>(SceneSize.y);
        colorDesc.format = render::RendererSceneColorFormat;
        colorDesc.usage = graphics::TextureUsage::RenderTarget;
        auto color = graph.CreateTexture(colorDesc, "AmbientTestSceneColor");
        built = built && color.IsOk();
        if (built) {
            inputs.sceneColor = color.Value();
            render::GraphColorTarget target;
            target.texture = color.Value();
            target.load = render::GraphLoadAction::Clear;
            target.clear = graphics::ClearColor{
                static_cast<float>(ClearColor[0]), static_cast<float>(ClearColor[1]),
                static_cast<float>(ClearColor[2]), static_cast<float>(ClearColor[3])};
            render::GraphPassAccesses accesses(graph);
            accesses.ColorTarget(target);
            built = graph
                        .AddPass(AmbientTestClearPassName, render::GraphPassKind::Raster,
                                 render::GraphPassFlags::None, accesses,
                                 [](render::GraphPassContext&) noexcept {})
                        .IsOk();
        }

        auto first =
            built ? UploadAmbientTestCube(graph, allocator, MakeAmbientTestCube(FirstCubeScale))
                  : Result<render::GraphTexture>::Failure(ErrorCode::InvalidArgument);
        auto second =
            first ? UploadAmbientTestCube(graph, allocator, MakeAmbientTestCube(SecondCubeScale))
                  : Result<render::GraphTexture>::Failure(ErrorCode::InvalidArgument);
        built = second.IsOk();
        Check(built, "the composite inputs and test cubes are uploaded");
        if (built) {
            // 빈 cube 항목은 InvalidArgument다(pass를 넣지 않는다).
            render::AmbientCubemapDraw invalid[1];
            auto rejected = render::AddAmbientCubemapCompositePass(
                graph, cache, set, opened, inputs,
                Span<const render::AmbientCubemapDraw>(invalid, 1));
            Check(!rejected && rejected.Error() == ErrorCode::InvalidArgument,
                  "an entry without a cube is rejected with InvalidArgument");
            // 항목이 없으면 아무것도 넣지 않는다.
            Check(render::AddAmbientCubemapCompositePass(graph, cache, set, opened, inputs, {})
                      .IsOk(),
                  "an empty entry list adds nothing");
        }

        render::AmbientCubemapDraw draws[2];
        if (built) {
            draws[0].cubemap = first.Value();
            draws[1].cubemap = second.Value();
            for (uint32 channel = 0; channel < 3; ++channel) {
                draws[0].tintMulScale[channel] = static_cast<float>(FirstTint[channel]);
                draws[1].tintMulScale[channel] = static_cast<float>(SecondTint[channel]);
            }
        }

        auto added = built ? render::AddAmbientCubemapCompositePass(
                                 graph, cache, set, opened, inputs,
                                 Span<const render::AmbientCubemapDraw>(draws, 2))
                           : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(added.IsOk(), "the ambient cubemap composite pass is added");
        auto handle = added ? graph.ExportTexture(inputs.sceneColor)
                            : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        exported = handle ? handle.Value() : render::RenderHandle{};
        auto executed =
            handle ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the composite graph executes");
        if (!executed && handle) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the composite graph");
    if (ok) {
        uint16 halves[ScenePixels * 4] = {};
        auto texture = handles.Texture(exported);
        ok = texture &&
             device
                 .ReadTexture(texture.Value(), 0, 0,
                              Span<uint8>(reinterpret_cast<uint8*>(halves), sizeof(halves)))
                 .IsOk();
        Check(ok, "the composited scene color reads back");
        for (uint32 pixel = 0; ok && pixel < ScenePixels; ++pixel) {
            out[pixel] = Vec4d(platform::PlatformMath::HalfToFloat(halves[pixel * 4 + 0]),
                               platform::PlatformMath::HalfToFloat(halves[pixel * 4 + 1]),
                               platform::PlatformMath::HalfToFloat(halves[pixel * 4 + 2]),
                               platform::PlatformMath::HalfToFloat(halves[pixel * 4 + 3]));
        }
    }

    if (!exported.IsNull()) {
        auto begun = handles.BeginRetire(exported);
        if (begun) {
            render::ReleaseRetiredResource(device, exported, begun.Value());
            Check(device.WaitIdle().IsOk(), "the device finishes the composite cleanup");
            Check(handles.Remove(exported).IsOk(), "the exported scene color is removed");
        }
    }

    Check(handles.Count() == 0, "the handle table is empty after the composite graph");
}

void CheckComposite(const CompositeScene& scene, const Vec4d (&gpu)[ScenePixels],
                    bool scatteringView) noexcept {
    const AmbientTestCube firstCube = MakeAmbientTestCube(FirstCubeScale);
    const AmbientTestCube secondCube = MakeAmbientTestCube(SecondCubeScale);
    uint32 mismatches = 0;
    uint32 changed = 0;
    for (uint32 pixel = 0; pixel < ScenePixels; ++pixel) {
        const Vec4d expected =
            Vec4d(ClearColor[0], ClearColor[1], ClearColor[2], ClearColor[3]) +
            ExpectedContribution(scene, pixel, firstCube, FirstTint, scatteringView) +
            ExpectedContribution(scene, pixel, secondCube, SecondTint, scatteringView);
        const Vec4d& actual = gpu[pixel];
        const bool same = Near(actual.x, expected.x) && Near(actual.y, expected.y) &&
                          Near(actual.z, expected.z) && Near(actual.w, expected.w);
        mismatches += same ? 0u : 1u;
        changed += actual.x != ClearColor[0] ? 1u : 0u;
        if (!same) {
            printf("    %s pixel %u: GPU (%.6g, %.6g, %.6g, %.6g) CPU (%.6g, %.6g, %.6g, %.6g)\n",
                   scatteringView ? "scattering" : "non-scattering", pixel, actual.x, actual.y,
                   actual.z, actual.w, expected.x, expected.y, expected.z, expected.w);
        }
    }

    Check(mismatches == 0, "the composited scene color equals the CPU reference");
    // 하늘·Unlit은 그대로, 표면 열은 바뀐다(대조가 공허하지 않다).
    Check(gpu[SkyPixel].x == ClearColor[0] && gpu[UnlitPixel].x == ClearColor[0] &&
              changed == ScenePixels - 2,
          "only the lit surface pixels receive ambient cubemap light");
    // 산란 켬 view의 profile 픽셀만 알파에 확산 휘도를 더한다.
    Check((gpu[ProfilePixel].w > ClearColor[3]) == scatteringView && gpu[2].w == ClearColor[3],
          scatteringView ? "the scattering profile pixel adds its diffuse luminance to alpha"
                         : "a non-scattering view adds nothing to alpha");
}

} // namespace

AmbientTestCube MakeAmbientTestCube(double scale) noexcept {
    AmbientTestCube cube;
    for (uint32 mip = 0; mip + 1 < AmbientTestCubeMips; ++mip) {
        const double step = static_cast<double>(mip);
        cube.mipColors[mip] =
            Vec3d(0.25 + 0.125 * step, 0.5 + 0.0625 * step, 1.0 - 0.125 * step) * scale;
    }

    const Vec3d faces[6] = {Vec3d(1.0, 0.0, 0.5), Vec3d(0.0, 1.0, 0.25), Vec3d(0.5, 0.5, 0.0),
                            Vec3d(2.0, 0.0, 0.0), Vec3d(0.0, 0.0, 1.0),  Vec3d(0.75, 0.25, 0.5)};
    for (uint32 face = 0; face < 6; ++face) {
        cube.faceColors[face] = faces[face] * scale;
    }

    return cube;
}

Vec3d AmbientTestCubeAverage(const AmbientTestCube& cube) noexcept {
    Vec3d faces[6];
    for (uint32 face = 0; face < 6; ++face) {
        faces[face] = Quantized(cube.faceColors[face]);
    }

    return render::AmbientCubemapAverageColor(faces);
}

Result<render::GraphTexture> UploadAmbientTestCube(render::RenderGraph& graph, Allocator& allocator,
                                                   const AmbientTestCube& cube) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::TextureCube;
    desc.width = AmbientTestCubeWidth;
    desc.height = AmbientTestCubeWidth;
    desc.mipLevels = AmbientTestCubeMips;
    desc.format = graphics::PixelFormat::RGBA16Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "AmbientTestCube");
    if (!texture) {
        return texture;
    }

    Array<uint16> halves(allocator);
    for (uint32 mip = 0; mip < AmbientTestCubeMips; ++mip) {
        const uint32 width = AmbientTestCubeWidth >> mip;
        const usize faceTexels = usize{width} * width;
        if (!halves.TryResize(faceTexels * 6 * 4)) {
            return Result<render::GraphTexture>::Failure(ErrorCode::OutOfMemory);
        }

        const bool last = mip + 1 == AmbientTestCubeMips;
        for (uint32 face = 0; face < 6; ++face) {
            const Vec3d color = last ? cube.faceColors[face] : cube.mipColors[mip];
            const uint16 rgba[4] = {
                platform::PlatformMath::FloatToHalf(static_cast<float>(color.x)),
                platform::PlatformMath::FloatToHalf(static_cast<float>(color.y)),
                platform::PlatformMath::FloatToHalf(static_cast<float>(color.z)),
                platform::PlatformMath::FloatToHalf(1.0f)};
            for (usize texel = 0; texel < faceTexels; ++texel) {
                for (uint32 channel = 0; channel < 4; ++channel) {
                    halves[(face * faceTexels + texel) * 4 + channel] = rgba[channel];
                }
            }
        }

        if (auto uploaded =
                graph.UploadTexture(texture.Value(), mip,
                                    Span<const uint8>(reinterpret_cast<const uint8*>(halves.Data()),
                                                      halves.Size() * sizeof(uint16)));
            !uploaded) {
            return Result<render::GraphTexture>::Failure(uploaded.Error());
        }
    }

    return texture;
}

uint32 RunAmbientCubemapChecks(const char* name, graphics::Device& device,
                               Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    const render::SharedConstantSlotTable& slots = shaders::Host().SharedConstantSlots();
    render::AmbientCubemapCompositeShaders opened;
    auto open = render::OpenAmbientCubemapComposite(allocator, *set, slots, false, false, opened);
    if (!open && open.Error() == ErrorCode::NotFound) {
        printf("  [NOT RUN] %s ambient cubemap: the engine shader set has no Deferred types\n",
               name);
        return failures;
    }

    Check(open.IsOk(), "the ambient cubemap composite shaders open");
    if (!opened.IsOpen()) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    CompositeScene scene;
    BuildScene(scene);
    const bool scatteringViews[2] = {true, false};
    for (const bool scatteringView : scatteringViews) {
        // 직교 view: 앞 방향 +Z(V = −Z), clip → translated는 항등이다. 산란 켬·끔 view 둘이다.
        render::ViewConstants viewConstants{};
        viewConstants.translatedWorldToView.m[0][0] = 1.0f;
        viewConstants.translatedWorldToView.m[1][1] = 1.0f;
        viewConstants.translatedWorldToView.m[2][2] = 1.0f;
        viewConstants.translatedWorldToView.m[3][3] = 1.0f;
        viewConstants.viewToClip.m[0][0] = 1.0f;
        viewConstants.viewToClip.m[1][1] = 1.0f;
        viewConstants.viewToClip.m[2][2] = 1.0f;
        viewConstants.viewToClip.m[3][3] = 1.0f;
        viewConstants.clipToTranslatedWorld = viewConstants.viewToClip;
        viewConstants.invRenderSize = {1.0f / static_cast<float>(SceneSize.x),
                                       1.0f / static_cast<float>(SceneSize.y)};
        viewConstants.preExposure = 1.0f;
        viewConstants.viewFlags = scatteringView ? render::SubsurfaceViewScattering : 0u;
        render::ConstantBlock viewBlock(allocator,
                                        shader::ShaderParameterLayoutOf<render::ViewConstants>(),
                                        render::ConstantBlockLifetime::PerFrame);
        render::SharedConstantBindings bindings(slots);
        const bool bound =
            viewBlock.Initialize().IsOk() && viewBlock.SetStruct(viewConstants).IsOk() &&
            viewBlock.Commit(device).IsOk() && bindings.Bind("View", &viewBlock).IsOk();
        Check(bound, "the ambient cubemap view constants are bound");
        Vec4d gpu[ScenePixels];
        bool ran = false;
        if (bound) {
            RunComposite(device, allocator, *set, opened, bindings, scene, gpu, ran);
        }

        if (ran) {
            CheckComposite(scene, gpu, scatteringView);
        }

        Check(device.WaitIdle().IsOk(), "the device idles after the ambient cubemap test");
    }

    Check(device.ValidationErrorCount() == validationBefore,
          "the ambient cubemap test leaves no validation errors");
    printf("  [%s] %s ambient cubemap\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox
