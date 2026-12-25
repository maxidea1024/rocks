#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/RadiaWorldProbeLayout.h>

// world probe 캐시의 상태를 되읽어 보는 검사다(Docs/Design/Renderer 37.5n절 9, 장면 RG가 쓴다).
namespace sandbox {

// 되읽은 버퍼다(배치는 Shared/RadiaWorldProbeLayout.h). 이번 갱신의 칸과 그 앞 갱신의 칸이다.
struct RadiaWorldProbeState {
    explicit RadiaWorldProbeState(rocks::Allocator& allocator) noexcept
        : cells(allocator), previousCells(allocator), state(allocator) {
    }

    rocks::render::RadiaWorldProbeLayout layout;
    rocks::uint32 number = 0;
    rocks::Array<rocks::uint8> cells;
    rocks::Array<rocks::uint8> previousCells;
    rocks::Array<rocks::uint8> state;
};

// 버퍼마다의 byte 수다.
rocks::usize RadiaWorldProbeCellBytes(const rocks::render::RadiaWorldProbeLayout& layout) noexcept;
rocks::usize RadiaWorldProbeStateBytes(const rocks::render::RadiaWorldProbeLayout& layout) noexcept;

using RadiaWorldProbeCheckFn = void (*)(bool, const char*) noexcept;

// 번호가 겹치지 않고, 내준 자리가 쓰는 자리와 빈 자리의 합이고, keepFrames 넘게 쓰지 않은 probe가
// 없는가다. settled면 화면이 쓰는 probe를 모두 추적했는가도 본다.
void CheckRadiaWorldProbeState(const RadiaWorldProbeState& state, rocks::uint32 keepFrames,
                               bool settled, RadiaWorldProbeCheckFn check) noexcept;

// 앞 갱신의 카메라에서 이번 카메라로 옮겨도 같은 자리의 probe가 번호를 잇는가다.
void CheckRadiaWorldProbeMove(const RadiaWorldProbeState& state, const rocks::Vec3d& previousCamera,
                              const rocks::Vec3d& camera, RadiaWorldProbeCheckFn check) noexcept;

} // namespace sandbox
