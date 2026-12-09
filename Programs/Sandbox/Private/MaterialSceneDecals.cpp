#include "MaterialSceneDecals.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/DecalRendering.h>
#include <stdio.h>

// 머티리얼 장면 self-test의 decal 몫이다(Docs/Design/Renderer 30.5절 RS7d2b).
namespace sandbox {

namespace {

// 시험 머티리얼 원본 값이다(TestContent Sources/Materials M_Decal*.rmaterial).
constexpr float BaseColorDecalColor[3] = {0.9f, 0.1f, 0.1f};
constexpr float BaseColorDecalOpacity = 0.75f;
constexpr double NormalDecalTangentNormal[3] = {0.6, 0.0, 0.8};
// roughness만 이었으므로 묶음의 metallic·specular는 고전 preset 기본값(0·0.5)이다.
constexpr float NormalDecalSurface[3] = {0.0f, 0.5f, 0.9f};
constexpr float EmissiveDecalColor[3] = {2.0f, 1.0f, 0.5f};

// decal 상자 반 크기(cm — 투영 축 X 두께, Y·Z 넓이)와 벽 위치다.
constexpr double DecalHalfDepth = 30.0;
constexpr double DecalHalfSize = 60.0;
// 장면 E 벽은 world x 600 cm다(self-test Place가 카메라 x 100 cm에 벽 거리 500 cm를 더한다).
constexpr double WallX = 600.0;

// 상자 경계 근처(decal local |x| ≈ 1)는 GPU float와 CPU double 판정이 갈릴 수 있어 뺀다.
constexpr double DecalBoundaryMargin = 1.0e-3;
// 허용 오차: sRGB·8비트 대상 2 LSB, 10비트 법선 2 LSB, 장면 색은 half 상대 오차.
constexpr int ByteTolerance = 2;
constexpr int TenBitTolerance = 2;
constexpr float ColorRelativeTolerance = 4.0e-3f;
constexpr float ColorAbsoluteTolerance = 1.0e-4f;
// 대조 픽셀 하한(decal마다, 수신 끔 cube)이다.
constexpr rocks::uint32 MinDecalPixels = 200;
constexpr rocks::uint32 MinReceiveOffPixels = 20;

rocks::Mat4d DecalBox(double y, double z) noexcept {
    return rocks::Mat4d::FromRows(
        rocks::Vec4d(DecalHalfDepth, 0.0, 0.0, 0.0), rocks::Vec4d(0.0, DecalHalfSize, 0.0, 0.0),
        rocks::Vec4d(0.0, 0.0, DecalHalfSize, 0.0), rocks::Vec4d(WallX, y, z, 1.0));
}

const DecalTestSpec Specs[] = {{DecalTestKind::BaseColor, DecalBox(130.0, 100.0)},
                               {DecalTestKind::NormalRoughness, DecalBox(-140.0, 110.0)},
                               {DecalTestKind::Emissive, DecalBox(130.0, -120.0)}};

float HalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    const rocks::uint16 bits =
        static_cast<rocks::uint16>(bytes[index * 2] | (bytes[index * 2 + 1] << 8));
    return rocks::Float16::FromBits(bits).ToFloat();
}

rocks::uint32 U32At(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint32 value = 0;
    rocks::platform::MemoryCopy(&value, bytes.Data() + index * 4, sizeof(value));
    return value;
}

float FloatAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    float value = 0.0f;
    rocks::platform::MemoryCopy(&value, bytes.Data() + index * 4, sizeof(value));
    return value;
}

float SrgbToLinear(float encoded) noexcept {
    return encoded <= 0.04045f
               ? encoded / 12.92f
               : rocks::platform::PlatformMath::Pow((encoded + 0.055f) / 1.055f, 2.4f);
}

float LinearToSrgb(float linear) noexcept {
    return linear <= 0.0031308f
               ? linear * 12.92f
               : 1.055f * rocks::platform::PlatformMath::Pow(linear, 1.0f / 2.4f) - 0.055f;
}

int Quantize(float value, float scale) noexcept {
    const float clamped = rocks::math::Clamp(value, 0.0f, 1.0f);
    return static_cast<int>(clamped * scale + 0.5f);
}

int Distance(int left, int right) noexcept {
    return left > right ? left - right : right - left;
}

// 픽셀의 decal 판정이다.
enum class Coverage : rocks::uint8 {
    Outside,
    Inside,
    Uncertain
};

