#include "MaterialSceneSubsurfaceBurley.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/RenderView.h>
#include <Renderer/SubsurfaceBurley.h>
#include <Renderer/SubsurfaceProfileAtlas.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <Renderer/SubsurfaceTiles.h>
#include <stdio.h>

#include "../../../Engine/Shaders/Shared/SubsurfaceTileLayout.h"

namespace sandbox {

namespace {

// PassOne 대조 허용(32.9.4절 — 4/255 + 3%, 알파 = 표본 수 정확)과 모호하지 않게 대조한 픽셀의 최소
// 수, 처음 몇 어긋남만 출력하는 수다.
constexpr double BurleySceneColorAbsolute = 4.0 / 255.0;
constexpr double BurleySceneColorRelative = 0.03;
constexpr rocks::uint32 BurleySceneMinimumCompared = 200;
constexpr rocks::uint32 BurleyScenePrintedMismatches = 4;
// GBuffer A(RGB10A2Unorm) 성분 최댓값·비트 폭이다.
constexpr rocks::uint32 BurleySceneNormalMax = 1023;
constexpr rocks::uint32 BurleySceneNormalBits = 10;
// atlas 한 행의 texel 수다.
constexpr rocks::uint32 BurleySceneAtlasTexelsPerRow =
    static_cast<rocks::uint32>(rocks::render::SubsurfaceAtlasRowValues / 4);

bool BurleySceneDecodeHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize count,
                           rocks::Array<rocks::Vec4d>& out) noexcept {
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

bool BurleySceneColorNear(const rocks::Vec4d& actual, const rocks::Vec4d& expected) noexcept {
    const double gpu[3] = {actual.x, actual.y, actual.z};
    const double cpu[3] = {expected.x, expected.y, expected.z};
    for (int channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(gpu[channel] - cpu[channel]) >
            BurleySceneColorAbsolute + BurleySceneColorRelative * rocks::math::Abs(cpu[channel])) {
            return false;
        }
    }

    return true;
}

// 그 프레임 GPU 입력에서 장면 texel(SubsurfaceProfile인가, D r·a 원값, 조명 뒤 장면 색, 깊이,
// GBuffer A 법선 — 셰이더처럼 normalize(rgb × 2 − 1))을 만든다.
bool BurleySceneBuild(const ShadingModelSceneReadback& run,
                      rocks::Array<rocks::render::SubsurfaceSceneTexel>& scene) noexcept {
    const SubsurfaceBurleyReadback& burley = run.subsurfaceBurley;
    const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
    rocks::Array<rocks::Vec4d> lit(scene.GetAllocator());
    if (burley.gbufferA.Size() != pixels * 4 || burley.gbufferB.Size() != pixels * 4 ||
        burley.gbufferC.Size() != pixels * 4 || burley.gbufferD.Size() != pixels * 4 ||
        burley.depth.Size() != pixels * sizeof(float) || !scene.TryResize(pixels) ||
        !BurleySceneDecodeHalf(burley.lit, pixels, lit)) {
        return false;
    }

    const rocks::Vec4 transform =
        rocks::render::ComputeInvDeviceZToWorldZTransform(run.view.viewToClip);
    for (rocks::usize index = 0; index < pixels; ++index) {
        rocks::render::GBufferTexels texels;
        rocks::platform::MemoryCopy(&texels.a, burley.gbufferA.Data() + index * 4, 4);
        rocks::platform::MemoryCopy(texels.b, burley.gbufferB.Data() + index * 4, 4);
        rocks::platform::MemoryCopy(texels.c, burley.gbufferC.Data() + index * 4, 4);
        rocks::platform::MemoryCopy(texels.d, burley.gbufferD.Data() + index * 4, 4);
        const rocks::render::GBufferSurface stored =
            rocks::render::DecodeGBuffer(texels, {run.clearCoatBottomNormal});
        rocks::render::SubsurfaceSceneTexel& texel = scene[index];
        texel.profile = stored.shadingModel ==
                        static_cast<rocks::uint32>(rocks::ShadingModel::SubsurfaceProfile);
        texel.profileEncoded = texels.d[0] / 255.0;
        texel.opacity = texels.d[3] / 255.0;
        texel.scatterCode =
            rocks::Vec3d(texels.d[1] / 255.0, texels.d[2] / 255.0, texels.d[3] / 255.0);
        texel.color = lit[index];
        float deviceZ = 0.0f;
        rocks::platform::MemoryCopy(&deviceZ, burley.depth.Data() + index * sizeof(float),
                                    sizeof(float));
        texel.depth = rocks::render::ConvertFromDeviceZ(deviceZ, transform);
        double normal[3] = {};
        for (rocks::uint32 channel = 0; channel < 3; ++channel) {
            const rocks::uint32 code =
                (texels.a >> (channel * BurleySceneNormalBits)) & BurleySceneNormalMax;
            normal[channel] = static_cast<double>(code) / BurleySceneNormalMax * 2.0 - 1.0;
        }

        const double length = rocks::math::Sqrt(normal[0] * normal[0] + normal[1] * normal[1] +
                                                normal[2] * normal[2]);
        texel.normal =
            length > 0.0 ? rocks::Vec3d(normal[0] / length, normal[1] / length, normal[2] / length)
                         : rocks::Vec3d(0.0, 0.0, 0.0);
    }

    return true;
}

} // namespace

