#pragma once

#include <Core/Result.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/GraphTypes.h>
#include <RenderGraph/RenderGraph.h>

namespace rocks::render {

// 그림자를 읽는 pass가 묶는 가상 그림자의 자원이다(Docs/Design/VirtualShadows 8.3절). 조명, 반투명,
// 물, 안개, 구름, 대기의 pass 입력이 하나씩 갖는다.
//
// 사용 예:
//   parameters->forwardLight.virtualShadowPages.view = reads.pages;
//   parameters->forwardLight.virtualShadowPool.texture = reads.pool;
//   DeclareVirtualShadowReads(reads, graphics::ResourceAccess::SrvGraphics, accesses);
struct VirtualShadowReads {
    // 페이지 표와, 그 끝에 이어진 이 화면의 맵 자료(raw)다. null이면 안 된다. 셰이더는 이 버퍼의
    // 크기로 맵이 있는지 안다.
    GraphBufferView pages;
    // 깊이의 풀이다. 가상 그림자를 쓰지 않는 화면은 null이다. 장치가 0인 텍스처로
    // 대신하고(RenderBase 9.13절) 셰이더는 읽지 않는다.
    GraphTexture pool;
};

// 가상 그림자를 쓰지 않는 화면이 묶는 것이다: 맵 하나보다 작은 버퍼와 빈 풀. 오류: 그래프 자원 생성
// 실패.
ROCKS_RENDERER_API Result<VirtualShadowReads>
CreateEmptyVirtualShadowReads(RenderGraph& graph) noexcept;

// pass가 읽는 것을 선언한다. access는 SrvGraphics 또는 SrvCompute다. 파라미터에서 모으는
// pass(CollectGraphPassAccesses)는 부르지 않는다.
ROCKS_RENDERER_API void DeclareVirtualShadowReads(const VirtualShadowReads& reads,
                                                  graphics::ResourceAccess access,
                                                  GraphPassAccesses& accesses) noexcept;

} // namespace rocks::render
