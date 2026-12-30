#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

// 장면 SK(실시간 sky light capture 시간 분할 — Docs/Design/Renderer 43.5e절 BW4)다. 대기와 대기
// 광원(해)이 있는 실시간 capture sky를 시간 분할 켬 렌더러와 끔 렌더러로 같은 순서로 그린다. 프레임
// 0에 더하고 프레임 1에 해 방향을 바꾼다. 켬 run은 프레임 0에 모두 찍고 프레임 1–16이 한 바퀴(2면씩
// — 하늘 3·구름 3·mip 1·필터 8·irradiance 1)이며 프레임 17에 ready cube를 바꾼다.
namespace sandbox {

inline constexpr rocks::uint32 SkyTimeSliceSceneFrames = 18;
// 켬 run의 irradiance가 바뀌는 프레임(상태 11)과 ready cube가 바뀌는 프레임이다.
inline constexpr rocks::uint32 SkyTimeSliceSceneIrradianceFrame = 16;
inline constexpr rocks::uint32 SkyTimeSliceSceneSwapFrame = 17;

// run readback이다. frames는 run이 프레임마다 하나씩 채운다(SkyTimeSliceSceneFrames개).
struct SkyTimeSliceSceneReadback {
    // 프레임 하나: 셰이딩이 읽는 convolved cube(RGBA16F — mip 순, 면 순)와 irradiance(RGBA32F)다.
    struct Frame {
        explicit Frame(rocks::Allocator& allocator) noexcept
            : cube(allocator), irradiance(allocator) {
        }

        rocks::Array<rocks::uint8> cube;
        rocks::Array<rocks::uint8> irradiance;
    };

    explicit SkyTimeSliceSceneReadback(rocks::Allocator& allocator) noexcept : frames(allocator) {
    }

    bool present = false;
    rocks::Array<Frame> frames;
};

using SkyTimeSliceSceneCheck = void (*)(bool, const char*) noexcept;

// (a) 프레임 0은 두 run의 cube·irradiance가 같다. (b) 켬 run의 cube는 프레임 16까지 프레임 0과 같고
// irradiance는 프레임 15까지 같다(해를 바꿔도 한 바퀴 동안 옛 결과를 쓴다). (c) 켬 run의
// irradiance는 프레임 16에, cube는 프레임 17에 끔 run과 byte가 같다(같은 셰이더·같은 입력 —
// 면·mip을 나눠 dispatch해도 texel 값이 같다). (d) 해를 바꾸면 끔 run의 cube가 바뀐다(시험이 변화를
// 본다).
void CheckSkyTimeSliceScene(const SkyTimeSliceSceneReadback& sliced,
                            const SkyTimeSliceSceneReadback& whole,
                            SkyTimeSliceSceneCheck check) noexcept;

} // namespace sandbox
