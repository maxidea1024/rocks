#pragma once

#include <Core/Hash/ContentHash.h>
#include <Object/AssetId.h>

namespace rocks {

// 라이트맵을 굽는 물체가 쓰는 메시와, 구운 UV를 정한 값의 키다(ComputeStaticMeshLightmapUvKey).
// 굽는 동안 메시를 고쳤을 때 미리보기의 자리가 아직 맞는지 견준다(Docs/Design/Ignis 14.20.9절).
struct BakeLightmapMesh {
    AssetId mesh;
    ContentHash uvKey;

    friend bool operator==(const BakeLightmapMesh&, const BakeLightmapMesh&) noexcept = default;
};

} // namespace rocks
