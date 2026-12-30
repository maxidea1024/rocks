#include "AnisotropySelfTest.h"
#include "SandboxShaders.h"

#include <Core/Containers/Array.h>
#include <Graphics/ShaderBindings.h>
#include <Platform/Memory.h>
#include <stdio.h>

namespace sandbox {

namespace {

// 대상 한 변이다(Texture.rsf GrazingTargetExtent와 같다).
constexpr rocks::uint32 AnisotropyTargetExtent = 32;
constexpr rocks::uint32 AnisotropyPixelBytes = 4;
constexpr rocks::usize AnisotropyImageBytes =
    AnisotropyTargetExtent * AnisotropyTargetExtent * AnisotropyPixelBytes;
// 바닥 텍스처 한 변과 mip 수다(256 → 1). 이방성 비 16에서 기본값 1은 mip 7, 16은 mip 3을 읽는다.
constexpr rocks::uint32 AnisotropyTextureExtent = 256;
constexpr rocks::uint32 AnisotropyTextureMips = 9;
// 최근접 mip 판 텍스처 한 변과 mip 수다(192 → 1). 이방성 비 16에서 LOD가 log2(96 / 16) = 2.58로
// 정수가 아니어서 AnisotropicPoint(mip 3)와 AnisotropicLinear(mip 2·3 섞음)가 다르다.
constexpr rocks::uint32 AnisotropyPointTextureExtent = 192;
constexpr rocks::uint32 AnisotropyPointTextureMips = 8;
// mip마다 다른 단색의 빨강·초록 간격이다(mip 8까지 255 안).
constexpr rocks::uint32 AnisotropyMipColorStep = 28;
// 텍스처를 만들 때의 기본값이다. 1·16과 달라 생성 때 값에 묶이면 (a)가 실패한다.
constexpr rocks::uint32 AnisotropyCreationDefault = 4;
constexpr rocks::uint32 AnisotropyLow = 1;
constexpr rocks::uint32 AnisotropyHigh = 16;
// 장치 한도보다 큰 값(한도로 잘린다)이다.
constexpr rocks::uint32 AnisotropyOversized = 40;
// "결과가 다르다"의 기준: 다른 pixel 수, pixel이 다르다고 볼 성분 차이(8-bit)다.
constexpr rocks::uint32 AnisotropyDifferentPixels = 64;
constexpr int AnisotropyChannelDelta = 8;

// 그린 결과 칸이다.
enum AnisotropyImage : rocks::uint32 {
    AnisotropyStart,        // 기본 1
    AnisotropyWide,         // 기본 16
    AnisotropyEnd,          // 기본 16 뒤 다시 1
    AnisotropyExplicitLow,  // 명시 1 SetSampler
    AnisotropyExplicitHigh, // 명시 16 SetSampler
    AnisotropyZeroDescLow,  // 0 desc SetSampler(기본 1 — 캐시 칸을 여기서 만든다)
    AnisotropyZeroDesc,     // 0 desc SetSampler(기본 16 — 같은 칸을 다시 푼다)
    AnisotropyViewLow,      // view, 기본 1
    AnisotropyViewHigh,     // view, 기본 16
    AnisotropyPointZero,    // 192 텍스처 AnisotropicPoint 0 desc, 기본 16
    AnisotropyPointHigh,    // 192 텍스처 AnisotropicPoint 명시 16
    AnisotropyPointLinear,  // 192 텍스처 AnisotropicLinear 명시 16
    AnisotropyImageCount
};

struct AnisotropyRun {
    const char* backend = "";
    rocks::uint32 failures = 0;

    void Check(bool condition, const char* what) noexcept {
        if (!condition) {
            ++failures;
            printf("  [FAIL] %s anisotropy: %s\n", backend, what);
        }
    }
};

void PrintAnisotropyError(rocks::graphics::Device& device) noexcept {
    printf("    %.*s\n", static_cast<int>(device.LastError().ByteCount()),
           device.LastError().Data());
}

// 대상(32×32 RGBA8Unorm)과 GrazingPS 파이프라인이다.
struct AnisotropyBench {
    rocks::graphics::Device* device = nullptr;
    rocks::graphics::TextureHandle target;
    rocks::graphics::PipelineHandle pipeline;
    rocks::uint32 textureSlot = rocks::graphics::MaxResourceSlots;
    rocks::uint32 samplerSlot = rocks::graphics::MaxResourceSlots;

