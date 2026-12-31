#pragma once

#include <AssetDatabase/DerivedAssetGenerator.h>
#include <PlumeSchema/PlumeStaticSwitchRecipe.h>

namespace rocks {

// Plume 렌더러의 static bool 머티리얼을 만드는 파생 에셋 생성기다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5절 PU6d3, PUD448). 원본은 렌더러 material의 에셋
// (MaterialBase)이고 값은 PlumeStaticSwitchRecipe.h의 정규형 글이다. 결과는 원본을 부모로 하고,
// 목록의 static switch 매개변수를 덮으며, 레시피의 정점 입력만 컴파일하는 static 변형
// MaterialInstance다. UE 렌더러가 만드는 MIC(UNiagaraRendererProperties::UpdateMICs)에 대응한다.
//
// - Describe: 대표 타입 MaterialInstance, 원본 Hard·Build 의존, 태그 MaterialParentTagKey·
//   MaterialStaticVariantTagKey(DescribeMaterialDerivedInstance). 값이 정규형이 아니거나 정점
//   입력을 모르면(지금은 PlumeSprite만 — PU7e가 Ribbon·Mesh를 더한다) InvalidArgument다.
// - Build: 부모를 잇고, 원본의 static switch 매개변수 가운데 이름이 같은 것(ASCII 대소문자
// 무시)마다
//   값을 덮는다(기본값과 같아도 덮는다). 머티리얼에 없는 이름은 Warning 로그 한 줄이다(UE는 말없이
//   무시 — PUD450). 정점 입력은 레시피의 하나만 컴파일한다(UseOnlyVertexInput — 그래서 늘 static
//   변형이다). 매개변수 목록은 Build마다 집합 Registry의 이름 pool 위에 MaterialCookCatalog를
//   만들어 얻는다(catalog가 이름 pool에 묶이기 때문이다).
//
// 사용 예:
//   PlumeStaticSwitchMaterial staticSwitch;      // table보다 오래 산다
//   if (auto added = table.AddDerivedGenerator(staticSwitch); !added) { return added; }
//
// Build 오류: 원본이 MaterialBase가 아니면 TypeMismatch, 레시피 값 InvalidArgument, catalog 만들기·
// 매개변수 목록·덮어쓰기·참조 모으기 오류, 할당 실패. 에디터 데이터 없는 빌드는 Unsupported다.
class ROCKS_PLUMECOOK_API PlumeStaticSwitchMaterial final : public DerivedAssetGenerator {
public:
    StringView Name() const noexcept override {
        return PlumeStaticSwitchGeneratorName;
    }

    uint32 Version() const noexcept override {
        return 1;
    }

    Result<void> Describe(const DerivedAssetRecipeView& recipe,
                          DerivedAssetDescription& out) const noexcept override;
    Result<void> Build(const DerivedAssetBuildContext& context) const noexcept override;
};

} // namespace rocks
