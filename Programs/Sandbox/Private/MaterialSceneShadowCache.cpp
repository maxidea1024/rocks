#include "MaterialSceneShadowCache.h"

#include <Renderer/ShadowSetup.h>

#include <stdio.h>
#include <string.h>

// 장면 SC(whole-scene 그림자 캐시 — Docs/Design/Renderer 43.5c절 BW3a) 대조다.
namespace sandbox {

namespace {

// 프레임 번호(0부터)다: 추가, 변경 없음, Movable 상자 이동, 정적 상자 이동, 변경 없음.
constexpr rocks::uint32 SceneScFirstFrame = 0;
constexpr rocks::uint32 SceneScStaticMovedFrame = 3;

bool SceneScSameBytes(const rocks::Array<rocks::uint8>& a,
                      const rocks::Array<rocks::uint8>& b) noexcept {
    return !a.IsEmpty() && a.Size() == b.Size() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

rocks::uint8 SceneScMode(rocks::render::ShadowCacheMode mode) noexcept {
    return static_cast<rocks::uint8>(mode);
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
    for (rocks::uint32 frame = 0; frame < ShadowCacheSceneFrames; ++frame) {
        const ShadowCacheSceneReadback::Frame& on = cached.frames[frame];
        const ShadowCacheSceneReadback::Frame& off = uncached.frames[frame];
        const bool atlasSame = SceneScSameBytes(on.atlas, off.atlas);
        const bool displaySame = SceneScSameBytes(on.display, off.display);
        rocks::uint32 spots = 0;
        rocks::uint32 faces = 0;
        rocks::uint32 wrong = 0;
        rocks::uint32 uncachedWrong = 0;
        for (rocks::usize view = 0; view < on.kinds.Size(); ++view) {
            const rocks::uint8 kind = on.kinds[view];
            const rocks::uint8 mode = on.modes[view];
            const bool spot = kind == static_cast<rocks::uint8>(ShadowViewKind::Spot);
            spots += spot ? 1u : 0u;
            faces += kind == static_cast<rocks::uint8>(ShadowViewKind::PointFace) ? 1u : 0u;
            rocks::uint8 expected = SceneScMode(ShadowCacheMode::Reuse);
            if (frame == SceneScFirstFrame || (frame == SceneScStaticMovedFrame && spot)) {
                expected = SceneScMode(ShadowCacheMode::Refresh);
            }

            if (mode != expected) {
                ++wrong;
                printf("    scene SC frame %u view %u: kind %u mode %u expected %u\n", frame + 1,
                       static_cast<rocks::uint32>(view), kind, mode, expected);
            }
        }

        for (const rocks::uint8 mode : off.modes) {
            uncachedWrong += mode != SceneScMode(ShadowCacheMode::Uncached) ? 1u : 0u;
        }

        printf("    scene SC frame %u: spot %u, point faces %u, wrong modes %u (uncached run %u), "
               "atlas %s, display %s\n",
               frame + 1, spots, faces, wrong, uncachedWrong, atlasSame ? "same" : "DIFFERENT",
               displaySame ? "same" : "DIFFERENT");
        check(spots == 1 && faces == rocks::render::ShadowPointFaceCount,
              "scene SC has one spot and six point faces");
        check(wrong == 0 && uncachedWrong == 0,
              "scene SC caches static shadow depth (refresh on add and static move, reuse "
              "otherwise, including the frame after the move)");
        check(atlasSame, "scene SC cached shadow atlas equals the uncached atlas");
        check(displaySame, "scene SC cached shadows draw the same picture");
    }
}

} // namespace sandbox