void CheckSubsurfaceBurley(const char* label, const ShadingModelSceneReadback& run,
                           rocks::Allocator& allocator, ShadingModelSceneCheck check) noexcept {
    if (run.kind != ShadingModelSceneKind::SubsurfaceProfile || !run.deferredCustomData) {
        return;
    }

    const SubsurfaceBurleyReadback& burley = run.subsurfaceBurley;
    check(burley.present, "scene I Burley frame renders and reads back");
    if (!burley.present) {
        return;
    }

    char what[192];
    const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
    rocks::Array<rocks::render::SubsurfaceSceneTexel> sceneTexels(allocator);
    rocks::Array<rocks::Vec4d> atlasTexels(allocator);
    rocks::Array<rocks::Vec4d> setup(allocator);
    rocks::Array<rocks::Vec4d> one(allocator);
    rocks::Array<rocks::uint32> profileIds(allocator);
    const rocks::usize atlasCount =
        static_cast<rocks::usize>(BurleySceneAtlasTexelsPerRow) * run.subsurfaceAtlasHeight;
    bool built = BurleySceneBuild(run, sceneTexels) && atlasCount > 0 &&
                 atlasTexels.TryResize(atlasCount).IsOk() &&
                 BurleySceneDecodeHalf(burley.setup, pixels, setup) &&
                 BurleySceneDecodeHalf(burley.subpassOne, pixels, one) &&
                 burley.profileIds.Size() == pixels * sizeof(rocks::uint32) &&
                 profileIds.TryResize(pixels).IsOk();
    for (rocks::uint32 row = 0; built && row < run.subsurfaceAtlasHeight; ++row) {
        for (rocks::uint32 column = 0; column < BurleySceneAtlasTexelsPerRow; ++column) {
            atlasTexels[static_cast<rocks::usize>(row) * BurleySceneAtlasTexelsPerRow + column] =
                SubsurfaceProfileAtlasTexel(run, row, column);
        }
    }

    if (built) {
        rocks::platform::MemoryCopy(profileIds.Data(), burley.profileIds.Data(),
                                    pixels * sizeof(rocks::uint32));
    }

    check(built, "scene I Burley CPU inputs build");
    if (!built) {
        return;
    }

    const rocks::render::SubsurfaceSceneView scene{sceneTexels.View(), run.size};
    const rocks::render::SubsurfaceAtlasView atlas{atlasTexels.View(), BurleySceneAtlasTexelsPerRow,
                                                   run.subsurfaceAtlasHeight};
    rocks::render::SubsurfaceSeparableSettings settings;
    settings.viewport =
        rocks::render::ComputeSubsurfaceViewport(rocks::IntVec2(0, 0), run.size, run.size, false);
    settings.viewRectMin = rocks::IntVec2(0, 0);
    settings.renderSize = run.size;
    settings.halfRes = false;
    settings.frameIndexMod8 = burley.frameIndexMod8;
    settings.sssScaleX =
        rocks::render::SubsurfaceScaleX(run.view.viewToClip.At(0, 0), burley.subsurfaceScale);
    settings.sssScaleZ =
        rocks::render::SubsurfaceScaleZ(run.view.viewToClip.At(0, 0), burley.subsurfaceScale);
    settings.kernel =
        rocks::render::SubsurfaceKernelForSampleSet(rocks::render::DefaultSubsurfaceSampleSet);
    settings.bilinear = true;
    const rocks::render::SubsurfaceViewport& viewport = settings.viewport;
    const rocks::usize tileCount =
        static_cast<rocks::usize>(burley.tileDimension.x) * burley.tileDimension.y;
    const rocks::int32 side = static_cast<rocks::int32>(rocks::render::SubsurfaceTileSize);

    // 1. 종류 표지(AllNonPassthrough 타일)·profile id cache다.
    rocks::uint32 flagMismatches = 0;
    rocks::uint32 cacheMismatches = 0;
    const rocks::uint32 allKind = rocks::render::SubsurfaceTileTypeAllNonPassthrough;
    for (rocks::uint32 entry = 0; entry < burley.counts[allKind] && entry < tileCount; ++entry) {
        const rocks::uint32 packed = burley.lists[allKind * tileCount + entry];
        const rocks::int32 tileX =
            static_cast<rocks::int32>(packed & rocks::render::SubsurfaceTileCoordMask);
        const rocks::int32 tileY =
            static_cast<rocks::int32>((packed >> rocks::render::SubsurfaceTileCoordBits) &
                                      rocks::render::SubsurfaceTileCoordMask);
        rocks::uint32 flags = 0;
        for (rocks::int32 local = 0; local < side * side; ++local) {
            const rocks::IntVec2 pos(viewport.rectMin.x + tileX * side + local % side,
                                     viewport.rectMin.y + tileY * side + local / side);
            const auto pixel =
                rocks::render::SubsurfaceBurleySetupPixel(scene, atlas, settings, false, pos);
            flags |= pixel.type;
            if (burley.profileIdCache && pos.x < viewport.extent.x && pos.y < viewport.extent.y &&
                (pixel.type & rocks::render::SubsurfacePixelTypeInViewportBit) != 0u &&
                profileIds[static_cast<rocks::usize>(pos.y) * viewport.extent.x + pos.x] !=
                    pixel.profileId) {
                ++cacheMismatches;
            }
        }

        flagMismatches +=
            burley.typeFlags[static_cast<rocks::usize>(tileY) * burley.tileDimension.x + tileX] ==
                    flags
                ? 0u
                : 1u;
    }

    snprintf(what, sizeof(what),
             "scene I Burley tile type flags and profile id cache match the CPU (%u, %u off)",
             flagMismatches, cacheMismatches);
    check(flagMismatches == 0 && cacheMismatches == 0, what);

    // 2. AFIS·SEPARABLE 목록(GPU 표지에서 CPU가 만든 목록과 같은 순서)이다.
    rocks::render::SubsurfaceTileLists cpuLists(allocator);
    bool listsMatch = cpuLists.lists.TryResize(burley.lists.Size()).IsOk();
    for (rocks::usize index = 0; listsMatch && index < burley.lists.Size(); ++index) {
        cpuLists.lists[index] = burley.lists[index];
    }

    for (rocks::uint32 kind = 0; listsMatch && kind < rocks::render::SubsurfaceTileTypeCount;
         ++kind) {
        cpuLists.counts[kind] = burley.counts[kind];
    }

    listsMatch = listsMatch && rocks::render::BuildSubsurfaceTileTypeLists(
                                   burley.typeFlags.View(), burley.tileDimension, cpuLists)
                                   .IsOk();
    for (rocks::uint32 kind = rocks::render::SubsurfaceTileTypeAfis;
         listsMatch && kind <= rocks::render::SubsurfaceTileTypeSeparable; ++kind) {
        listsMatch = cpuLists.counts[kind] == burley.counts[kind];
        for (rocks::uint32 entry = 0; listsMatch && entry < burley.counts[kind]; ++entry) {
            listsMatch =
                cpuLists.lists[kind * tileCount + entry] == burley.lists[kind * tileCount + entry];
        }
    }

    const rocks::uint32 afisCount = burley.counts[rocks::render::SubsurfaceTileTypeAfis];
    snprintf(what, sizeof(what), "scene I Burley AFIS (%u) and SEPARABLE (%u) lists match the CPU",
             afisCount, burley.counts[rocks::render::SubsurfaceTileTypeSeparable]);
    check(listsMatch && afisCount > 0, what);

    // 3. PassOne(AFIS 타일 픽셀 — history 없음, 8표본)이다. 장면 I는 AFIS 타일 수가 mip 문턱 아래라
    // Setup mip 0만 읽는다.
    const bool useMips = afisCount >= burley.minMipsTileCount;
    check(!useMips, "scene I Burley frame stays below the mip tile threshold (mip 0 only)");
    if (useMips) {
        return;
    }

    const rocks::render::SubsurfaceImage mip0{setup.View(), viewport.extent};
    rocks::render::SubsurfaceBurleyInputs inputs;
    inputs.setupMips = rocks::Span<const rocks::render::SubsurfaceImage>(&mip0, 1);
    inputs.profileIds = profileIds.View();
    inputs.scene = scene;
    inputs.atlas = atlas;
    rocks::render::SubsurfaceBurleySettings passOne;
    passOne.viewport = viewport;
    passOne.halfRes = false;
    passOne.sssScaleX = static_cast<float>(settings.sssScaleX);
    passOne.frameNumber = burley.frameNumber;
    passOne.numSamples = rocks::render::SubsurfaceBurleySampleCount(rocks::Vec4d(), false, 0);
    passOne.useMips = false;
    passOne.profileIdCache = burley.profileIdCache;
    passOne.bilateralNormal = burley.bilateralNormal;
    rocks::uint32 compared = 0;
    rocks::uint32 ambiguous = 0;
    rocks::uint32 mismatches = 0;
    const rocks::usize afisBase =
        static_cast<rocks::usize>(rocks::render::SubsurfaceTileTypeAfis) * tileCount;
    for (rocks::uint32 entry = 0; entry < afisCount && entry < tileCount; ++entry) {
        const rocks::uint32 packed = burley.lists[afisBase + entry];
        const rocks::int32 tileX =
            static_cast<rocks::int32>(packed & rocks::render::SubsurfaceTileCoordMask);
        const rocks::int32 tileY =
            static_cast<rocks::int32>((packed >> rocks::render::SubsurfaceTileCoordBits) &
                                      rocks::render::SubsurfaceTileCoordMask);
        for (rocks::int32 local = 0; local < side * side; ++local) {
            const rocks::IntVec2 pos(viewport.rectMin.x + tileX * side + local % side,
                                     viewport.rectMin.y + tileY * side + local / side);
            if (pos.x >= viewport.extent.x || pos.y >= viewport.extent.y) {
                continue;
            }

            rocks::render::SubsurfaceBurleyTrace trace;
            const rocks::Vec4d cpu =
                rocks::render::SubsurfaceBurleyPixel(inputs, passOne, pos, &trace);
            if (trace.texelBoundary || trace.mipBoundary || trace.sceneTexelBoundary) {
                ++ambiguous;
                continue;
            }

            if (!(cpu.w > 0.0)) {
                continue;
            }

            ++compared;
            const rocks::Vec4d& gpu =
                one[static_cast<rocks::usize>(pos.y) * viewport.extent.x + pos.x];
            if (!BurleySceneColorNear(gpu, cpu) || gpu.w != cpu.w) {
                if (mismatches < BurleyScenePrintedMismatches) {
                    printf(
                        "    %s scene I Burley PassOne mismatch at (%d, %d): GPU (%.5f %.5f %.5f "
                        "%.1f) CPU (%.5f %.5f %.5f %.1f)\n",
                        label, pos.x, pos.y, gpu.x, gpu.y, gpu.z, gpu.w, cpu.x, cpu.y, cpu.z,
                        cpu.w);
                }

                ++mismatches;
            }
        }
    }

    printf("    %s scene I Burley PassOne: %u compared, %u ambiguous, %u mismatches\n", label,
           compared, ambiguous, mismatches);
    snprintf(what, sizeof(what),
             "scene I Burley PassOne matches the CPU sample sequence (%u compared, %u off)",
             compared, mismatches);
    check(mismatches == 0 && compared >= BurleySceneMinimumCompared, what);
}

} // namespace sandbox
