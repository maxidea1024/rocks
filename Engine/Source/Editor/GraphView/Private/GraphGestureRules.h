#pragma once

#include <Core/Containers/OrderedSet.h>
#include <Core/Guid.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks::editor {

// 캔버스 몸짓 규칙이다(Docs/Design/NodeGraph 11.4절 NG5c — UE FGraphSelectionManager·
// FMarqueeOperation·SNodePanel 그대로인 순수 함수). 캔버스가 부르고 시험이 직접 확인한다.

// 두 번 누르기 횟수다(PointerEvent::clickCount). 세 번째 누름은 다시 부르지 않는다.
inline constexpr uint8 GraphDoubleClickCount = 2;
// 노드 drag 격자 칸이다(그래프 단위 — UE UEditorStyleSettings::GridSnapSize 기본).
inline constexpr float GraphSnapGridSize = 16.0f;
// 가장자리 자동 pan(UE SNodePanel::ComputeEdgePanAmount): 가장자리에서 이 거리(패널 px) 안이면
// 옮긴다.
inline constexpr float GraphEdgePanZone = 30.0f;
// 자동 pan 속도 = 계수 × (들어간 거리)^지수, 한 번에 최대값(패널 px)이다.
inline constexpr float GraphEdgePanCoefficient = 2.0f;
inline constexpr float GraphEdgePanPower = 0.6f;
inline constexpr float GraphEdgePanMax = 200.0f;

// 누를 때의 수식키다.
struct GraphPointerModifiers {
    bool control = false;
    bool shift = false;
    bool alt = false;
};

// marquee 종류다(UE FMarqueeOperation::Type).
enum class GraphMarqueeMode : uint8 {
    // 영향 노드로 바꾼다(수식키 없음).
    Replace,
    // 지금 선택에 더한다(Shift).
    Add,
    // 지금 선택에서 뺀다(Alt).
    Remove,
    // 영향 노드의 선택을 뒤집는다(Ctrl).
    Invert
};

// 누를 때 수식키로 marquee 종류를 정한다: Ctrl 반전, 아니면 Shift 더하기, 아니면 Alt 빼기, 아니면
// 바꾸기(UE OperationTypeFromMouseEvent).
GraphMarqueeMode MarqueeModeFor(const GraphPointerModifiers& modifiers) noexcept;

// dead zone 안에서 노드를 클릭했을 때의 선택이다(UE ClickedOnNode): Shift는 더하고, 아니면 Ctrl은
// 뒤집고, 아니면 그 노드만 남긴다. 오류: 할당 실패(selection은 그대로).
Result<void> ApplyNodeClick(OrderedSet<Guid>& selection, Guid node,
                            const GraphPointerModifiers& modifiers) noexcept;

// 노드 drag를 시작할 때의 선택이다(UE StartDraggingNode): 이미 선택된 노드면 그대로, 아니면
// Ctrl·Shift는 더하고 아니면 그 노드만 남긴다. 오류: 할당 실패.
Result<void> ApplyNodeDragStart(OrderedSet<Guid>& selection, Guid node,
                                const GraphPointerModifiers& modifiers) noexcept;

// marquee를 지금 선택에 적용한 결과를 out에 채운다(UE ApplyMarqueeSelection): 바꾸기 = 영향, 더하기
// = 합, 빼기 = 차, 반전 = 대칭차. 순서는 지금 선택 순서 뒤에 새로 든 영향 노드 순서다. 오류: 할당
// 실패(out은 비울 수 있다).
Result<void> ApplyMarquee(const OrderedSet<Guid>& current, const OrderedSet<Guid>& affected,
                          GraphMarqueeMode mode, OrderedSet<Guid>& out) noexcept;

// from을 to에 복사한다(순서 그대로, to는 먼저 비운다). 오류: 할당 실패(to는 일부만 찰 수 있다).
Result<void> CopySelectionSet(const OrderedSet<Guid>& from, OrderedSet<Guid>& to) noexcept;

// 두 집합이 순서와 무관하게 같은지다(선택 변경 통지를 거른다).
bool SameSelection(const OrderedSet<Guid>& left, const OrderedSet<Guid>& right) noexcept;

// 패널 로컬 커서 local과 패널 크기 size의 가장자리 자동 pan 양(패널 px — 배율로 나눠 viewOffset에
// 더한다)이다. 축마다 가장자리에서 GraphEdgePanZone 안(밖 포함)이면 그 쪽으로
// 계수 × (Zone − 거리)^지수, 최대 GraphEdgePanMax다(UE ComputeEdgePanAmount — 왼쪽·위를 먼저 본다).
Vec2 ComputeGraphEdgePan(Vec2 local, Vec2 size) noexcept;

// 그래프 점을 격자 GraphSnapGridSize에 반올림해 맞춘다(UE SNodePanel 973–974행).
Vec2 SnapToGraphGrid(Vec2 point) noexcept;

} // namespace rocks::editor
