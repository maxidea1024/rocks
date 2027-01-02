#pragma once

#include <Base/Types.h>
#include <Core/Guid.h>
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
// 천을 고르고 고치는 탭이다(12.5절). 기본 배치에는 없고 Window 메뉴로 연다.
inline constexpr StringView SkeletalMeshEditorClothingTab = "SkeletalMeshEditor.ClothPainting";
// 본과 소켓의 트리 탭이다(17.4절). 오른쪽 기둥의 위 묶음에 열려 있다.
inline constexpr StringView SkeletalMeshEditorSkeletonTreeTab = "SkeletalMeshEditor.SkeletonTree";
// morph target 목록과 가중치 미리 보기 탭이다(17.10절).
inline constexpr StringView SkeletalMeshEditorMorphTargetsTab = "SkeletalMeshEditor.MorphTargets";
// 메시의 커브 정보 탭이다(17.11절).
inline constexpr StringView SkeletalMeshEditorAnimCurvesTab = "SkeletalMeshEditor.AnimCurves";
// 여러 에셋에서 이름을 찾고 바꾸는 탭이다(17.12절). 기본 배치에는 없고 Window 메뉴로 연다.
inline constexpr StringView SkeletalMeshEditorFindReplaceTab = "SkeletalMeshEditor.FindReplace";
// 고른 본과 소켓, 커브의 값 탭이다(17.8·17.11절). 에셋 세부와 같은 묶음에 열려 있다.
inline constexpr StringView SkeletalMeshEditorDetailsTab = "SkeletalMeshEditor.Details";
// 미리보기 조명·배경 프로필을 고르고 고치는 탭이다(13.7절). 정적 메시는 기본 배치에 없고 Window
// 메뉴로 연다.
inline constexpr StringView StaticMeshEditorPreviewSceneTab = "StaticMeshEditor.PreviewScene";
inline constexpr StringView SkeletalMeshEditorPreviewSceneTab = "SkeletalMeshEditor.PreviewScene";

// 볼록 나누기 설정 탭이다(16.4절 12). 기본 배치에는 없고 Auto Convex Collision이나 Window 메뉴로
// 연다.
inline constexpr StringView StaticMeshEditorConvexDecompositionTab =
    "StaticMeshEditor.ConvexDecomposition";
// 소켓 목록과 고른 소켓의 Details 탭이다(16.5절). Details와 같은 묶음에 열려 있다.
inline constexpr StringView StaticMeshEditorSocketManagerTab = "StaticMeshEditor.SocketManager";

// 메시 편집기 명령 셋이다(6.6절 — UE FStaticMeshEditorCommands·FSkeletalMeshEditorCommands). 사용자
// 단축키 파일이 id로 가리키므로 바꾸지 않는다.
inline constexpr StringView StaticMeshEditorCommandSetName = "Strata.StaticMeshEditor";
inline constexpr StringView SkeletalMeshEditorCommandSetName = "Strata.SkeletalMeshEditor";
// 명령 id 영역이다("STRASMED"·"STRASKED").
inline constexpr uint64 StaticMeshEditorCommandDomain = 0x53545241534D4544ull;
inline constexpr uint64 SkeletalMeshEditorCommandDomain = 0x53545241534B4544ull;

