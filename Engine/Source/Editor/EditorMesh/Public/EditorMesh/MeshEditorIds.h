#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 메시 편집기 둘의 셸 등록 이름과 탭 id다(Docs/Design/MeshEditor 6.3절). 사용자 배치 파일
// (`AssetEditor-StaticMeshEditor`)과 메뉴 이름(`AssetEditor.StaticMeshEditor.*`)이 가리키므로
// 바꾸지 않는다. 다른 모듈이 이 편집기의 툴바·메뉴에 항목을 더하거나 열린 창이 메시 편집기인지 볼
// 때 쓴다.
//
// 사용 예(그 타입의 편집기가 정적 메시 편집기인지 본다):
//   if (extensions.AssetEditorName(type) == StaticMeshEditorName) { … }
inline constexpr StringView StaticMeshEditorName = "StaticMeshEditor";
inline constexpr StringView StaticMeshEditorViewportTab = "StaticMeshEditor.Viewport";
inline constexpr StringView StaticMeshEditorDetailsTab = "StaticMeshEditor.Details";

inline constexpr StringView SkeletalMeshEditorName = "SkeletalMeshEditor";
inline constexpr StringView SkeletalMeshEditorViewportTab = "SkeletalMeshEditor.Viewport";
inline constexpr StringView SkeletalMeshEditorAssetDetailsTab = "SkeletalMeshEditor.AssetDetails";

// 메시 편집기 명령 셋이다(6.6절 — UE FStaticMeshEditorCommands·FSkeletalMeshEditorCommands). MX1
// 에는 명령이 없고 Reimport(MX2)부터 더한다. 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다.
inline constexpr StringView StaticMeshEditorCommandSetName = "Strata.StaticMeshEditor";
inline constexpr StringView SkeletalMeshEditorCommandSetName = "Strata.SkeletalMeshEditor";
// 명령 id 영역이다("STRASMED"·"STRASKED").
inline constexpr uint64 StaticMeshEditorCommandDomain = 0x53545241534D4544ull;
inline constexpr uint64 SkeletalMeshEditorCommandDomain = 0x53545241534B4544ull;

} // namespace rocks::editor
