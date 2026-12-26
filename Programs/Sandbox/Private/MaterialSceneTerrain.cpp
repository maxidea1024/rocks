#include "MaterialSceneTerrain.h"

#include <Renderer/DrawItemKey.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/TerrainFrame.h>

#include <stdio.h>
#include <string.h>

// 장면 TR(지형 그리기 기록 — Docs/Design/Renderer 45.2.10절 TNR1b3b2) 대조다.
namespace sandbox {

namespace {

using rocks::render::MeshPass;
using rocks::render::ShadowCacheMode;
using rocks::render::TerrainDrawPhase;
using rocks::render::TerrainDrawRecord;

// 지형 없는 화면과 다른 픽셀 하한이다(256² 화면의 아래쪽 — 지형이 화면 아래 절반 가까이를 덮는다).
constexpr rocks::usize TerrainSceneMinTerrainPixels = 4096;
constexpr rocks::usize TerrainScenePixelBytes = 4;
// 단언 글 버퍼 byte 수다.
constexpr rocks::usize TerrainSceneMessageBytes = 192;

bool IsDepthPass(MeshPass pass) noexcept {
    return pass == MeshPass::PositionDepth || pass == MeshPass::MaterialDepth;
}

bool IsShadowPass(MeshPass pass) noexcept {
    return pass == MeshPass::ShadowDepth || pass == MeshPass::ShadowMaterial;
}

// 그리기 가운데 pass 판정이 참이고 블록 시작이 blockStart인 것의 수다.
template <typename Predicate>
rocks::uint32 CountDraws(const TerrainSceneReadback::Frame& frame, Predicate predicate,
                         rocks::uint32 blockStart) noexcept {
    rocks::uint32 count = 0;
    for (const TerrainDrawRecord& draw : frame.draws) {
        count += predicate(draw) && draw.blockStart == blockStart ? 1u : 0u;
    }

    return count;
}

// 한 run의 프레임마다 그리기 값·수·fallback을 대조한다.
void CheckTerrainSceneDraws(const char* label, const TerrainSceneReadback& run,
                            TerrainSceneCheck check) noexcept {
    for (rocks::uint32 index = 0; index < run.frames.Size(); ++index) {
        const TerrainSceneReadback::Frame& frame = run.frames[index];
        bool values = frame.lodCellCount > 0;
        for (const TerrainDrawRecord& draw : frame.draws) {
            const bool row = draw.row < TerrainSceneComponents;
            values = values && row && draw.record == frame.records[draw.row] &&
                     draw.record != rocks::render::NoTerrainRecord && draw.lod < run.lodCount &&
                     draw.firstIndex == run.lods[draw.lod].first &&
                     draw.indexCount == run.lods[draw.lod].count &&
                     draw.blockStart % frame.lodCellCount == 0;
        }

        char message[TerrainSceneMessageBytes];
        snprintf(message, sizeof(message),
                 "scene TR %s frame %u terrain draws carry the row record, the LOD index range "
                 "and a LOD block start",
                 label, index + 1);
        check(values, message);
        if (index < TerrainSceneLimitLiftFrame) {
            snprintf(message, sizeof(message),
                     "scene TR %s frame %u over the terrain data limit records no terrain draw",
                     label, index + 1);
            check(frame.draws.IsEmpty(), message);
            continue;
        }

        const rocks::uint32 cells = frame.lodCellCount;
        const auto depth = [](const TerrainDrawRecord& draw) noexcept {
            return IsDepthPass(draw.pass) && draw.phase == TerrainDrawPhase::DepthFirst;
        };
        // 가림 2차(P2) 그리기는 앞 프레임 HZB가 있을 때만 기록된다(45.2.12절 TNR1d1).
        const auto depthSecond = [](const TerrainDrawRecord& draw) noexcept {
            return IsDepthPass(draw.pass) && draw.phase == TerrainDrawPhase::DepthSecond;
        };
        const auto base = [](const TerrainDrawRecord& draw) noexcept {
            return draw.pass == MeshPass::BasePass;
        };
        const auto wire = [](const TerrainDrawRecord& draw) noexcept {
            return draw.pass == MeshPass::Wireframe;
        };
        const rocks::uint32 litViews[] = {TerrainSceneForwardView, TerrainSceneDeferredView};
        bool counts = true;
        for (const rocks::uint32 view : litViews) {
            counts = counts && CountDraws(frame, depth, view * cells) == TerrainSceneComponents &&
                     CountDraws(frame, depthSecond, view * cells) == TerrainSceneComponents &&
                     CountDraws(frame, base, view * cells) == TerrainSceneComponents;
        }

        const rocks::uint32 wireStart = TerrainSceneWireframeView * cells;
        counts = counts &&
                 (run.wireframeFill ? CountDraws(frame, wire, wireStart) == TerrainSceneComponents
                                    : CountDraws(frame, base, wireStart) == TerrainSceneComponents);
        snprintf(message, sizeof(message),
                 "scene TR %s frame %u draws each terrain component once per view in both depth "
                 "phases, base and wireframe",
                 label, index + 1);
        check(counts, message);
        const bool pending = index < TerrainSceneHeightmapFrame;
        bool fallback = !frame.draws.IsEmpty();
        for (const TerrainDrawRecord& draw : frame.draws) {
            fallback = fallback && draw.fallbackHeightmap == pending;
        }

        snprintf(message, sizeof(message),
                 pending ? "scene TR %s frame %u binds the black fallback heightmap while the "
                           "heightmap is pending"
                         : "scene TR %s frame %u binds the ready heightmap",
                 label, index + 1);
        check(fallback, message);
    }
}

// 켬 run의 캐시 방식과 그림자 지형 그리기다.
void CheckTerrainSceneCached(const TerrainSceneReadback& run, TerrainSceneCheck check) noexcept {
    const rocks::uint8 refresh = static_cast<rocks::uint8>(ShadowCacheMode::Refresh);
    const rocks::uint8 reuse = static_cast<rocks::uint8>(ShadowCacheMode::Reuse);
    for (rocks::uint32 index = 1; index < run.frames.Size(); ++index) {
        const TerrainSceneReadback::Frame& frame = run.frames[index];
        bool anyRefresh = false;
        bool allReuse = !frame.modes.IsEmpty();
        for (const rocks::uint8 mode : frame.modes) {
            anyRefresh = anyRefresh || mode == refresh;
            allReuse = allReuse && mode == reuse;
        }

        rocks::uint32 cachedDraws = 0;
        rocks::uint32 atlasDraws = 0;
        for (const TerrainDrawRecord& draw : frame.draws) {
            if (IsShadowPass(draw.pass)) {
                cachedDraws += draw.shadowCache ? 1u : 0u;
                atlasDraws += draw.shadowCache ? 0u : 1u;
            }
        }

        char message[TerrainSceneMessageBytes];
        const bool last = index + 1 == run.frames.Size();
        if (!last) {
            snprintf(message, sizeof(message),
                     "scene TR cached frame %u refreshes a shadow cache entry that missed terrain",
                     index + 1);
            check(anyRefresh, message);
        } else {
            check(allReuse && cachedDraws == 0 && atlasDraws == 0,
                  "scene TR cached last frame reuses every complete shadow cache entry and draws "
                  "no shadow terrain");
        }

        if (index >= TerrainSceneLimitLiftFrame && !last) {
            snprintf(message, sizeof(message),
                     "scene TR cached frame %u draws terrain into the shadow cache", index + 1);
            check(cachedDraws > 0, message);
        }
    }
}

// 끔 run의 캐시 방식과 그림자 지형 그리기다.
void CheckTerrainSceneUncached(const TerrainSceneReadback& run, TerrainSceneCheck check) noexcept {
    const rocks::uint8 uncached = static_cast<rocks::uint8>(ShadowCacheMode::Uncached);
    for (rocks::uint32 index = 0; index < run.frames.Size(); ++index) {
        const TerrainSceneReadback::Frame& frame = run.frames[index];
        bool allUncached = !frame.modes.IsEmpty();
        for (const rocks::uint8 mode : frame.modes) {
            allUncached = allUncached && mode == uncached;
        }

        rocks::uint32 cachedDraws = 0;
        rocks::uint32 atlasDraws = 0;
        for (const TerrainDrawRecord& draw : frame.draws) {
            if (IsShadowPass(draw.pass)) {
                cachedDraws += draw.shadowCache ? 1u : 0u;
                atlasDraws += draw.shadowCache ? 0u : 1u;
            }
        }

        char message[TerrainSceneMessageBytes];
        snprintf(message, sizeof(message),
                 "scene TR uncached frame %u uses no shadow cache and draws terrain into the atlas",
                 index + 1);
        check(allUncached && cachedDraws == 0 &&
                  (index < TerrainSceneLimitLiftFrame || atlasDraws > 0),
              message);
    }
}

rocks::usize DifferentPixels(const rocks::Array<rocks::uint8>& a,
                             const rocks::Array<rocks::uint8>& b) noexcept {
    rocks::usize count = 0;
    for (rocks::usize at = 0; at + TerrainScenePixelBytes <= a.Size();
         at += TerrainScenePixelBytes) {
        count += memcmp(a.Data() + at, b.Data() + at, TerrainScenePixelBytes) != 0 ? 1u : 0u;
    }

    return count;
}

} // namespace

void CheckTerrainScene(const TerrainSceneReadback& cached, const TerrainSceneReadback& uncached,
                       TerrainSceneCheck check) noexcept {
    const bool present = cached.present && uncached.present &&
                         cached.frames.Size() == TerrainSceneFrames &&
                         uncached.frames.Size() == TerrainSceneFrames && cached.lodCount > 0;
    check(present, "scene TR renders every frame of both runs");
    if (!present) {
        return;
    }

    CheckTerrainSceneDraws("cached", cached, check);
    CheckTerrainSceneDraws("uncached", uncached, check);
    CheckTerrainSceneCached(cached, check);
    CheckTerrainSceneUncached(uncached, check);
    for (rocks::uint32 index = TerrainSceneHeightmapFrame; index < TerrainSceneFrames; ++index) {
        const rocks::Array<rocks::uint8>& a = cached.frames[index].display;
        const rocks::Array<rocks::uint8>& b = uncached.frames[index].display;
        const bool same = !a.IsEmpty() && a.Size() == b.Size() && DifferentPixels(a, b) == 0;
        char message[TerrainSceneMessageBytes];
        snprintf(message, sizeof(message),
                 "scene TR frame %u display is the same with and without the shadow cache",
                 index + 1);
        check(same, message);
        if (!same && a.Size() == b.Size()) {
            printf("    scene TR frame %u differs in %zu pixels\n", index + 1,
                   static_cast<size_t>(DifferentPixels(a, b)));
        }
    }

    const rocks::Array<rocks::uint8>& empty = uncached.frames[0].display;
    const rocks::Array<rocks::uint8>& drawn = uncached.frames[TerrainSceneFrames - 1].display;
    const rocks::usize terrainPixels =
        empty.Size() == drawn.Size() ? DifferentPixels(empty, drawn) : 0;
    printf("    scene TR terrain covers %zu pixels\n", static_cast<size_t>(terrainPixels));
    check(terrainPixels >= TerrainSceneMinTerrainPixels,
          "scene TR terrain covers the lower screen once it is drawn");
}

} // namespace sandbox
