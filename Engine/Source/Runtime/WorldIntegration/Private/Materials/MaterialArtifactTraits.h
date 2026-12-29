// 쿠킹한 머티리얼의 셰이더 특성을 읽는다(WorldIntegration 내부).
#pragma once

#include <Core/Containers/Span.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>

namespace rocks {

// artifact마다 특성을 읽어 visit(const material::MaterialShaderTraitsFixed&)를 부른다. 특성은
// 셰이더 형식마다 다를 수 있다(IsMobile 스위치의 한쪽에만 WPO를 이은 머티리얼). 읽지 못한
// artifact는 렌더러가 엔진 기본 머티리얼(불투명)로 바꾸므로 건너뛴다.
//
// 사용 예:
//   bool usesWpo = false;
//   ForEachArtifactTraits(desc.artifacts, [&](const material::MaterialShaderTraitsFixed& traits) {
//       usesWpo = usesWpo || traits.usesWpo;
//   });
template <class Visitor>
void ForEachArtifactTraits(Span<const material::MaterialArtifact> artifacts,
                           Visitor visit) noexcept {
    for (const material::MaterialArtifact& artifact : artifacts) {
        material::MaterialShaderTraitsFixed traits;
        usize consumed = 0;
        if (material::ReadMaterialShaderTraitsFixed(artifact.traits.View(), traits, consumed)) {
            visit(traits);
        }
    }
}

} // namespace rocks
