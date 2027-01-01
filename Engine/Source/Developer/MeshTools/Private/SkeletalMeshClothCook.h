#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>
#include <MeshSource/MeshSourceTypes.h>
#include <MeshTools/MeshCookWarning.h>
#include <MeshTools/SkinnedClothSectionPack.h>
#include <MeshTools/StaticMeshBuilder.h>

// 스킨 메시 쿠킹 처리기의 천 단계다(Docs/Design/ClothSimulation 8.9·8.10절 — CX2b2). 처리기
// (SkeletalMeshCook.cpp)만 쓰는 내부 헤더다. 실패는 mesh_cook::CookFail로 알리고 그 결과를
// 돌려준다.
//
// 처리기 순서:
//   ClothCookValues cloth(allocator);
//   PrepareClothValues(context, mesh, sourceLods, cloth);       // 1. 매번(읽기 Borrow 안)
//   WriteClothKey(writer, mesh, sourceLods);                     // 지역 키
//   ReadClothPart(part2, cloth) 또는 ComputeClothExpensive(...);  // 2. 적중이면 part 2
//   BindClothSections(...);                                      // 3. 쿠킹 LOD마다(빌드 뒤)
//   ValidateClothValues(...);                                    // 5. 검증
//   SwapClothValues(mesh, cloth); 쓰기; SwapClothValues(mesh, cloth);  // 6. 쓰고 되돌리기
//   ReportClothWarnings(context, cloth);                         // 7. 메시 경고 다음
namespace rocks {
namespace skeletal_mesh_cloth_cook {

// 천 쿠킹의 버전이다(Docs/Design/ClothSimulation 8.10절). 지역 키의 천 항목이나 천 계산의 결과가
// 바뀌면 올린다(너겟 키와 설정 키).
inline constexpr uint32 ClothCookVersion = 1;

// 쿠킹 천 값이다(8.9절 1·2). cloths는 원본 천의 깊은 복사본이다(ClothingData는 ObjectRef를 담아
// nothrow 이동이 아니므로 UniquePtr로 둔다 — physicsAsset은 바꾸지 않아 복사하지 않는다). views·
// targets는 같은 천의 포인터 목록이다(검증·codec 인자). mappingDegenerate는 천마다 영향 하나 매핑의
// 퇴화 여부(전환·렌더 매핑), warnings는 1의 경고(lod = 천 번호, 천 순서)다.
struct ClothCookValues {
    explicit ClothCookValues(Allocator& allocator) noexcept
        : cloths(allocator), views(allocator), targets(allocator), mappingDegenerate(allocator),
          warnings(allocator) {
    }

