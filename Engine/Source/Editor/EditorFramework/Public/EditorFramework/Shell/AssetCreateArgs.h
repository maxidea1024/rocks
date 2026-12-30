#pragma once

#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetNameChoice.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 새 에셋 만들기 인자다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.12절 5 — UE
// UFactory::FactoryCreateNew의 경로·클래스 대응). AssetKindDesc::create가 받는다.
//
// - path: 확정된 논리 경로("/Game/Maps/NewLevelAsset" — 이름 편집이 끝난 값). 부르는 동안만
//   유효하다.
// - type: 만들 에셋 타입(종류의 type).
// - choice: 경로가 차 있을 때 하는 일이다. 사용자가 대화상자에서 고른 경로면 Exact다.
struct AssetCreateArgs {
    StringView path{};
    TypeId type{};
    AssetNameChoice choice = AssetNameChoice::FirstFree;
};

} // namespace rocks::editor