    bool Initialize(rocks::graphics::Device& owner) noexcept {
        using namespace rocks::graphics;
        device = &owner;
        TextureDesc desc;
        desc.width = AnisotropyTargetExtent;
        desc.height = AnisotropyTargetExtent;
        desc.format = PixelFormat::RGBA8Unorm;
        desc.usage = TextureUsage::RenderTarget;
        auto created = owner.CreateTexture(desc, {});
        PipelineDesc pipelineDesc;
        pipelineDesc.colorFormats[0] = PixelFormat::RGBA8Unorm;
        auto made = shaders::CreateGraphicsPipeline(owner, shaders::FullScreenVS,
                                                    shaders::TextureGrazingPS, pipelineDesc);
        if (created) {
            target = created.Value();
        }
        if (made) {
            pipeline = made.Value();
        }
        if (!created || !made) {
            printf("    anisotropy bench: %s failed (%s)\n",
                   created ? "the pipeline" : "the target",
                   rocks::ErrorCodeName(created ? made.Error() : created.Error()));
            PrintAnisotropyError(owner);
            return false;
        }
        textureSlot = shaders::TextureSlot(shaders::TextureGrazingPS, "Grazing");
        const rocks::shader::ShaderBindingLayout* layout =
            shaders::Layout(shaders::TextureGrazingPS);
        auto sampler = layout != nullptr
                           ? FindSamplerSlot(*layout, "GrazingSampler")
                           : rocks::Result<rocks::uint32>::Failure(rocks::ErrorCode::NotFound);
        if (!sampler || textureSlot >= MaxResourceSlots) {
            printf(
                "    anisotropy bench: GrazingPS has no Grazing texture or GrazingSampler slot\n");
            return false;
        }
        samplerSlot = sampler.Value();
        return true;
    }

    // texture를 묶어 그리고 대상을 out에 읽는다. sampler가 있으면 자기 샘플러 slot에 그 값을 준다.
    bool Render(rocks::graphics::TextureHandle texture, const rocks::graphics::SamplerDesc* sampler,
                rocks::Span<rocks::uint8> out) noexcept {
        using namespace rocks::graphics;
        auto frame = device->BeginOffscreen(target, {});
        if (!frame) {
            PrintAnisotropyError(*device);
            return false;
        }
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline);
        commands.SetTexture(ShaderStage::Pixel, textureSlot, texture);
        const bool given = commands.SetSampler(ShaderStage::Pixel, samplerSlot, sampler).IsOk();
        commands.Draw(3);
        const bool ended = device->EndFrame().IsOk();
        return given && ended && device->ReadPixels(target, out).IsOk();
    }

    void Release() noexcept {
        if (device == nullptr) {
            return;
        }
        if (!pipeline.IsNull()) {
            device->Retire(pipeline);
        }
        if (!target.IsNull()) {
            device->Retire(target);
        }
    }
};

// mip 0은 texel마다 흑백이 바뀌는 체커, 나머지 mip은 mip마다 다른 단색이다.
void FillAnisotropyTexture(rocks::Span<rocks::uint8> data, rocks::uint32 baseExtent,
                           rocks::uint32 mips) noexcept {
    using namespace rocks;
    usize offset = 0;
    for (uint32 mip = 0; mip < mips; ++mip) {
        const uint32 extent = baseExtent >> mip;
        for (uint32 y = 0; y < extent; ++y) {
            for (uint32 x = 0; x < extent; ++x) {
                uint8* texel = data.Data() + offset;
                if (mip == 0) {
                    const uint8 value = ((x ^ y) & 1u) != 0 ? 255 : 0;
                    texel[0] = value;
                    texel[1] = value;
                    texel[2] = value;
                } else {
                    texel[0] = static_cast<uint8>(mip * AnisotropyMipColorStep);
                    texel[1] = static_cast<uint8>(255 - mip * AnisotropyMipColorStep);
                    texel[2] = (mip & 1u) != 0 ? 255 : 0;
                }
                texel[3] = 255;
                offset += AnisotropyPixelBytes;
            }
        }
    }
}

// 성분 하나라도 AnisotropyChannelDelta보다 크게 다른 pixel 수다.
rocks::uint32 CountAnisotropyDifferences(const rocks::uint8* first,
                                         const rocks::uint8* second) noexcept {
    rocks::uint32 count = 0;
    for (rocks::usize pixel = 0; pixel < AnisotropyImageBytes; pixel += AnisotropyPixelBytes) {
        for (rocks::usize channel = 0; channel < AnisotropyPixelBytes; ++channel) {
            const int delta = static_cast<int>(first[pixel + channel]) -
                              static_cast<int>(second[pixel + channel]);
            if (delta > AnisotropyChannelDelta || delta < -AnisotropyChannelDelta) {
                ++count;
                break;
            }
        }
    }
    return count;
}

bool SameAnisotropyImage(const rocks::uint8* first, const rocks::uint8* second) noexcept {
    return rocks::platform::MemoryCompare(first, second, AnisotropyImageBytes) == 0;
}

} // namespace

