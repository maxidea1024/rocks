#pragma once

#include <Object/AssetId.h>

namespace rocks {

class MaterialCookSources;
struct MaterialReferenceTables;

namespace material {

class MaterialNodeCatalog;

} // namespace material

namespace nodegraph {

struct GraphDocument;

} // namespace nodegraph

// MaterialTranslationLinker의 입력이다(모두 빌린다 — linker보다 오래 산다). 쿠킹 밖에서는
// MaterialTranslationPrepared::LinkInputs가 채운다.
struct MaterialTranslationLinkInputs {
    const material::MaterialNodeCatalog* catalog = nullptr;
    // 루트 Material의 그래프와 에셋이다(루트 그래프 파라미터의 소유 에셋).
    const nodegraph::GraphDocument* root = nullptr;
    AssetId rootAsset{};
    // 번역에 쓴 모은 참조다.
    const MaterialCookSources* sources = nullptr;
    // 대표 에셋(변형·잎 인스턴스면 그 인스턴스)을 주인으로 다시 만든 참조 번호 공간이다
    // (CollectMaterialReferenceTables).
    const MaterialReferenceTables* references = nullptr;
    // Log에 적는 대표 에셋이다.
    AssetId asset{};
    // 번역이 읽은 파라미터만 표에 넣는다. 끄면 번역이 읽지 않은 custom primitive data
    // 파라미터도 넣는다(컴포넌트가 이름으로 값을 쓴다). 노드 하나의 그림이 켠다 — 그래프의
    // 다른 곳에서 어긋난 기본값이 그림을 막지 않는다(MaterialEditor 12.5b절 MED42).
    bool translatedOnly = false;
};

} // namespace rocks
