#pragma once

#include <AssetRuntime/BulkData.h>
#include <Object/AssetId.h>

namespace rocks {

// 메시의 굽기 모양을 빌드할 때 읽을 원본 하나와 그것을 담은 패키지다(StaticMeshBakeOccluderInput,
// StaticMeshBakeDisplacement).
struct StaticMeshBakeBulk {
    AssetId package{};
    BulkDataRef ref{};
};

} // namespace rocks
