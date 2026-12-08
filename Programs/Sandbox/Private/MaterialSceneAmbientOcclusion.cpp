#include "MaterialSceneAmbientOcclusion.h"
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Platform/Memory.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

namespace sandbox {

namespace {

// 대조 허용 오차다: setup(half 저장)은 절대 + 상대, step·final(RGBA8Unorm)은 byte 단위다.
constexpr float SetupAbsoluteTolerance = 2.0e-3f;
constexpr float SetupRelativeTolerance = 1.0f / 1024.0f;
constexpr float PassByteTolerance = 2.0f;
// min(GBuffer AO, 화면 AO)가 GBuffer AO인 머티리얼 AO 픽셀의 하한이다(30.4절 개정 121).
constexpr rocks::uint32 MinMaterialOccludedPixels = 32;
// 비공허 하한이다: final 사각형에서 가려진(AO < 0.95) 픽셀과 AO로 어두워진 장면 색 픽셀 수.
constexpr float OccludedThreshold = 0.95f;
constexpr rocks::uint32 MinOccludedPixels = 64;
constexpr rocks::uint32 MinDarkenedPixels = 32;
// 어두워짐 판정(채널 하나라도 기준의 99% 미만)과 밝아지지 않음 허용(half 반올림)이다.
constexpr float DarkenedFraction = 0.99f;
constexpr float BrighterTolerance = 1.0f / 1024.0f;
// RGB10A2Unorm 채널 최댓값이다.
constexpr float TenBitMax = 1023.0f;
constexpr float TwoBitMax = 3.0f;
constexpr rocks::uint32 MaxHzbMips = 16;

float HalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    const rocks::uint16 bits =
        static_cast<rocks::uint16>(bytes[index * 2] | (bytes[index * 2 + 1] << 8));
    return rocks::Float16::FromBits(bits).ToFloat();
}

// RGBA16Float readback을 float 4채널로 펼친다.
bool UnpackHalves(const rocks::Array<rocks::uint8>& bytes, rocks::Array<float>& out) noexcept {
    const rocks::usize count = bytes.Size() / 2;
    if (!out.TryResize(count)) {
        return false;
    }

    for (rocks::usize index = 0; index < count; ++index) {
        out[index] = HalfAt(bytes, index);
    }

    return true;
}

// RGBA8Unorm readback의 R을 float로 펼친다.
bool UnpackRed(const rocks::Array<rocks::uint8>& bytes, rocks::Array<float>& out) noexcept {
    const rocks::usize count = bytes.Size() / 4;
    if (!out.TryResize(count)) {
        return false;
    }

    for (rocks::usize index = 0; index < count; ++index) {
        out[index] = static_cast<float>(bytes[index * 4]) / 255.0f;
    }

    return true;
}

// 단계 대조 결과다(첫 어긋남은 진단 출력용).
struct StageResult {
    rocks::uint32 compared = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 uncertain = 0;
    rocks::int32 firstX = -1;
    rocks::int32 firstY = -1;
    float firstExpected = 0.0f;
    float firstActual = 0.0f;
};

void Report(const char* label, const char* stage, const StageResult& result) noexcept {
    if (result.mismatches != 0) {
        printf("    %s AO %s: %u of %u texels differ (%u uncertain skipped), first (%d, %d) "
               "expected %.6f actual %.6f\n",
               label, stage, result.mismatches, result.compared, result.uncertain, result.firstX,
               result.firstY, static_cast<double>(result.firstExpected),
               static_cast<double>(result.firstActual));
    }
}

void Note(StageResult& result, rocks::int32 x, rocks::int32 y, float expected,
          float actual) noexcept {
    if (result.mismatches++ == 0) {
        result.firstX = x;
        result.firstY = y;
        result.firstExpected = expected;
        result.firstActual = actual;
    }
}

// setup 대조(CPU float ↔ GPU half)다.
StageResult CompareSetup(const rocks::render::AmbientOcclusionViewport& viewport,
                         rocks::Span<const rocks::Vec4> expected,
                         rocks::Span<const rocks::uint8> uncertain,
                         const rocks::Array<float>& actual) noexcept {
    StageResult result;
    for (rocks::int32 y = viewport.rectMin.y; y < viewport.rectMax.y; ++y) {
        for (rocks::int32 x = viewport.rectMin.x; x < viewport.rectMax.x; ++x) {
            const rocks::usize index =
                static_cast<rocks::usize>(y) * static_cast<rocks::usize>(viewport.extent.x) +
                static_cast<rocks::usize>(x);
            if (uncertain[index] != 0) {
                ++result.uncertain;
                continue;
            }

            ++result.compared;
            const float values[4] = {expected[index].x, expected[index].y, expected[index].z,
                                     expected[index].w};
            for (rocks::uint32 channel = 0; channel < 4; ++channel) {
                const float gpu = actual[index * 4 + channel];
                // 하늘 깊이도 셰이더가 half 최대 유한값으로 잘라 같은 식으로 비교한다(개정 121).
                const float tolerance = SetupAbsoluteTolerance +
                                        SetupRelativeTolerance * rocks::math::Abs(values[channel]);
                if (!(rocks::math::Abs(gpu - values[channel]) <= tolerance)) {
                    Note(result, x, y, values[channel], gpu);
                    break;
                }
            }
        }
    }

    return result;
}

// step·final 대조(CPU float ↔ GPU RGBA8 R)다.
StageResult ComparePass(const rocks::render::AmbientOcclusionViewport& viewport,
                        rocks::Span<const float> expected,
                        rocks::Span<const rocks::uint8> uncertain,
                        const rocks::Array<float>& actual) noexcept {
    StageResult result;
    for (rocks::int32 y = viewport.rectMin.y; y < viewport.rectMax.y; ++y) {
        for (rocks::int32 x = viewport.rectMin.x; x < viewport.rectMax.x; ++x) {
            const rocks::usize index =
                static_cast<rocks::usize>(y) * static_cast<rocks::usize>(viewport.extent.x) +
                static_cast<rocks::usize>(x);
            if (uncertain[index] != 0) {
                ++result.uncertain;
                continue;
            }

            ++result.compared;
            if (!(rocks::math::Abs(actual[index] - expected[index]) * 255.0f <=
                  PassByteTolerance)) {
                Note(result, x, y, expected[index], actual[index]);
            }
        }
    }

    return result;
}

rocks::usize TexelCount(rocks::IntVec2 extent) noexcept {
    return static_cast<rocks::usize>(extent.x) * static_cast<rocks::usize>(extent.y);
}

} // namespace