Coverage CoverageOf(const rocks::Vec3d& local) noexcept {
    const double extent =
        rocks::math::Max(rocks::math::Abs(local.x),
                         rocks::math::Max(rocks::math::Abs(local.y), rocks::math::Abs(local.z)));
    if (extent > 1.0 + DecalBoundaryMargin) {
        return Coverage::Outside;
    }

    return extent < 1.0 - DecalBoundaryMargin ? Coverage::Inside : Coverage::Uncertain;
}

} // namespace

bool ExportDecalFrame(rocks::render::RenderGraph& graph,
                      const rocks::render::RendererSceneOutput& output,
                      rocks::render::RenderHandle (&exported)[DecalExportCount]) noexcept {
    const rocks::render::GraphTexture textures[DecalExportCount] = {
        output.sceneColor, output.depth, output.gbufferA, output.gbufferB, output.gbufferC};
    for (rocks::uint32 index = 0; index < DecalExportCount; ++index) {
        auto handle = graph.ExportTexture(textures[index]);
        if (!handle) {
            return false;
        }

        exported[index] = handle.Value();
    }

    return true;
}

void ReadDecalFrame(rocks::graphics::Device& device, rocks::render::RenderHandleTable& handles,
                    const rocks::render::RendererGpu& gpu,
                    const rocks::render::RenderHandle (&exported)[DecalExportCount],
                    DecalFrameReadback& out) noexcept {
    const rocks::usize pixels =
        static_cast<rocks::usize>(out.view.bufferSize.x) * out.view.bufferSize.y;
    // float 깊이 plane 해석은 D32FloatS8Uint 전제다.
    out.present = gpu.SceneDepthFormat() == rocks::graphics::PixelFormat::D32FloatS8Uint;
    if (!out.present) {
        printf("    decal readback needs D32FloatS8Uint scene depth\n");
        return;
    }

    struct Read {
        rocks::Array<rocks::uint8>* bytes;
        rocks::usize size;
        rocks::uint32 plane;
        rocks::uint32 export_;
    };
    const Read reads[] = {{&out.color, pixels * 4 * sizeof(rocks::uint16), 0, 0},
                          {&out.depth, pixels * sizeof(float), 0, 1},
                          {&out.stencil, pixels, 1, 1},
                          {&out.gbufferA, pixels * 4, 0, 2},
                          {&out.gbufferB, pixels * 4, 0, 3},
                          {&out.gbufferC, pixels * 4, 0, 4}};
    for (const Read& read : reads) {
        auto texture = handles.Texture(exported[read.export_]);
        out.present = out.present && texture && read.bytes->TryResize(read.size) &&
                      device.ReadTexture(texture.Value(), 0, read.plane, read.bytes->View()).IsOk();
    }

    if (!out.present) {
        printf("    decal frame readback failed\n");
    }
}

rocks::Span<const DecalTestSpec> DecalTestSpecs() noexcept {
    return rocks::Span<const DecalTestSpec>(Specs);
}

rocks::Mat4d DecalReceiveOffCube() noexcept {
    // 첫 decal 상자(y 130, z 100) 안, 벽(x 600) 앞 x 585(반 크기 10 cm — cube mesh 한 변 100 cm ×
    // 0.2).
    constexpr double Scale = 0.2;
    return rocks::Mat4d::FromRows(
        rocks::Vec4d(Scale, 0.0, 0.0, 0.0), rocks::Vec4d(0.0, Scale, 0.0, 0.0),
        rocks::Vec4d(0.0, 0.0, Scale, 0.0), rocks::Vec4d(WallX - 15.0, 130.0, 100.0, 1.0));
}

