#pragma once

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 에셋의 이름(논리 경로의 끝)이다. 저장하지 않은 새 에셋은 만들 때의 경로에서 얻고, 어디에도 없으면
// 비어 있다. 내보낼 파일의 이름을 짓는 데 쓴다. 다음 편집까지 산다.
//
// 사용 예:
//   const StringView name = FontAssetName(packages, asset);   // "/Game/Fonts/Title" → "Title"
StringView FontAssetName(const EditorPackageSet& packages, AssetId asset) noexcept;

} // namespace rocks::editor
