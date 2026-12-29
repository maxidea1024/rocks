#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshPrepare.h>

namespace rocks::render {

// 렌더러가 받은 준비 요청 하나다(Docs/Design/Renderer 53.14.8절). RenderScene이 갖고, 목록에 있는
// 동안 메시와 머티리얼의 사용자를 하나씩 잡는다.
struct RenderMeshPrepareRequest {
    // 이만큼 보아도 준비되지 않으면 끝난 것으로 한다.
    static constexpr uint32 MaxChecks = 120;

    explicit RenderMeshPrepareRequest(Allocator& allocator) noexcept : materials(allocator) {
    }

    RenderInstanceId instance;
    RenderMeshId mesh;
    // 메시의 section마다 하나다(null일 수 있다).
    Array<RenderMaterialId> materials;
    // null이 아니다.
    SharedPtr<RenderMeshPrepareSource> source;
    // 광선 장면이 준비되었는지 본 횟수다.
    uint32 checks = 0;
};

} // namespace rocks::render
