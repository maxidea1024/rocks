#pragma once

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// asset의 지금 이름(논리 경로의 끝)을 out에 쓴다. 아직 저장하지 않은 에셋이면 열린 패키지의
// 경로에서 읽는다. 이름을 바꾸는 동안에는 잠시 없을 수 있다. 오류: 색인에도 열린 패키지에도 없음
// NotFound, 할당 실패. 실패하면 out은 그대로다.
//
// 사용 예:
//   String name(allocator);
//   if (ReadAssetName(packages, mesh, name, allocator)) { label = Text::FromValue(name.View()); }
Result<void> ReadAssetName(const EditorPackageSet& packages, AssetId asset, String& out,
                           Allocator& allocator) noexcept;

// packages의 에셋이 쓰는 이름의 글이다. None이거나 읽지 못하면 빈 Text다.
Text ReadNameText(EditorPackageSet& packages, Name name) noexcept;

} // namespace rocks::editor
