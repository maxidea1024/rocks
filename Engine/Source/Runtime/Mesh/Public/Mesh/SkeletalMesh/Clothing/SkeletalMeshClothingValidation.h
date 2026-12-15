#pragma once

#include <Base/NumericLimits.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <MeshSource/MeshSourceTypes.h>

// 스킨 메시 천 데이터 로드 검증이다(Docs/Design/ClothSimulation 2.7절·7.4절). 정적·스킨 메시 렌더
// 검증과 같이 위반은 손상(CorruptPackage·CorruptData)이고, ValidateSkeletalMesh가 본 계층 검사 뒤
// 부른다. 열거 값 범위는 리플렉션 로드(UndeclaredEnumPolicy)가 이미 본다.
namespace rocks {

class SkeletalMesh;

// lodMap 길이를 보지 않음을 나타내는 메시 LOD 수다(쿠킹 LOD도 원본 LOD도 없는 빌드).
inline constexpr usize ClothUncheckedLodCount = NumericLimits<usize>::Max();

// 천 하나를 본다(7.4절 표에서 이름·공유 설정을 뺀 행 — 그 둘은 메시 안 다른 천과 견주는 규칙이라
// ValidateSkeletalMeshClothing이 본다). boneCount는 메시 본 수, meshLodCount는 lodMap 길이가 같아야
// 할 메시 LOD 수(ClothUncheckedLodCount면 길이 상한 SkeletalMeshMaxLods만 본다)다.
//
// 사용 예:
//   MeshDiagnostic failure;
//   if (!ValidateClothingData(cloth, 0, mesh.bones.bones.Size(), lodCount, &failure)) {
//       Report(MeshIssueName(failure.issue), failure.index, failure.attribute, failure.count);
//   }
//
// 오류: 위반은 failure->code CorruptPackage, error CorruptData, issue Cloth*, index = dataIndex,
// attribute = 천 LOD(데이터 단위 규칙은 MeshNoAttribute), count = 7.4절 표의 위치. 처음 걸린 하나만
// 채운다. 스레드: 읽기만 한다.
ROCKS_MESH_API Result<void> ValidateClothingData(const ClothingData& data, uint32 dataIndex,
                                                 usize boneCount, usize meshLodCount,
                                                 MeshDiagnostic* failure = nullptr) noexcept;

// mesh의 천 데이터 전부를 본다: 천마다 이름(None 아님·앞 천과 다름), 공유 설정이 0번 천과 같음,
// ValidateClothingData 차례다. lodMap 길이 기준은 쿠킹 LOD가 있으면 그 수(SkeletalMeshMaxLods를
// 넘으면 렌더 검증에 맡기고 ClothUncheckedLodCount), 없으면 에디터 데이터 빌드에서 원본 LOD 수,
// 그 밖은 ClothUncheckedLodCount다. 에디터 데이터 빌드는 그 뒤 원본 LOD마다 clothBindings를 본다
// (section 엄격 증가, dataIndex < 천 수·LOD 안 유일, clothLod = lodMap[LOD] — 7.7.6절). 천이 없으면
// 바인딩도 없어야 성공이다.
//
// 오류: ValidateClothingData와 같다(ClothName·ClothSharedConfig 포함). 바인딩 위반은
// ClothSourceBinding, index = 원본 LOD, attribute = MeshNoAttribute, count = 바인딩 위치다. 스레드:
// 읽기만 한다.
ROCKS_MESH_API Result<void>
ValidateSkeletalMeshClothing(const SkeletalMesh& mesh, MeshDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