    Array<UniquePtr<ClothingData>> cloths;
    Array<const ClothingData*> views;
    Array<ClothingData*> targets;
    Array<bool> mappingDegenerate;
    Array<MeshCookWarning> warnings;
};

// 1. 쿠킹 천 값을 out에 만든다(8.9절 1): 원본 검사(ValidateClothingSet — 이름·공유 설정,
// ValidateSkeletalMeshClothBindings — 원본 LOD 바인딩), 천마다 깊은 복사, lodMap을 쿠킹 LOD로
// 옮김(sourceLods = 쿠킹 LOD마다 원본 LOD 번호), weight map 밀어 넣기, bone 정규화, 고정 정점 수,
// 본 번호(없으면 Warning ClothBoneMissing), 기준 본, 미사용 설정(Warning ClothFeatureUnsupported).
// 비싼 칸 (자기 충돌·tether·전환)은 비워 둔다.
//
// 오류(CookFail): 원본 검사 위반 InvalidSource(InvalidArgument, detail = 천 번호 — 바인딩은 원본
// LOD), 그 밖은 detail = 천 번호로 켜진 map 값 수 ≠ 정점 수 InvalidSetting(InvalidArgument),
// 원본 lodMap이 원본 LOD보다 짧음·bone 영향 수·기준 본 번호 위반 InvalidSource(InvalidArgument),
// 끝의 천 단위 검사(ValidateClothValues — 비싼 칸이 빈 쿠킹 값) 위반 InvalidSource(InvalidArgument,
// detail = 위반 위치), 할당 실패 OutOfMemory(진단 None).
Result<void> PrepareClothValues(const CookContext& context, const SkeletalMesh& mesh,
                                Span<const uint32> sourceLods, ClothCookValues& out) noexcept;

// 지역 키의 천 항목을 쓴다(8.10절): ClothCookVersion, 천 수, 천마다 LOD 수·LOD마다 sim 위치·법선·
// index·켜진 원본 map(대상·값)·LOD 세 값, useGeodesicDistance, tetherStiffness, 자기 충돌
// 켜짐·반경· cull 배수, 그리고 쿠킹 LOD마다 그 원본 LOD의 clothBindings. 모든 목록은 길이가 앞에
// 온다.
void WriteClothKey(NuggetKeyWriter& writer, const SkeletalMesh& mesh,
                   Span<const uint32> sourceLods) noexcept;

// 2. 비싼 계산이다(8.9절 2 — 미적중·verify): 천 LOD마다 tether·자기 충돌 정점·전환 자료를 다시
// 채우고 mappingDegenerate를 전환 매핑의 퇴화로 다시 정한다(적중 판정이 읽다 만 값·퇴화 여부는 모두
// 덮는다).
//
// 오류(CookFail, detail = 천 번호): sim 메시 위반 InvalidSource(InvalidArgument), 할당 실패.
Result<void> ComputeClothExpensive(const CookContext& context, ClothCookValues& values) noexcept;

// 너겟 part 2(천 계산 값)를 values에 읽는다. 천이 없으면 bytes가 비어야 한다. 오류: 형식 위반
// CorruptData(미적중으로 다룬다 — values의 비싼 칸은 ComputeClothExpensive가 덮는다), 할당 실패.
Result<void> ReadClothPart(Span<const uint8> bytes, ClothCookValues& values) noexcept;

// 너겟 part 2 byte를 out에 쓴다(천이 없으면 빈 byte). 오류: WriteClothCookedValues의 오류.
Result<void> WriteClothPart(const ClothCookValues& values, Array<uint8>& out) noexcept;

// 3. 쿠킹 LOD 하나(cookedLod)의 섹션 바인딩이다(8.9절 3·8.7절): 바인딩마다 빌드 섹션의 렌더 정점에
// 천 LOD sim 메시를 매핑해 mappings에 두고, packs에 패킹 인자를 만든다(packs는 mappings를
// 가리킨다 — 둘 다 비우고 채운다). 영향 하나 매핑의 퇴화는 values.mappingDegenerate에 더한다.
//
// 오류(CookFail): 섹션 번호 ≥ 빌드 섹션 수·삼각형 0 섹션 InvalidSetting(InvalidArgument, detail =
// 쿠킹 LOD), 천·천 LOD 번호가 범위 밖 InvalidSource(InvalidArgument, detail = 쿠킹 LOD), 매핑 입력
// 위반(ValidateClothMappingInput) InvalidSource(detail = 천 번호), 영향 다섯 매핑의 퇴화 원천
// 삼각형 InvalidSetting(InvalidArgument, detail = 천 번호), 할당 실패.
Result<void> BindClothSections(const CookContext& context,
                               Span<const SkeletalMeshClothBinding> bindings, uint32 cookedLod,
                               const StaticMeshBuildResult& built, ClothCookValues& values,
                               Array<Array<ClothRenderMapping>>& mappings,
                               Array<SkinnedClothSectionPack>& packs) noexcept;

// 5. 쿠킹 천 값의 ValidateClothingSet(이름·공유 설정), 천마다 ValidateClothingData(meshLodCount =
// 쿠킹 LOD 수)다. 오류: 그 오류(failure).
Result<void> ValidateClothValues(const ClothCookValues& values, usize boneCount, usize lodCount,
                                 MeshDiagnostic* failure) noexcept;

// 6. 객체 천의 쿠킹으로 바뀌는 칸을 values와 맞바꾼다(8.9절 6 — lodMap·usedBoneIndices·
// referenceBoneIndex, LOD마다 sim weightMaps·boneData·selfCollisionVertices·tether 둘·
// fixedVertexCount·전환 둘). 같은 인자로 두 번 부르면 제자리다. 할당하지 않는다. values는
// PrepareClothValues가 같은 mesh에서 만든 것이다.
//
// 오류: 천 수나 천마다 LOD 수가 values와 다르면 InvalidArgument(아무 칸도 바꾸지 않는다).
Result<void> SwapClothValues(SkeletalMesh& mesh, ClothCookValues& values) noexcept;

// 7. 천 경고를 낸다(천 번호 순서 — 천마다 1의 경고, 그다음 ClothMappingDegenerate, detail = 천
// 번호). 오류: CookWarn의 오류.
Result<void> ReportClothWarnings(const CookContext& context,
                                 const ClothCookValues& values) noexcept;

} // namespace skeletal_mesh_cloth_cook
} // namespace rocks
