#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Object/AssetId.h>

namespace rocks::bake_extract {

// 곧은 메시를 스플라인으로 휜 결과다(BakeExtractCache). 나머지 값은 곧은 메시(MeshBuild)의 것을
// 쓴다.
struct BentMeshBuild {
    explicit BentMeshBuild(Allocator& allocator) noexcept
        : lods(allocator), dependencies(allocator) {
    }

    BentMeshBuild(BentMeshBuild&&) noexcept = default;
    BentMeshBuild& operator=(BentMeshBuild&&) noexcept = default;

    // 실제 메시 상자로 만든 곡선의 해시다(MeshAsset::curveHash).
    ContentHash curveHash{};
    Array<StaticMeshBuildResult> lods;
    MeshBuildBounds materialBounds;
    // 곧은 메시의 것이다.
    Array<AssetId> dependencies;
};

} // namespace rocks::bake_extract
