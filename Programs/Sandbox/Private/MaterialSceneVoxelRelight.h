#pragma once

#include "MaterialSceneShadingModels.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/VoxelConeTracing.h>

// 장면 VR(voxel 시간 분할 재조명 — Docs/Design/Renderer 36.6b절 BW5b)이다. 바닥과 상자 둘에
// directional 빛을 주고 모드 1·bounce 1·재조명 예산 VoxelRelightSceneBudget으로 그린다. 프레임 0에
// 모두 주입하고 프레임 1에 상자 하나를 옮긴 뒤, 대기 brick이 0이 될 때까지 프레임을 더 그린다.
namespace sandbox {

inline constexpr rocks::uint32 VoxelRelightSceneBudget = 4;
// 대기가 비기를 기다리는 프레임 상한이다.
inline constexpr rocks::uint32 VoxelRelightSceneMaxFrames = 48;
// 상자를 옮기는 프레임(0부터)이다.
inline constexpr rocks::uint32 VoxelRelightSceneMoveFrame = 1;

struct VoxelRelightSceneReadback {
    explicit VoxelRelightSceneReadback(rocks::Allocator& allocator) noexcept
        : pending(allocator), injected(allocator), voxel(allocator) {
    }

    bool present = false;
    rocks::render::VoxelConeTracingSettings settings;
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
// CPU 주입 참조와 맞는다(장면 V 대조 규칙).
void CheckVoxelRelightScene(const char* label, const VoxelRelightSceneReadback& run,
                            VoxelRelightSceneCheck check) noexcept;

} // namespace sandbox
