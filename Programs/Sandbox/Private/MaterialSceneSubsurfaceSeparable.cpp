#include "MaterialSceneSubsurfaceSeparable.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/RenderView.h>
#include <Renderer/SubsurfaceProfileAtlas.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <Renderer/SubsurfaceTiles.h>
#include <stdio.h>

#include "../../../Engine/Shaders/Shared/SubsurfaceSeparableLayout.h"
#include "../../../Engine/Shaders/Shared/SubsurfaceTileLayout.h"

namespace sandbox {

namespace {

// 픽셀 대조 허용(32.8.4절 — 4/255 + 3%)이다. 알파 깊이는 RGBA16Float 저장(반정밀 상대 2^-11)과 GPU
// float 깊이를 덮는 상대 허용이다.
constexpr double ColorAbsoluteTolerance = 4.0 / 255.0;
constexpr double ColorRelativeTolerance = 0.03;
constexpr double DepthRelativeTolerance = 2.0e-3;
// bilinear footprint 안 양의 깊이 폭이 이보다 크면 모호다(cm — 하드웨어 subtexel 가중 오차 1/512 ×
// 폭이 깊이 차 가중 s를 수 % 움직이지 않는 범위, 32.8.4절).
constexpr double FootprintDepthSpreadLimit = 20.0;
// 단계마다 모호하지 않게 대조한 산란 픽셀의 최소 수(32.8.4절 — 두 프레임 합, HalfRes는 픽셀이
// ¼이다)다.
constexpr rocks::uint32 MinimumComparedPixels = 200;
// 커널이 결과를 바꾼 픽셀의 판정이다(비공허 — 32.8.4절): CPU 기준의 Setup 대비 rgb 상대 변화가
// ChangedRelativeMinimum을 넘고, GPU가 그 변화를 변화의 TrackedErrorFraction보다 작은 오차로
// 따라간 픽셀이다. no-op 구현은 오차가 변화 그대로라 여기서 빠진다. 장면 I는 산란이 1픽셀
// 안이라(UE 기본 배율) 변화가 작지만, 세로 GPU·CPU 차는 반정밀 수준(최대 1e-3 — 측정)이라 0.3%
// 변화를 구별한다.
constexpr double ChangedRelativeMinimum = 3.0e-3;
constexpr double TrackedErrorFraction = 0.25;
// 그런 픽셀의 최소 수다(두 프레임 합 — 측정 약 55).
constexpr rocks::uint32 MinimumChangedPixels = 20;
// 균일 입력 판정(이웃 rgb의 중심 대비 상대 차)과 그때 출력의 허용(상대 + 반정밀 절대)이다.
constexpr double UniformInputDeviation = 1.0e-3;
constexpr double UniformOutputRelative = 2.0e-3;
constexpr double UniformOutputAbsolute = 1.0e-3;
// 처음 몇 어긋남만 출력한다.
constexpr rocks::uint32 PrintedMismatches = 4;
// 타일 종류 표지(픽셀마다)다.
constexpr rocks::uint8 PixelOutsideTiles = 0;
constexpr rocks::uint8 PixelNonPassthrough = 1;
constexpr rocks::uint8 PixelPassthrough = 2;
// 간접광(HalfRes) 프레임 profile 픽셀의 재합성 반경(PixelSizeRadius) 상한 여유다(32.8.5절
// RS9b3c): 반경이 4 − 여유 이하면 HalfRes LerpFactor가 0이라 그 프레임과 투과 프레임의 Bypass
// 대조가 그대로 맞는다. LerpFactor 0은 saturate가 문턱 근처를 가리므로 반경 자체를 본다.
constexpr double SubsurfaceSceneIRadiusMargin = 0.5;
// atlas 한 행의 texel 수다.
constexpr rocks::uint32 AtlasTexelsPerRow =
    static_cast<rocks::uint32>(rocks::render::SubsurfaceAtlasRowValues / 4);

bool DecodeHalfImage(const rocks::Array<rocks::uint8>& bytes, rocks::IntVec2 extent,
                     rocks::Array<rocks::Vec4d>& out) noexcept {
    const rocks::usize count = static_cast<rocks::usize>(extent.x) * extent.y;
    if (bytes.Size() != count * 4 * sizeof(rocks::uint16) || !out.TryResize(count)) {
        return false;
    }

    for (rocks::usize index = 0; index < count; ++index) {
        double values[4] = {};
        for (rocks::usize channel = 0; channel < 4; ++channel) {
            rocks::uint16 value = 0;
            rocks::platform::MemoryCopy(
                &value, bytes.Data() + (index * 4 + channel) * sizeof(rocks::uint16),
                sizeof(value));
            values[channel] = rocks::Float16{value}.ToFloat();
        }

        out[index] = rocks::Vec4d(values[0], values[1], values[2], values[3]);
    }

    return true;
}

bool ColorNear(const rocks::Vec4d& actual, const rocks::Vec4d& expected) noexcept {
    const double gpu[3] = {actual.x, actual.y, actual.z};
    const double cpu[3] = {expected.x, expected.y, expected.z};
    for (int channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(gpu[channel] - cpu[channel]) >
            ColorAbsoluteTolerance + ColorRelativeTolerance * rocks::math::Abs(cpu[channel])) {
            return false;
        }
    }