rocks::uint32 RunAnisotropyChecks(const char* name, rocks::graphics::Device& device,
                                  rocks::Allocator& allocator) noexcept {
    using namespace rocks;
    using namespace rocks::graphics;
    AnisotropyRun run;
    run.backend = name;
    const uint32 previous = device.DefaultMaxAnisotropy();
    const uint32 limit = device.Caps().limits.samplerAnisotropy;
    if (limit <= 1) {
        // 이방성이 없는 장치는 기본값이 늘 1이다.
        run.Check(device.SetDefaultMaxAnisotropy(AnisotropyHigh).IsOk() &&
                      device.DefaultMaxAnisotropy() == 1,
                  "the default max anisotropy clamps to 1 without device anisotropy");
        run.Check(device.SetDefaultMaxAnisotropy(previous).IsOk(),
                  "the previous default max anisotropy is restored");
        printf("  %s anisotropy: skipped (device limit %u), default clamps to 1, %u failure%s\n",
               name, limit, run.failures, run.failures == 1 ? "" : "s");
        return run.failures;
    }

    const uint32 high = ClampDeviceMaxAnisotropy(AnisotropyHigh, limit);
    // 값은 1–16과 장치 한도로 잘린다.
    run.Check(device.SetDefaultMaxAnisotropy(0).IsOk() && device.DefaultMaxAnisotropy() == 1,
              "a default max anisotropy of 0 clamps to 1");
    run.Check(device.SetDefaultMaxAnisotropy(AnisotropyOversized).IsOk() &&
                  device.DefaultMaxAnisotropy() == high,
              "an oversized default max anisotropy clamps to the device limit");
    run.Check(device.SetDefaultMaxAnisotropy(AnisotropyCreationDefault).IsOk(),
              "the creation default max anisotropy is set");

    AnisotropyBench bench;
    Array<uint8> images(allocator);
    TextureDesc desc;
    desc.width = AnisotropyTextureExtent;
    desc.height = AnisotropyTextureExtent;
    desc.format = PixelFormat::RGBA8Unorm;
    desc.mipLevels = AnisotropyTextureMips;
    desc.sampler.filter = Filter::AnisotropicLinear;
    desc.sampler.maxAnisotropy = 0;
    Array<uint8> data(allocator);
    if (!bench.Initialize(device) ||
        !images.TryResize(AnisotropyImageBytes * AnisotropyImageCount) ||
        !data.TryResize(static_cast<usize>(TextureDataBytes(desc)))) {
        run.Check(false, "the anisotropy bench is created");
        bench.Release();
        (void)device.SetDefaultMaxAnisotropy(previous);
        return run.failures;
    }

    FillAnisotropyTexture(data.View(), AnisotropyTextureExtent, AnisotropyTextureMips);
    auto texture = device.CreateTexture(desc, data.View());
    run.Check(texture.IsOk(), "the default-anisotropy floor texture is created");
    if (!texture) {
        PrintAnisotropyError(device);
        bench.Release();
        (void)device.SetDefaultMaxAnisotropy(previous);
        return run.failures;
    }

    auto view = device.CreateTextureView(texture.Value(), TextureViewDesc{});
    run.Check(view.IsOk(), "a whole-mip view of the floor texture is created");
    if (!view) {
        PrintAnisotropyError(device);
    }

    const auto image = [&](AnisotropyImage index) noexcept {
        return Span<uint8>(images.Data() + AnisotropyImageBytes * index, AnisotropyImageBytes);
    };
    SamplerDesc explicitLow = desc.sampler;
    explicitLow.maxAnisotropy = AnisotropyLow;
    SamplerDesc explicitHigh = desc.sampler;
    explicitHigh.maxAnisotropy = high;
    const SamplerDesc zero = desc.sampler;

    // 기본 1: 텍스처 샘플러·view·명시 1.
    run.Check(device.SetDefaultMaxAnisotropy(AnisotropyLow).IsOk(), "the default becomes 1");
    run.Check(bench.Render(texture.Value(), nullptr, image(AnisotropyStart)),
              "the floor draws with default 1");
    run.Check(bench.Render(texture.Value(), &explicitLow, image(AnisotropyExplicitLow)),
              "the floor draws with an explicit 1 sampler");
    run.Check(bench.Render(texture.Value(), &zero, image(AnisotropyZeroDescLow)),
              "the floor draws with a maxAnisotropy 0 SetSampler value at default 1");
    if (view) {
        run.Check(bench.Render(view.Value(), nullptr, image(AnisotropyViewLow)),
                  "the floor view draws with default 1");
    }

    // 기본 16: 텍스처 샘플러·view·명시 16·0 desc.
    run.Check(device.SetDefaultMaxAnisotropy(high).IsOk() && device.DefaultMaxAnisotropy() == high,
              "the default becomes 16");
    run.Check(bench.Render(texture.Value(), nullptr, image(AnisotropyWide)),
              "the floor draws with default 16");
    run.Check(bench.Render(texture.Value(), &explicitHigh, image(AnisotropyExplicitHigh)),
              "the floor draws with an explicit 16 sampler");
    run.Check(bench.Render(texture.Value(), &zero, image(AnisotropyZeroDesc)),
              "the floor draws with a maxAnisotropy 0 SetSampler value");
    if (view) {
        run.Check(bench.Render(view.Value(), nullptr, image(AnisotropyViewHigh)),
                  "the floor view draws with default 16");
    }

    // (h) AnisotropicPoint: 0 desc가 명시 16과 같다. D3D12(OPTIONS19 필터 — API가 최근접 mip을
    // 정한다)는 LOD가 정수가 아닐 때 AnisotropicLinear와 다르다. 대응 필터가 없는 장치(D3D11·
    // OPTIONS19 없는 D3D12)는 AnisotropicLinear로 만들어 같다. Vulkan·OpenGL ES는 이방성 표본이
    // 구현 정의라 드라이버가 mip 모드를 무시할 수 있어(NVIDIA Vulkan — UE도 같다) 차이 수만
    // 출력한다.
    TextureDesc pointDesc = desc;
    pointDesc.width = AnisotropyPointTextureExtent;
    pointDesc.height = AnisotropyPointTextureExtent;
    pointDesc.mipLevels = AnisotropyPointTextureMips;
    pointDesc.sampler.filter = Filter::AnisotropicPoint;
    Array<uint8> pointData(allocator);
    bool pointDrawn = false;
    if (pointData.TryResize(static_cast<usize>(TextureDataBytes(pointDesc)))) {
        FillAnisotropyTexture(pointData.View(), AnisotropyPointTextureExtent,
                              AnisotropyPointTextureMips);
        auto pointTexture = device.CreateTexture(pointDesc, pointData.View());
        run.Check(pointTexture.IsOk(), "the AnisotropicPoint floor texture is created");
        if (pointTexture) {
            SamplerDesc pointHigh = pointDesc.sampler;
            pointHigh.maxAnisotropy = high;
            SamplerDesc linearHigh = pointHigh;
            linearHigh.filter = Filter::AnisotropicLinear;
            pointDrawn =
                bench.Render(pointTexture.Value(), nullptr, image(AnisotropyPointZero)) &&
                bench.Render(pointTexture.Value(), &pointHigh, image(AnisotropyPointHigh)) &&
                bench.Render(pointTexture.Value(), &linearHigh, image(AnisotropyPointLinear));
            run.Check(pointDrawn, "the AnisotropicPoint floor draws");
            device.Retire(pointTexture.Value());
        } else {
            PrintAnisotropyError(device);
        }
    } else {
        run.Check(false, "the AnisotropicPoint floor data is allocated");
    }

    // (f) 기록이 열린 동안에는 바꾸지 못한다.
    auto recording = device.BeginOffscreen(bench.target, {});
    run.Check(recording.IsOk(), "a recording opens for the Busy check");
    if (recording) {
        auto refused = device.SetDefaultMaxAnisotropy(AnisotropyLow);
        run.Check(!refused && refused.Error() == ErrorCode::Busy,
                  "SetDefaultMaxAnisotropy while recording is Busy");
        run.Check(device.DefaultMaxAnisotropy() == high,
                  "a refused SetDefaultMaxAnisotropy keeps the default");
        run.Check(device.EndFrame().IsOk(), "the Busy check recording ends");
    }

    // (c) 다시 1.
    run.Check(device.SetDefaultMaxAnisotropy(AnisotropyLow).IsOk(), "the default returns to 1");
    run.Check(bench.Render(texture.Value(), nullptr, image(AnisotropyEnd)),
              "the floor draws again with default 1");

    const uint32 differences =
        CountAnisotropyDifferences(image(AnisotropyStart).Data(), image(AnisotropyWide).Data());
    char what[160];
    snprintf(what, sizeof(what), "default 1 and 16 differ in at least %u pixels (%u)",
             AnisotropyDifferentPixels, differences);
    run.Check(differences >= AnisotropyDifferentPixels, what);
    run.Check(
        SameAnisotropyImage(image(AnisotropyWide).Data(), image(AnisotropyExplicitHigh).Data()),
        "default 16 matches an explicit 16 sampler byte for byte");
    run.Check(
        SameAnisotropyImage(image(AnisotropyStart).Data(), image(AnisotropyExplicitLow).Data()),
        "default 1 matches an explicit 1 sampler byte for byte");
    run.Check(SameAnisotropyImage(image(AnisotropyEnd).Data(), image(AnisotropyStart).Data()),
              "default 1 after 16 matches the first default 1 byte for byte");
    run.Check(
        SameAnisotropyImage(image(AnisotropyZeroDesc).Data(), image(AnisotropyExplicitHigh).Data()),
        "a maxAnisotropy 0 SetSampler value matches an explicit 16 sampler");
    // 기본 1에서 만든 SetSampler 캐시 칸이 기본 16으로 다시 풀린다(OpenGL ES는 그 칸의 샘플러
    // 객체 배율을 다시 준다).
    run.Check(SameAnisotropyImage(image(AnisotropyZeroDescLow).Data(),
                                  image(AnisotropyExplicitLow).Data()),
              "a maxAnisotropy 0 SetSampler value matches an explicit 1 sampler at default 1");
    uint32 pointDifferences = 0;
    if (pointDrawn) {
        run.Check(SameAnisotropyImage(image(AnisotropyPointZero).Data(),
                                      image(AnisotropyPointHigh).Data()),
                  "an AnisotropicPoint 0 sampler matches an explicit 16 sampler at default 16");
        pointDifferences = CountAnisotropyDifferences(image(AnisotropyPointHigh).Data(),
                                                      image(AnisotropyPointLinear).Data());
        const bool pointFilter = device.Caps().features.anisotropicPointFilter;
        if (pointFilter && device.Info().backend == Backend::D3D12) {
            snprintf(what, sizeof(what),
                     "AnisotropicPoint and AnisotropicLinear differ in at least %u pixels (%u)",
                     AnisotropyDifferentPixels, pointDifferences);
            run.Check(pointDifferences >= AnisotropyDifferentPixels, what);
        } else if (!pointFilter) {
            run.Check(SameAnisotropyImage(image(AnisotropyPointHigh).Data(),
                                          image(AnisotropyPointLinear).Data()),
                      "AnisotropicPoint draws as AnisotropicLinear without the nearest-mip filter");
        }
    }

    if (view) {
        const uint32 viewDifferences = CountAnisotropyDifferences(image(AnisotropyViewLow).Data(),
                                                                  image(AnisotropyViewHigh).Data());
        snprintf(what, sizeof(what),
                 "the view's default 1 and 16 differ in at least %u pixels (%u)",
                 AnisotropyDifferentPixels, viewDifferences);
        run.Check(viewDifferences >= AnisotropyDifferentPixels, what);
        run.Check(
            SameAnisotropyImage(image(AnisotropyViewLow).Data(), image(AnisotropyStart).Data()) &&
                SameAnisotropyImage(image(AnisotropyViewHigh).Data(), image(AnisotropyWide).Data()),
            "the view draws the same as its texture at defaults 1 and 16");
        device.Retire(view.Value());
    }

    device.Retire(texture.Value());
    bench.Release();
    run.Check(device.SetDefaultMaxAnisotropy(previous).IsOk() &&
                  device.DefaultMaxAnisotropy() == previous,
              "the previous default max anisotropy is restored");
    auto flushed = device.WaitIdle();
    run.Check(flushed.IsOk(), "WaitIdle after anisotropy checks");
    printf("  %s anisotropy: limit %u, default 1 vs %u differ in %u pixels, point vs linear %u "
           "(nearest-mip filter %s), %u failure%s\n",
           name, limit, high, differences, pointDifferences,
           device.Caps().features.anisotropicPointFilter ? "yes" : "no", run.failures,
           run.failures == 1 ? "" : "s");
    return run.failures;
}

} // namespace sandbox
