#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 블렌드 편집기의 셸 등록 이름과 탭, 명령 id다(Docs/Design/AnimationBlend 10.2, 10.11.5절). 사용자
// 배치 파일(`AssetEditor-AnimationBlendEditor`)과 단축키 파일, 메뉴 이름이 가리키므로 바꾸지
// 않는다. 다른 모듈이 이 편집기의 툴바나 메뉴에 항목을 더할 때 쓴다.
inline constexpr StringView AnimationBlendEditorName = "AnimationBlendEditor";
inline constexpr StringView AnimationBlendGridTab = "AnimationBlendEditor.Grid";
inline constexpr StringView AnimationBlendSkeletonTreeTab = "AnimationBlendEditor.SkeletonTree";
inline constexpr StringView AnimationBlendDetailsTab = "AnimationBlendEditor.Details";
inline constexpr StringView AnimationBlendAssetBrowserTab = "AnimationBlendEditor.AssetBrowser";
inline constexpr StringView AnimationBlendViewportTab = "AnimationBlendEditor.Viewport";
inline constexpr StringView AnimationBlendPreviewSceneTab = "AnimationBlendEditor.PreviewScene";

// 명령 셋이다(부모는 공용 편집 셋).
inline constexpr StringView AnimationBlendEditorCommandSetName = "Strata.AnimationBlendEditor";
// 명령 id 영역이다("ANIMBLED").
inline constexpr uint64 AnimationBlendEditorCommandDomain = 0x414e494d424c4544ull;
// 미리 보기의 메시를 에셋에 적는다.
inline constexpr Guid AnimationBlendEditorApplyPreviewMeshCommand{AnimationBlendEditorCommandDomain,
                                                                  1};
// 100부터는 미리 보기의 재생 명령이다(Private/Preview/AnimationPreviewCommands.h).

// 툴바와 그 묶음이다.
inline constexpr StringView AnimationBlendEditorToolBarName =
    "AssetEditor.AnimationBlendEditor.ToolBar";
inline constexpr StringView AnimationBlendPreviewMeshSection = "PreviewMesh";
inline constexpr StringView AnimationBlendStatusSection = "BlendStatus";

} // namespace rocks::editor