    return true;
}

bool DepthNear(double actual, double expected) noexcept {
    return rocks::math::Abs(actual - expected) <=
           DepthRelativeTolerance * rocks::math::Max(rocks::math::Abs(expected), 1.0);
}

bool IsZero(const rocks::Vec4d& value) noexcept {
    return value.x == 0.0 && value.y == 0.0 && value.z == 0.0 && value.w == 0.0;
}

// 한 단계의 대조 수다.
struct StageStats {
    rocks::uint32 compared = 0;
    rocks::uint32 ambiguous = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 outsideNonZero = 0;
    rocks::uint32 changed = 0;
    rocks::uint32 uniform = 0;
    rocks::uint32 uniformMismatches = 0;
    // GPU와 CPU의 rgb 차 최댓값(|차| ÷ (1e-3 + |CPU|))이다(출력 — 허용 근거).
    double maximumError = 0.0;
};

// rgb 상대 차(|a − b| ÷ (1e-3 + |b|))의 채널 최댓값이다.
double RelativeDifference(const rocks::Vec4d& actual, const rocks::Vec4d& reference) noexcept {
    const double a[3] = {actual.x, actual.y, actual.z};
    const double b[3] = {reference.x, reference.y, reference.z};
    double out = 0.0;
    for (int channel = 0; channel < 3; ++channel) {
        out = rocks::math::Max(out, rocks::math::Abs(a[channel] - b[channel]) /
                                        (1.0e-3 + rocks::math::Abs(b[channel])));
    }

    return out;
}

void PrintMismatch(const char* label, const char* frame, const char* stage, rocks::IntVec2 pos,
                   const rocks::Vec4d& gpu, const rocks::Vec4d& cpu, StageStats& stats) noexcept {
    if (stats.mismatches < PrintedMismatches) {
        printf("    %s scene I subsurface %s %s (%d, %d): GPU (%.5f, %.5f, %.5f, %.4f) CPU (%.5f, "
               "%.5f, %.5f, %.4f)\n",
               label, frame, stage, pos.x, pos.y, gpu.x, gpu.y, gpu.z, gpu.w, cpu.x, cpu.y, cpu.z,
               cpu.w);
    }

    ++stats.mismatches;
}

// 두 프레임 합이다.
struct SeparableTotals {
    rocks::uint32 horizontalCompared = 0;
    rocks::uint32 verticalCompared = 0;
    rocks::uint32 changed = 0;
    rocks::uint32 uniform = 0;
};

// 한 프레임의 입력·결과다.
struct SeparableFrame {
    explicit SeparableFrame(rocks::Allocator& allocator) noexcept
        : scene(allocator), atlas(allocator), setup(allocator), one(allocator), two(allocator),
          kinds(allocator) {
    }

