#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 머티리얼 편집기의 셸 등록 이름과 탭 id다(Docs/Design/MaterialEditor 5.8절). 사용자 배치 파일
// (`AssetEditor-MaterialEditor`)과 메뉴 이름(`AssetEditor.MaterialEditor.*`)이 가리키므로 바꾸지
// 않는다. 다른 모듈이 이 편집기의 툴바·메뉴에 항목을 더할 때 쓴다.
//
// 사용 예(열린 창이 머티리얼 편집기인지 본다):
//   if (assetEditors.FindEditorName(asset) == MaterialEditorName) { … }
inline constexpr StringView MaterialEditorName = "MaterialEditor";
inline constexpr StringView MaterialEditorViewportTab = "MaterialEditor.Viewport";
inline constexpr StringView MaterialEditorDetailsTab = "MaterialEditor.Details";
inline constexpr StringView MaterialEditorGraphTab = "MaterialEditor.Graph";
inline constexpr StringView MaterialEditorPaletteTab = "MaterialEditor.Palette";
inline constexpr StringView MaterialEditorFindResultsTab = "MaterialEditor.FindResults";
inline constexpr StringView MaterialEditorStatsTab = "MaterialEditor.Stats";
inline constexpr StringView MaterialEditorHlslCodeTab = "MaterialEditor.HlslCode";
inline constexpr StringView MaterialEditorPlatformStatsTab = "MaterialEditor.PlatformStats";
inline constexpr StringView MaterialEditorPreviewSceneTab = "MaterialEditor.PreviewScene";
inline constexpr StringView MaterialEditorParametersTab = "MaterialEditor.Parameters";
inline constexpr StringView MaterialEditorCustomPrimitiveDataTab =
    "MaterialEditor.CustomPrimitiveData";
// 레이어 노드가 처음 갖는 레이어다(함수 창에는 없다).
inline constexpr StringView MaterialEditorLayersTab = "MaterialEditor.LayerParameters";
inline constexpr StringView MaterialEditorOverviewTab = "MaterialEditor.Overview";
inline constexpr StringView MaterialEditorNamedReroutesTab = "MaterialEditor.NamedReroutes";

