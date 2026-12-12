#include "MaterialSceneSubsurfaceTiles.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/SubsurfaceTiles.h>
#include <stdio.h>

namespace sandbox {

namespace {

// GPU float와 CPU double의 중심 CDF가 이 안에서 문턱과 가까우면 그 픽셀의 passthrough 판정은
// 모호다(그 픽셀을 품은 타일은 passthrough 비트 둘 다 받는다 — 32.8.3절). float CDF 오차(1e-6대)와
// CPU 기하· 깊이 버퍼 깊이 차의 영향보다 넉넉하고, 모호 타일이 판정 대조를 덮지 않게 좁다(리뷰
// 반영).
constexpr double CenterCdfAmbiguity = 1.0e-4;
// 프레임마다 모호하지 않은 passthrough 타일과 효과 있는 타일이 이만큼은 있어야 한다(공허 방지).
constexpr rocks::uint32 MinimumDecidedTiles = 4;
// 처음 몇 어긋남만 출력한다.
constexpr rocks::uint32 PrintedTileMismatches = 4;
// 타일 최소 CDF 분포를 출력하는 분위수(%)다(프레임 문턱을 고른 근거 — 측정).
constexpr rocks::uint32 TileCdfQuantiles[] = {10, 25, 50, 75, 90};

// 장면 texel 하나의 산란 판정 재료다.
struct TileTexel {
    bool scatter = false;
    bool effective = false;
    bool ambiguous = false;
    double cdf = 0.0;
};

TileTexel ClassifyTexel(const ShadingModelSceneReadback& run, rocks::IntVec2 texel,
                        const rocks::render::SubsurfaceViewport& viewport, double sssScaleX,
                        double threshold) noexcept {
    TileTexel out;
    const rocks::usize index = static_cast<rocks::usize>(texel.y) * run.size.x + texel.x;
    rocks::render::GBufferTexels texels;
    rocks::platform::MemoryCopy(&texels.a, run.indirectGbufferA.Data() + index * 4, 4);
    rocks::platform::MemoryCopy(texels.b, run.indirectGbufferB.Data() + index * 4, 4);
    rocks::platform::MemoryCopy(texels.c, run.indirectGbufferC.Data() + index * 4, 4);
    if (!run.indirectGbufferD.IsEmpty()) {
        rocks::platform::MemoryCopy(texels.d, run.indirectGbufferD.Data() + index * 4, 4);
    }

    const rocks::render::GBufferSurface stored =
        rocks::render::DecodeGBuffer(texels, {run.clearCoatBottomNormal});
    out.scatter =
        stored.shadingModel == static_cast<rocks::uint32>(rocks::ShadingModel::SubsurfaceProfile);
    if (!out.scatter) {
        return out;
    }

    // 선형 깊이는 CPU 기하(픽셀 중심 광선의 첫 교차)의 view z다. 빗나간 픽셀은 효과 없음(깊이
    // 0)이다.
    const ShadingModelPixel& pixel = run.pixels[index];
    if (pixel.id == ShadingModelSceneMiss) {
        return out;
    }

    const rocks::Vec3d translated = pixel.position - run.view.cameraLocation;
    const double depth = run.view.translatedWorldToView.TransformPoint(translated).z;
    const rocks::uint32 row = static_cast<rocks::uint32>(stored.subsurfaceProfile * 255.0f + 0.5f);
    const rocks::render::SubsurfaceBurleyParameters parameters =
        rocks::render::MakeSubsurfaceBurleyParameters(
            SubsurfaceProfileAtlasTexel(run, row, rocks::render::SubsurfaceTintScaleColumn),
            SubsurfaceProfileAtlasTexel(run, row, rocks::render::SubsurfaceSurfaceAlbedoColumn),
            SubsurfaceProfileAtlasTexel(run, row,
                                        rocks::render::SubsurfaceDiffuseMeanFreePathColumn),
            stored.opacity);
    if (!(depth > 0.0)) {
        return out;
    }

    out.cdf = rocks::render::SubsurfaceCenterSampleCdf(
        parameters, depth, sssScaleX, rocks::Vec2d(viewport.rectSize.x, viewport.rectSize.y),
        rocks::Vec2d(viewport.extent.x, viewport.extent.y));
    out.effective = out.cdf < threshold;
    out.ambiguous = rocks::math::Abs(out.cdf - threshold) < CenterCdfAmbiguity;
    return out;
}

// 장면 UV의 point texel이다(셰이더 SubsurfaceTileSceneTexel).
rocks::IntVec2 SceneTexel(double u, double v, rocks::IntVec2 extent) noexcept {
    const rocks::int32 x = static_cast<rocks::int32>(rocks::math::Floor(u * extent.x));
    const rocks::int32 y = static_cast<rocks::int32>(rocks::math::Floor(v * extent.y));
    return rocks::IntVec2(rocks::math::Clamp(x, 0, extent.x - 1),
                          rocks::math::Clamp(y, 0, extent.y - 1));
}

void CheckTileFrame(const char* label, const ShadingModelSceneReadback& run, rocks::uint32 slot,
                    rocks::Allocator& allocator, ShadingModelSceneCheck check) noexcept {
    const SubsurfaceTileReadback& tiles = run.subsurfaceTiles[slot];
    const char* name = slot == SubsurfaceTileFrameHalfRes ? "HalfRes" : "FullRes";
    check(tiles.present, "scene I subsurface tiles render and read back");
    if (!tiles.present) {
        return;
    }

    const rocks::IntVec2 sceneExtent = run.size;
    const rocks::render::SubsurfaceViewport viewport = rocks::render::ComputeSubsurfaceViewport(
        rocks::IntVec2(0, 0), run.size, sceneExtent, tiles.halfRes);
    const rocks::IntVec2 dimension = rocks::render::SubsurfaceTileDimension(viewport);
    check(dimension.x == tiles.tileDimension.x && dimension.y == tiles.tileDimension.y,
          "scene I subsurface tile dimension matches the CPU viewport");
    const rocks::usize tileCount =
        static_cast<rocks::usize>(dimension.x) * static_cast<rocks::usize>(dimension.y);
    const rocks::usize pixelCount = static_cast<rocks::usize>(run.size.x) * run.size.y;
    if (tiles.flags.Size() != tileCount || run.indirectGbufferB.Size() != pixelCount * 4 ||
        run.pixels.Size() != pixelCount) {
        check(false, "scene I subsurface tile inputs are complete");
        return;
    }

    const double sssScaleX =
        rocks::render::SubsurfaceScaleX(run.view.viewToClip.At(0, 0), tiles.subsurfaceScale);
    const double threshold = tiles.threshold;
    const double sceneInverseX = 1.0 / sceneExtent.x;
    const double sceneInverseY = 1.0 / sceneExtent.y;
    const double uvMaxX = (sceneExtent.x - 0.5) * sceneInverseX;
    const double uvMaxY = (sceneExtent.y - 0.5) * sceneInverseY;
    rocks::uint32 mismatches = 0;
    rocks::uint32 ambiguousTiles = 0;
    rocks::uint32 decidedPassthrough = 0;
    rocks::uint32 decidedEffective = 0;
    rocks::uint32 scatterTiles = 0;
    double minimumCdf = 2.0;
    // 산란 타일마다 산란 표본 CDF의 최솟값이다(타일 passthrough는 모든 표본이 문턱 이상).
    rocks::Array<double> tileCdfs(allocator);
    double maximumCdf = -1.0;
    const rocks::int32 tileSize = static_cast<rocks::int32>(rocks::render::SubsurfaceTileSize);
    for (rocks::int32 tileY = 0; tileY < dimension.y; ++tileY) {
        for (rocks::int32 tileX = 0; tileX < dimension.x; ++tileX) {
            rocks::uint32 scatterCount = 0;
            rocks::uint32 passthroughCount = 0;
            bool ambiguous = false;
            double tileMinimumCdf = 2.0;
            for (rocks::int32 thread = 0; thread < tileSize * tileSize; ++thread) {
                const rocks::IntVec2 pos(viewport.rectMin.x + tileX * tileSize + thread % tileSize,
                                         viewport.rectMin.y + tileY * tileSize + thread / tileSize);
                if (pos.x >= viewport.rectMin.x + viewport.rectSize.x ||
                    pos.y >= viewport.rectMin.y + viewport.rectSize.y) {
                    continue;
                }

                const double u = (pos.x + 0.5) / viewport.extent.x;
                const double v = (pos.y + 0.5) / viewport.extent.y;
                bool scatter = false;
                bool effective = false;
                if (tiles.halfRes) {
                    // UE 순서 A(−, +)·B(+, +)·C(+, −)·D(−, −), 끝 bilinear UV로 자른다.
                    const double offsets[4][2] = {
                        {-0.5, 0.5}, {0.5, 0.5}, {0.5, -0.5}, {-0.5, -0.5}};
                    for (const auto& offset : offsets) {
                        const TileTexel sample = ClassifyTexel(
                            run,
                            SceneTexel(rocks::math::Min(u + offset[0] * sceneInverseX, uvMaxX),
                                       rocks::math::Min(v + offset[1] * sceneInverseY, uvMaxY),
                                       sceneExtent),
                            viewport, sssScaleX, threshold);
                        if (sample.scatter) {
                            scatter = true;
                            effective = effective || sample.effective;
                            ambiguous = ambiguous || sample.ambiguous;
                            minimumCdf = rocks::math::Min(minimumCdf, sample.cdf);
                            tileMinimumCdf = rocks::math::Min(tileMinimumCdf, sample.cdf);
                            maximumCdf = rocks::math::Max(maximumCdf, sample.cdf);
                        }
                    }
                } else {
                    const TileTexel sample = ClassifyTexel(run, SceneTexel(u, v, sceneExtent),
                                                           viewport, sssScaleX, threshold);
                    scatter = sample.scatter;
                    effective = sample.effective;
                    ambiguous = ambiguous || sample.ambiguous;
                    if (sample.scatter) {
                        minimumCdf = rocks::math::Min(minimumCdf, sample.cdf);
                        tileMinimumCdf = rocks::math::Min(tileMinimumCdf, sample.cdf);
                        maximumCdf = rocks::math::Max(maximumCdf, sample.cdf);
                    }
                }

                scatterCount += scatter ? 1u : 0u;
                passthroughCount += scatter && !effective ? 1u : 0u;
            }

            rocks::uint32 expected = 0;
            if (scatterCount > 0) {
                expected = rocks::render::SubsurfaceTileFlagScatter;
                if (passthroughCount == scatterCount) {
                    expected |= rocks::render::SubsurfaceTileFlagPassthrough;
                }
            }

            const rocks::uint32 actual =
                tiles.flags[static_cast<rocks::usize>(tileY) * dimension.x + tileX];
            scatterTiles += scatterCount > 0 ? 1u : 0u;
            if (scatterCount > 0) {
                (void)tileCdfs.TryPushBack(tileMinimumCdf);
            }
            ambiguousTiles += ambiguous ? 1u : 0u;
            if (scatterCount > 0 && !ambiguous) {
                decidedPassthrough += passthroughCount == scatterCount ? 1u : 0u;
                decidedEffective += passthroughCount != scatterCount ? 1u : 0u;
            }
            const rocks::uint32 compareMask =
                ambiguous ? rocks::render::SubsurfaceTileFlagScatter : 0xFFFF'FFFFu;
            if ((actual & compareMask) != (expected & compareMask)) {
                if (mismatches < PrintedTileMismatches) {
                    printf("    %s scene I subsurface tiles %s tile (%d, %d): GPU %u CPU %u (%u "
                           "scatter, %u "
                           "passthrough px)\n",
                           label, name, tileX, tileY, actual, expected, scatterCount,
                           passthroughCount);
                }

                ++mismatches;
            }
        }
    }

    // 목록·개수·간접 인자: GPU 표지에서 CPU가 같은 순서로 만든 목록과 bit 같다.
    rocks::render::SubsurfaceTileLists lists(allocator);
    const bool built =
        rocks::render::BuildSubsurfaceTileLists(tiles.flags.View(), dimension, lists).IsOk();
    bool listsMatch = built && tiles.lists.Size() == lists.lists.Size() &&
                      tiles.counts.Size() == rocks::render::SubsurfaceTileTypeCount &&
                      tiles.dispatch.Size() == rocks::render::SubsurfaceTileTypeCount *
                                                   rocks::render::SubsurfaceTileDispatchUints;
    for (rocks::uint32 type = 0; listsMatch && type < rocks::render::SubsurfaceTileTypeCount;
         ++type) {
        listsMatch = tiles.counts[type] == lists.counts[type] &&
                     tiles.dispatch[type * rocks::render::SubsurfaceTileDispatchUints] ==
                         lists.counts[type] &&
                     tiles.dispatch[type * rocks::render::SubsurfaceTileDispatchUints + 1] == 1u &&
                     tiles.dispatch[type * rocks::render::SubsurfaceTileDispatchUints + 2] == 1u;
        for (rocks::uint32 entry = 0; listsMatch && entry < lists.counts[type]; ++entry) {
            const rocks::usize at = type * tileCount + entry;
            listsMatch = tiles.lists[at] == lists.lists[at];
        }
    }

    const rocks::uint32 all = tiles.counts.Size() > rocks::render::SubsurfaceTileTypeAll
                                  ? tiles.counts[rocks::render::SubsurfaceTileTypeAll]
                                  : 0u;
    const rocks::uint32 passthrough =
        tiles.counts.Size() > rocks::render::SubsurfaceTileTypePassthrough
            ? tiles.counts[rocks::render::SubsurfaceTileTypePassthrough]
            : 0u;
    printf("    %s scene I subsurface tiles %s: %d x %d tiles, %u scatter (GPU all %u, passthrough "
           "%u), %u "
           "ambiguous, %u mismatches, center CDF %.5f-%.5f (threshold %.3f)\n",
           label, name, dimension.x, dimension.y, scatterTiles, all, passthrough, ambiguousTiles,
           mismatches, minimumCdf, maximumCdf, threshold);
    check(mismatches == 0, "scene I subsurface tile flags match the CPU classification");
    check(listsMatch,
          "scene I subsurface tile lists, counts and dispatch arguments match the flags in order");
    check(all > 0, "scene I subsurface tiles find scattering pixels");
    // 두 프레임 모두 모호하지 않은 passthrough 타일과 효과 있는 타일이 함께 있어야 한다(공허 방지 —
    // 리뷰 반영: 모호 타일은 passthrough 비트를 대조하지 않는다).
    // 타일 최소 CDF 분위수다(삽입 정렬 — 타일 수백 개).
    for (rocks::usize index = 1; index < tileCdfs.Size(); ++index) {
        const double value = tileCdfs[index];
        rocks::usize at = index;
        while (at > 0 && tileCdfs[at - 1] > value) {
            tileCdfs[at] = tileCdfs[at - 1];
            --at;
        }

        tileCdfs[at] = value;
    }

    if (!tileCdfs.IsEmpty()) {
        printf("    %s scene I subsurface tiles %s: tile minimum CDF", label, name);
        for (const rocks::uint32 quantile : TileCdfQuantiles) {
            const rocks::usize at = (tileCdfs.Size() - 1) * quantile / 100;
            printf(" p%u %.4f", quantile, tileCdfs[at]);
        }

        printf("\n");
    }

    printf("    %s scene I subsurface tiles %s: decided passthrough %u, decided effective %u\n",
           label, name, decidedPassthrough, decidedEffective);
    check(passthrough > 0 && passthrough < all && decidedPassthrough >= MinimumDecidedTiles &&
              decidedEffective >= MinimumDecidedTiles,
          "scene I subsurface tiles decide both passthrough and scattering tiles");
}

} // namespace

void CheckSubsurfaceTiles(const char* label, const ShadingModelSceneReadback& run,
                          rocks::Allocator& allocator, ShadingModelSceneCheck check) noexcept {
    if (run.kind != ShadingModelSceneKind::SubsurfaceProfile || !run.deferredCustomData) {
        return;
    }

    for (rocks::uint32 slot = 0; slot < SubsurfaceTileFrameCount; ++slot) {
        CheckTileFrame(label, run, slot, allocator, check);
    }
}

} // namespace sandbox