    rocks::Array<rocks::render::SubsurfaceSceneTexel> scene;
    rocks::Array<rocks::Vec4d> atlas;
    rocks::Array<rocks::Vec4d> setup;
    rocks::Array<rocks::Vec4d> one;
    rocks::Array<rocks::Vec4d> two;
    rocks::Array<rocks::uint8> kinds;
    rocks::render::SubsurfaceSeparableSettings settings;
};

// 장면 texel 입력(GBuffer B shading model, D r·a 원값, 조명 뒤 장면 색, 깊이 readback)을 만든다.
bool BuildScene(const ShadingModelSceneReadback& run, const SubsurfaceTileReadback& tiles,
                const rocks::Array<rocks::uint8>& lit, SeparableFrame& frame) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
    if (run.indirectGbufferB.Size() != pixels * 4 || run.indirectGbufferD.Size() != pixels * 4 ||
        tiles.depth.Size() != pixels * sizeof(float) ||
        lit.Size() != pixels * 4 * sizeof(rocks::uint16) || !frame.scene.TryResize(pixels)) {
        return false;
    }

    const rocks::Vec4 transform =
        rocks::render::ComputeInvDeviceZToWorldZTransform(run.view.viewToClip);
    for (rocks::usize index = 0; index < pixels; ++index) {
        rocks::render::GBufferTexels texels;
        rocks::platform::MemoryCopy(&texels.a, run.indirectGbufferA.Data() + index * 4, 4);
        rocks::platform::MemoryCopy(texels.b, run.indirectGbufferB.Data() + index * 4, 4);
        rocks::platform::MemoryCopy(texels.c, run.indirectGbufferC.Data() + index * 4, 4);
        rocks::platform::MemoryCopy(texels.d, run.indirectGbufferD.Data() + index * 4, 4);
        const rocks::render::GBufferSurface stored =
            rocks::render::DecodeGBuffer(texels, {run.clearCoatBottomNormal});
        rocks::render::SubsurfaceSceneTexel& texel = frame.scene[index];
        texel.profile = stored.shadingModel ==
                        static_cast<rocks::uint32>(rocks::ShadingModel::SubsurfaceProfile);
        // GPU는 GBuffer D(RGBA8Unorm)를 해독 없이 읽는다(r = profile, a = opacity).
        texel.profileEncoded = texels.d[0] / 255.0;
        texel.opacity = texels.d[3] / 255.0;
        texel.scatterCode =
            rocks::Vec3d(texels.d[1] / 255.0, texels.d[2] / 255.0, texels.d[3] / 255.0);
        double color[4] = {};
        for (rocks::usize channel = 0; channel < 4; ++channel) {
            rocks::uint16 value = 0;
            rocks::platform::MemoryCopy(
                &value, lit.Data() + (index * 4 + channel) * sizeof(rocks::uint16), sizeof(value));
            color[channel] = rocks::Float16{value}.ToFloat();
        }

        texel.color = rocks::Vec4d(color[0], color[1], color[2], color[3]);
        float deviceZ = 0.0f;
        rocks::platform::MemoryCopy(&deviceZ, tiles.depth.Data() + index * sizeof(float),
                                    sizeof(float));
        texel.depth = rocks::render::ConvertFromDeviceZ(deviceZ, transform);
    }

    return true;
}

bool BuildAtlas(const ShadingModelSceneReadback& run, SeparableFrame& frame) noexcept {
    const rocks::usize count =
        static_cast<rocks::usize>(AtlasTexelsPerRow) * run.subsurfaceAtlasHeight;
    if (count == 0 || !frame.atlas.TryResize(count)) {
        return false;
    }

    for (rocks::uint32 row = 0; row < run.subsurfaceAtlasHeight; ++row) {
        for (rocks::uint32 column = 0; column < AtlasTexelsPerRow; ++column) {
            frame.atlas[static_cast<rocks::usize>(row) * AtlasTexelsPerRow + column] =
                SubsurfaceProfileAtlasTexel(run, row, column);
        }
    }

    return true;
}

