#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>
#include <MeshSource/MeshSourceData.h>

#include "MeshImportKeep.h"

// 스킨 메시 재임포트가 남길 LOD의 본 번호 맞추기다(Docs/Design/MeshEditor 10장 MXD19).
namespace rocks {

class SkeletalMesh;
struct BoneHierarchy;

namespace skeletal_mesh_import {

// 본 번호를 고쳐 출력 bulk에 다시 쓴 원본이다(lod = 옛 LOD 번호).
struct RemappedLodSource {
    explicit RemappedLodSource(Allocator& allocator) noexcept
        : source(allocator), bakedSource(allocator) {
    }

    uint32 lod = 0;
    MeshSourceData source;
    MeshSourceData bakedSource;
};

// mesh(output의 옛 값)에서 남길 LOD를 고르고, 본 번호가 바뀌었으면 그 LOD의 원본 영향을 이름으로
// 다시 맞춰 remapped에 둔다. 영향이 쓰는 본이 bones에 없는 LOD는 빼고 KeptLodDropped 경고를
// 남긴다(UE RestoreExistingSkelMeshData — detail = 옛 LOD 번호).
//
// 오류: 원본 읽기·쓰기 실패와 할당 실패는 그 오류고 진단은 context.Fail로 남긴다.
Result<void> KeepSkeletalLods(AssetImportContext& context, ObjectHandle output, NamePool& names,
                              const BoneHierarchy& bones, usize importedCount, Allocator& allocator,
                              mesh_import::KeptLods& kept,
                              Array<RemappedLodSource>& remapped) noexcept;

} // namespace skeletal_mesh_import
} // namespace rocks
