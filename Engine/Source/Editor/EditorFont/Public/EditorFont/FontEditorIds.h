#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 글꼴 편집기의 셸 등록 이름과 탭 id다(Docs/Design/Font 17장). 사용자 배치 파일
// (`AssetEditor-FontFaceEditor`)과 메뉴 이름(`AssetEditor.FontFaceEditor.*`)이 가리키므로 바꾸지
// 않는다. 다른 모듈이 이 편집기의 툴바·메뉴에 항목을 더할 때 쓴다.
//
// 사용 예(그 타입의 편집기가 FontFace 창인지 본다):
//   if (extensions.AssetEditorName(type) == FontFaceEditorName) { … }
inline constexpr StringView FontFaceEditorName = "FontFaceEditor";
inline constexpr StringView FontFaceEditorDetailsTab = "FontFaceEditor.Details";
inline constexpr StringView FontFaceEditorPreviewTab = "FontFaceEditor.Preview";

// 툴바와 Asset 메뉴, 그 안의 묶음이다.
inline constexpr StringView FontFaceEditorToolBarName = "AssetEditor.FontFaceEditor.ToolBar";
inline constexpr StringView FontFaceEditorAssetMenuName =
    "AssetEditor.FontFaceEditor.MainMenu.Asset";
inline constexpr StringView FontFaceEditorFileSection = "FontFaceFile";

// FontFace 창의 명령 셋이다. 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다.
inline constexpr StringView FontFaceEditorCommandSetName = "Strata.FontFaceEditor";
// 명령 id 영역이다("STRFONTF").
inline constexpr uint64 FontFaceEditorCommandDomain = 0x535452464F4E5446ull;
// 원본 파일을 다시 읽는다(기록이 없으면 파일을 묻는다).
inline constexpr Guid FontFaceReimportCommand{FontFaceEditorCommandDomain, 1};
// 다른 원본 파일을 골라 읽는다.
inline constexpr Guid FontFaceReimportNewFileCommand{FontFaceEditorCommandDomain, 2};
// 원본 파일을 그대로 내보낸다.
inline constexpr Guid FontFaceExportCommand{FontFaceEditorCommandDomain, 3};
inline constexpr uint32 FontFaceEditorCommandCount = 3;

// Font 창의 셸 등록 이름과 탭 id다(배치 파일 `AssetEditor-FontEditor`, 메뉴
// `AssetEditor.FontEditor.*`).
inline constexpr StringView FontEditorName = "FontEditor";
inline constexpr StringView FontEditorCompositeFontTab = "FontEditor.CompositeFont";
inline constexpr StringView FontEditorPreviewTab = "FontEditor.Preview";
inline constexpr StringView FontEditorDetailsTab = "FontEditor.Details";
// Prebaked 글꼴의 창에만 있다. Composite Font 탭은 On Demand 글꼴의 창에만 있다.
inline constexpr StringView FontEditorTexturePagesTab = "FontEditor.TexturePages";
inline constexpr StringView FontEditorPageDetailsTab = "FontEditor.PageDetails";
// Prebaked 글꼴의 창이 배치를 따로 저장하는 이름이다(AssetEditorContent::layoutVariant).
inline constexpr StringView FontEditorPrebakedLayout = "Prebaked";

inline constexpr StringView FontEditorToolBarName = "AssetEditor.FontEditor.ToolBar";
inline constexpr StringView FontEditorAssetMenuName = "AssetEditor.FontEditor.MainMenu.Asset";
// 미리보기 색을 고르는 묶음이다.
inline constexpr StringView FontEditorPreviewSection = "FontPreview";
// 다시 굽는 묶음과 페이지 파일의 묶음이다(Prebaked).
inline constexpr StringView FontEditorBakeSection = "FontBake";
inline constexpr StringView FontEditorPagesSection = "FontPages";

// Font 창의 명령 셋이다. 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다.
inline constexpr StringView FontEditorCommandSetName = "Strata.FontEditor";
// 명령 id 영역이다("STRFONTE").
inline constexpr uint64 FontEditorCommandDomain = 0x535452464F4E5445ull;
// 미리보기의 배경색과 글자색을 고른다.
inline constexpr Guid FontBackgroundColorCommand{FontEditorCommandDomain, 1};
inline constexpr Guid FontForegroundColorCommand{FontEditorCommandDomain, 2};
// 아래는 Prebaked 글꼴의 창에만 보인다. 앞의 둘은 다시 굽기다: 기록된 설정 그대로, 설정을 고쳐서.
inline constexpr Guid FontReimportCommand{FontEditorCommandDomain, 3};
inline constexpr Guid FontBakeSettingsCommand{FontEditorCommandDomain, 4};
// 고른 페이지나 모든 페이지를 그림 파일로 바꾸고 내보낸다.
inline constexpr Guid FontUpdatePageCommand{FontEditorCommandDomain, 5};
inline constexpr Guid FontUpdateAllPagesCommand{FontEditorCommandDomain, 6};
inline constexpr Guid FontExportPageCommand{FontEditorCommandDomain, 7};
inline constexpr Guid FontExportAllPagesCommand{FontEditorCommandDomain, 8};
inline constexpr uint32 FontEditorCommandCount = 8;

} // namespace rocks::editor
