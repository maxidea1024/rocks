#pragma once

#include <Base/Types.h>

namespace rocks {
struct StaticMeshRenderLod;
} // namespace rocks

namespace rocks::editor {

// 렌더 LOD 하나의 UV 채널 수다. 스트림 하나가 채널을 둘까지 갖는다.
//
// 사용 예:
//   const bool hasChannel = channel < CountRenderUvChannels(mesh.renderData.lods[0]);
uint32 CountRenderUvChannels(const StaticMeshRenderLod& lod) noexcept;

} // namespace rocks::editor
