#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

// 장면 SC(whole-scene 그림자 캐시 — Docs/Design/Renderer 43.5c절 BW3a)다. 수신 벽, 정적 상자 A(spot
// 근처 — point 영향 밖), Movable 상자 B, 그림자 spot·point 하나씩을 프레임 다섯으로 그린다: (1)
// 추가, (2) 변경 없음, (3) B 이동, (4) A 이동, (5) 변경 없음(A 이동 다음 프레임 — 이전 변환 맞춤은
// 모양 변경이 아니다). 캐시 켬 run과 끔 run을 같은 순서로 그린다.
namespace sandbox {

inline constexpr rocks::uint32 ShadowCacheSceneFrames = 5;

// run readback이다. frames는 run이 프레임마다 하나씩 채운다(ShadowCacheSceneFrames개).
struct ShadowCacheSceneReadback {
    // 프레임 하나: 표시 텍스처(RGBA8 sRGB), 그림자 atlas(D16 — atlasSize² × 2 byte), 그림자
    // view마다 (종류, 캐시 방식) 값(render::ShadowViewKind·ShadowCacheMode의 uint8)이다.
    struct Frame {
        explicit Frame(rocks::Allocator& allocator) noexcept
            : display(allocator), atlas(allocator), kinds(allocator), modes(allocator) {
        }

        rocks::Array<rocks::uint8> display;
        rocks::Array<rocks::uint8> atlas;
        rocks::Array<rocks::uint8> kinds;
        rocks::Array<rocks::uint8> modes;
    };

    explicit ShadowCacheSceneReadback(rocks::Allocator& allocator) noexcept : frames(allocator) {
    }

    bool present = false;
    bool cacheEnabled = false;
    rocks::IntVec2 size;
    rocks::Array<Frame> frames;
};

using ShadowCacheSceneCheck = void (*)(bool, const char*) noexcept;

// (a) 프레임마다 두 run의 atlas·표시 byte가 같다. (b) 켬 run의 local view 방식: 1 Refresh, 2·3
// Reuse, 4 spot Refresh·point 면 Reuse, 5 Reuse. 끔 run은 모두 Uncached다. CSM 단은
// 없다(directional 없음).
void CheckShadowCacheScene(const ShadowCacheSceneReadback& cached,
                           const ShadowCacheSceneReadback& uncached,
                           ShadowCacheSceneCheck check) noexcept;

} // namespace sandbox
