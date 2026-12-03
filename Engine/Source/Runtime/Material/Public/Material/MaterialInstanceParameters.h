#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 인스턴스 사슬을 따라가는 최대 단계 수다(사슬 순환은 검증 V3 오류라 로드된 데이터에는 없어야
// 한다 — 넘으면 계약 위반 CorruptData).
inline constexpr usize MaxMaterialInstanceChain = 64;

// 머티리얼의 실행 파라미터 값을 부모 사슬로 푼다(Docs/Design/MaterialSystem 12.9절 MS6a, UE
// UMaterialInstance::GetScalarParameterValue 등이 부모를 따라가는 것과 같다). material은 Material
// 또는 MaterialInstance다. 루트 Material의 handle을 돌려준다(static 아닌 인스턴스는 루트 artifact·
// 셰이더 묶음을 쓴다).
// - parameters: 루트 Material::parameters와 같은 순서·길이의 사본이다. 키가 같은 override 가운데
//   잎에 가장 가까운 것의 값이 defaults에 들어간다(Scalar·Vector·DoubleVector·DynamicBool) —
//   MaterialConstantInputs.parameters에 그대로 넣는다.
// - textures: parameters와 같은 길이다. Texture 파라미터면 가장 가까운 override 텍스처 또는 루트
//   referencedTextures[texture], 아니면 null이다. 렌더는 텍스처 slot의 parameter 번호로 이 표를
//   본다 — parameters[i].texture는 루트 번호 그대로라 override를 담지 않는다. 값이 null인 텍스처
//   override는 건너뛴다(UE IsValidParameterValue). override 텍스처 종류가 slot kind와 맞는지는
//   렌더가 대조한다(UE ValidateTextureOverrides — 이 함수는 slot을 모른다).
// 종류가 다른 같은 키 override와 아직 적용하지 않는 종류(TextureCollection·Font·
// RuntimeVirtualTexture·SparseVolumeTexture·ParameterCollection)의 override는 Warning을 남기고
// 기본값을 둔다. static 값이 있는 인스턴스(MS6 뒤쪽)도 Warning이다. 루트 표에 없는 키의 override는
// 무시한다(UE와 같다). 에셋 Registry 접근 범위 안에서
// 부른다(부모·텍스처는 hard 참조라 함께 상주한다).
//
// 사용 예(렌더 — 메시 슬롯 머티리얼, 게임 스레드):
//   Array<material::MaterialParameterInfo> parameters(allocator);
//   Array<ObjectHandle> textures(allocator);
//   auto root = ResolveMaterialInstanceParameters(registry, access, slot, parameters, textures);
//   if (!root) { /* 엔진 기본 머티리얼로 그리고 원인을 Log */ }
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch,
// 부모가 없는 인스턴스는 NotFound, 사슬이 MaxMaterialInstanceChain을 넘거나 루트 참조 텍스처
// 번호가 범위 밖이면 CorruptData(Error Log), 객체를 열지 못함(Resolve의 오류), 할당 실패. 실패하면
// out 내용은 정해지지 않는다.
ROCKS_MATERIAL_API Result<ObjectHandle> ResolveMaterialInstanceParameters(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle material,
    Array<material::MaterialParameterInfo>& parameters, Array<ObjectHandle>& textures) noexcept;

} // namespace rocks
