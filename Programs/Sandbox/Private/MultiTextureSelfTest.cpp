#include "MultiTextureSelfTest.h"
#include "SandboxShaders.h"

#include <Graphics/ShaderBindings.h>
#include <RenderBase/ParameterBatch.h>
#include <RenderBase/ShaderResourceMap.h>
#include <stdio.h>

// 다중 텍스처 slot self-test다(Docs/Design/RenderBase 9.13절). 셰이더는 MultiTexture.rsf이고,
// slot은 장치 형식의 값 1에서 자원 지도가 이름으로 찾는다(형식마다 다르다 — GLES VS 유닛은 16부터,
// Vulkan binding은 종류를 이어 매긴다). 대상의 열 x가 자원 하나를 보여 준다. 텍스처는 점 필터이고
// 색은 UNORM8·정수라 정확하다(허용 오차 ±2).
namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

// 대상 열 수다(MultiPS의 열 0–4).
constexpr uint32 TargetWidth = 5;
constexpr int ColorTolerance = 2;
// 샘플러를 번갈아 묶는 그리기 수다. table이 샘플러 셋이라 다시 쓰지 않으면 1024칸 ring을 넘는다.
constexpr uint32 SamplerSwitchDraws = 1024;
// 텍스처를 번갈아 묶는 그리기 수다. PS table이 텍스처 넷이라 D3D12의 descriptor ring 131,072칸을
// 넘는다.
constexpr uint32 TextureSwitchDraws = 33'000;
static_assert(TextureSwitchDraws % 2 == 0, "the last draw must bind the second texture");
// RGBA8 texel 하나의 byte 수다.
constexpr uint32 TexelBytes = 4;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s multi-texture: %s\n", backendName, what);
    }
}

// MultiTexture.rsf의 자원 표다(손으로 쓴 표 — P7 전).
constexpr render::ResourceParameter MultiTextureResources[] = {
    {"Heights", render::ResourceParameterKind::Texture},
    {"Albedo", render::ResourceParameterKind::Texture},
    {"AlbedoSampler", render::ResourceParameterKind::Sampler},
    {"Layers", render::ResourceParameterKind::Texture},
    {"LayersSampler", render::ResourceParameterKind::Sampler},
    {"Detail", render::ResourceParameterKind::Texture},
    {"SharedClampSampler", render::ResourceParameterKind::Sampler},
    {"Codes", render::ResourceParameterKind::Texture}};

struct Rgba {
    int r = 0;
    int g = 0;
    int b = 0;
    int a = 0;
};

// 열마다 기대 색이다: Albedo(Wrap이면 빨강, Clamp면 초록), Layers 층 1 노랑, Detail 공유 Clamp
// 자홍, Codes 정수 (10, 20, 30, 255), VS Heights (64, 128, 192, 255).
constexpr Rgba WrappedAlbedo = {255, 0, 0, 255};
constexpr Rgba ClampedAlbedo = {0, 255, 0, 255};
// 비운 Albedo slot이 읽는 장치 흰 텍스처다.
constexpr Rgba ClearedAlbedo = {255, 255, 255, 255};
constexpr Rgba LayerOne = {255, 255, 0, 255};
constexpr Rgba ClampedDetail = {255, 0, 255, 255};
constexpr Rgba CodeColor = {10, 20, 30, 255};
constexpr Rgba HeightColor = {64, 128, 192, 255};

bool Near(int actual, int expected) noexcept {
    return actual - expected <= ColorTolerance && expected - actual <= ColorTolerance;
}

bool PixelIs(const uint8* pixels, uint32 column, Rgba expected) noexcept {
    const uint8* pixel = pixels + column * TexelBytes;
    return Near(pixel[0], expected.r) && Near(pixel[1], expected.g) && Near(pixel[2], expected.b) &&
           Near(pixel[3], expected.a);
}

void PrintPixels(const uint8* pixels) noexcept {
    for (uint32 column = 0; column < TargetWidth; ++column) {
        const uint8* pixel = pixels + column * TexelBytes;
        printf("    column %u: %u %u %u %u\n", column, pixel[0], pixel[1], pixel[2], pixel[3]);
    }
}

