#pragma once

#include <Core/Containers/Array.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <MeshTools/Import/MeshLodImport.h>

// 스킨 메시의 형상만 다른 파일의 것으로 바꾸는 함수들이다(Docs/Design/MeshEditor 11.3절 2, UE
// Reimport Geometry Only). 차례는 PrepareSkeletalGeometry(메시를 바꾸지 않음) → StageMeshSource →
// 편집 안에서 ImportSkeletalGeometry다. 본과 가중치만 바꾸는 것은 SkeletalSkinImport.h다.
namespace rocks {

class MeshSource;
class SkeletalMesh;

// source(파일에서 읽은 새 형상)의 스킨 가중치를 모두 지우고 previous(메시 LOD 0의 원본)의 가중치와
// 프로필을 옮긴다(TransferSkinWeights). 본 번호는 메시의 것이고 파일의 본은 보지 않으므로, 스킨이
// 없는 파일도 된다. 맞는 정점을 찾지 못해 본 0에 붙인 정점 수를 돌려준다.
//
// 오류: TransferSkinWeights와 같다. 실패하면 source는 버린다.
ROCKS_MESHTOOLS_API Result<uint32> PrepareSkeletalGeometry(const MeshSource& previous,
                                                           MeshSource& source) noexcept;

// LOD 0의 원본을 input으로 바꾼다. 슬롯·섹션 정보·천 바인딩·lodMaterialMap·우선 섹션은
// ImportSkeletalMeshLod와 같은 규칙으로 잇는다. 다른 점:
// - 빌드·축소 설정과 화면 크기를 지킨다. LOD 0은 여전히 기본 메시와 함께 임포트한 LOD다.
// - input.file은 contentSources.geometry가 된다(빈 자리면 기본 원본의 파일이라는 뜻이다).
//   contentSources.last는 Geometry다.
// - 본·소켓·스켈레톤·프로필 목록·다른 LOD는 그대로다.
//
// 오류: LOD가 없음 InvalidArgument, 슬롯 수 상한 CapacityExceeded(둘 다 아무것도 쓰지 않는다), 이름
// intern·Registry 오류와 할당 실패(일부를 고친 뒤일 수 있다 — 부르는 쪽이 연 Transaction을 취소해
// 되돌린다).
ROCKS_MESHTOOLS_API Result<void> ImportSkeletalGeometry(SkeletalMesh& mesh,
                                                        const MeshLodImportContext& context,
                                                        MeshLodImportInput&& input,
                                                        Array<LostClothBinding>& lost) noexcept;

} // namespace rocks
