#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <MaterialCompiler/MaterialLayerOverride.h>
#include <MaterialCompiler/MaterialStaticLayerWeight.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialSchema/MaterialAttributeTable.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRegistry.h>

// 번역 너겟 키의 입력이다(Docs/Design/MaterialSystem 12.2절 테이블·12.8절 MS3c "번역 너겟"). 번역
// 입력과 같은 값을 가리킨다(같은 Gather 결과).
//
// 사용 예:
//   MaterialTranslationKeyDesc desc;
//   desc.catalog = &catalog;  desc.registry = context.registry;  desc.access = context.access;
//   desc.root = &material.graph;  desc.traits = &material.traits;  desc.target = target;
//   desc.sources = &sources;  desc.asset = TypeIdOf<Material>().value;
namespace rocks {

struct MaterialTranslationKeyDesc {
    const MaterialCookCatalog* catalog = nullptr;
    // 기본 속성(리플렉션 정규 인코딩)을 쓰는 Registry·접근 문맥이다.
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
    // 에셋 TypeId 값이다(Material — static 변형도 Material로 쓴다, 번역 값은 에셋과 무관하다).
    Guid assetType{};
    const nodegraph::GraphDocument* root = nullptr;
    const material::MaterialTraitsDesc* traits = nullptr;
    // 인스턴스 유효 레이어 스택이다(12.10절 MS7a 3항 — 번역 입력과 같다).
    Span<const material::MaterialLayerOverride> layers{};
    bool overridesLayers = false;
    // static 값이다(사슬 합침 — 순서 무관, 키가 (parameterId, scope, layer) 순으로 쓴다).
    Span<const material::MaterialStaticParameterValue> statics{};
    // 칠 layer weight와 미리보기 여부다(지형 14.6.2절 — 번역 입력과 같다, 정규형).
    Span<const material::MaterialStaticLayerWeight> layerWeights{};
    bool preview = false;
    material::MaterialTranslationTarget target{};
    // 머티리얼 전체 대신 보일 노드다(MaterialEditor 12.5b절 MED49 — 없으면 0이고 키에 쓰지 않는다).
    Guid previewNode{};
    const MaterialCookSources* sources = nullptr;
    // 번역에 넘기는 custom 속성 테이블이다(null이면 내장 테이블만 — 번역 입력 attributes와 같은
    // 값).
    const material::MaterialAttributeTable* attributes = nullptr;
    // 키 공통 헤더의 프로젝트 세대다(NuggetCache::ProjectGeneration).
    Guid projectGeneration{};
};

} // namespace rocks
