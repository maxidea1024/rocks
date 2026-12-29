// 쿠킹한 머티리얼의 셰이더 특성을 읽는다(WorldIntegration 내부).
#pragma once

#include <Core/Containers/Span.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>

namespace rocks {

// 첫 artifact의 특성을 읽는다(특성은 모든 artifact가 같다). 읽지 못하면 렌더러가 엔진 기본
// 머티리얼(불투명)로 바꾸므로 거짓이다.
inline bool ReadArtifactTraits(Span<const material::MaterialArtifact> artifacts,
                               material::MaterialShaderTraitsFixed& out) noexcept {
    usize consumed = 0;
    return !artifacts.IsEmpty() &&
           material::ReadMaterialShaderTraitsFixed(artifacts[0].traits.View(), out, consumed);
}

} // namespace rocks
