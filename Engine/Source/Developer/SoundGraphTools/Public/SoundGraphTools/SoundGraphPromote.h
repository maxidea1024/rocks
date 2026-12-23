#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>

// 핀을 그래프 입력·출력·변수로 올린다(Docs/Design/AudioSystem 3.60a.8절 — UE MetaSound Promote To
// Graph Input 등). 새 멤버의 이름은 핀 이름이고 기본값은 그 핀의 저장 값이다. 이어지지 않은 핀
// 하나를 올리면 소리가 그대로다. 이어진 핀을 바꾸거나 여러 핀이 입력 하나를 함께 쓰면 달라질 수
// 있다. 함수는 문서를 바꾸지 않고 명령을 list에 더한다. 부르는 쪽이 한 번에 실행한다.
//
// 사용 예(핀 메뉴):
//   const SoundGraphPinRef pin{graph, node, key, nodegraph::PinDirection::Input};
//   auto can = CanPromoteSoundGraphPin(context, pin, SoundGraphPromotion::Input);
//   if (can && can.Value()) {
//       auto made = PromoteSoundGraphPin(context, pin, SoundGraphPromotion::Input, layout, ids,
//                                        list);
//   }
//
// 스레드: 문서 소유 lane이다.
namespace rocks::soundgraph {

struct SoundPinValue;

// 핀을 무엇으로 올릴지다.
enum class SoundGraphPromotion : uint8 {
    // 입력 핀 → 입력 노드.
    Input,
    // 출력 핀 → 값 출력 노드.
    Output,
    // 입력 핀 → 변수와 Get, 출력 핀 → 변수와 Set.
    Variable,
    // 입력 핀 → 변수와 Get Delayed.
    DeferredVariable
};

// 문서의 핀 하나다.
struct SoundGraphPinRef {
    Guid graph;
    Guid node;
    Name pin;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;
};

// pin을 promotion으로 올릴 수 있는지다. 거짓: 핀이 없음(고아 핀 포함), 방향이 맞지 않음, 그 타입의
// 노드 종류가 없음, Patch에서만 쓰는 종류인데 문서가 Patch가 아님. 오류: 핀 목록을 읽을 수 없음,
// 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<bool>
CanPromoteSoundGraphPin(const SoundGraphMemberEditContext& context, const SoundGraphPinRef& pin,
                        SoundGraphPromotion promotion) noexcept;

// pin 이름의 멤버를 만들어 잇는다. 이어져 있던 입력 핀은 새 노드로 바꾼다. 핀에 저장한 값은 그대로
// 둔다. 자리는 원래 노드의 왼쪽(입력 핀)이나 오른쪽(출력 핀)이다. 돌려주는 값은 새 노드 id다. 오류:
// 올릴 수 없는 핀이면 InvalidArgument, 읽을 수 없는 멤버·핀 값, id 발급·할당 오류. value가 있으면
// 입력 핀의 값 대신 새 멤버의 기본값으로 쓴다(에셋 놓기 — 핀 타입의 칸을 옮겨 간다,
// context.registry.ObjectAllocator()로 만든 것이다).
ROCKS_SOUNDGRAPHTOOLS_API Result<Guid>
PromoteSoundGraphPin(const SoundGraphMemberEditContext& context, const SoundGraphPinRef& pin,
                     SoundGraphPromotion promotion, const nodegraph::GraphDocumentLayout& layout,
                     nodegraph::GraphIdSource& ids, nodegraph::GraphCommandList& list,
                     SoundPinValue* value = nullptr) noexcept;

// nodes 가운데 이어지지 않았고 입력으로 올릴 수 있는 입력 핀을 가진 노드 수다(메뉴의 켜짐 —
// 하나씩은 1 이상, 함께는 2 이상).
ROCKS_SOUNDGRAPHTOOLS_API Result<uint32>
CountPromotableSoundGraphNodes(const SoundGraphMemberEditContext& context, Guid graph,
                               Span<const Guid> nodes) noexcept;

// nodes의 이어지지 않은 입력 핀을 모두 그래프 입력으로 올린다. shared면 이름과 타입이 같은 핀들이
// 입력 하나를 함께 쓴다(기본값은 첫 핀의 것 — UE와 같다). 올릴 수 없는 핀은 건너뛴다. 새 노드 id를
// created 끝에 더한다. 오류는 PromoteSoundGraphPin과 같다.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
PromoteSoundGraphInputs(const SoundGraphMemberEditContext& context, Guid graph,
                        Span<const Guid> nodes, bool shared,
                        const nodegraph::GraphDocumentLayout& layout, nodegraph::GraphIdSource& ids,
                        nodegraph::GraphCommandList& list, Array<Guid>& created) noexcept;

} // namespace rocks::soundgraph