// 머티리얼 편집기 명령 셋이다(5.8절 ME1c2 세부 2 — UE FMaterialEditorCommands, 부모는 GraphEditor
// 셋). 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다.
//
// 사용 예(다른 모듈이 Home을 자기 메뉴에 놓는다 — 창 명령 목록에서 찾는 명령 항목):
//   (void)menus.AddEntry(owner, menu, section, {.kind = MenuEntryKind::Command, .name = "Home",
//                                               .command = MaterialEditorHomeCommand});
inline constexpr StringView MaterialEditorCommandSetName = "Strata.MaterialEditor";
// 명령 id 영역이다("STRAMTED").
inline constexpr uint64 MaterialEditorCommandDomain = 0x535452414D544544ull;
// 결과 노드를 보기 가운데에 두고 고른다(없으면 원점 — 배율 그대로, UE CameraHome).
inline constexpr Guid MaterialEditorHomeCommand{MaterialEditorCommandDomain, 1};
// 연결선 모양이다(라디오 — 창마다, 기본 Curve).
inline constexpr Guid MaterialEditorCurveWiresCommand{MaterialEditorCommandDomain, 2};
inline constexpr Guid MaterialEditorLineWiresCommand{MaterialEditorCommandDomain, 3};
// Find Results 탭을 앞에 열고 검색 칸에 초점을 준다(10.2절 MEF2 — UE FindInMaterial).
inline constexpr Guid MaterialEditorSearchCommand{MaterialEditorCommandDomain, 4};
// Stats 탭을 열고 닫는다(11.2절 MES9 — UE ToggleMaterialStats). 탭이 열려 있으면 체크다.
inline constexpr Guid MaterialEditorStatsCommand{MaterialEditorCommandDomain, 5};
// 변경을 원본에 적용해 레벨에 보인다(12.4절 — UE Apply). 적용할 것이 있을 때만 켜진다.
inline constexpr Guid MaterialEditorApplyCommand{MaterialEditorCommandDomain, 6};
// 편집을 미리보기에 바로 보일지다(토글 — UE ToggleLivePreview).
inline constexpr Guid MaterialEditorLivePreviewCommand{MaterialEditorCommandDomain, 7};
// 시간에 따라 달라지는 노드의 그림을 움직일지다(토글 — UE ToggleRealtimeExpressions).
inline constexpr Guid MaterialEditorRealtimeNodesCommand{MaterialEditorCommandDomain, 8};
// 그래프를 고칠 때마다 모든 노드의 그림을 다시 만들지다(토글 — UE AlwaysRefreshAllPreviews).
inline constexpr Guid MaterialEditorAllNodePreviewsCommand{MaterialEditorCommandDomain, 9};
// 모든 노드의 그림을 지금 다시 만든다(UE ForceRefreshPreviews).
inline constexpr Guid MaterialEditorRefreshPreviewsCommand{MaterialEditorCommandDomain, 10};
// 마우스 아래의 노드를 뷰포트로 본다(12.5b절 — UE PreviewHoveredNode). 이미 보이는 노드이거나
// 아래에 노드가 없으면 멈춘다.
inline constexpr Guid MaterialEditorPreviewHoveredNodeCommand{MaterialEditorCommandDomain, 11};
// 결과에 쓰이지 않는 노드를 모두 지운다(13.3절 — UE CleanUnusedExpressions).
inline constexpr Guid MaterialEditorCleanUpCommand{MaterialEditorCommandDomain, 12};
// 연결 없는 핀을 숨길지다(토글 — UE ShowHideConnectors).
inline constexpr Guid MaterialEditorHideUnconnectedPinsCommand{MaterialEditorCommandDomain, 13};
// 텍스처와 맞지 않는 샘플러 종류를 고친다(UE FixupMismatchedSamplers).
inline constexpr Guid MaterialEditorFixSamplersCommand{MaterialEditorCommandDomain, 14};
// 고른 노드와 관련 없는 노드를 흐리게 할지다(토글 — UE ToggleHideUnrelatedNodes). 아래 셋은 그
// 옵션 토글이다.
inline constexpr Guid MaterialEditorHideUnrelatedCommand{MaterialEditorCommandDomain, 15};
inline constexpr Guid MaterialEditorLockNodeStateCommand{MaterialEditorCommandDomain, 16};
inline constexpr Guid MaterialEditorFocusWholeChainCommand{MaterialEditorCommandDomain, 17};
inline constexpr Guid MaterialEditorSelectFocusedNodesCommand{MaterialEditorCommandDomain, 18};
// 고른 노드에 하는 명령이다(13.4절). 노드 메뉴에는 누른 노드의 종류에 맞는 것만 선다.
// Asset Browser에서 고른 텍스처를 넣는다(UE UseCurrentTexture).
inline constexpr Guid MaterialEditorUseCurrentTextureCommand{MaterialEditorCommandDomain, 19};
inline constexpr Guid MaterialEditorConvertToTextureObjectsCommand{MaterialEditorCommandDomain, 20};
inline constexpr Guid MaterialEditorConvertToTextureSamplesCommand{MaterialEditorCommandDomain, 21};
// 이름 있는 재경유다. 다섯은 노드 하나를 골랐을 때만 할 수 있다.
inline constexpr Guid MaterialEditorConvertToNamedRerouteCommand{MaterialEditorCommandDomain, 22};
inline constexpr Guid MaterialEditorSelectRerouteUsagesCommand{MaterialEditorCommandDomain, 23};
inline constexpr Guid MaterialEditorCreateRerouteUsageCommand{MaterialEditorCommandDomain, 24};
inline constexpr Guid MaterialEditorSelectRerouteDeclarationCommand{MaterialEditorCommandDomain,
                                                                    25};