// 기본 메시 재임포트다(10.13절 — 기록된 원본, 새 파일).
inline constexpr Guid StaticMeshReimportCommand{StaticMeshEditorCommandDomain, 1};
inline constexpr Guid StaticMeshReimportNewFileCommand{StaticMeshEditorCommandDomain, 2};
inline constexpr Guid SkeletalMeshReimportCommand{SkeletalMeshEditorCommandDomain, 1};
inline constexpr Guid SkeletalMeshReimportNewFileCommand{SkeletalMeshEditorCommandDomain, 2};
// 기본 메시와 따로 넣은 LOD의 재임포트다(10.14절 7 — 새 파일은 기본 메시에만 쓴다).
inline constexpr Guid StaticMeshReimportLodsCommand{StaticMeshEditorCommandDomain, 3};
inline constexpr Guid StaticMeshReimportLodsNewFileCommand{StaticMeshEditorCommandDomain, 4};
inline constexpr Guid SkeletalMeshReimportLodsCommand{SkeletalMeshEditorCommandDomain, 3};
inline constexpr Guid SkeletalMeshReimportLodsNewFileCommand{SkeletalMeshEditorCommandDomain, 4};
// 정적 메시의 단순 충돌 명령이다(16.4절 4 — 메뉴 차례).
inline constexpr Guid StaticMeshAddSphereCollisionCommand{StaticMeshEditorCommandDomain, 5};
inline constexpr Guid StaticMeshAddCapsuleCollisionCommand{StaticMeshEditorCommandDomain, 6};
inline constexpr Guid StaticMeshAddBoxCollisionCommand{StaticMeshEditorCommandDomain, 7};
inline constexpr Guid StaticMeshAdd10DopXCollisionCommand{StaticMeshEditorCommandDomain, 8};
inline constexpr Guid StaticMeshAdd10DopYCollisionCommand{StaticMeshEditorCommandDomain, 9};
inline constexpr Guid StaticMeshAdd10DopZCollisionCommand{StaticMeshEditorCommandDomain, 10};
inline constexpr Guid StaticMeshAdd18DopCollisionCommand{StaticMeshEditorCommandDomain, 11};
inline constexpr Guid StaticMeshAdd26DopCollisionCommand{StaticMeshEditorCommandDomain, 12};
inline constexpr Guid StaticMeshConvertBoxesCommand{StaticMeshEditorCommandDomain, 13};
inline constexpr Guid StaticMeshRemoveCollisionCommand{StaticMeshEditorCommandDomain, 14};
inline constexpr Guid StaticMeshDeleteCollisionCommand{StaticMeshEditorCommandDomain, 15};
inline constexpr Guid StaticMeshDuplicateCollisionCommand{StaticMeshEditorCommandDomain, 16};
inline constexpr Guid StaticMeshCopyCollisionCommand{StaticMeshEditorCommandDomain, 17};
inline constexpr Guid StaticMeshPasteCollisionCommand{StaticMeshEditorCommandDomain, 18};
inline constexpr Guid StaticMeshAutoConvexCommand{StaticMeshEditorCommandDomain, 19};
inline constexpr Guid StaticMeshCopyCollisionFromSelectedCommand{StaticMeshEditorCommandDomain, 20};
inline constexpr Guid StaticMeshFindSourceCommand{StaticMeshEditorCommandDomain, 21};
// 정적 메시 viewport의 보기 명령이다(16.6절 1 — Show 메뉴 차례).
inline constexpr Guid StaticMeshShowSocketsCommand{StaticMeshEditorCommandDomain, 22};
inline constexpr Guid StaticMeshShowVerticesCommand{StaticMeshEditorCommandDomain, 23};
inline constexpr Guid StaticMeshShowNormalsCommand{StaticMeshEditorCommandDomain, 24};
inline constexpr Guid StaticMeshShowTangentsCommand{StaticMeshEditorCommandDomain, 25};
inline constexpr Guid StaticMeshShowBinormalsCommand{StaticMeshEditorCommandDomain, 26};
inline constexpr Guid StaticMeshShowPivotCommand{StaticMeshEditorCommandDomain, 27};
inline constexpr Guid StaticMeshShowBoundsCommand{StaticMeshEditorCommandDomain, 28};
inline constexpr Guid StaticMeshShowSimpleCollisionCommand{StaticMeshEditorCommandDomain, 29};
inline constexpr Guid StaticMeshShowComplexCollisionCommand{StaticMeshEditorCommandDomain, 30};
inline constexpr Guid StaticMeshShowVertexColorsCommand{StaticMeshEditorCommandDomain, 31};
inline constexpr Guid StaticMeshShowMaterialMasksCommand{StaticMeshEditorCommandDomain, 32};
// 천 칠하기를 켜고 끈다(14.6절 1).
inline constexpr Guid SkeletalMeshClothPaintCommand{SkeletalMeshEditorCommandDomain, 5};
// 천 칠하기 단축키다(14.8절 5·6 — 미리보기 viewport가 초점을 가졌을 때).
inline constexpr Guid SkeletalMeshBrushRadiusUpCommand{SkeletalMeshEditorCommandDomain, 6};
inline constexpr Guid SkeletalMeshBrushRadiusDownCommand{SkeletalMeshEditorCommandDomain, 7};
inline constexpr Guid SkeletalMeshBrushStrengthUpCommand{SkeletalMeshEditorCommandDomain, 8};
inline constexpr Guid SkeletalMeshBrushStrengthDownCommand{SkeletalMeshEditorCommandDomain, 9};
inline constexpr Guid SkeletalMeshBrushFalloffUpCommand{SkeletalMeshEditorCommandDomain, 10};
inline constexpr Guid SkeletalMeshBrushFalloffDownCommand{SkeletalMeshEditorCommandDomain, 11};
inline constexpr Guid SkeletalMeshApplyClothGradientCommand{SkeletalMeshEditorCommandDomain, 12};
// 스킨 메시 viewport의 본 보기 명령이다(17.5절 10 — Bones 메뉴 차례, 첫 것은 메뉴에 없다).
inline constexpr Guid SkeletalMeshShowBonesCommand{SkeletalMeshEditorCommandDomain, 13};
inline constexpr Guid SkeletalMeshShowSocketsCommand{SkeletalMeshEditorCommandDomain, 14};
inline constexpr Guid SkeletalMeshShowBoneNamesCommand{SkeletalMeshEditorCommandDomain, 15};
inline constexpr Guid SkeletalMeshMultiColorBonesCommand{SkeletalMeshEditorCommandDomain, 16};
inline constexpr Guid SkeletalMeshDrawAllBonesCommand{SkeletalMeshEditorCommandDomain, 17};
inline constexpr Guid SkeletalMeshDrawSelectedBonesCommand{SkeletalMeshEditorCommandDomain, 18};
inline constexpr Guid SkeletalMeshDrawSelectedAndParentsCommand{SkeletalMeshEditorCommandDomain,
                                                                19};
