#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Renderer/VirtualShadowMeshReference.h>

namespace rocks::virtual_shadow_test {

// draws의 구간을 GPU처럼 편 것이다. 묶음이 배치의 약속을 어기거나 할당에 실패하면 빈다.
//
// 사용 예:
//   const auto candidates = CandidatesOf(draws, allocator);
//   REQUIRE(candidates.Size() == expected);
inline Array<render::VirtualShadowMeshCandidate>
CandidatesOf(const render::VirtualShadowMeshDraws& draws, Allocator& allocator) noexcept {
    Array<render::VirtualShadowMeshCandidate> out(allocator);
    if (!render::ExpandVirtualShadowMeshRuns(draws.View(), out)) {
        out.Clear();
    }

    return out;
}

} // namespace rocks::virtual_shadow_test
