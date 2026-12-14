#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

// 장면 SC(whole-scene 그림자 캐시 — Docs/Design/Renderer 43.5c절 BW3a·43.5d절 BW3b)다. 수신 벽,
// 정적 상자 A(spot 근처 — point 영향 밖), Movable 상자 B, 그림자 spot·point·directional 하나씩을
// 멈춘 카메라로 프레임 여덟 그린다: (1) 추가, (2) 변경 없음, (3) B 이동, (4) A 이동, (5) 변경
// 없음(A 이동 다음 프레임 — 이전 변환 맞춤은 모양 변경이 아니다), (6) directional 방향 변경,
// (7)·(8) 변경 없음. 캐시 켬 run(local·CSM 모두)과 끔 run을 같은 순서로 그린다.
namespace sandbox {

inline constexpr rocks::uint32 ShadowCacheSceneFrames = 8;

// run readback이다. frames는 run이 프레임마다 하나씩 채운다(ShadowCacheSceneFrames개).
struct ShadowCacheSceneReadback {
    // 프레임 하나: 표시 텍스처(RGBA8 sRGB), 그림자 atlas(D16 — atlasSize² × 2 byte), 그림자
    // view마다 (종류, 캐시 방식, 정적 상자 A가 그 view의 정적 시전 목록에 있는가)
    // 값(render::ShadowViewKind· ShadowCacheMode의 uint8, 0·1)이다.
    struct Frame {
        explicit Frame(rocks::Allocator& allocator) noexcept
            : display(allocator), atlas(allocator), kinds(allocator), modes(allocator),
              staticBox(allocator) {
        }

        rocks::Array<rocks::uint8> display;
        rocks::Array<rocks::uint8> atlas;
        rocks::Array<rocks::uint8> kinds;
        rocks::Array<rocks::uint8> modes;
        rocks::Array<rocks::uint8> staticBox;
    };

    explicit ShadowCacheSceneReadback(rocks::Allocator& allocator) noexcept : frames(allocator) {
    }

    bool present = false;
    bool cacheEnabled = false;
    rocks::IntVec2 size;
    rocks::Array<Frame> frames;
};

using ShadowCacheSceneCheck = void (*)(bool, const char*) noexcept;

// (a) 프레임마다 두 run의 표시 byte가 같고 atlas는 D16 한 단계 안이다(래스터라이저 위치 반올림).
// (b) 켬 run의 view 방식: (1) 모두 Refresh, (4)
// 정적 상자 A가 직전·이번 프레임의 정적 시전 목록에 있는 view만 Refresh, (6) CSM 단 Uncached(방향
// 변경 — 항목 무효화)·local Reuse, (7) CSM 단 Refresh, 나머지 Reuse. 끔 run은 모두 Uncached다. (c)
// spot 하나·point 면 여섯·CSM 단 하나 이상이 있고, 상자 A가 어느 view의 정적 시전 목록에 있다.
void CheckShadowCacheScene(const ShadowCacheSceneReadback& cached,
                           const ShadowCacheSceneReadback& uncached,
                           ShadowCacheSceneCheck check) noexcept;

} // namespace sandbox