// GPU 목록(AllNonPassthrough·Passthrough)으로 산란 픽셀의 타일 종류를 표시한다.
bool MarkTileKinds(const SubsurfaceTileReadback& tiles, SeparableFrame& frame) noexcept {
    const rocks::render::SubsurfaceViewport& viewport = frame.settings.viewport;
    const rocks::usize count = static_cast<rocks::usize>(viewport.extent.x) * viewport.extent.y;
    const rocks::usize tileCount =
        static_cast<rocks::usize>(tiles.tileDimension.x) * tiles.tileDimension.y;
    if (!frame.kinds.TryResize(count) ||
        tiles.lists.Size() != tileCount * rocks::render::SubsurfaceTileTypeCount ||
        tiles.counts.Size() != rocks::render::SubsurfaceTileTypeCount) {
        return false;
    }

    for (rocks::usize index = 0; index < count; ++index) {
        frame.kinds[index] = PixelOutsideTiles;
    }

    const rocks::uint32 kinds[2] = {rocks::render::SubsurfaceTileTypeAllNonPassthrough,
                                    rocks::render::SubsurfaceTileTypePassthrough};
    const rocks::uint8 marks[2] = {PixelNonPassthrough, PixelPassthrough};
    const rocks::int32 size = static_cast<rocks::int32>(rocks::render::SubsurfaceTileSize);
    for (rocks::uint32 kind = 0; kind < 2; ++kind) {
        for (rocks::uint32 entry = 0; entry < tiles.counts[kinds[kind]]; ++entry) {
            const rocks::uint32 packed = tiles.lists[kinds[kind] * tileCount + entry];
            const rocks::int32 tileX =
                static_cast<rocks::int32>(packed & rocks::render::SubsurfaceTileCoordMask);
            const rocks::int32 tileY =
                static_cast<rocks::int32>((packed >> rocks::render::SubsurfaceTileCoordBits) &
                                          rocks::render::SubsurfaceTileCoordMask);
            for (rocks::int32 local = 0; local < size * size; ++local) {
                const rocks::int32 x = viewport.rectMin.x + tileX * size + local % size;
                const rocks::int32 y = viewport.rectMin.y + tileY * size + local / size;
                if (x < viewport.rectMin.x + viewport.rectSize.x &&
                    y < viewport.rectMin.y + viewport.rectSize.y) {
                    frame.kinds[static_cast<rocks::usize>(y) * viewport.extent.x + x] = marks[kind];
                }
            }
        }
    }

    return true;
}

bool Ambiguous(const rocks::render::SubsurfaceSeparableTrace& trace) noexcept {
    return trace.sceneTexelBoundary || trace.footprintMaskMixed ||
           trace.footprintDepthSpread > FootprintDepthSpreadLimit;
}

