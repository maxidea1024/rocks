#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Object/StructRefArray.h>

// 천 없는 메시의 천 데이터다(렌더 검증의 clothing 인자 — Docs/Design/ClothSimulation 7.7.4절).
// Mesh·MeshTools 시험이 함께 쓴다.
namespace rocks::mesh_test {

inline const StructRefArray<ClothingData>& NoClothing() noexcept {
    static SystemAllocator allocator;
    static const StructRefArray<ClothingData> empty(allocator);
    return empty;
}

} // namespace rocks::mesh_test