Result<TextureHandle> MakeTexture(Device& device, TextureDimension dimension, uint32 width,
                                  uint32 layers, PixelFormat format, AddressMode address,
                                  Span<const uint8> texels) noexcept {
    TextureDesc desc;
    desc.dimension = dimension;
    desc.width = width;
    desc.height = 1;
    desc.arraySize = layers;
    desc.format = format;
    desc.sampler.filter = Filter::Point;
    desc.sampler.addressU = address;
    desc.sampler.addressV = address;
    return device.CreateTexture(desc, texels);
}

struct Bench {
    Device* device = nullptr;
    TextureHandle target;
    uint8 pixels[TargetWidth * TexelBytes] = {};

    // record로 그리고 대상을 읽는다(검은 투명 clear).
    template <class Record>
    bool Draw(Record&& record) noexcept {
        auto frame = device->BeginOffscreen(target, ClearColor{0.0f, 0.0f, 0.0f, 0.0f});
        if (!frame) {
            return false;
        }

        record(*frame.Value());
        return device->EndFrame().IsOk() &&
               device->ReadPixels(target, Span<uint8>(pixels, sizeof(pixels))).IsOk();
    }

    bool Shows(Rgba albedo) const noexcept {
        return PixelIs(pixels, 0, albedo) && PixelIs(pixels, 1, LayerOne) &&
               PixelIs(pixels, 2, ClampedDetail) && PixelIs(pixels, 3, CodeColor) &&
               PixelIs(pixels, 4, HeightColor);
    }
};