inline constexpr Guid SkeletalMeshDrawSelectedAndChildrenCommand{SkeletalMeshEditorCommandDomain,
                                                                 20};
inline constexpr Guid SkeletalMeshDrawSelectedAndBothCommand{SkeletalMeshEditorCommandDomain, 21};
inline constexpr Guid SkeletalMeshDrawNoBonesCommand{SkeletalMeshEditorCommandDomain, 22};
inline constexpr Guid SkeletalMeshAllLocalAxesCommand{SkeletalMeshEditorCommandDomain, 23};
inline constexpr Guid SkeletalMeshSelectedLocalAxesCommand{SkeletalMeshEditorCommandDomain, 24};
inline constexpr Guid SkeletalMeshNoLocalAxesCommand{SkeletalMeshEditorCommandDomain, 25};
// 스킨 메시 창의 소켓 편집이다(MeshEditor 17.7절). 지우기·복사·붙여넣기·이름 바꾸기는 공용 편집
// 명령이다.
inline constexpr Guid SkeletalMeshAddSocketCommand{SkeletalMeshEditorCommandDomain, 26};
inline constexpr Guid SkeletalMeshPasteSocketsToBoneCommand{SkeletalMeshEditorCommandDomain, 27};
inline constexpr Guid SkeletalMeshCreateMeshSocketCommand{SkeletalMeshEditorCommandDomain, 28};
inline constexpr Guid SkeletalMeshRemoveMeshSocketCommand{SkeletalMeshEditorCommandDomain, 29};
inline constexpr Guid SkeletalMeshPromoteSocketCommand{SkeletalMeshEditorCommandDomain, 30};
// Anim Curves 탭의 "Find Curve Uses"다(MeshEditor 17.12절 MX9h3 6).
inline constexpr Guid SkeletalMeshFindCurveUsesCommand{SkeletalMeshEditorCommandDomain, 31};
// 미리보기의 본에 더한 자세를 뺀다(17.13절 6 — UE FSkeletonTreeCommands).
inline constexpr Guid SkeletalMeshResetBoneTransformsCommand{SkeletalMeshEditorCommandDomain, 32};
inline constexpr Guid SkeletalMeshResetAllBoneTransformsCommand{SkeletalMeshEditorCommandDomain,
                                                                33};

// 툴바와 그 Mesh 묶음, 재임포트 펼침 메뉴와 그 묶음이다(UE "Mesh"·"Reimport").
inline constexpr StringView StaticMeshEditorToolBarName = "AssetEditor.StaticMeshEditor.ToolBar";
inline constexpr StringView SkeletalMeshEditorToolBarName =
    "AssetEditor.SkeletalMeshEditor.ToolBar";
inline constexpr StringView MeshEditorToolBarSection = "Mesh";
inline constexpr StringView StaticMeshEditorReimportMenuName =
    "AssetEditor.StaticMeshEditor.ToolBar.Reimport";
inline constexpr StringView SkeletalMeshEditorReimportMenuName =
    "AssetEditor.SkeletalMeshEditor.ToolBar.Reimport";
inline constexpr StringView MeshEditorReimportSection = "Reimport";
// 정적 메시의 충돌 메뉴다(16.4절 3). 메뉴 막대와 툴바의 Command 묶음이 같은 메뉴를 연다. 묶음
// Edit는 형상을 고치는 명령, Tools는 나누기·다른 메시·소스 파일이다.
inline constexpr StringView StaticMeshEditorMainMenuName = "AssetEditor.StaticMeshEditor.MainMenu";
inline constexpr StringView StaticMeshEditorCollisionMenuName =
    "AssetEditor.StaticMeshEditor.MainMenu.Collision";
inline constexpr StringView MeshEditorCollisionEntry = "Collision";
inline constexpr StringView MeshEditorToolBarCommandSection = "Command";
// 툴바의 Command 묶음에서 Collision 뒤에 서는 UV 메뉴와 그 묶음이다(16.6절 8 — UE "UVToolbar").
inline constexpr StringView StaticMeshEditorUvMenuName = "AssetEditor.StaticMeshEditor.ToolBar.UV";
inline constexpr StringView MeshEditorUvEntry = "UVToolbar";
inline constexpr StringView MeshEditorUvSection = "UVDisplayOptions";
inline constexpr StringView MeshEditorCollisionEditSection = "CollisionEdit";
inline constexpr StringView MeshEditorCollisionToolsSection = "CollisionTools";
// 정적 메시의 Asset 메뉴와 그 안의 Find Source다(16.4절 3). 셸의 Asset 묶음에 잇는다.
inline constexpr StringView StaticMeshEditorAssetMenuName =
    "AssetEditor.StaticMeshEditor.MainMenu.Asset";
inline constexpr StringView MeshEditorFindSourceEntry = "FindSource";
// 정적 메시의 Edit 메뉴와 소켓 묶음이다(16.5절 8).
inline constexpr StringView StaticMeshEditorEditMenuName =
    "AssetEditor.StaticMeshEditor.MainMenu.Edit";
inline constexpr StringView MeshEditorSocketsSection = "Sockets";

} // namespace rocks::editor