bool ReadAmbientOcclusionHzb(rocks::graphics::Device& device,
                             rocks::graphics::TextureHandle texture,
                             rocks::graphics::PixelFormat format, rocks::IntVec2 size,
                             rocks::Array<float>& out) noexcept {
    const bool half = format == rocks::graphics::PixelFormat::R16Float;
    if (!half && format != rocks::graphics::PixelFormat::R32Float) {
        return false;
    }

    const rocks::uint32 mips = rocks::render::HzbMipCountFor(size);
    rocks::Array<rocks::uint8> bytes(out.GetAllocator());
    out.Clear();
    for (rocks::uint32 mip = 0; mip < mips; ++mip) {
        const rocks::uint32 width =
            rocks::graphics::MipExtent(static_cast<rocks::uint32>(size.x), mip);
        const rocks::uint32 height =
            rocks::graphics::MipExtent(static_cast<rocks::uint32>(size.y), mip);
        const rocks::usize texels = static_cast<rocks::usize>(width) * height;
        const rocks::usize base = out.Size();
        if (!bytes.TryResize(texels * (half ? sizeof(rocks::uint16) : sizeof(float))) ||
            !out.TryResize(base + texels) ||
            !device.ReadTexture(texture, mip, 0, bytes.View()).IsOk()) {
            return false;
        }

        for (rocks::usize texel = 0; texel < texels; ++texel) {
            if (half) {
                out[base + texel] = HalfAt(bytes, texel);
            } else {
                rocks::platform::MemoryCopy(&out[base + texel],
                                            bytes.Data() + texel * sizeof(float), sizeof(float));
            }
        }
    }

    return true;
}

