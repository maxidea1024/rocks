#include "MaterialSceneShadowCache.h"

#include <Renderer/ShadowSetup.h>

#include <stdio.h>
#include <string.h>

// 장면 SC(whole-scene 그림자 캐시 — Docs/Design/Renderer 43.5c절 BW3a·43.5d절 BW3b) 대조다.
namespace sandbox {

namespace {

// 프레임 번호(0부터)다: 추가, 변경 없음, Movable 상자 이동, 정적 상자 이동, 변경 없음, directional
// 방향 변경, 변경 없음 둘.
constexpr rocks::uint32 SceneScFirstFrame = 0;
constexpr rocks::uint32 SceneScStaticMovedFrame = 3;
constexpr rocks::uint32 SceneScSunTurnedFrame = 5;
// 캐시 켬·끔 atlas의 허용 차이(D16 단계)다. 캐시는 정적 깊이를 캐시 텍스처 원점에 그려 atlas 타일로
// 복사하므로, 깊이 보간이 화면 위치에 따라 다른 래스터라이저(lavapipe)에서는 같은 삼각형이 한 단계
// 다르게 반올림될 수 있다(43.5d절 BW3b 기록). 캐시가 틀리면 차이가 크다(상자 이동 40 cm).
constexpr rocks::uint32 SceneScAtlasToleranceSteps = 1;

// 두 D16 atlas의 다른 texel 수와 가장 큰 차이(단계)다.
struct SceneScAtlasDifference {
    rocks::uint32 texels = 0;
    rocks::uint32 largest = 0;
};

SceneScAtlasDifference SceneScCompareAtlas(const rocks::Array<rocks::uint8>& a,
                                           const rocks::Array<rocks::uint8>& b) noexcept {
    SceneScAtlasDifference difference;
    for (rocks::usize at = 0; at + 1 < a.Size(); at += 2) {
        const rocks::int32 left = a[at] | (a[at + 1] << 8);
        const rocks::int32 right = b[at] | (b[at + 1] << 8);
        const rocks::uint32 step =
            static_cast<rocks::uint32>(left > right ? left - right : right - left);
        difference.texels += step != 0 ? 1u : 0u;
        difference.largest = step > difference.largest ? step : difference.largest;
    }

    return difference;
}

bool SceneScSameBytes(const rocks::Array<rocks::uint8>& a,
                      const rocks::Array<rocks::uint8>& b) noexcept {
    return !a.IsEmpty() && a.Size() == b.Size() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

rocks::uint8 SceneScMode(rocks::render::ShadowCacheMode mode) noexcept {
    return static_cast<rocks::uint8>(mode);
}

// 켬 run의 기대 방식이다(view 순서는 프레임마다 같다 — 같은 광원·멈춘 카메라).
rocks::uint8 SceneScExpectedMode(const ShadowCacheSceneReadback& cached, rocks::uint32 frame,
                                 rocks::usize view) noexcept {
    using rocks::render::ShadowCacheMode;
    const bool cascade = cached.frames[frame].kinds[view] ==
                         static_cast<rocks::uint8>(rocks::render::ShadowViewKind::Cascade);
    if (frame == SceneScFirstFrame) {
        return SceneScMode(ShadowCacheMode::Refresh);
    }

    if (frame == SceneScStaticMovedFrame) {
        const rocks::Array<rocks::uint8>& before = cached.frames[frame - 1].staticBox;
        const bool listed = cached.frames[frame].staticBox[view] != 0 ||
                            (view < before.Size() && before[view] != 0);
        return SceneScMode(listed ? ShadowCacheMode::Refresh : ShadowCacheMode::Reuse);
    }

    if (cascade && frame == SceneScSunTurnedFrame) {
        return SceneScMode(ShadowCacheMode::Uncached);
    }

    if (cascade && frame == SceneScSunTurnedFrame + 1) {
        return SceneScMode(ShadowCacheMode::Refresh);
    }

    return SceneScMode(ShadowCacheMode::Reuse);
}

} // namespace

void CheckShadowCacheScene(const ShadowCacheSceneReadback& cached,
                           const ShadowCacheSceneReadback& uncached,
                           ShadowCacheSceneCheck check) noexcept {
    const bool present = cached.present && uncached.present &&
                         cached.frames.Size() == ShadowCacheSceneFrames &&
                         uncached.frames.Size() == ShadowCacheSceneFrames;
    check(present, "scene SC runs read back every frame");
    if (!present) {
        return;
    }

    using rocks::render::ShadowCacheMode;
    using rocks::render::ShadowViewKind;
    rocks::uint32 boxListed = 0;
    for (rocks::uint32 frame = 0; frame < ShadowCacheSceneFrames; ++frame) {
        const ShadowCacheSceneReadback::Frame& on = cached.frames[frame];
        const ShadowCacheSceneReadback::Frame& off = uncached.frames[frame];
        const bool atlasSized = !on.atlas.IsEmpty() && on.atlas.Size() == off.atlas.Size();
        const SceneScAtlasDifference atlasDifference =
            atlasSized ? SceneScCompareAtlas(on.atlas, off.atlas) : SceneScAtlasDifference{};
        const bool atlasClose = atlasSized && atlasDifference.largest <= SceneScAtlasToleranceSteps;
        const bool displaySame = SceneScSameBytes(on.display, off.display);
        rocks::uint32 spots = 0;
        rocks::uint32 faces = 0;
        rocks::uint32 cascades = 0;
        rocks::uint32 wrong = 0;
        rocks::uint32 uncachedWrong = 0;
        for (rocks::usize view = 0; view < on.kinds.Size(); ++view) {
            const rocks::uint8 kind = on.kinds[view];
            const rocks::uint8 mode = on.modes[view];
            spots += kind == static_cast<rocks::uint8>(ShadowViewKind::Spot) ? 1u : 0u;
            faces += kind == static_cast<rocks::uint8>(ShadowViewKind::PointFace) ? 1u : 0u;
            cascades += kind == static_cast<rocks::uint8>(ShadowViewKind::Cascade) ? 1u : 0u;
            boxListed += on.staticBox[view];
            const rocks::uint8 expected = SceneScExpectedMode(cached, frame, view);
            if (mode != expected) {
                ++wrong;
                printf("    scene SC frame %u view %u: kind %u mode %u expected %u\n", frame + 1,
                       static_cast<rocks::uint32>(view), kind, mode, expected);
            }
        }

        for (const rocks::uint8 mode : off.modes) {
            uncachedWrong += mode != SceneScMode(ShadowCacheMode::Uncached) ? 1u : 0u;
        }

        printf("    scene SC frame %u: spot %u, point faces %u, cascades %u, wrong modes %u "
               "(uncached run %u), atlas %u texels differ (largest %u steps), display %s\n",
               frame + 1, spots, faces, cascades, wrong, uncachedWrong, atlasDifference.texels,
               atlasDifference.largest, displaySame ? "same" : "DIFFERENT");
        check(spots == 1 && faces == rocks::render::ShadowPointFaceCount && cascades > 0,
              "scene SC has one spot, six point faces and the cascades");
        check(on.kinds.Size() == off.kinds.Size(), "scene SC runs have the same shadow views");
        check(wrong == 0 && uncachedWrong == 0,
              "scene SC caches static shadow depth (refresh on add, static move and the frame "
              "after a cascade direction change, reuse otherwise)");
        check(atlasClose,
              "scene SC cached shadow atlas matches the uncached atlas within one depth step");
        check(displaySame, "scene SC cached shadows draw the same picture");
    }

    check(boxListed > 0, "scene SC static box casts into a cached shadow view");
}

} // namespace sandbox
