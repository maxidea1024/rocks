#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::ui {
class BindingManager;
class CommandList;
class CommandSet;
} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;

// 머티리얼 편집기 창 명령 목록을 만든다(Docs/Design/MaterialEditor 5.8절 ME1c2 세부 3): Home·연결선
// Curve·Line을 캔버스에 잇는다. 명령은 캔버스에 모델이 있는 동안만 켜진다(창 release가 모델을 뗀다
// — AssetEditorContent 계약). 목록은 창보다 오래 산다(host 메뉴 막대·툴바 문맥이 창이 닫힐 때까지
// 쥔다): 그래서 람다는 창이 아니라 캔버스를 약하게 잡고(캔버스가 부서지면 꺼짐·체크 없음·실행
// 안 됨), 셋은 공유 소유로 잡는다(목록은 셋을 참조로 쥔다 — 모듈 등록이 먼저 부서져도 목록이
// 사는 동안 셋이 산다). outputType은 결과 노드 종류 이름이다(Home이 찾는다 — 빈 이름이면
// InvalidArgument). 오류: 할당 실패, 셋에 없는 명령 NotFound(Map).
//
// 사용 예(창 Build):
//   auto list = MakeMaterialEditorCommandList(allocator, set, *editor.bindings,
//                                             WeakPtr<GraphCanvas>(canvas), outputType);
Result<SharedPtr<ui::CommandList>> MakeMaterialEditorCommandList(Allocator& allocator,
                                                                 SharedPtr<ui::CommandSet> set,
                                                                 const ui::BindingManager& bindings,
                                                                 WeakPtr<GraphCanvas> canvas,
                                                                 Name outputType) noexcept;

// Home 몸체다(ME1c2 세부 5 — UE RecenterEditor): 캔버스 그래프에서 outputType 노드를 찾아 그 하나를
// 고르고 보기 가운데에 둔다(배율 그대로 — JumpToNode). 없으면 보기 가운데를 원점으로 옮긴다(UE
// SetViewLocation(Zero, CurrZoomLevel)). 옮겼으면 true다. 모델이 없거나 읽지 못하면 Warning과
// false, 캔버스 그래프가 문서에 없으면 Error와 false, 결과 노드가 없는데 캔버스가 배치 전이면
// Warning과 false다.
bool GoMaterialEditorHome(GraphCanvas& canvas, Name outputType) noexcept;

} // namespace rocks::editor