inline constexpr Guid MaterialEditorConvertToRerouteCommand{MaterialEditorCommandDomain, 26};
inline constexpr Guid MaterialEditorConvertToParameterCommand{MaterialEditorCommandDomain, 27};
inline constexpr Guid MaterialEditorConvertToConstantCommand{MaterialEditorCommandDomain, 28};
inline constexpr Guid MaterialEditorPromoteToDoubleCommand{MaterialEditorCommandDomain, 29};
inline constexpr Guid MaterialEditorPromoteToFloatCommand{MaterialEditorCommandDomain, 30};
// 마우스 자리에 ComponentMask 노드를 만든다(UE CreateComponentMaskNode).
inline constexpr Guid MaterialEditorCreateComponentMaskCommand{MaterialEditorCommandDomain, 31};
// 고른 노드 하나의 종류를 즐겨 찾는 노드에 넣고 뺀다(13.4절 MED69). 읽기 전용 창에서도 된다.
inline constexpr Guid MaterialEditorAddToFavoritesCommand{MaterialEditorCommandDomain, 32};
inline constexpr Guid MaterialEditorRemoveFromFavoritesCommand{MaterialEditorCommandDomain, 33};
// Preview State다(14.3절 — UE QualityLevel_*·FeatureLevel_*). 고른 품질과 기능 등급에서 쓰이지 않는
// 노드를 흐리게 한다. 품질 다섯과 등급 넷은 저마다 하나만 고른다.
inline constexpr Guid MaterialEditorQualityAllCommand{MaterialEditorCommandDomain, 34};
inline constexpr Guid MaterialEditorQualityEpicCommand{MaterialEditorCommandDomain, 35};
inline constexpr Guid MaterialEditorQualityHighCommand{MaterialEditorCommandDomain, 36};
inline constexpr Guid MaterialEditorQualityMediumCommand{MaterialEditorCommandDomain, 37};
inline constexpr Guid MaterialEditorQualityLowCommand{MaterialEditorCommandDomain, 38};
inline constexpr Guid MaterialEditorTierAllCommand{MaterialEditorCommandDomain, 39};
inline constexpr Guid MaterialEditorTierMobileCommand{MaterialEditorCommandDomain, 40};
inline constexpr Guid MaterialEditorTierSm5Command{MaterialEditorCommandDomain, 41};
inline constexpr Guid MaterialEditorTierSm6Command{MaterialEditorCommandDomain, 42};
// 정적 스위치의 값이 고르지 않는 쪽의 노드도 흐리게 할지다(토글 — UE Hide Disabled).
inline constexpr Guid MaterialEditorHideDisabledCommand{MaterialEditorCommandDomain, 43};
// Platform Stats 탭을 열고 닫는다(14.6절 — UE TogglePlatformStats). 탭이 열려 있으면 체크다.
inline constexpr Guid MaterialEditorPlatformStatsCommand{MaterialEditorCommandDomain, 44};

// 키로 노드를 만드는 명령 셋이다(9.2절 MEN4 — UE FMaterialEditorSpawnNodeCommands, 부모 없음). 키를
// 누른 채 그래프를 클릭하면 노드가 생긴다. 명령은 어느 목록에도 매핑하지 않는다. 단축키 표에서
// 키를 바꾸는 데 쓴다. 번호는 단축키 파일이 가리키므로 바꾸지 않는다(MaterialNodeKeys.cpp의 표).
inline constexpr StringView MaterialNodeCommandSetName = "Strata.MaterialEditor.Nodes";
// 명령 id 영역이다("STRAMTNK").
inline constexpr uint64 MaterialNodeCommandDomain = 0x535452414D544E4Bull;

// 툴바 묶음과 하위 메뉴다(5.8절 ME1c2 세부 7, 13.3절 — UE 묶음 이름 MaterialTools·Graph).
inline constexpr StringView MaterialEditorToolBarName = "AssetEditor.MaterialEditor.ToolBar";
inline constexpr StringView MaterialEditorToolsSection = "MaterialTools";
inline constexpr StringView MaterialEditorGraphSection = "Graph";
inline constexpr StringView MaterialEditorStatsSection = "Stats";
inline constexpr StringView MaterialEditorHierarchyMenuName =
    "AssetEditor.MaterialEditor.ToolBar.Hierarchy";
inline constexpr StringView MaterialEditorWiresMenuName =
    "AssetEditor.MaterialEditor.ToolBar.Wires";
