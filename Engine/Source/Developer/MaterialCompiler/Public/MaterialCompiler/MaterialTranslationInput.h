#pragma once

#include <MaterialCompiler/MaterialFontFacts.h>
#include <MaterialCompiler/MaterialPreviewRoot.h>
#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Core/Text/NamePool.h>
#include <MaterialCompiler/MaterialCollectionLayout.h>
#include <MaterialCompiler/MaterialLayerOverride.h>
#include <MaterialCompiler/MaterialSourceProvider.h>
#include <MaterialCompiler/MaterialSparseVolumeTextureFacts.h>
#include <MaterialCompiler/MaterialVirtualTextureFacts.h>
#include <MaterialCompiler/MaterialStaticLayerWeight.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>
#include <MaterialCompiler/MaterialTextureFacts.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialSchema/MaterialAttributeTable.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeSnapshot.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <NodeGraph/GraphDocument.h>

// 머티리얼 그래프 번역의 입력이다(Docs/Design/MaterialSystem 6.3·6.8절). 객체 주소를 들고 가지
// 않는다: 그래프 문서 snapshot, 노드 카탈로그, 기본 속성, 번역 대상, static 값, 컬렉션 layout을
// 값으로 받는다.
//
// 수명: 가리키는 문서·카탈로그·이름 pool·속성은 번역이 끝날 때까지 살아 있고 바뀌지 않아야 한다.
namespace rocks::material {

struct MaterialTranslationInput {
    // 도메인 Material인 그래프 문서다. 번역은 주 그래프(mainGraph)의 출력 노드에서 시작한다.
    const nodegraph::GraphDocument& document;
    // 문서 노드 종류의 정의다(종류 Name으로 찾는다).
    const MaterialNodeCatalog& catalog;
    // 문서 Name이 속한 pool이다. 번역은 TryFind로만 찾고 정적 키를 intern한다.
    NamePool& names;
    // 영역·블렌드 모드·반투명 속성(출력 핀 활성 판정 — V5).
    const MaterialTraitsDesc& traits;
    // 진단에 넣는 자산 id(AssetId의 Guid 값)다.
    Guid asset;
    // 번역 대상(품질·형식 사실·프로필 기능 — 6.9절 MS2b3)이다. 기본값은 UE 기본이다.
    MaterialTranslationTarget target{};
    // static 파라미터 값이다(6.10절 MS2c2 — 없는 파라미터는 노드 기본값).
    Span<const MaterialStaticParameterValue> staticParameters{};
    // 머티리얼이 참조할 수 있는 파라미터 컬렉션 layout이다(6.10절 MS2c2 — 없으면 컬렉션 노드는
    // "invalid Collection" 오류다).
    Span<const MaterialCollectionLayout> collections{};
    // 머티리얼이 참조하는 텍스처 에셋 사실이다(6.10절 MS2c3 — 없는 asset 참조는 해석 오류).
    Span<const MaterialTextureFacts> textures{};
    // 등록된 custom 속성 테이블이다(6.12절 MS2e1 — 없으면 내장 테이블만). 번역 동안 살아 있어야
    // 한다.
    const MaterialAttributeTable* attributes = nullptr;
    // 원본 공급이다(6.12절 MS2e2 — 함수 호출·MaterialSample). 없으면 그 노드는 에셋 없음 진단이다.
    const MaterialSourceProvider* sources = nullptr;
    // 도달 판정 모드다(5.4절 V12 개정 65 — Unreal 교환 UXR14 c): static 선택의 고르지 않은 쪽
    // (StaticSwitch·StaticSwitchParameter의 다른 가지, StaticSwitch Value 위쪽, 숨긴 레이어)도
    // 번역해 닿는 것으로 보고, 닿는 자리 노드를 MaterialTranslation::reachedUnknownNodes에 담는다.
    // 결과 IR은 셰이더로 쓰지 않는다 — FindReachingUnknownNodes가 켠다.
    bool allStaticBranches = false;
    // 인스턴스 유효 레이어 스택이다(12.10절 MS7a 3항): overridesLayers면 주 그래프 레이어 노드가
    // defaultLayers 대신 이 목록을 읽는다(MaterialSample 사본 안 레이어 노드에는 걸지 않는다).
    Span<const MaterialLayerOverride> layers{};
    bool overridesLayers = false;
    // 노드 미리보기다(Docs/Design/MaterialEditor 12.5b절 MED42). 0이 아니면 출력 노드의 연결 대신
    // 이 노드의 첫 출력을 색으로 바꿔 Emissive Color에 넣고, 그 노드의 상류만 번역한다. 하위 그래프
    // 안의 노드도 된다. 함수의 출력 노드면 그 입력에 이은 값이다(MaterialEditor 15.6절 — 함수
    // 미리보기). 이 노드가 없거나 출력이 없으면 번역은 InvalidArgument다. traits는 부르는
    // 쪽이 정한다(노드 그림은 UserInterface·Opaque).
    Guid previewNode{};
    // previewNode의 값을 잇는 자리다. Color가 아니면 값의 종류가 맞아야 한다. 종류는 Color로 번역한
    // 결과의 MaterialTranslation::previewRoot로 안다.
    MaterialPreviewRoot previewRoot = MaterialPreviewRoot::Color;
    // 출력 노드의 핀 이름이다("BaseColor"). previewNode가 출력 노드일 때만 쓰고, 그 핀에 이은 값을
    // 보인다(텍스처로 굽기 — Docs/Design/TextureGraph.ko.md 5.8절). 잇지 않은 핀이면 번역은
    // InvalidArgument다.
    StringView previewPin{};
    // 보이는 값이 속성 집합일 때 색으로 바꿀 속성의 이름이다. 비었으면 Base Color다.
    StringView previewAttribute{};
    // 머티리얼이 참조하는 sparse volume texture 에셋 사실이다(6.14절 6항 — 없는 asset 참조는
    // "Requires valid SparseVolumeTexture" 오류다).
    Span<const MaterialSparseVolumeTextureFacts> sparseVolumeTextures{};
    // 런타임 가상 텍스처 사실이다(참조마다 하나 — Docs/Design/VirtualTexture 7.6절).
    Span<const MaterialVirtualTextureFacts> virtualTextures{};
    // 글꼴 사실이다(참조한 글꼴마다 하나 — 6.15절 2항). 글꼴 노드가 읽는 페이지의 사실은 textures에
    // 있어야 한다.
    Span<const MaterialFontFacts> fonts{};
    // catalog를 만든 노드 스냅숏이다(지형 14.6.1절 — 등록한 모듈 노드의 lowering). null이면 엔진
    // 노드만 번역한다.
    const MaterialNodeSnapshot* nodes = nullptr;
    // 칠 layer weight다(지형 14.6.2절 — NormalizeStaticLayerWeights를 거친 것). 비지 않으면
    // textures에 EmptyWeightmapTextureId의 사실이 있어야 한다.
    Span<const MaterialStaticLayerWeight> layerWeights{};
    // 지형 없이 보는 미리보기인가다. 참이면 layerWeights에 없는 layer가 노드의 미리보기 weight를
    // 쓴다(UE 머티리얼 에디터의 preview 머티리얼).
    bool preview = false;
};

} // namespace rocks::material
