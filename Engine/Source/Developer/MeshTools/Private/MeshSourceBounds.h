#pragma once

#include <AssetRuntime/AssetBoundsExtension.h>

// 메시 원본에서 지역 bounds를 구하는 확장이다(Docs/Design/WorldStreaming 2.5.1절).
namespace rocks::mesh_source_bounds {

extern const AssetBoundsHook StaticMeshBoundsHook;
extern const AssetBoundsHook SkeletalMeshBoundsHook;

} // namespace rocks::mesh_source_bounds
