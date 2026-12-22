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
    // 대표 에셋(변형·잎 인스턴스면 그 인스턴스)을 주인으로 푼 참조 번호 공간이다
    // (ResolveMaterialReferenceTables).
    const MaterialReferenceTables* references = nullptr;
    // Log에 적는 대표 에셋이다.
    AssetId asset{};
};

} // namespace rocks