// 분리형 한 단계(가로·세로)를 대조한다.
StageStats CheckSeparableStage(const char* label, const char* frameName,
                               const SeparableFrame& frame,
                               const rocks::render::SubsurfaceAtlasView& atlas,
                               bool vertical) noexcept {
    StageStats stats;
    const rocks::render::SubsurfaceViewport& viewport = frame.settings.viewport;
    const rocks::Array<rocks::Vec4d>& inputTexels = vertical ? frame.one : frame.setup;
    const rocks::Array<rocks::Vec4d>& outputTexels = vertical ? frame.two : frame.one;
    rocks::render::SubsurfaceImage input;
    input.texels = inputTexels.View();
    input.extent = viewport.extent;
    rocks::render::SubsurfaceSceneView scene;
    scene.texels = frame.scene.View();
    scene.extent = frame.settings.renderSize;
    const char* stage = vertical ? "vertical" : "horizontal";
    for (rocks::int32 y = viewport.rectMin.y; y < viewport.rectMin.y + viewport.rectSize.y; ++y) {
        for (rocks::int32 x = viewport.rectMin.x; x < viewport.rectMin.x + viewport.rectSize.x;
             ++x) {
            const rocks::usize index = static_cast<rocks::usize>(y) * viewport.extent.x + x;
            const rocks::Vec4d& gpu = outputTexels[index];
            const rocks::uint8 kind = frame.kinds[index];
            if (kind != PixelNonPassthrough) {
                // 가로 결과는 AllNonPassthrough 타일 밖에서 0이다. 세로 결과(SubpassTwo)는
                // passthrough setup이 쓴 타일이 있으므로 어느 타일에도 없는 픽셀만 0이다.
                if ((!vertical || kind == PixelOutsideTiles) && !IsZero(gpu)) {
                    ++stats.outsideNonZero;
                }

                continue;
            }

            rocks::render::SubsurfaceSeparableTrace trace;
            const rocks::Vec4d expected = rocks::render::SubsurfaceSeparablePixel(
                input, scene, atlas, frame.settings, vertical, rocks::IntVec2(x, y), &trace);
            if (!(inputTexels[index].w > 0.0)) {
                // 산란 픽셀이 아니면(알파 깊이 0) 0이다.
                if (!IsZero(gpu)) {
                    PrintMismatch(label, frameName, stage, rocks::IntVec2(x, y), gpu, expected,
                                  stats);
                }

                continue;
            }

            if (Ambiguous(trace)) {
                ++stats.ambiguous;
                continue;
            }

            ++stats.compared;
            stats.maximumError =
                rocks::math::Max(stats.maximumError, RelativeDifference(gpu, expected));
            const bool alphaNear = vertical ? gpu.w == expected.w : DepthNear(gpu.w, expected.w);
            if (!ColorNear(gpu, expected) || !alphaNear) {
                PrintMismatch(label, frameName, stage, rocks::IntVec2(x, y), gpu, expected, stats);
            }

            // 균일 입력 불변: 같은 profile 이웃만 받았고 그 rgb가 중심과 같으면 출력도 중심이다.
            if (!trace.tapTinted && trace.tapColorDeviation <= UniformInputDeviation) {
                ++stats.uniform;
                const rocks::Vec4d& center = inputTexels[index];
                const double values[3][2] = {
                    {gpu.x, center.x}, {gpu.y, center.y}, {gpu.z, center.z}};
                for (const auto& value : values) {
                    if (rocks::math::Abs(value[0] - value[1]) >
                        UniformOutputAbsolute +
                            UniformOutputRelative * rocks::math::Abs(value[1])) {
                        ++stats.uniformMismatches;
                        break;
                    }
                }
            }

            // 세로 결과에서 커널이 결과를 바꾸고 GPU가 그 변화를 따라간 픽셀이다.
            if (vertical) {
                const double change = RelativeDifference(expected, frame.setup[index]);
                if (change > ChangedRelativeMinimum &&
                    RelativeDifference(gpu, expected) < TrackedErrorFraction * change) {
                    ++stats.changed;
                }
            }
        }
    }

    return stats;
}

