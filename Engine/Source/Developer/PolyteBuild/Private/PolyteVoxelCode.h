#pragma once

#include <Core/Containers/Span.h>

#include "PolyteClusterCode.h"

// voxel cluster의 brick을 page에 적는다(Docs/Design/Polyte 10.4절).
namespace rocks::polyte_build {

// voxel cluster 하나가 가질 수 있는 voxel 수다. 속성이 많은 메시(UV 채널 넷 이상)는 상한을 다 쓰면
// 루트 page보다 커지므로 적다. 64보다 작지 않다.
ROCKS_POLYTEBUILD_API uint32 ClusterVoxelLimit(const PolyteVertexFormat& format) noexcept;

// brick 자리의 최솟값, 자료 크기, 상자, 본을 잰다.
void MeasureBricks(const PolyteClusterSet& set, const PolyteCluster& cluster, bool skinned,
                   ClusterCode& out) noexcept;

// 0으로 채운 words(code.positionWords개)에 적는다.
void WriteBricks(const PolyteClusterSet& set, const PolyteCluster& cluster, const ClusterCode& code,
                 Span<uint32> words) noexcept;

// brick마다의 본 번호를 0으로 채운 words에 이어 적는다.
void WriteBrickBones(const PolyteClusterSet& set, const PolyteCluster& cluster,
                     const ClusterCode& code, Span<uint32> words) noexcept;

} // namespace rocks::polyte_build