inline constexpr StringView MaterialEditorWireShapeSection = "WireShape";
inline constexpr StringView MaterialEditorLiveUpdateMenuName =
    "AssetEditor.MaterialEditor.ToolBar.LiveUpdate";
inline constexpr StringView MaterialEditorLiveUpdateSection = "LiveUpdateOptions";
inline constexpr StringView MaterialEditorCleanGraphMenuName =
    "AssetEditor.MaterialEditor.ToolBar.CleanGraph";
inline constexpr StringView MaterialEditorCleanGraphSection = "General";
inline constexpr StringView MaterialEditorPreviewStateMenuName =
    "AssetEditor.MaterialEditor.ToolBar.PreviewState";
inline constexpr StringView MaterialEditorPreviewQualitySection = "MaterialEditorQualityPreview";
inline constexpr StringView MaterialEditorPreviewTierSection = "MaterialEditorFeaturePreview";
inline constexpr StringView MaterialEditorPreviewSwitchSection = "StaticSwitchPreview";
inline constexpr StringView MaterialEditorHideUnrelatedMenuName =
    "AssetEditor.MaterialEditor.ToolBar.HideUnrelatedOptions";
inline constexpr StringView MaterialEditorHideUnrelatedSection = "OptionsSection";

// 머티리얼 인스턴스 창의 이름과 탭과 명령이다(15.5절 — UE FMaterialInstanceEditor). 바꾸지 않는
// 까닭은 머티리얼 편집기의 이름과 같다.
//
// 사용 예(다른 모듈이 인스턴스 창의 툴바에 항목을 더한다):
//   (void)menus.AddEntry(owner, MaterialInstanceEditorToolBarName,
//   MaterialInstanceEditorToolsSection,
//                        {.kind = MenuEntryKind::Command, .name = "Export", .command =
//                        ExportCommand});
inline constexpr StringView MaterialInstanceEditorName = "MaterialInstanceEditor";
inline constexpr StringView MaterialInstanceEditorViewportTab = "MaterialInstanceEditor.Viewport";
inline constexpr StringView MaterialInstanceEditorDetailsTab = "MaterialInstanceEditor.Details";
// 레이어와 그 안의 파라미터다(머티리얼 인스턴스만 — 함수 인스턴스에는 레이어가 없다).
inline constexpr StringView MaterialInstanceEditorLayersTab =
    "MaterialInstanceEditor.LayerParameters";
inline constexpr StringView MaterialInstanceEditorPreviewSceneTab =
    "MaterialInstanceEditor.PreviewScene";
inline constexpr StringView MaterialInstanceEditorPlatformStatsTab =
    "MaterialInstanceEditor.PlatformStats";
inline constexpr StringView MaterialInstanceEditorCommandSetName = "Strata.MaterialInstanceEditor";
// 명령 id 영역이다("STRAMTIN").
inline constexpr uint64 MaterialInstanceEditorCommandDomain = 0x535452414D54494Eull;
// 지금 결과에 닿지 않는 파라미터도 보일지다(토글 — UE ShowAllMaterialParameters).
inline constexpr Guid MaterialInstanceEditorShowInactiveCommand{MaterialInstanceEditorCommandDomain,
                                                                1};
// Platform Stats 탭을 열고 닫는다(UE TogglePlatformStats). 탭이 열려 있으면 체크다.
inline constexpr Guid MaterialInstanceEditorPlatformStatsCommand{
    MaterialInstanceEditorCommandDomain, 2};
// 함수 인스턴스의 편집을 레벨에 적용한다(15.7절 — 머티리얼 인스턴스의 창에는 없다).
inline constexpr Guid MaterialInstanceEditorApplyCommand{MaterialInstanceEditorCommandDomain, 3};
inline constexpr StringView MaterialInstanceEditorToolBarName =
    "AssetEditor.MaterialInstanceEditor.ToolBar";
inline constexpr StringView MaterialInstanceEditorToolsSection = "MaterialInstanceTools";
inline constexpr StringView MaterialInstanceEditorStatsSection = "Stats";
inline constexpr StringView MaterialInstanceEditorHierarchyMenuName =
    "AssetEditor.MaterialInstanceEditor.ToolBar.Hierarchy";

} // namespace rocks::editor
