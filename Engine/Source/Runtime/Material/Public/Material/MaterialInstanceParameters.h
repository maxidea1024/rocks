#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Material/MaterialDraftDefault.h>
#include <Material/MaterialInstanceResolution.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 인스턴스 사슬을 따라가는 최대 단계 수다(사슬 순환은 검증 V3 오류라 로드된 데이터에는 없어야
// 한다 — 넘으면 계약 위반 CorruptData).
inline constexpr usize MaxMaterialInstanceChain = 64;

// 머티리얼의 실행 파라미터 값을 부모 사슬로 푼다(Docs/Design/MaterialSystem 12.9절 MS6a·MS6b3, UE
// UMaterialInstance::GetScalarParameterValue 등이 부모를 따라가는 것과 같다). material은 Material
// 또는 MaterialInstance다. 루트와 artifact 주인(잎 → 루트로 staticPermutation.artifacts가 빈 것이
// 아닌 처음 인스턴스, 없으면 루트 — UE GetMaterialResource MI:2098–2110)을 돌려준다. 렌더는 주인의
// artifact·셰이더 묶음을 쓴다.
// - parameters: 주인 파라미터 표(변형이면 staticPermutation.parameters, 아니면 루트
//   Material::parameters)와 같은 순서·길이의 사본이다. 키가 같은 override 가운데 잎에 가장 가까운
//   것의 값이 defaults에 들어간다(Scalar·Vector·DoubleVector·DynamicBool) —
//   MaterialConstantInputs.parameters에 그대로 넣는다.
// - textures: parameters와 같은 길이다. Texture 파라미터면 가장 가까운 override 텍스처 또는 표의
//   texture 번호(주인 텍스처 번호 공간 — ResolveMaterialReferenceTables, 12.10절 MS7a 5항)의
//   텍스처, SparseVolumeTexture 파라미터면 같은 규칙의 SVT(주인 SVT 번호 공간 — 6.14절 3항),
//   RuntimeVirtualTexture 파라미터면 같은 규칙의 가상 텍스처다. 가상 텍스처 override는 내용의
//   종류가 파라미터의 것과 다르면 Warning을 남기고 버린다(VirtualTexture 7.5절). 글꼴
//   파라미터(Texture 종류이고 isFont가 켜짐)면 가장 가까운 유효한 글꼴 override의 페이지
//   텍스처다. 글꼴이 미리 구운 것이 아니거나 그 페이지가 없으면 Warning을 남기고 부모 값을
//   쓴다(6.15절 3항). 다른 종류의 파라미터는 null이다. 렌더는 텍스처 slot의 parameter 번호로 이
//   표를 본다 — parameters[i].texture는 번호 그대로라 override를 담지 않는다. 값이 null인
//   override는 건너뛴다(UE IsValidParameterValue). override 텍스처 종류가 slot kind와 맞는지는
//   렌더가 대조한다(UE ValidateTextureOverrides — 이 함수는 slot을 모른다).
// - drafts: 주인 표의 기본값 대신 쓸 값이다(머티리얼 에디터가 아직 적용하지 않은 값).
// 종류가 다른 같은 키 override와 아직 적용하지 않는 종류(TextureCollection·
// ParameterCollection)의 override는 Warning을 남기고 기본값을 둔다. 쿠킹
// 안 된 패키지에서 static override(값·변형 trait·레이어 스택 —
// HasMaterialStaticVariantOverrides)를 가진 인스턴스가 주인보다 잎 쪽이면 Warning이다(쿠킹 패키지는
// 쿠커가 판정했다). 주인 표에 없는 키의 override는 무시한다(UE와 같다). 에셋 Registry 접근 범위
// 안에서 부른다(부모·텍스처는 hard 참조라 함께 상주한다).
//
// 사용 예(렌더 — 메시 슬롯 머티리얼, 게임 스레드):
//   Array<material::MaterialParameterInfo> parameters(allocator);
//   Array<ObjectHandle> textures(allocator);
//   auto resolved =
//       ResolveMaterialInstanceParameters(registry, access, slot, parameters, textures);
//   if (!resolved) {
//       // 엔진 기본 머티리얼로 그리고 원인을 Log
//   }
//
//   // resolved.Value().artifactOwner의 artifact로 그린다.
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch,
// 부모가 없는 인스턴스는 NotFound, 사슬이 MaxMaterialInstanceChain을 넘거나 주인 표가 정렬·유일이
// 아니거나 그 텍스처·SVT 번호가 주인 번호 공간 밖이면 CorruptData(Error Log), 객체를 열지 못함
// (Resolve의 오류), 할당 실패. 실패하면 out 내용은 정해지지 않는다.
ROCKS_MATERIAL_API Result<MaterialInstanceResolution> ResolveMaterialInstanceParameters(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle material,
    Array<material::MaterialParameterInfo>& parameters, Array<ObjectHandle>& textures,
    Span<const MaterialDraftDefault> drafts = {}) noexcept;

// 준 파라미터 표에 material 사슬의 override를 덮는다(Docs/Design/Ignis 결정 IGD55 —
// ResolveMaterialInstanceParameters에서 주인 표를 정하는 앞부분을 뺀 것과 같은 규칙이다). 쿠킹
// 표가 없는 에디터 패키지에서, 부르는 쪽이 그 material의 유효 static 값으로 번역해 표를 직접 만든
// 경우에 쓴다(MaterialCook MaterialTranslationLinker — 조명 굽기). 그래서 static override 경고를
// 내지 않는다.
// - table: 주인 파라미터 표다(CompareParameterKeys 순·유일). parameters와 겹치면 안 된다.
// - referenced: table의 texture 번호가 가리키는 번호 공간이다(ResolveMaterialReferenceTables —
//   Texture는 textures, SparseVolumeTexture는 sparseVolumeTextures, RuntimeVirtualTexture는
//   virtualTextures).
// - parameters·textures: ResolveMaterialInstanceParameters와 같은 결과다.
//
// 사용 예:
//   if (auto applied = ApplyMaterialInstanceOverrides(registry, access, asset, table.View(),
//                                                     references, parameters,
//                                                     textures);
//       !applied) { ... }
//
// 오류: ResolveMaterialInstanceParameters와 같다(표가 정렬·유일이 아니거나 텍스처 번호가 범위
// 밖이면 CorruptData). 실패하면 out 내용은 정해지지 않는다.
ROCKS_MATERIAL_API Result<void> ApplyMaterialInstanceOverrides(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle material,
    Span<const material::MaterialParameterInfo> table, const MaterialReferenceTables& referenced,
    Array<material::MaterialParameterInfo>& parameters, Array<ObjectHandle>& textures) noexcept;

} // namespace rocks
