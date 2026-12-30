#pragma once

#include "MaterialSceneShadingModels.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/VoxelConeTracing.h>

// 장면 VR(voxel 시간 분할 재조명 — Docs/Design/Renderer 36.6b절 BW5b·36.6c절 BW5c)이다. 바닥과
// 상자 둘에 directional 빛을 주고 모드 1·bounce 1·재조명 예산 VoxelRelightSceneBudget으로 그린다.
// 프레임 0에 모두 주입하고 프레임 1에 상자 하나를 옮긴 뒤, 대기 brick이 0이 될 때까지 프레임을 더
// 그린다. 동적 run은 옮기는 상자가 Movable이고(동적 층) local 광원이 rect다(36.10절). 상자와 함께
// local 광원도 옮긴다(36.7.7절 — 옛 자리와 새 자리에 닿는 brick이 대기 표로 간다). 전파 run은
// bounce 2다: 대기 표가 빈 뒤 한 번 더 돌아 처음부터 모두 주입한 것과 같은 값으로 모인다.
namespace sandbox {

inline constexpr rocks::uint32 VoxelRelightSceneBudget = 4;
// 전파 run의 예산이다(모든 brick을 두 번 돈다).
inline constexpr rocks::uint32 VoxelRelightSceneBounceBudget = 32;
// 대기가 비기를 기다리는 프레임 상한이다.
inline constexpr rocks::uint32 VoxelRelightSceneMaxFrames = 48;
// 상자를 옮기는 프레임(0부터)이다.
inline constexpr rocks::uint32 VoxelRelightSceneMoveFrame = 1;

struct VoxelRelightSceneReadback {
    explicit VoxelRelightSceneReadback(rocks::Allocator& allocator) noexcept
        : firstAtlas(allocator), pending(allocator), injected(allocator), voxel(allocator) {
    }

    bool present = false;
    // 옮기는 상자가 Movable(동적 층 — 36.6c절 BW5c)인 run인가다.
    bool movable = false;
    rocks::render::VoxelConeTracingSettings settings;
    // 상자를 옮긴 프레임의 voxel화 갱신 수와 그 가운데 동적 층(brick pool 뒤 ¼) 수다.
    rocks::uint32 movedUpdates = 0;
    rocks::uint32 movedDynamicUpdates = 0;
    // 프레임 0의 opacity atlas(정적 brick이 옮긴 뒤에도 같은지 본다)다.
    rocks::Array<rocks::uint8> firstAtlas;
    // 프레임마다 그린 뒤의 대기 brick 수와 그 프레임에 주입한 brick 수다.
    rocks::Array<rocks::uint32> pending;
    rocks::Array<rocks::uint32> injected;
    // 대기가 0이 된 프레임(0부터, 없으면 VoxelRelightSceneMaxFrames)과 그 프레임의 voxel 자원
    // readback(atlas·페이지 표·재질·radiance·광원·창 원점)이다.
    rocks::uint32 drainedFrame = VoxelRelightSceneMaxFrames;
    VoxelSceneViewReadback voxel;
};

using VoxelRelightSceneCheck = void (*)(bool, const char*) noexcept;

// (a) 상자를 옮긴 프레임의 대기 수가 예산보다 크다(나눠 주입한다). (b) 그 뒤 프레임마다 주입
// brick은 예산 이하이고 대기는 줄어든다. (c) 상한 안에 대기가 0이 된다. (d) 그 프레임의 radiance가
// CPU 주입 참조와 맞는다(장면 V 대조 규칙 — 두 층 표본). (e) 동적 run은 옮긴 프레임의 voxel화
// 갱신이 모두 동적 층이고 정적 brick의 opacity byte가 프레임 0과 같다. 정적 run은 모두 정적
// 층이다. (f) 전파 run은 (a)와 대기가 줄어드는 것을 보지 않고 전파 radiance를 CPU 전파 참조와
// 대조한다.
void CheckVoxelRelightScene(const char* label, const VoxelRelightSceneReadback& run,
                            VoxelRelightSceneCheck check) noexcept;

} // namespace sandbox
