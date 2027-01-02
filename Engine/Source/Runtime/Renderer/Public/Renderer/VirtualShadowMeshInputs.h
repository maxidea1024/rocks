#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

namespace rocks::render {

struct VirtualShadowMeshDrawView;

// 그리기 하나(VirtualShadowMeshDraws::Draws의 차례)의 간접 인자를 만드는 틀이다.
struct VirtualShadowMeshTemplate {
    // 0이면 그리지 않는다. 메시가 아직 GPU에 없는 그리기도 이렇게 준다.
    uint32 indexCount = 0;
    uint32 firstIndex = 0;
    // 항목 하나의 인스턴스 수다. 입자만 1이 아니다.
    uint32 instances = 1;
};

// CS에 올리는 입력 버퍼에서 부분마다의 시작 word와 전체 크기다. 구간의 묶음은 0부터다. 배치는
// Shared/VirtualShadowMeshLayout.h다.
struct VirtualShadowMeshPlaces {
    uint32 runs = 0;
    uint32 groups = 0;
    uint32 drawLists = 0;
    uint32 lights = 0;
    uint32 cameras = 0;
    uint32 templates = 0;
    uint32 words = 0;
};

ROCKS_RENDERER_API VirtualShadowMeshPlaces
PlaceVirtualShadowMeshInputs(const VirtualShadowMeshDrawView& draws) noexcept;

// 입력을 out(places.words개)에 적는다. templates는 그리기마다 하나다.
//
// 사용 예:
//   const VirtualShadowMeshPlaces places = PlaceVirtualShadowMeshInputs(draws.View());
//   ... places.words개를 할당한다 ...
//   EncodeVirtualShadowMeshInputs(draws.View(), templates, places, words);
ROCKS_RENDERER_API void
EncodeVirtualShadowMeshInputs(const VirtualShadowMeshDrawView& draws,
                              Span<const VirtualShadowMeshTemplate> templates,
                              const VirtualShadowMeshPlaces& places, Span<uint32> out) noexcept;

} // namespace rocks::render
