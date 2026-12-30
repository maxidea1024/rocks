#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Localization/Text.h>

// 핀 문맥 메뉴 하위 항목 이름이다(Docs/Design/NodeGraph 11.4.7절 GD-V58 — UE
// SGraphEditorImpl GetPinLinkMenuEntryName·FGraphEditorCommonCommands "Break Link to …"·"Jump to
// …").
namespace rocks::editor {

// 연결 하나의 상대 노드 제목과 상대 핀 이름이다(부르는 동안 빌린다).
struct GraphLinkName {
    const Text* node = nullptr;
    const Text* pin = nullptr;
};

// links마다 pattern({NodeTitle}·{PinName})으로 이름을 지어 out에 같은 순서로 담는다. 핀 이름이
// 비면(Text::IsEmpty — 이름 없는 Flow·단일 출력 핀) nodeOnlyPattern({NodeTitle})을 쓴다(UE
// GetMenuEntryForPin은 PinDisplayName이 비면 "(PinName)"을 붙이지 않는다). 앞에 같은 (노드 제목, 핀
// 이름)이 k개 있으면 " (k)"를 붙인다(같은 이름의 둘째부터 1, 2, … — UE의 k−1). 이름 같음은
// Text::IsIdentical이다.
//
// 사용 예:
//   const GraphLinkName names[] = {{&titleA, &pinValue}, {&titleA, &pinValue}};
//   Array<Text> labels(allocator);
//   (void)MakeGraphLinkLabels(names, Text(Loc("Jump", "Jump to {NodeTitle} ({PinName})")),
//                             Text(Loc("JumpNode", "Jump to {NodeTitle}")), labels);
//   // labels: "Jump to Constant (Value)", "Jump to Constant (Value) (1)"
//
// 오류: 할당 실패(out은 비워진 채일 수 있다). 이름 포인터가 null이면 InvalidArgument다.
Result<void> MakeGraphLinkLabels(Span<const GraphLinkName> links, const Text& pattern,
                                 const Text& nodeOnlyPattern, Array<Text>& out) noexcept;

} // namespace rocks::editor
