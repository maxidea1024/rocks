#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/SkeletalMeshMorphFile.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/SkeletalMeshImportLod.h>

// 스킨 메시 재임포트가 파일로 따로 넣은 morph target을 새 원본으로 옮기는 단계다
// (Docs/Design/MeshEditor 17.10절 MX9f3 4).
namespace rocks {

class NamePool;

namespace skeletal_mesh_import {

// 옮긴 morph를 더한 LOD 원본 하나다. 명세의 원본 대신 저장한다.
struct KeptLodMorphs {
    explicit KeptLodMorphs(Allocator& allocator) noexcept : source(allocator), files(allocator) {
    }

    uint32 lod = 0;
    // 명세의 bakedSource를 대신하는지다(거짓이면 source).
    bool baked = false;
    MeshSource source;
    // 옮긴 morph의 기록이다.
    Array<SkeletalMeshMorphFile> files;
};

// output(옛 메시)의 기록에 있는 morph를 lods의 같은 LOD로 옮겨 out에 둔다. 옮긴 것이 없는 LOD는
// out에 없다. 옮기지 못한 morph가 있는 LOD마다 ImportedMorphDropped 경고를 남긴다(detail = LOD
// 번호). 옛 원본을 읽지 못한 것도 옮기지 못한 것이다.
//
// 오류: 메시 읽기, 이름, 할당의 오류고 진단은 context.Fail로 남긴다.
Result<void> KeepImportedMorphs(AssetImportContext& context, ObjectHandle output, NamePool& names,
                                Span<const SkeletalMeshImportLod> lods, Allocator& allocator,
                                Array<KeptLodMorphs>& out) noexcept;

} // namespace skeletal_mesh_import
} // namespace rocks
