#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 텍스처 편집기의 셸 등록 이름과 탭 id다(Docs/Design/TextureEditor.ko.md 3장). 사용자 배치 파일
// (`AssetEditor-TextureEditor`)과 메뉴 이름(`AssetEditor.TextureEditor.*`)이 가리키므로 바꾸지
// 않는다. 텍스처 종류 다섯이 편집기 하나를 나눠 쓴다. 다른 모듈이 이 편집기의 툴바·메뉴에 항목을
// 더할 때 쓴다.
//
// 사용 예(그 타입의 편집기가 텍스처 편집기인지 본다):
//   if (extensions.AssetEditorName(type) == TextureEditorName) { … }
inline constexpr StringView TextureEditorName = "TextureEditor";
inline constexpr StringView TextureEditorViewportTab = "TextureEditor.Viewport";
inline constexpr StringView TextureEditorDetailsTab = "TextureEditor.Details";

// 툴바와 그 묶음이다(동적 — 텍스처 종류·형식에 있는 칸만 선다).
inline constexpr StringView TextureEditorToolBarName = "AssetEditor.TextureEditor.ToolBar";
inline constexpr StringView TextureEditorViewSection = "TextureView";

// 텍스처 편집기 명령 셋이다. 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다.
inline constexpr StringView TextureEditorCommandSetName = "Strata.TextureEditor";
// 명령 id 영역이다("STRATXED").
inline constexpr uint64 TextureEditorCommandDomain = 0x5354524154584544ull;
// 맞춤·배율이다.
inline constexpr Guid TextureScaleToFitCommand{TextureEditorCommandDomain, 1};
inline constexpr Guid TextureScaleToFillCommand{TextureEditorCommandDomain, 2};
inline constexpr Guid TextureActualSizeCommand{TextureEditorCommandDomain, 3};
inline constexpr Guid TextureZoomInCommand{TextureEditorCommandDomain, 4};
inline constexpr Guid TextureZoomOutCommand{TextureEditorCommandDomain, 5};
// 채널 토글과 회색 보기다.
inline constexpr Guid TextureRedChannelCommand{TextureEditorCommandDomain, 6};
inline constexpr Guid TextureGreenChannelCommand{TextureEditorCommandDomain, 7};
inline constexpr Guid TextureBlueChannelCommand{TextureEditorCommandDomain, 8};
inline constexpr Guid TextureAlphaChannelCommand{TextureEditorCommandDomain, 9};
inline constexpr Guid TextureDesaturateCommand{TextureEditorCommandDomain, 10};
// mip 고정과 앞뒤 mip이다.
inline constexpr Guid TextureFixedMipCommand{TextureEditorCommandDomain, 11};
inline constexpr Guid TextureNextMipCommand{TextureEditorCommandDomain, 12};
inline constexpr Guid TexturePreviousMipCommand{TextureEditorCommandDomain, 13};
// 배경·테두리·표본 방식이다(사용자 설정 — 열린 편집기 모두가 따른다).
inline constexpr Guid TextureSolidBackgroundCommand{TextureEditorCommandDomain, 14};
inline constexpr Guid TextureCheckeredBackgroundCommand{TextureEditorCommandDomain, 15};
inline constexpr Guid TextureCheckeredFillBackgroundCommand{TextureEditorCommandDomain, 16};
inline constexpr Guid TextureDrawBorderCommand{TextureEditorCommandDomain, 17};
inline constexpr Guid TextureDefaultSamplingCommand{TextureEditorCommandDomain, 18};
inline constexpr Guid TextureNearestSamplingCommand{TextureEditorCommandDomain, 19};
// 원본 파일 다시 읽기와 설정 화면 열기다.
inline constexpr Guid TextureReimportCommand{TextureEditorCommandDomain, 20};
inline constexpr Guid TextureSettingsCommand{TextureEditorCommandDomain, 21};
inline constexpr uint32 TextureEditorCommandCount = 21;

} // namespace rocks::editor