void RunDraws(Device& device, Allocator& allocator, Bench& bench) noexcept {
    const uint8 heights[] = {64, 128, 192, 255};
    const uint8 albedo[] = {255, 0, 0, 255, 0, 255, 0, 255};
    const uint8 layers[] = {0, 0, 255, 255, 255, 255, 0, 255};
    const uint8 detail[] = {0, 255, 255, 255, 255, 0, 255, 255};
    const uint8 codes[] = {10, 20, 30, 255};
    if (!HasPixelFormatCaps(device.GetPixelFormatCaps(PixelFormat::RGBA8Uint),
                            PixelFormatCaps::Sampled)) {
        printf("  [NOT RUN] %s multi-texture: RGBA8Uint is not sampled on this device\n",
               backendName);
        return;
    }

    // Detail의 desc 샘플러는 Wrap이다 — 공유 샘플러(Clamp)가 쓰이면 오른쪽 texel(자홍)이다.
    auto heightsTexture = MakeTexture(device, TextureDimension::Texture2D, 1, 1,
                                      PixelFormat::RGBA8Unorm, AddressMode::Clamp, heights);
    auto albedoTexture = MakeTexture(device, TextureDimension::Texture2D, 2, 1,
                                     PixelFormat::RGBA8Unorm, AddressMode::Wrap, albedo);
    auto layersTexture = MakeTexture(device, TextureDimension::Texture2DArray, 1, 2,
                                     PixelFormat::RGBA8Unorm, AddressMode::Clamp, layers);
    auto detailTexture = MakeTexture(device, TextureDimension::Texture2D, 2, 1,
                                     PixelFormat::RGBA8Unorm, AddressMode::Wrap, detail);
    auto codesTexture = MakeTexture(device, TextureDimension::Texture2D, 1, 1,
                                    PixelFormat::RGBA8Uint, AddressMode::Clamp, codes);
    PipelineDesc desc;
    desc.colorFormats[0] = PixelFormat::RGBA8Unorm;
    auto first = shaders::CreateGraphicsPipeline(device, shaders::MultiTextureVS,
                                                 shaders::MultiTexturePS, desc);
    auto second = shaders::CreateGraphicsPipeline(device, shaders::MultiTextureVS,
                                                  shaders::MultiTexturePS, desc);
    Check(heightsTexture && albedoTexture && layersTexture && detailTexture && codesTexture,
          "textures are created");
    Check(first && second, "pipelines are created");
    if (!first || !second) {
        printf("    %.*s\n", static_cast<int>(device.LastError().ByteCount()),
               device.LastError().Data());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders::Layout(shaders::MultiTextureVS),
                                                   shaders::Layout(shaders::MultiTexturePS)};
    const char* reason = "";
    auto map = render::ShaderResourceMap::Build(allocator, MultiTextureResources, stages,
                                                desc.bindings, &reason);
    Check(map.IsOk(), "the resource map matches the shader layouts");
    if (!map) {
        printf("    %s\n", reason);
    }

    const bool ready = heightsTexture && albedoTexture && layersTexture && detailTexture &&
                       codesTexture && first && second && map;
    if (ready) {
        const uint64 nullBefore = device.NullTextureBindings();
        const uint64 ignoredBefore = device.IgnoredDraws();
        render::ParameterBatch batch(allocator, map.Value());
        SamplerDesc clamp;
        clamp.filter = Filter::Point;
        clamp.addressU = AddressMode::Clamp;
        clamp.addressV = AddressMode::Clamp;
        const bool filled = batch.Initialize() &&
                            batch.SetTexture("Heights", heightsTexture.Value()) &&
                            batch.SetTexture("Albedo", albedoTexture.Value()) &&
                            batch.SetTexture("Layers", layersTexture.Value()) &&
                            batch.SetTexture("Detail", detailTexture.Value()) &&
                            batch.SetTexture("Codes", codesTexture.Value()) &&
                            batch.SetSampler("SharedClampSampler", clamp);
        auto validated = filled ? batch.Validate(device, &reason)
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(filled && validated, "the parameter batch validates");
        if (!validated) {
            printf("    %s\n", reason);
        }

        // 1) 자원 묶음 하나로 다섯 텍스처를 묶는다. 자기 샘플러 값이 없으니 Albedo는 desc Wrap이다.
        Check(validated && bench.Draw([&](CommandContext& commands) noexcept {
            commands.SetPipeline(first.Value());
            Check(batch.Apply(commands).IsOk(), "the parameter batch applies");
            commands.Draw(3);
        }) && bench.Shows(WrappedAlbedo),
              "five textures in one pass match (texture desc sampler, shared clamp sampler)");
        if (!bench.Shows(WrappedAlbedo)) {
            PrintPixels(bench.pixels);
        }

        // 2) 자기 샘플러 값(Clamp)을 주고, 묶은 뒤 다른 파이프라인으로 바꿔도 묶음이 남는다.
        Check(batch.SetSampler("AlbedoSampler", clamp) && batch.Validate(device),
              "the sampler value validates");
        Check(bench.Draw([&](CommandContext& commands) noexcept {
            commands.SetPipeline(first.Value());
            Check(batch.Apply(commands).IsOk(), "the parameter batch applies again");
            commands.SetPipeline(second.Value());
            commands.Draw(3);
        }) && bench.Shows(ClampedAlbedo),
              "a sampler value replaces the texture desc sampler and bindings survive "
              "SetPipeline");
        if (!bench.Shows(ClampedAlbedo)) {
            PrintPixels(bench.pixels);
        }

        // 3) 공유 샘플러 값을 지우면 그리기를 무시한다(대상은 clear 그대로).
        auto shared =
            shaders::Layout(shaders::MultiTexturePS) != nullptr
                ? FindSamplerSlot(*shaders::Layout(shaders::MultiTexturePS), "SharedClampSampler")
                : Result<uint32>::Failure(ErrorCode::NotFound);
        Check(shared.IsOk(), "the shared sampler slot is found");
        const uint64 ignoredBeforeShared = device.IgnoredDraws();
        Check(shared && bench.Draw([&](CommandContext& commands) noexcept {
            commands.SetPipeline(first.Value());
            (void)batch.Apply(commands);
            Check(commands.SetSampler(ShaderStage::Pixel, shared.Value(), nullptr).IsOk(),
                  "a sampler value can be cleared");
            commands.Draw(3);
        }) && PixelIs(bench.pixels, 0, Rgba{}) &&
                  PixelIs(bench.pixels, 4, Rgba{}),
              "a draw without a shared sampler value leaves the target cleared");
        Check(device.IgnoredDraws() == ignoredBeforeShared + 1,
              "the draw without a shared sampler value is counted as ignored");
        Check(device.IgnoredDraws() == ignoredBefore + 1, "only that draw is ignored");

        // 4) 같은 기록 안에서 Albedo slot을 비우면 뒤 그리기는 흰 텍스처를 읽고 null 묶음으로
        //    세지 않는다(RenderBase 9.13절 2항, 개정 79 — ClearTexture).
        auto albedoSlot = shaders::Layout(shaders::MultiTexturePS) != nullptr
                              ? FindTextureSlot(*shaders::Layout(shaders::MultiTexturePS), "Albedo")
                              : Result<uint32>::Failure(ErrorCode::NotFound);
        Check(albedoSlot.IsOk(), "the albedo texture slot is found");
        const uint64 nullBeforeClear = device.NullTextureBindings();
        Check(albedoSlot && bench.Draw([&](CommandContext& commands) noexcept {
            commands.SetPipeline(first.Value());
            (void)batch.Apply(commands);
            commands.Draw(3);
            commands.ClearTexture(ShaderStage::Pixel, albedoSlot.Value());
            commands.Draw(3);
        }) && bench.Shows(ClearedAlbedo),
              "a cleared texture slot reads the white texture in a later draw");
        if (!bench.Shows(ClearedAlbedo)) {
            PrintPixels(bench.pixels);
        }

        // 5) 샘플러 둘을 그리기마다 번갈아 묶는다. 바로 앞 그리기와만 견주면 table이 그리기 수만큼
        //    복사되어 D3D12 shader-visible sampler heap이 차고 뒤 그리기가 사라진다(RenderBase
        //    9.13절 4항, 개정 98).
        SamplerDesc wrap = clamp;
        wrap.addressU = AddressMode::Wrap;
        wrap.addressV = AddressMode::Wrap;
        auto albedoSampler =
            shaders::Layout(shaders::MultiTexturePS) != nullptr
                ? FindSamplerSlot(*shaders::Layout(shaders::MultiTexturePS), "AlbedoSampler")
                : Result<uint32>::Failure(ErrorCode::NotFound);
        Check(albedoSampler.IsOk(), "the albedo sampler slot is found");
        const uint64 ignoredBeforeSwitches = device.IgnoredDraws();
        Check(albedoSampler && bench.Draw([&](CommandContext& commands) noexcept {
            commands.SetPipeline(first.Value());
            (void)batch.Apply(commands);
            for (uint32 draw = 0; draw < SamplerSwitchDraws; ++draw) {
                (void)commands.SetSampler(ShaderStage::Pixel, albedoSampler.Value(),
                                          draw % 2 == 0 ? &clamp : &wrap);
                commands.Draw(3);
            }
        }) && bench.Shows(WrappedAlbedo),
              "the last draw is kept after many sampler switches in one recording");
        if (!bench.Shows(WrappedAlbedo)) {
            PrintPixels(bench.pixels);
        }

        Check(device.IgnoredDraws() == ignoredBeforeSwitches,
              "sampler switches in one recording ignore no draw");

        // 6) 텍스처 둘을 그리기마다 번갈아 묶는다. D3D12는 ring을 다 쓴 뒤 다른 heap으로 갈아탄다
        //    (9.11절, 개정 134). VS table은 갈아타기 훨씬 전에 복사한 것이라, 옛
        //    heap의 자리를 잊지 않으면 마지막 그리기의 VS 열이 틀린다. Sampler heap은 바뀌지
        //    않는다.
        const uint64 ignoredBeforeTextures = device.IgnoredDraws();
        Check(albedoSlot && bench.Draw([&](CommandContext& commands) noexcept {
            commands.SetPipeline(first.Value());
            (void)batch.Apply(commands);
            for (uint32 draw = 0; draw < TextureSwitchDraws; ++draw) {
                commands.SetTexture(ShaderStage::Pixel, albedoSlot.Value(),
                                    draw % 2 == 0 ? detailTexture.Value() : albedoTexture.Value());
                commands.Draw(3);
            }
        }) && bench.Shows(ClampedAlbedo),
              "the last draw is right after more texture switches than the descriptor ring holds");
        if (!bench.Shows(ClampedAlbedo)) {
            PrintPixels(bench.pixels);
        }

        Check(device.IgnoredDraws() == ignoredBeforeTextures,
              "texture switches in one recording ignore no draw");

        Check(device.NullTextureBindings() == nullBeforeClear,
              "clearing a texture slot is not counted as a null binding");
        Check(device.NullTextureBindings() == nullBefore,
              "the parameter batch path binds no null texture");
    }

    const Result<TextureHandle>* textures[] = {&heightsTexture, &albedoTexture, &layersTexture,
                                               &detailTexture, &codesTexture};
    for (const Result<TextureHandle>* texture : textures) {
        if (*texture) {
            device.Retire(texture->Value());
        }
    }

    if (first) {
        device.Retire(first.Value());
    }

    if (second) {
        device.Retire(second.Value());
    }
}

