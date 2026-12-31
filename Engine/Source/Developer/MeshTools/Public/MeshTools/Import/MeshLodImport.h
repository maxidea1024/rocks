#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Mesh/Common/MeshLodImportFile.h>
#include <MeshSource/MeshSourceData.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

// 메시 LOD 하나를 파일에서 읽은 원본으로 만들거나 바꾸는 함수들이다(Docs/Design/MeshEditor 10.14절
// 2·4 — UE UStaticMesh::SetCustomLOD). 화면과 파일 읽기는 모르고, 메시 편집기가 편집 명령 안에서
// 부른다. 차례는 StageMeshSource(원본 bulk를 열린 패키지에 둠) → 편집 안에서
// ImportStaticMeshLod이고, 편집이 실패하면 UnstageMeshSource로 bulk를 뗀다.
namespace rocks {

class EditorPackageSet;
class MeshSource;
class StaticMesh;

namespace mesh_import {

struct InterchangeMesh;

} // namespace mesh_import

// 고칠 메시와 그 Registry다.
struct MeshLodImportContext {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    // 고칠 메시 객체다(함수 인자 mesh가 이 객체의 값이다).
    ObjectHandle mesh;
    NamePool& names;
};

// LOD 하나에 넣을 원본이다. view는 부르는 동안 산다.
struct MeshLodImportInput {
    // 열린 패키지에 둔 원본이다(StageMeshSource). 성공하면 메시로 옮긴다.
    MeshSourceData source;
    // 원본의 다각형 묶음(섹션)마다 슬롯 이름이다(ReadGroupSlotNames).
    Span<const StringView> groups;
    // 바꾸기 전 그 LOD의 묶음 이름이다(새 LOD이거나 원본이 없었으면 빈 Span).
    Span<const StringView> previousGroups;
    // 고른 파일의 자리다. 성공하면 메시로 옮긴다.
    MeshLodImportFile file;
    // 파일에 법선·접선이 없어 빌드가 계산해야 하는지다(새 LOD의 빌드 설정에만 쓴다).
    bool recomputeNormals = false;
    bool recomputeTangents = false;
    // 새 원본으로 옮긴 morph target이다(CarryMorphTargets의 kept). 여기 없는 morph의 파일 기록은
    // 지운다. 스킨 메시만 쓴다.
    Span<const Name> keptMorphs{};
};

// mesh(파일에서 읽은 메시)에 법선·접선이 없으면 input의 다시 계산할지를 켜고, 있으면 끈다. 법선을
// 다시 계산하면 접선도 다시 계산한다.
//
// 사용 예:
//   auto parsed = reader.read(file.sources.View(), mesh);
//   DescribeImportedNormals(mesh, input);
ROCKS_MESHTOOLS_API void DescribeImportedNormals(const mesh_import::InterchangeMesh& mesh,
                                                 MeshLodImportInput& input) noexcept;

// mesh를 id 패키지의 저장 전 bulk로 두고 그것을 가리키는 원본 값을 out에 만든다. 패키지는 열려
// 있어야 한다. 오류: 열려 있지 않음 NotFound, 원본 저장(MeshSource::Store)의 오류, 할당 실패.
// 실패하면 이미 둔 bulk를 떼고 out은 그대로다.
ROCKS_MESHTOOLS_API Result<void> StageMeshSource(EditorPackageSet& packages, AssetId id,
                                                 const MeshSource& mesh, NamePool& names,
                                                 MeshSourceData& out) noexcept;

// StageMeshSource가 둔 bulk를 뗀다(편집이 실패했을 때 — 메시가 가리키면 부르지 않는다).
ROCKS_MESHTOOLS_API void UnstageMeshSource(EditorPackageSet& packages, AssetId id,
                                           const MeshSourceData& data) noexcept;

// 원본 LOD lod를 input으로 만들거나(lod == LOD 수) 바꾼다.
// - 새 LOD: 빌드 설정은 기본값에 재계산 플래그와 메시의 라이트맵 좌표 번호만, 축소는 기본값(줄이지
//   않음)이고 기준은 자기 번호다. 화면 크기를 손으로 정하는 메시면 앞 LOD의 절반이다.
// - 있는 LOD: 빌드 설정·화면 크기를 지킨다. 원본 없이 만들던 LOD였으면 축소 설정을 되돌린다
//   (임포트한 원본이 다시 줄지 않게).
// - 묶음 이름과 importedSlotName이 같은 슬롯이 없으면 빈 머티리얼 슬롯을 끝에 더한다.
// - 이름이 같은 묶음의 섹션 정보는 새 섹션 번호로 옮기고, 새 이름은 그 슬롯을 쓰는 기본값이다.
//   다른 LOD의 항목은 그대로다.
//
// 사용 예(편집 명령 안):
//   auto imported = ImportStaticMeshLod(mesh, context, lod, Move(input));
//
// 오류: lod가 0이거나 LOD 수보다 큼 InvalidArgument, LOD나 슬롯 수 상한 CapacityExceeded(둘 다
// 아무것도 쓰지 않는다), 이름 intern·Registry 오류와 할당 실패(일부를 고친 뒤일 수 있다 —
// 부르는 쪽이 연 Transaction을 취소해 되돌린다).
ROCKS_MESHTOOLS_API Result<void> ImportStaticMeshLod(StaticMesh& mesh,
                                                     const MeshLodImportContext& context,
                                                     uint32 lod,
                                                     MeshLodImportInput&& input) noexcept;

} // namespace rocks
