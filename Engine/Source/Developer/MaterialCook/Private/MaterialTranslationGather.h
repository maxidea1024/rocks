#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialStaticVariantInputs.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

// 번역 입력 모으기의 공용 단계다(Docs/Design/MaterialSystem 12.10절 끝 개정 149 — 쿠킹 처리기와
// 조명 굽기 PrepareMaterialTranslation이 같은 함수를 쓴다). 쿠킹 전용 단계(참조 번호
// 공간·artifact)는 쿠킹에 남는다.
//
// 사용 예(쿠킹 실행):
//   detail::MaterialTranslationGatherInputs inputs{&gather, &catalog, asset, variant, rootId,
//                                                  &material};
//   AssetId missing{};
//   auto inSync = detail::GatherMaterialTranslation(allocator, inputs, sources, statics, missing);
namespace rocks {

class Material;
class MaterialCookCatalog;
class ObjectRegistry;
struct ObjectAccessContext;

namespace detail {

struct MaterialTranslationGatherInputs {
    const MaterialCookGatherContext* gather = nullptr;
    const MaterialCookCatalog* catalog = nullptr;
    // 대표 에셋이다(Material 또는 static 변형 해석을 거친 MaterialInstance).
    ObjectHandle asset{};
    // 인스턴스면 ResolveMaterialStaticVariantInputs 결과, Material이면 null이다.
    const MaterialStaticVariantInputs* variant = nullptr;
    // 루트 Material의 AssetId다(파라미터 표 출처).
    AssetId root{};
    // 루트 Material이다(호출자가 읽기 borrow를 쥔다).
    const Material* material = nullptr;
};

// 객체가 든 패키지의 AssetId다(쿠킹 변형 루트·조명 굽기 루트 — 같은 함수). 오류: Registry 조회
// 오류.
Result<AssetId> MaterialPackageAssetId(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle object) noexcept;

// 모으기와 참조 동기화 대조, 변형 static 값 거르기다. variant의 유효 레이어 스택 함수와
// 칠 layer weight의 빈 weightmap도 연다(12.10절 MS7a 4항, 지형 14.6.2절). 대조는 Material이면 자기
// 참조 필드, 인스턴스면 인스턴스 번호 공간이다. 빠진 참조가 있으면 거짓을 돌려주고 첫 빠진 참조를
// missing에 쓴다(쿠킹은 MaterialReferencesOutOfSync로 진단한다). statics는 들어올 때 variant static
// 값이고, 나갈 때 루트 기본값과 다른 것만 남는다(12.9절 MS6b 3항). 오류: 인자 null InvalidArgument,
// 모으기·대조·거르기 오류, 할당 실패.
Result<bool> GatherMaterialTranslation(Allocator& allocator,
                                       const MaterialTranslationGatherInputs& inputs,
                                       MaterialCookSources& sources,
                                       Array<material::MaterialStaticParameterValue>& statics,
                                       AssetId& missing) noexcept;

} // namespace detail

} // namespace rocks
