#pragma once

#include <Core/Result.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>

namespace rocks::render {

// 그림자의 머티리얼 셰이더는 가상 그림자의 풀에도 그린다(Docs/Design/VirtualShadows 5.6절). atlas에
// 그릴 때는 풀을 읽고 쓰지 않지만 자리를 비워 둘 수 없으므로 이 작은 것을 묶는다. 텍스처를 쓰는
// 장치(pixelStores)에서만 부른다. 오류: 할당·그래프 자원 생성 실패.
//
// 사용 예:
//   auto pool = CreateEmptyShadowPool(graph);
//   DeclareShadowPool(*pool.Value(), accesses);
Result<const VirtualShadowDrawParameters*> CreateEmptyShadowPool(RenderGraph& graph) noexcept;

// 풀에 그리는 메시 pass가 읽고 쓰는 것을 선언한다.
void DeclareShadowPool(const VirtualShadowDrawParameters& pool,
                       GraphPassAccesses& accesses) noexcept;

} // namespace rocks::render