void CheckSeparableFrame(const char* label, const ShadingModelSceneReadback& run,
                         rocks::uint32 slot, rocks::Allocator& allocator,
                         ShadingModelSceneCheck check, SeparableTotals& totals) noexcept {
    const SubsurfaceTileReadback& tiles = run.subsurfaceTiles[slot];
    const char* frameName = slot == SubsurfaceTileFrameHalfRes ? "HalfRes" : "FullRes";
    check(tiles.present && tiles.separablePresent,
          "scene I subsurface separable textures render and read back");
    // 렌더러가 재합성에 view 모드를 넘긴다(32.8.5절 RS9b3c — 직접광 FullRes, 간접광 HalfRes).
    const rocks::render::SubsurfaceMode expectedMode = tiles.halfRes
                                                           ? rocks::render::SubsurfaceMode::HalfRes
                                                           : rocks::render::SubsurfaceMode::FullRes;
    printf("    %s scene I subsurface %s recombine mode %u\n", label, frameName,
           static_cast<rocks::uint32>(tiles.recombineMode));
    check(tiles.recombineMode == expectedMode,
          "scene I recombine uses the view scattering mode (direct FullRes, indirect HalfRes)");
    if (!tiles.present || !tiles.separablePresent) {
        return;
    }

    SeparableFrame frame(allocator);
    rocks::render::SubsurfaceSeparableSettings& settings = frame.settings;
    settings.viewport = rocks::render::ComputeSubsurfaceViewport(rocks::IntVec2(0, 0), run.size,
                                                                 run.size, tiles.halfRes);
    settings.viewRectMin = rocks::IntVec2(0, 0);
    settings.renderSize = run.size;
    settings.halfRes = tiles.halfRes;
    settings.frameIndexMod8 = tiles.frameIndexMod8;
    settings.sssScaleX =
        rocks::render::SubsurfaceScaleX(run.view.viewToClip.At(0, 0), tiles.subsurfaceScale);
    settings.sssScaleZ =
        rocks::render::SubsurfaceScaleZ(run.view.viewToClip.At(0, 0), tiles.subsurfaceScale);
    settings.kernel = rocks::render::SubsurfaceKernelForSampleSet(tiles.sampleSet);
    settings.bilinear = tiles.bilinear;
    const rocks::Array<rocks::uint8>& lit =
        slot == SubsurfaceTileFrameHalfRes ? run.indirectScatterLit : run.directScatterLit;
    const bool built = BuildScene(run, tiles, lit, frame) && BuildAtlas(run, frame) &&
                       DecodeHalfImage(tiles.setup, settings.viewport.extent, frame.setup) &&
                       DecodeHalfImage(tiles.subpassOne, settings.viewport.extent, frame.one) &&
                       DecodeHalfImage(tiles.subpassTwo, settings.viewport.extent, frame.two) &&
                       MarkTileKinds(tiles, frame);
    check(built, "scene I subsurface separable inputs are complete");
    if (!built) {
        return;
    }

    rocks::render::SubsurfaceSceneView scene;
    scene.texels = frame.scene.View();
    scene.extent = run.size;
    rocks::render::SubsurfaceAtlasView atlas;
    atlas.texels = frame.atlas.View();
    atlas.width = AtlasTexelsPerRow;
    atlas.rows = run.subsurfaceAtlasHeight;

    // HalfRes 재합성 반경(32.8.5절 RS9b3c)이다: 장면 I 배율에서는 모든 profile 픽셀이 섞기 문턱
    // 아래다.
    if (tiles.halfRes) {
        double maximumRadius = 0.0;
        rocks::uint32 profilePixels = 0;
        for (const rocks::render::SubsurfaceSceneTexel& texel : frame.scene) {
            if (!texel.profile || !(texel.depth > 0.0)) {
                continue;
            }

            const rocks::render::SubsurfaceRecombineProfile profile =
                rocks::render::SubsurfaceRecombineProfileOf(atlas, texel);
            maximumRadius = rocks::math::Max(
                maximumRadius,
                rocks::render::SubsurfacePixelSizeRadius(profile.radiusScale, settings.sssScaleX,
                                                         texel.depth, settings.viewport.extent.x));
            ++profilePixels;
        }

        printf("    %s scene I subsurface %s recombine: %u profile px, max pixel size radius "
               "%.4f\n",
               label, frameName, profilePixels, maximumRadius);
        check(profilePixels > 0 && maximumRadius <= rocks::render::SubsurfaceFullResLerpPixelSize -
                                                        SubsurfaceSceneIRadiusMargin,
              "scene I HalfRes recombine radius stays below the full resolution lerp start");
    }

    // setup(main은 Setup, passthrough는 SubpassTwo에 알파 mask로)이다.
    StageStats setupStats;
    StageStats passthroughStats;
    const rocks::render::SubsurfaceViewport& viewport = settings.viewport;
    for (rocks::int32 y = viewport.rectMin.y; y < viewport.rectMin.y + viewport.rectSize.y; ++y) {
        for (rocks::int32 x = viewport.rectMin.x; x < viewport.rectMin.x + viewport.rectSize.x;
             ++x) {
            const rocks::usize index = static_cast<rocks::usize>(y) * viewport.extent.x + x;
            const rocks::uint8 kind = frame.kinds[index];
            if (kind == PixelOutsideTiles) {
                setupStats.outsideNonZero += IsZero(frame.setup[index]) ? 0u : 1u;
                continue;
            }

            rocks::Vec4d expected =
                rocks::render::SubsurfaceSetupPixel(scene, settings, rocks::IntVec2(x, y));
            if (kind == PixelNonPassthrough) {
                ++setupStats.compared;
                const rocks::Vec4d& gpu = frame.setup[index];
                if (!ColorNear(gpu, expected) || !DepthNear(gpu.w, expected.w)) {
                    PrintMismatch(label, frameName, "setup", rocks::IntVec2(x, y), gpu, expected,
                                  setupStats);
                }
            } else {
                // passthrough 타일은 Setup에 쓰지 않는다(지운 0).
                setupStats.outsideNonZero += IsZero(frame.setup[index]) ? 0u : 1u;
                expected.w = expected.w > 0.0 ? 1.0 : 0.0;
                ++passthroughStats.compared;
                const rocks::Vec4d& gpu = frame.two[index];
                if (!ColorNear(gpu, expected) || gpu.w != expected.w) {
                    PrintMismatch(label, frameName, "passthrough setup", rocks::IntVec2(x, y), gpu,
                                  expected, passthroughStats);
                }
            }
        }
    }

    const StageStats horizontal = CheckSeparableStage(label, frameName, frame, atlas, false);
    const StageStats vertical = CheckSeparableStage(label, frameName, frame, atlas, true);
    printf("    %s scene I subsurface %s: setup %u px (%u mismatches), passthrough %u px (%u "
           "mismatches), outside tiles non-zero %u\n",
           label, frameName, setupStats.compared, setupStats.mismatches, passthroughStats.compared,
           passthroughStats.mismatches, setupStats.outsideNonZero);
    const StageStats* stages[2] = {&horizontal, &vertical};
    const char* names[2] = {"horizontal", "vertical"};
    for (rocks::uint32 index = 0; index < 2; ++index) {
        printf("    %s scene I subsurface %s %s: %u compared, %u ambiguous, %u mismatches, outside "
               "non-zero %u, uniform %u (%u off)\n",
               label, frameName, names[index], stages[index]->compared, stages[index]->ambiguous,
               stages[index]->mismatches, stages[index]->outsideNonZero, stages[index]->uniform,
               stages[index]->uniformMismatches);
    }

    printf("    %s scene I subsurface %s: kernel changed %u px, max error horizontal %.5f "
           "vertical %.5f\n",
           label, frameName, vertical.changed, horizontal.maximumError, vertical.maximumError);
    check(setupStats.compared > 0 && setupStats.mismatches == 0 &&
              passthroughStats.mismatches == 0 && setupStats.outsideNonZero == 0,
          "scene I subsurface setup matches the CPU reference and leaves other tiles cleared");
    check(horizontal.mismatches == 0 && vertical.mismatches == 0 &&
              horizontal.outsideNonZero == 0 && vertical.outsideNonZero == 0,
          "scene I subsurface separable passes match the CPU reference");
    check(horizontal.compared > 0 && vertical.compared > 0,
          "scene I subsurface separable passes compare unambiguous pixels in every frame");
    check(horizontal.uniformMismatches == 0 && vertical.uniformMismatches == 0,
          "scene I subsurface separable keeps uniform input unchanged");
    totals.horizontalCompared += horizontal.compared;
    totals.verticalCompared += vertical.compared;
    totals.changed += vertical.changed;
    totals.uniform += horizontal.uniform + vertical.uniform;
}

} // namespace

