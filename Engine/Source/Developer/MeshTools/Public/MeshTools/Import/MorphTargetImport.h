#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

// 스킨 메시에 morph target을 파일로 따로 넣는 일의 데이터 단계다(Docs/Design/MeshEditor 17.10절
// MX9f3, UE UInterchangeMeshUtilities::ImportMorphTarget). 파일 읽기와 bulk 두기는 부르는 쪽이
// 하고, 형상의 차는 MorphShapeImport.h가 만든다.
namespace rocks {

class MeshSource;
class NamePool;
class SkeletalMesh;
struct MeshLodImportFile;
struct MeshSourceData;
struct SkeletalMeshMorphFile;
struct SkeletalMeshSourceLod;

// morph를 넣을 원본이다.
struct MorphTargetBase {
    // 쿠킹이 그 LOD에서 읽는 원본이다. 없으면 null이고 그 LOD에는 넣을 수 없다. 메시를 고칠 때까지
    // 산다.
    const MeshSourceData* source = nullptr;
    // 노멀의 차도 쓸지다. 빌드가 노멀을 다시 계산하는 LOD면 거짓이다.
    bool normals = false;
};

// LOD lod의 원본이다. 없는 LOD면 빈 값이다.
ROCKS_MESHTOOLS_API MorphTargetBase FindMorphTargetBase(const SkeletalMesh& mesh,
                                                        uint32 lod) noexcept;

// lod에 파일로 넣은 morph의 기록이다. 파일로 넣은 것이 아니면 null이다. 메시를 고칠 때까지 산다.
ROCKS_MESHTOOLS_API const SkeletalMeshMorphFile* FindMorphFile(const SkeletalMeshSourceLod& lod,
                                                               Name morph) noexcept;

// FindMorphTargetBase의 원본을 source로 바꾸고 morph의 기록을 file로 둔다. source는 그 원본에
// WriteMorphShape로 morph를 쓴 것을 열린 패키지에 둔 것이다(StageMeshSource).
//
// 사용 예:
//   const MorphTargetBase base = FindMorphTargetBase(mesh, 0);
//   …                              // base.source를 읽어 WriteMorphShape, StageMeshSource
//   auto done = ImportMorphTarget(mesh, 0, smile, Move(staged), Move(file));
//
// 오류: 원본이 없는 LOD이거나 morph가 None InvalidArgument, 할당 실패(메시는 그대로다).
ROCKS_MESHTOOLS_API Result<void> ImportMorphTarget(SkeletalMesh& mesh, uint32 lod, Name morph,
                                                   MeshSourceData&& source,
                                                   MeshLodImportFile&& file) noexcept;

// 새 원본으로 옮긴 morph와 옮기지 못한 morph의 이름이다.
struct CarriedMorphs {
    explicit CarriedMorphs(Allocator& allocator) noexcept : kept(allocator), dropped(allocator) {
    }

    Array<Name> kept;
    Array<Name> dropped;
};

// 파일로 넣은 morph들(files)을 옛 원본에서 그 LOD의 새 원본 source로 옮긴다. source에 같은 이름의
// morph가 있으면 바꾼다. 토폴로지가 달라졌거나 previous에 없는 morph는 out.dropped에 더한다. 오류:
// 이름 읽기와 할당의 오류(source는 버린다).
ROCKS_MESHTOOLS_API Result<void> CarryMorphTargets(Span<const SkeletalMeshMorphFile> files,
                                                   const MeshSource& previous, NamePool& names,
                                                   MeshSource& source, CarriedMorphs& out) noexcept;

} // namespace rocks
