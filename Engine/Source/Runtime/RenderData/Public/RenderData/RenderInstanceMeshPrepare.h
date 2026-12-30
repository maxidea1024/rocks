#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshPrepare.h>

namespace rocks::render {

// 인스턴스가 곧 바꿀 메시를 광선 장면에 미리 준비하는 요청이다(Docs/Design/Renderer 53.14.8절).
// 같은 메시로 RenderInstanceMeshUpdate를 보내기 전에 한 번 보낸다. 같은 인스턴스의 새 요청은 앞의
// 요청을 Cancelled로 끝내고 대신한다.
//
// 요청이 끝나거나 게임이 취소할 때까지 렌더러가 mesh와 머티리얼을 쓴다. 그 전에 지우려면 먼저
// Cancel을 부른다.
struct RenderInstanceMeshPrepare {
    RenderInstanceId id;
    RenderMeshId mesh;
    // mesh의 section마다 하나다. 규칙은 RenderInstanceDesc와 같다.
    Span<const RenderMaterialId> sectionMaterials;
    // null이 아니다.
    SharedPtr<RenderMeshPrepareSource> source;
};

} // namespace rocks::render