void CheckSubsurfaceSeparable(const char* label, const ShadingModelSceneReadback& run,
                              rocks::Allocator& allocator, ShadingModelSceneCheck check) noexcept {
    if (run.kind != ShadingModelSceneKind::SubsurfaceProfile || !run.deferredCustomData) {
        return;
    }

    SeparableTotals totals;
    for (rocks::uint32 slot = 0; slot < SubsurfaceTileFrameCount; ++slot) {
        CheckSeparableFrame(label, run, slot, allocator, check, totals);
    }

    // 비공허 단언은 두 프레임 합이다: 대조 수, 커널이 결과를 바꾼 픽셀, 균일 입력 픽셀.
    printf("    %s scene I subsurface separable totals: horizontal %u, vertical %u compared, "
           "kernel changed %u, uniform %u\n",
           label, totals.horizontalCompared, totals.verticalCompared, totals.changed,
           totals.uniform);
    check(totals.horizontalCompared >= MinimumComparedPixels &&
              totals.verticalCompared >= MinimumComparedPixels,
          "scene I subsurface separable passes compare enough unambiguous pixels");
    check(totals.changed >= MinimumChangedPixels,
          "scene I subsurface separable kernel changes the scattered pixels");
    check(totals.uniform > 0, "scene I subsurface separable finds uniform input pixels");
}

} // namespace sandbox
