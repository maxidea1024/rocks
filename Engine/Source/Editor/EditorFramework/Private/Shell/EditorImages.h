#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class VectorImageAtlas;

} // namespace rocks::ui

namespace rocks::editor {

// 엔진 폴더 기준 에디터 그림 폴더다(Docs/Design/RocksStrata 22.5절 ST8a4 5 — UE
// Engine/Content/Editor/Slate). 엔진 UI 그림(Content/Ui/Icons — 게임도 쓴다)과 나눈다.
inline constexpr StringView EditorIconDirectory = "Content/Editor/Icons";

// 에디터 그림(EditorIconDirectory 아래 *.svg — 키는 그 폴더 기준 상대 경로, 예
// "AssetBrowser/Folder")을 atlas에 더한다. 엔진 UI 그림 뒤에 부른다. 실패하면 원인을 Warning으로
// 남기고 오류를 돌려준다(셸은 아이콘 없이 연다 — 패널이 빈 아이콘을 그린다). 오류: 엔진 폴더 없음
// NotFound, 경로가 너무 김 Overflow, 할당 실패, RegisterDirectory의 오류.
Result<usize> RegisterEditorImages(ui::VectorImageAtlas& atlas) noexcept;

} // namespace rocks::editor
