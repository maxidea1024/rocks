#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::ui {
class DockManager;
} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphFindResults;
class MaterialApplyFlow;
class MaterialGraphTools;
class MaterialNodeActions;
class MaterialNodePreviews;
class MaterialNodeViewing;

// 창 명령이 움직이는 부품이다. 목록이 창보다 오래 살므로 약하게 쥔다.
struct MaterialEditorCommandTargets {
    WeakPtr<GraphCanvas> canvas;
    // Search, Stats, Platform Stats가 여는 탭의 독 영역과 찾기 화면이다(없으면 그 명령이 꺼진다).
    WeakPtr<ui::DockManager> docks{};
    WeakPtr<GraphFindResults> find{};
    // Apply와 Live Update가 쓰는 적용한 상태다(없으면 그 명령이 꺼진다).
    WeakPtr<MaterialApplyFlow> apply{};
    // 노드 그림이다(그릴 수 없는 실행이면 없고, 그 명령이 꺼진다).
    WeakPtr<MaterialNodePreviews> previews{};
    // 뷰포트로 보는 노드다(없거나 볼 수 없는 창이면 Preview Hovered Node가 꺼진다).
    WeakPtr<MaterialNodeViewing> viewing{};
    // 그래프 정리 도구다(없으면 Clean Graph, Preview State, Hide Unrelated의 명령이 꺼진다).
    WeakPtr<MaterialGraphTools> tools{};
    // 고른 노드에 하는 명령이다(없으면 그 명령이 꺼진다).
    WeakPtr<MaterialNodeActions> actions{};
};

// Find Results 탭을 앞에 열고 그 화면을 준다. 없거나 열지 못하면 null이다(까닭은 Error 로그).
SharedPtr<GraphFindResults> OpenMaterialFindResults(const WeakPtr<ui::DockManager>& docks,
                                                    const WeakPtr<GraphFindResults>& find) noexcept;

// 탭을 열고 닫는 명령의 동작이다. 다른 탭 뒤에 있어도 열린 탭이므로 닫는다(UE). 열려 있으면
// 체크다. tab은 상수 id다. 독 영역이 사라지면 꺼진다.
//
// 사용 예:
//   (void)list.Map(StatsCommand, MaterialTabToggle(docks, StatsTab));
ui::CommandAction MaterialTabToggle(const WeakPtr<ui::DockManager>& docks, StringView tab) noexcept;

// 창의 편집을 적용하는 명령의 동작이다. 적용할 것이 있을 때만 켜진다. 창을 놓으면 꺼진다.
//
// 사용 예:
//   (void)list.Map(MaterialEditorApplyCommand, MaterialApplyAction(apply));
ui::CommandAction MaterialApplyAction(const WeakPtr<MaterialApplyFlow>& apply) noexcept;

// 머티리얼 편집기 창 명령 목록을 만든다(Docs/Design/MaterialEditor 5.8절 ME1c2 세부 3): Home·연결선
// Curve·Line은 캔버스에, Search, Stats, Platform Stats는 자기 탭에 잇는다(10.2절 MEF2, 11.2절
// MES9). Stats는 독 영역이 있는 동안 켜진다. Apply는 적용할 것이 있을 때만 켜진다(12.4절). 나머지는
// 캔버스에 모델이 있는 동안만 켜진다(창 release가 모델을 뗀다 — AssetEditorContent 계약). 목록은
// 창보다 오래 산다(host 메뉴 막대·툴바 문맥이 창이 닫힐 때까지 쥔다): 그래서 람다는 창이 아니라
// 부품을 약하게 잡고(부품이 부서지면 꺼짐·체크 없음·실행 안 됨), 셋은 공유 소유로 잡는다(목록은
// 셋을 참조로 쥔다 — 모듈 등록이 먼저 부서져도 목록이 사는 동안 셋이 산다). outputType은 결과 노드
// 종류 이름이다(Home이 찾는다 — 빈 이름이면 InvalidArgument). 오류: 할당 실패, 셋에 없는 명령
// NotFound(Map).
//
// 사용 예(창 Build):
//   auto list = MakeMaterialEditorCommandList(allocator, set, *editor.bindings,
//                                             {.canvas = canvas, .docks = docks, .find = find},
//                                             outputType);
Result<SharedPtr<ui::CommandList>> MakeMaterialEditorCommandList(
    Allocator& allocator, SharedPtr<ui::CommandSet> set, const ui::BindingManager& bindings,
    const MaterialEditorCommandTargets& targets, Name outputType) noexcept;

// Home 몸체다(ME1c2 세부 5 — UE RecenterEditor): 캔버스 그래프에서 outputType 노드를 찾아 그 하나를
// 고르고 보기 가운데에 둔다(배율 그대로 — JumpToNode). 함수 창(viewing에 처음 노드가 있다)이면
// 보고 있는 출력 노드나 첫 출력 노드로 간다. 없으면 보기 가운데를 원점으로 옮긴다(UE
// SetViewLocation(Zero, CurrZoomLevel)). 옮겼으면 true다. 모델이 없거나 읽지 못하면 Warning과
// false, 캔버스 그래프가 문서에 없으면 Error와 false, 결과 노드가 없는데 캔버스가 배치 전이면
// Warning과 false다.
bool GoMaterialEditorHome(GraphCanvas& canvas, Name outputType,
                          const MaterialNodeViewing* viewing = nullptr) noexcept;

} // namespace rocks::editor
