#pragma once

#include <RenderData/RenderRequest.h>
#include <RenderData/RenderRequestSource.h>

namespace rocks::render {

// 인스턴스의 메시를 곧 바꾸려고 광선 장면에 필요한 것을 미리 만드는 요청의
// 상태다(Docs/Design/Renderer 53.14.8절). SceneChangeList::meshPrepares로 보낸다. 끝나면 게임
// lane이 같은 메시로 RenderInstanceMeshUpdate를 보낸다. 그러면 교체한 프레임에도 광선 그림자와
// 반사가 끊기지 않는다.
//
// 광선 장면이 없거나, 미리 만들 수 없는 메시거나, 너무 오래 걸려도 Done이다. 화면이 있는 packet을
// 120번 그리기 전에는 끝난다. 화면을 그리지 않는 동안에는 Waiting에 머문다.
//
// 사용 예:
//   auto prepare = SharedPtr<render::RenderMeshPrepare>::TryMake(allocator);
//   auto source = SharedPtr<render::RenderMeshPrepareSource>::TryMake(allocator, prepare.Value());
//   const render::RenderInstanceMeshPrepare request{id, mesh, materials, source.Value()};
//   changes.meshPrepares = Span<const render::RenderInstanceMeshPrepare>(&request, 1);
//   ...
//   if (prepare.Value()->State() != render::RenderRequestState::Waiting) { SwapMesh(); }
//
// Failed여도 교체를 보낼 수 있다. Error의 뜻은 다음과 같다.
// - NotFound: 인스턴스, 장면, 렌더러 가운데 하나가 사라졌다.
// - InvalidArgument: 맞지 않는 요청이다. 렌더러가 Error를 남긴다.
// - OutOfMemory 등: 요청을 받는 동안의 오류다.
//
// 스레드: 모든 함수를 아무 스레드에서나 부를 수 있다.
using RenderMeshPrepare = RenderRequest;
using RenderMeshPrepareSource = RenderRequestSource;

} // namespace rocks::render
