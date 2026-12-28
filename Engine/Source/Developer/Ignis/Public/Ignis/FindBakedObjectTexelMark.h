#pragma once

#include <IgnisCore/Lightmap/LightmapTexelMarkSet.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 구웠지만 atlas에 자리가 없는 컴포넌트의 texel 상태다(Docs/Design/Ignis 14.19.6절). marks는
// ReadLightmapTexelMarks가 읽은 것이다. LOD가 여럿이면 가장 앞 LOD의 것이고, 목록에 없으면(굽지
// 않았거나 atlas가 있다) Outside다. 게임 스레드에서 부른다.
//
// 사용 예: RenderUnbuiltLightmapQuery(WorldIntegration)의 예를 본다. 값은
// render::RenderLightmapTexelMark와 같다.
ROCKS_IGNIS_API ignis::LightmapTexelMark
FindBakedObjectTexelMark(World& world, const ignis::LightmapTexelMarkSet& marks,
                         ObjectHandle component) noexcept;

} // namespace rocks
