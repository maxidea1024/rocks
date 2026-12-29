#pragma once

#include <Base/Types.h>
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
// Done이 된 뒤에는 준비한 것을 렌더러 프레임 RenderMeshPrepareKeepFrames번 동안만 들고 있다. 그
// 안에 메시를 바꾸거나, 아직 바꿀 수 없으면 같은 요청을 다시 보낸다. 렌더러 프레임은 장면과
// 상관없이 센다. 이 장면을 그리지 않는 동안에도 지나간다.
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

// 요청이 끝난 뒤 준비한 것을 들고 있는 렌더러 프레임 수다.
inline constexpr uint64 RenderMeshPrepareKeepFrames = 120;

} // namespace rocks::render