// 아무것도 묶지 않은 자리는 셰이더가 선언한 모양의 대체 텍스처를 읽는다: float는 흰색, 정수는
// 0이다(RenderBase 9.13절 2항, 개정 124). 검증 오류는 부르는 쪽이 센다.
void RunEmptySlots(Device& device, Bench& bench) noexcept {
    PipelineDesc desc;
    desc.colorFormats[0] = PixelFormat::RGBA8Unorm;
    auto pipeline = shaders::CreateGraphicsPipeline(device, shaders::MultiTextureVS,
                                                    shaders::EmptyTexturePS, desc);
    Check(pipeline.IsOk(), "the pipeline that reads empty slots is created");
    if (!pipeline) {
        printf("    %.*s\n", static_cast<int>(device.LastError().ByteCount()),
               device.LastError().Data());
        return;
    }

    constexpr Rgba White = {255, 255, 255, 255};
    constexpr Rgba ZeroIntegers = {255, 0, 0, 255};
    const uint64 nullBefore = device.NullTextureBindings();
    const uint64 ignoredBefore = device.IgnoredDraws();
    const bool drawn = bench.Draw([&](CommandContext& commands) noexcept {
        commands.SetPipeline(pipeline.Value());
        commands.Draw(3);
    });
    bool shown = drawn && PixelIs(bench.pixels, TargetWidth - 1, ZeroIntegers);
    for (uint32 column = 0; column + 1 < TargetWidth; ++column) {
        shown = shown && PixelIs(bench.pixels, column, White);
    }

    Check(shown, "empty slots read a substitute of the declared shape and value type");
    if (!shown) {
        PrintPixels(bench.pixels);
    }

    Check(device.NullTextureBindings() == nullBefore && device.IgnoredDraws() == ignoredBefore,
          "a draw with empty slots is drawn and not counted as a null binding");

    // 없는 텍스처를 묶으면 세고, 읽는 것은 같다.
    const shader::ShaderBindingLayout* layout = shaders::Layout(shaders::EmptyTexturePS);
    auto cube = layout != nullptr ? FindTextureSlot(*layout, "EmptyCube")
                                  : Result<uint32>::Failure(ErrorCode::NotFound);
    Check(cube && bench.Draw([&](CommandContext& commands) noexcept {
        commands.SetPipeline(pipeline.Value());
        commands.SetTexture(ShaderStage::Pixel, cube.Value(), TextureHandle{});
        commands.Draw(3);
    }) && PixelIs(bench.pixels, 3, White),
          "a null cube binding reads the white cube");
    Check(device.NullTextureBindings() == nullBefore + 1, "a null cube binding is counted");
    device.Retire(pipeline.Value());
}

} // namespace

