#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;

} // namespace rocks

// Sandbox 게임 HUD 견본이다(Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md 51.5절
// "Sandbox HUD"). Designer 전이라 WidgetAsset 원본을 이 코드가 짓는다. 글꼴 에셋(Font FT3)이 없어
// 글자 없이 단색 brush와 진행 막대만 쓴다(UI flat 규칙 — 그라데이션 없음).
namespace rocks::ui {

// HUD 에셋의 논리 경로다(Sandbox `TestContent` 프로젝트의 `/Game`).
inline constexpr StringView SandboxHudPath = "/Game/Ui/W_SandboxHud";

// HUD 에셋의 고정 id다. 다시 만들어도(`ui-sample-content --replace`) 같아서 참조가 바뀌지 않는다.
inline constexpr AssetId SandboxHudAssetId{Guid{0x5244424855443031ull, 0x53414e44424f5848ull}};

// HUD의 화면 스택과 동작 표시줄 Widget 이름이다(Docs/Design/UiToolkit/51-Ut5Completion/
// 51.07-Ug3Design.ko.md "UG3c 구현 세부" 8항 — Sandbox가 이름으로 찾아 화면을 올린다).
inline constexpr StringView SandboxHudScreensName = "Screens";
inline constexpr StringView SandboxHudActionBarName = "ActionBar";
// 막대·조준선을 담은 캐시 판 이름이다(Docs/Design/UiToolkit 53.10.5절).
inline constexpr StringView SandboxHudFixedName = "HudFixed";

// asset(WidgetAsset handle)의 템플릿 트리를 HUD로 짓는다: root `AnchorCanvasWidget` "Hud" 아래에
// 차례로 캔버스 전체 `CachePanelWidget` "HudFixed", 캔버스 전체 `ScreenStackWidget` "Screens", 동작
// 표시줄을 둔다. "HudFixed" 안 `AnchorCanvasWidget` "HudFixedCanvas"에는 왼쪽 아래에 어두운 반투명
// `BorderWidget` 틀 둘("HealthFrame"·"EnergyFrame")과 그 안 `ProgressBarWidget` 둘("HealthBar" —
// 빨강, "EnergyBar" — 파랑, 고정 값), 가운데에 가로·세로 `BorderWidget`
// 조준선("CrosshairHorizontal"·"CrosshairVertical"), 오른쪽 아래에 가로 `BoundActionBarWidget`
// "ActionBar"(기본 단추 클래스, 크기는 내용대로). 트리가 없으면 먼저 WidgetAsset::Initialize로
// 만든다. 소유 스레드에서 부른다(안에서 objects의 소유 문맥 범위를 연다).
//
// 사용 예(열린 패키지의 대표 에셋):
//   auto asset = set.Registry().FindChild(set.Access(), package, StringView());
//   if (auto built = ui::BuildSandboxHud(set.Registry(), asset.Value()); !built) { ... }
//   set.Save(id, lock, EditorSaveOptions{});   // 새 패키지는 이미 dirty다
//
// 오류: asset이 WidgetAsset이 아니거나 없음(Resolve의 오류), 트리에 이미 root가 있음
// AlreadyExists, Widget 만들기·배치의 오류, 할당 실패. 실패하면 일부 Widget이 트리에 남을 수
// 있다(부른 쪽은 그 패키지를 저장하지 않는다 — 새 패키지 파일은 첫 Save가 만들므로 디스크에는
// 아무것도 생기지 않는다). EditorAssetInitializer(공개 전 트랜잭션)로 짓지 않는 것은 WidgetTree
// API가 공개된 객체에만 동작하기 때문이다.
ROCKS_UISAMPLECONTENT_API Result<void> BuildSandboxHud(ObjectRegistry& objects,
                                                       ObjectHandle asset) noexcept;

} // namespace rocks::ui
