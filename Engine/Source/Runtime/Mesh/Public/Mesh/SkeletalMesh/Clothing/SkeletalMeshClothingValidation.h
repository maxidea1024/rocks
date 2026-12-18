#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>
#include <MeshSource/MeshSourceTypes.h>
#include <Object/StructRefArray.h>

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

// 천 하나의 메시 LOD → 천 LOD 표다(7.4절 표 ClothLodMap): lods가 비지 않음, lodMap 길이 ≤
// SkeletalMeshMaxLods이고 meshLodCount와 같음(ClothUncheckedLodCount면 길이를 보지 않는다), 값이
// ClothNoLod 또는 lods 범위 안, ClothNoLod가 아닌 값이 앞 칸과 겹치지 않음. ValidateClothingData가
// 먼저 부르고, 쿠킹 처리기는 원본 lodMap을 원본 LOD 수로 LOD를 빼기 전에 본다(ClothSimulation 8.9절
// 1).
//
// 사용 예:
//   MeshDiagnostic failure;
//   if (!ValidateClothLodMap(cloth, index, mesh.sourceLods.Size(), &failure)) { /* 원본 위반 */ }
//
// 오류: 위반은 failure->code CorruptPackage, error CorruptData, issue ClothLodMap, index =
// dataIndex, attribute = MeshNoAttribute, count = lodMap 위치(빈 lods·길이는 0). 스레드: 읽기만
// 한다.
ROCKS_MESH_API Result<void> ValidateClothLodMap(const ClothingData& data, uint32 dataIndex,
                                                usize meshLodCount,
                                                MeshDiagnostic* failure = nullptr) noexcept;

// 메시 단위 천 규칙이다(7.4절 표 ClothName·ClothSharedConfig): 천마다 이름이 None이 아니고 앞
// 천과 다름, 공유 설정이 0번 천과 같음. clothing은 객체의 천 목록 또는 쿠킹 천 값 포인터다(쿠킹
// 처리기가 원본 검사와 저장 전 검증에 부른다 — ClothSimulation 8.9절 1·5).
//
// 사용 예:
//   MeshDiagnostic failure;
//   if (!ValidateClothingSet(mesh.clothing, &failure)) { /* failure.index = 천 번호 */ }
//
// 오류: 위반은 failure->code CorruptPackage, error CorruptData, issue ClothName(count = 같은 이름의
// 앞 천 번호, None이면 0)·ClothSharedConfig(count 0), index = 천 번호, attribute =
// MeshNoAttribute. 처음 걸린 하나만 채운다. 스레드: 읽기만 한다.
ROCKS_MESH_API Result<void> ValidateClothingSet(const StructRefArray<ClothingData>& clothing,
                                                MeshDiagnostic* failure = nullptr) noexcept;
ROCKS_MESH_API Result<void> ValidateClothingSet(Span<const ClothingData* const> clothing,
                                                MeshDiagnostic* failure = nullptr) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// 원본 LOD 하나의 바인딩 목록을 본다(7.7.6절): section 엄격 증가, dataIndex < 천 수·목록 안 유일,
// clothLod = 그 천 lodMap[sourceLod]. clothing은 바인딩이 가리킬 천 목록이다(임포트 서비스가 저장
// 전 명세 값으로 부른다 — MeshAnimationAssets 6.7.3절 6).
//
// 사용 예:
//   MeshDiagnostic invalid;
//   if (!ValidateClothBindings(lod.clothBindings, 0, cloths, &invalid)) { /* invalid.count = 위치
//   */ }
//
// 오류: 위반은 failure->code CorruptPackage, error CorruptData, issue ClothSourceBinding, index =
// sourceLod, attribute = MeshNoAttribute, count = 바인딩 위치. 스레드: 읽기만 한다.
ROCKS_MESH_API Result<void> ValidateClothBindings(Span<const SkeletalMeshClothBinding> bindings,
                                                  uint32 sourceLod,
                                                  Span<const ClothingData* const> clothing,
                                                  MeshDiagnostic* failure = nullptr) noexcept;

// 원본 LOD마다 clothBindings를 본다(7.7.6절): section 엄격 증가, dataIndex < 천 수·LOD 안 유일,
// clothLod = lodMap[원본 LOD]. 천이 없으면 바인딩도 없어야 성공이다(쿠킹 처리기의 원본 검사도
// 부른다 — ClothSimulation 8.9절 1).
//
// 사용 예:
//   MeshDiagnostic invalid;
//   if (!ValidateSkeletalMeshClothBindings(mesh, &invalid)) { /* invalid.index = 원본 LOD */ }
//
// 오류: 위반은 failure->code CorruptPackage, error CorruptData, issue ClothSourceBinding, index =
// 원본 LOD, attribute = MeshNoAttribute, count = 바인딩 위치. 스레드: 읽기만 한다.
ROCKS_MESH_API Result<void>
ValidateSkeletalMeshClothBindings(const SkeletalMesh& mesh,
                                  MeshDiagnostic* failure = nullptr) noexcept;
#endif

// mesh의 천 데이터 전부를 본다: ValidateClothingSet(모든 천의 이름·공유 설정 먼저), 천마다
// ValidateClothingData 차례다. lodMap 길이 기준은 쿠킹 LOD가 있으면 그 수(SkeletalMeshMaxLods를
// 넘으면 렌더 검증에 맡기고 ClothUncheckedLodCount), 없으면 에디터 데이터 빌드에서 원본 LOD 수,
// 그 밖은 ClothUncheckedLodCount다. 에디터 데이터 빌드는 그 뒤 ValidateSkeletalMeshClothBindings다.
//
// 오류: ValidateClothingData와 같다(ClothName·ClothSharedConfig 포함). 바인딩 위반은
// ClothSourceBinding, index = 원본 LOD, attribute = MeshNoAttribute, count = 바인딩 위치다. 스레드:
// 읽기만 한다.
ROCKS_MESH_API Result<void>
ValidateSkeletalMeshClothing(const SkeletalMesh& mesh, MeshDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