uint32 RunMultiTextureChecks(const char* name, Device& device, Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    if (!shaders::Has(shaders::MultiTexturePS) || !shaders::Has(shaders::MultiTextureVS)) {
        printf("  [NOT RUN] %s multi-texture: no shader set\n", name);
        return 0;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    Bench bench;
    bench.device = &device;
    TextureDesc targetDesc;
    targetDesc.width = TargetWidth;
    targetDesc.height = 1;
    targetDesc.format = PixelFormat::RGBA8Unorm;
    targetDesc.usage = TextureUsage::RenderTarget;
    auto target = device.CreateTexture(targetDesc, {});
    Check(target.IsOk(), "render target creation");
    if (!target) {
        return failures;
    }

    bench.target = target.Value();
    RunDraws(device, allocator, bench);
    if (shaders::Has(shaders::EmptyTexturePS)) {
        RunEmptySlots(device, bench);
    } else {
        Check(false, "the shader that reads empty slots exists");
    }

    device.Retire(bench.target);
    Check(device.WaitIdle().IsOk() && device.PendingRetireCount() == 0,
          "multi-texture check resources are reclaimed");
    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    printf("  %s multi-texture slots: %u failure%s\n", name, failures, failures == 1 ? "" : "s");
    return failures;
}

} // namespace sandbox