void CheckAmbientOcclusionFrame(const char* label, const AmbientOcclusionFrameReadback& frame,
                                const rocks::Array<rocks::uint8>& baselineColor,
                                bool materialOcclusion, rocks::Allocator& allocator,
                                AmbientOcclusionCheck check) noexcept {
    using namespace rocks;
    check(frame.present, "the ambient occlusion frame reads back its stages and scene color");
    if (!frame.present) {
        return;
    }

    const render::AmbientOcclusionPlan& plan = frame.plan;
    const render::RenderView& view = frame.view;
    const IntVec2 sceneExtent = plan.scene.extent;
    const usize scenePixels = TexelCount(sceneExtent);
    const int32 levels = plan.config.levels;
    bool sized = frame.depth.Size() == scenePixels * sizeof(float) &&
                 frame.gbufferA.Size() == scenePixels * sizeof(uint32) &&
                 frame.gbufferC.Size() == scenePixels * 4 &&
                 frame.color.Size() == scenePixels * 4 * sizeof(uint16) &&
                 baselineColor.Size() == frame.color.Size() &&
                 frame.screen.Size() == scenePixels * 4;
    for (int32 level = 0; level < 2; ++level) {
        const bool used = levels >= level + 2;
        const usize texels = used ? TexelCount(plan.setup[level].extent) : 0;
        sized = sized && frame.setup[level].Size() == texels * 4 * sizeof(uint16) &&
                frame.step[level].Size() == texels * 4;
    }

    check(sized, "the ambient occlusion readbacks have the planned extents");
    if (!sized) {
        return;
    }

    // CPU 참조 입력(GPU가 읽은 값 그대로)이다.
    Array<float> depth(allocator);
    Array<float> gbuffer(allocator);
    Array<float> random(allocator);
    uint8 randomBytes[render::AmbientOcclusionRandomSize * render::AmbientOcclusionRandomSize * 2] =
        {};
    bool built = depth.TryResize(scenePixels) && gbuffer.TryResize(scenePixels * 4) &&
                 random.TryResize(sizeof(randomBytes)) &&
                 render::FillAmbientOcclusionRandomTexture(Span<uint8>(randomBytes));
    if (built) {
        platform::MemoryCopy(depth.Data(), frame.depth.Data(), scenePixels * sizeof(float));
        for (usize pixel = 0; pixel < scenePixels; ++pixel) {
            uint32 packed = 0;
            platform::MemoryCopy(&packed, frame.gbufferA.Data() + pixel * sizeof(uint32),
                                 sizeof(uint32));
            gbuffer[pixel * 4 + 0] = static_cast<float>(packed & 1023u) / TenBitMax;
            gbuffer[pixel * 4 + 1] = static_cast<float>((packed >> 10) & 1023u) / TenBitMax;
            gbuffer[pixel * 4 + 2] = static_cast<float>((packed >> 20) & 1023u) / TenBitMax;
            gbuffer[pixel * 4 + 3] = static_cast<float>(packed >> 30) / TwoBitMax;
        }

        for (usize index = 0; index < sizeof(randomBytes); ++index) {
            random[index] = static_cast<float>(randomBytes[index]) / 255.0f;
        }
    }

    render::AmbientOcclusionImage hzbImages[MaxHzbMips];
    const uint32 hzbMips = render::HzbMipCountFor(frame.hzbSize);
    usize hzbOffset = 0;
    for (uint32 mip = 0; mip < hzbMips && mip < MaxHzbMips; ++mip) {
        const IntVec2 size(
            static_cast<int32>(graphics::MipExtent(static_cast<uint32>(frame.hzbSize.x), mip)),
            static_cast<int32>(graphics::MipExtent(static_cast<uint32>(frame.hzbSize.y), mip)));
        hzbImages[mip] = {frame.hzb.Data() + hzbOffset, size, 1};
        hzbOffset += TexelCount(size);
    }

    built = built && hzbMips <= MaxHzbMips && hzbOffset == frame.hzb.Size();
    check(built, "the ambient occlusion CPU reference inputs are built");
    if (!built) {
        return;
    }

    render::AmbientOcclusionReferenceInputs inputs;
    inputs.sceneDepth = {depth.Data(), sceneExtent, 1};
    inputs.gbufferA = {gbuffer.Data(), sceneExtent, 4};
    inputs.hzb = Span<const render::AmbientOcclusionImage>(hzbImages, hzbMips);
    inputs.random = {
        random.Data(),
        IntVec2(render::AmbientOcclusionRandomSize, render::AmbientOcclusionRandomSize), 2};
    inputs.invDeviceZToWorldZ = render::ComputeInvDeviceZToWorldZTransform(view.viewToClip);
    for (int32 row = 0; row < 3; ++row) {
        for (int32 column = 0; column < 3; ++column) {
            inputs.translatedWorldToView[row][column] =
                static_cast<float>(view.translatedWorldToView.At(row, column));
        }
    }

    render::AmbientOcclusionViewInputs viewInputs;
    viewInputs.viewRectMin = view.viewRectMin;
    viewInputs.renderSize = view.renderSize;
    viewInputs.unscaledSize = view.outputSize;
    viewInputs.invTanHalfFov = view.invTanHalfFov[0];
    viewInputs.temporalSampleIndex = view.temporalAA ? view.temporalSampleIndex : 0u;
    viewInputs.viewToClip = view.viewToClip;
    viewInputs.hzbSize = frame.hzbSize;
    const uint32 quality = plan.config.shaderQuality;

    // GPU 단계 결과(다음 단계 입력)다.
    Array<float> gpuSetup[2] = {Array<float>(allocator), Array<float>(allocator)};
    Array<float> gpuStep[2] = {Array<float>(allocator), Array<float>(allocator)};
    Array<float> gpuScreen(allocator);
    bool unpacked = UnpackRed(frame.screen, gpuScreen);
    for (int32 level = 0; level < 2; ++level) {
        unpacked = unpacked && UnpackHalves(frame.setup[level], gpuSetup[level]) &&
                   UnpackRed(frame.step[level], gpuStep[level]);
    }

    Array<Vec4> setupExpected(allocator);
    Array<float> passExpected(allocator);
    Array<uint8> uncertain(allocator);
    check(unpacked, "the ambient occlusion GPU stage results unpack");
    if (!unpacked) {
        return;
    }

    const auto setupImage = [&](int32 level) noexcept {
        return render::AmbientOcclusionImage{gpuSetup[level].Data(), plan.setup[level].extent, 4};
    };
    const auto stepImage = [&](int32 level) noexcept {
        return render::AmbientOcclusionImage{gpuStep[level].Data(), plan.setup[level].extent, 1};
    };
    bool allMatch = true;
    // setup: [0]은 장면 → ½, [1]은 ½ 사각형 → ¼(둘 다 장면 텍스처를 읽는다 — UE Setup2).
    for (int32 level = 0; level < 2 && levels >= level + 2; ++level) {
        const render::AmbientOcclusionViewport& output = plan.setup[level];
        const render::AmbientOcclusionViewport& input = level == 0 ? plan.scene : plan.setup[0];
        const usize texels = TexelCount(output.extent);
        const render::AmbientOcclusionSetupParameters parameters =
            render::ComputeAmbientOcclusionSetupParameters(view.post, input, output, plan.scene);
        const bool computed =
            setupExpected.TryResize(texels) && uncertain.TryResize(texels) &&
            render::ComputeAmbientOcclusionSetupReference(inputs, parameters, output.extent,
                                                          setupExpected.View(), uncertain.View());
        check(computed, "the ambient occlusion setup reference computes");
        if (!computed) {
            return;
        }

        const StageResult result =
            CompareSetup(output, setupExpected.View(), uncertain.View(), gpuSetup[level]);
        Report(label, level == 0 ? "setup 1" : "setup 2", result);
        allMatch = allMatch && result.mismatches == 0 && result.compared > texels / 2;
    }

    check(allMatch, "the ambient occlusion setup passes match the CPU reference");
    // step: 낮은 level부터(step 2는 upsample 없음, step 1은 step 2를 upsample)다.
    allMatch = true;
    for (int32 level = 1; level >= 0; --level) {
        if (levels < level + 2) {
            continue;
        }

        const render::AmbientOcclusionViewport& viewport = plan.setup[level];
        const bool upsample = level == 0 && levels >= 3;
        const usize texels = TexelCount(viewport.extent);
        const render::AmbientOcclusionPassParameters parameters =
            render::ComputeAmbientOcclusionPassParameters(
                view.post, viewInputs, quality, viewport, plan.scene,
                upsample ? &plan.setup[1] : nullptr, true, false);
        render::AmbientOcclusionPassImages images;
        images.setup = setupImage(level);
        images.normals = setupImage(level);
        if (upsample) {
            images.downsampledAo = stepImage(1);
        }

        const bool computed =
            passExpected.TryResize(texels) && uncertain.TryResize(texels) &&
            render::ComputeAmbientOcclusionPassReference(
                inputs, parameters, images, viewport.extent, passExpected.View(), uncertain.View());
        check(computed, "the ambient occlusion step reference computes");
        if (!computed) {
            return;
        }

        const StageResult result =
            ComparePass(viewport, passExpected.View(), uncertain.View(), gpuStep[level]);
        Report(label, level == 0 ? "step 1" : "step 2", result);
        allMatch = allMatch && result.mismatches == 0 && result.compared > texels / 2;
    }

    check(allMatch, "the ambient occlusion step passes match the CPU reference");
    // final(장면 사각형 — level 2·3은 step 1을 upsample, level 1은 깊이 경계 시험)이다.
    const bool upsample = levels >= 2;
    const render::AmbientOcclusionPassParameters finalParameters =
        render::ComputeAmbientOcclusionPassParameters(
            view.post, viewInputs, quality, plan.scene, plan.scene,
            upsample ? &plan.setup[0] : nullptr, false, plan.depthBounds);
    render::AmbientOcclusionPassImages finalImages;
    if (upsample) {
        finalImages.normals = setupImage(0);
        finalImages.downsampledAo = stepImage(0);
    }

    const bool computed = passExpected.TryResize(scenePixels) && uncertain.TryResize(scenePixels) &&
                          render::ComputeAmbientOcclusionPassReference(
                              inputs, finalParameters, finalImages, sceneExtent,
                              passExpected.View(), uncertain.View());
    check(computed, "the ambient occlusion final reference computes");
    if (!computed) {
        return;
    }

    const StageResult finalResult =
        ComparePass(plan.scene, passExpected.View(), uncertain.View(), gpuScreen);
    Report(label, "final", finalResult);
    check(finalResult.mismatches == 0 && finalResult.compared > scenePixels / 2,
          "the screen ambient occlusion matches the CPU reference");

    // 소비: AO 1인 픽셀은 AO를 끈 기준 색과 bit 단위로 같고, 가려진 픽셀은 밝아지지 않으며 sky
    // light를 받는 가려진 픽셀은 어두워진다(UE sky diffuse min(GBuffer AO, 화면 AO)·반사 곱, 그림자
    // 없는 광원 × 화면 AO). 머티리얼 AO 장면(광원 없음, specular 0)은 화면 AO ≥ GBuffer AO인 픽셀도
    // 같다(min).
    uint32 occluded = 0;
    uint32 darkened = 0;
    uint32 unchangedMismatches = 0;
    uint32 brighter = 0;
    uint32 materialOccluded = 0;
    for (int32 y = plan.scene.rectMin.y; y < plan.scene.rectMax.y; ++y) {
        for (int32 x = plan.scene.rectMin.x; x < plan.scene.rectMax.x; ++x) {
            const usize pixel =
                static_cast<usize>(y) * static_cast<usize>(sceneExtent.x) + static_cast<usize>(x);
            const uint8 ao = frame.screen[pixel * 4];
            const uint8 materialAo = frame.gbufferC[pixel * 4 + 3];
            const bool minHolds =
                materialOcclusion && materialAo < 255 && ao < 255 && ao >= materialAo;
            materialOccluded += minHolds ? 1u : 0u;
            if (ao == 255 || minHolds) {
                for (usize byte = 0; byte < 6; ++byte) {
                    if (frame.color[pixel * 8 + byte] != baselineColor[pixel * 8 + byte]) {
                        ++unchangedMismatches;
                        break;
                    }
                }

                continue;
            }

            occluded += static_cast<float>(ao) / 255.0f < OccludedThreshold ? 1u : 0u;
            bool darker = false;
            bool lighter = false;
            for (usize channel = 0; channel < 3; ++channel) {
                const float before = HalfAt(baselineColor, pixel * 4 + channel);
                const float after = HalfAt(frame.color, pixel * 4 + channel);
                darker = darker || after < before * DarkenedFraction;
                lighter = lighter || after > before * (1.0f + BrighterTolerance) + 1.0e-6f;
            }

            darkened += darker ? 1u : 0u;
            brighter += lighter ? 1u : 0u;
        }
    }

    const bool materialEnough = !materialOcclusion || materialOccluded >= MinMaterialOccludedPixels;
    // 머티리얼 AO 프레임은 가려진 픽셀 대부분이 min 대조로 빠지므로 가려짐 하한을 두지 않고, 남은
    // 픽셀의 어두워짐 하한만 요구한다(30.4절 개정 121).
    const bool occludedEnough = materialOcclusion || occluded >= MinOccludedPixels;
    if (unchangedMismatches != 0 || brighter != 0 || !occludedEnough ||
        darkened < MinDarkenedPixels || !materialEnough) {
        printf("    %s AO (levels %d): unoccluded changed %u, brighter %u, occluded %u, darkened "
               "%u, material occluded %u\n",
               label, levels, unchangedMismatches, brighter, occluded, darkened, materialOccluded);
    }

    check(unchangedMismatches == 0,
          "pixels without screen ambient occlusion (or with screen AO at or above the material AO) "
          "keep the scene color drawn without it");
    check(materialEnough, "the material occlusion frame has enough pixels where min(GBuffer AO, "
                          "screen AO) is the material AO");
    check(brighter == 0, "screen ambient occlusion never brightens the Deferred scene color");
    check(occludedEnough && darkened >= MinDarkenedPixels,
          "screen ambient occlusion occludes and darkens enough sky lit pixels");
}

} // namespace sandbox