void CheckDecalFrames(const char* label, const DecalFrameReadback& baseline,
                      const DecalFrameReadback& decals, rocks::Allocator& allocator,
                      DecalCheck check) noexcept {
    (void)allocator;
    check(baseline.present && decals.present, "the decal frames are read back");
    if (!baseline.present || !decals.present) {
        return;
    }

    const rocks::render::RenderView& view = decals.view;
    constexpr rocks::uint32 SpecCount = sizeof(Specs) / sizeof(Specs[0]);
    rocks::render::DecalTransforms transforms[SpecCount];
    for (rocks::uint32 index = 0; index < SpecCount; ++index) {
        auto computed = rocks::render::ComputeDecalTransforms(Specs[index].decalToWorld, view);
        check(computed.IsOk(), "the decal test transforms are invertible");
        if (!computed) {
            return;
        }

        transforms[index] = computed.Value();
    }

    const rocks::Vec3d tangent(NormalDecalTangentNormal[0], NormalDecalTangentNormal[1],
                               NormalDecalTangentNormal[2]);
    const rocks::Vec3d decalNormal = rocks::render::TransformDecalNormal(
        tangent, transforms[1].invScale, transforms[1].decalToTranslatedWorld);
    const float encodedNormal[3] = {static_cast<float>(decalNormal.x) * 0.5f + 0.5f,
                                    static_cast<float>(decalNormal.y) * 0.5f + 0.5f,
                                    static_cast<float>(decalNormal.z) * 0.5f + 0.5f};
    const rocks::uint32 width = static_cast<rocks::uint32>(view.bufferSize.x);
    rocks::uint32 unchangedMismatches = 0;
    rocks::uint32 kindPixels[SpecCount] = {};
    rocks::uint32 kindMismatches[SpecCount] = {};
    rocks::uint32 receiveOff = 0;
    rocks::uint32 uncertain = 0;
    // 진단: 깊이가 있는 픽셀, 수신 bit 픽셀, decal 상자 안 픽셀(수신 무관), 두 프레임 GBuffer C가
    // 다른 픽셀이다(실패 때 출력).
    rocks::uint32 covered = 0;
    rocks::uint32 receiving = 0;
    rocks::uint32 insideAny[SpecCount] = {};
    rocks::uint32 changedC = 0;
    // emissive 픽셀의 pre-exposure 추정(장면 색 차이 ÷ emissive × opacity)이다.
    float exposureReference = -1.0f;
    for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
        for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x; ++x) {
            const rocks::usize pixel =
                static_cast<rocks::usize>(y) * width + static_cast<rocks::usize>(x);
            const float deviceZ = FloatAt(decals.depth, pixel);
            const bool receives =
                (decals.stencil[pixel] & rocks::render::RendererStencilReceiveDecal) != 0;
            rocks::uint32 inside = SpecCount;
            bool skip = false;
            for (rocks::uint32 index = 0; deviceZ > 0.0f && index < SpecCount; ++index) {
                const rocks::Vec3d local = rocks::render::SvPositionToDecalLocal(
                    transforms[index].svPositionToDecal, x + 0.5, y + 0.5, deviceZ);
                const Coverage coverage = CoverageOf(local);
                skip = skip || coverage == Coverage::Uncertain;
                inside = coverage == Coverage::Inside ? index : inside;
            }

            if (skip) {
                ++uncertain;
                continue;
            }

            covered += deviceZ > 0.0f ? 1u : 0u;
            receiving += receives ? 1u : 0u;
            if (inside < SpecCount) {
                ++insideAny[inside];
            }

            changedC += rocks::platform::MemoryCompare(baseline.gbufferC.Data() + pixel * 4,
                                                       decals.gbufferC.Data() + pixel * 4, 4) != 0
                            ? 1u
                            : 0u;
            if (inside < SpecCount && !receives) {
                ++receiveOff;
            }

            const bool decalled = inside < SpecCount && receives;
            const DecalTestKind kind = decalled ? Specs[inside].kind : DecalTestKind::BaseColor;
            const auto same = [&](const rocks::Array<rocks::uint8>& before,
                                  const rocks::Array<rocks::uint8>& after, rocks::usize offset,
                                  rocks::usize bytes) noexcept {
                return rocks::platform::MemoryCompare(before.Data() + offset, after.Data() + offset,
                                                      bytes) == 0;
            };
            const bool sameA = same(baseline.gbufferA, decals.gbufferA, pixel * 4, 4);
            const bool sameB = same(baseline.gbufferB, decals.gbufferB, pixel * 4, 4);
            const bool sameC = same(baseline.gbufferC, decals.gbufferC, pixel * 4, 4);
            const bool sameColor = same(baseline.color, decals.color, pixel * 8, 8);
            if (!decalled) {
                unchangedMismatches += sameA && sameB && sameC && sameColor ? 0u : 1u;
                continue;
            }

            ++kindPixels[inside];
            const rocks::Vec3d local = rocks::render::SvPositionToDecalLocal(
                transforms[inside].svPositionToDecal, x + 0.5, y + 0.5, deviceZ);
            const float fading = rocks::render::ComputeDecalPixel(local, 1.0f).fading;
            bool ok = true;
            if (kind == DecalTestKind::BaseColor) {
                // NoNormal 모드: C rgb = lerp(dst, src, α)(sRGB 대상 — 블렌드는 선형), C a·A·B
                // 그대로.
                const float alpha = BaseColorDecalOpacity * fading;
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    const float dst = SrgbToLinear(baseline.gbufferC[pixel * 4 + channel] / 255.0f);
                    const float blended =
                        dst * (1.0f - alpha) + BaseColorDecalColor[channel] * alpha;
                    const int expected = Quantize(LinearToSrgb(blended), 255.0f);
                    ok = ok &&
                         Distance(expected, decals.gbufferC[pixel * 4 + channel]) <= ByteTolerance;
                }

                ok = ok && sameA && sameB &&
                     baseline.gbufferC[pixel * 4 + 3] == decals.gbufferC[pixel * 4 + 3];
            } else if (kind == DecalTestKind::NormalRoughness) {
                // GBuffer 모드: A rgb(10비트) = lerp(dst, n × 0.5 + 0.5, α), B rgb = lerp(dst,
                // (metallic, specular, roughness), α), 알파·C 그대로.
                const float alpha = fading;
                const rocks::uint32 before = U32At(baseline.gbufferA, pixel);
                const rocks::uint32 after = U32At(decals.gbufferA, pixel);
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    const float dst =
                        static_cast<float>((before >> (channel * 10)) & 0x3FFu) / 1023.0f;
                    const int expected =
                        Quantize(dst * (1.0f - alpha) + encodedNormal[channel] * alpha, 1023.0f);
                    ok = ok && Distance(expected, static_cast<int>((after >> (channel * 10)) &
                                                                   0x3FFu)) <= TenBitTolerance;
                    const float dstB = baseline.gbufferB[pixel * 4 + channel] / 255.0f;
                    const int expectedB = Quantize(
                        dstB * (1.0f - alpha) + NormalDecalSurface[channel] * alpha, 255.0f);
                    ok = ok &&
                         Distance(expectedB, decals.gbufferB[pixel * 4 + channel]) <= ByteTolerance;
                }

                ok = ok && (before >> 30) == (after >> 30) &&
                     baseline.gbufferB[pixel * 4 + 3] == decals.gbufferB[pixel * 4 + 3] && sameC;
            } else {
                // emissive: GBuffer 그대로, 장면 색 차이 = emissive × pre-exposure × α(조명은
                // 같다).
                ok = sameA && sameB && sameC;
                for (rocks::uint32 channel = 0; channel < 3 && ok; ++channel) {
                    const float before = HalfAt(baseline.color, pixel * 4 + channel);
                    const float after = HalfAt(decals.color, pixel * 4 + channel);
                    const float added = EmissiveDecalColor[channel] * fading;
                    if (exposureReference < 0.0f && fading >= 1.0f && channel == 0) {
                        exposureReference = (after - before) / added;
                    }

                    const float expected = before + added * exposureReference;
                    const float tolerance =
                        ColorRelativeTolerance * rocks::math::Max(rocks::math::Abs(after), 1.0f) +
                        ColorAbsoluteTolerance;
                    ok =
                        exposureReference > 0.0f && rocks::math::Abs(after - expected) <= tolerance;
                }
            }

            kindMismatches[inside] += ok ? 0u : 1u;
        }
    }

    const char* const names[SpecCount] = {"base color", "normal and roughness", "emissive"};
    for (rocks::uint32 index = 0; index < SpecCount; ++index) {
        if (kindMismatches[index] != 0 || kindPixels[index] < MinDecalPixels) {
            printf("    %s %s decal: %u of %u pixels differ from the CPU blend\n", label,
                   names[index], kindMismatches[index], kindPixels[index]);
        }
    }

    if (kindPixels[0] < MinDecalPixels || kindPixels[1] < MinDecalPixels ||
        kindPixels[2] < MinDecalPixels) {
        printf("    %s decal coverage: %u covered, %u receiving, inside %u/%u/%u, %u GBuffer C "
               "changed\n",
               label, covered, receiving, insideAny[0], insideAny[1], insideAny[2], changedC);
    }

    if (unchangedMismatches != 0 || receiveOff < MinReceiveOffPixels) {
        printf("    %s decal frame: %u pixels outside decals changed, %u receive-off pixels, %u "
               "uncertain\n",
               label, unchangedMismatches, receiveOff, uncertain);
    }

    check(kindPixels[0] >= MinDecalPixels && kindMismatches[0] == 0,
          "a base color decal blends GBuffer C like the CPU reference");
    check(kindPixels[1] >= MinDecalPixels && kindMismatches[1] == 0,
          "a normal and roughness decal blends GBuffer A and B like the CPU reference");
    check(kindPixels[2] >= MinDecalPixels && kindMismatches[2] == 0 && exposureReference > 0.0f,
          "an emissive decal adds its emissive to the scene color before lighting");
    check(unchangedMismatches == 0,
          "pixels outside decals and on receive-off instances are bit-identical to the baseline");
    check(receiveOff >= MinReceiveOffPixels,
          "the receive-off instance covers pixels inside a decal box");
}

} // namespace sandbox
