#pragma once

#include <AnimationGraph/AnimationValueType.h>
#include <AnimationGraphTools/AnimationGraphMemberEdits.h>
#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>

// 노드의 핀을 늘리고 줄이고 종류를 바꾸는 편집이다(Docs/Design/AnimationGraph 24.8절). 함수는
// 문서를 고치지 않고 명령만 out 끝에 더한다. 부르는 쪽이 한 번에 실행하면 실행 취소도 하나다.
// 실패하면 out에 쓰다 만 명령이 남을 수 있으니 실행하지 않는다.
//
// 사용 예(마우스 아래 핀의 입력 묶음 빼기):
//   const AnimationGraphNodeContext context{graph.document, graph.layout, nodes.Catalog(), names,
//                                           allocator};
//   auto entry = FindAnimationInputEntry(context, {graphId, nodeId}, pin);
//   nodegraph::GraphCommandList commands(allocator);
//   if (entry && entry.Value() &&
//       RemoveAnimationInputEntry(context, {graphId, nodeId}, *entry.Value(), commands)) {
//       model.Execute(commands, title);
//   }
//
// 공통 오류: 그래프나 노드가 없음 NotFound, 속성을 읽을 수 없음, 이름과 할당의 오류.
// 스레드: 문서의 소유 스레드.
namespace rocks {

class AnimationGraphCatalog;
struct AnimationGraphSignature;

// 함수가 함께 쓰는 재료다. 가리키는 것은 호출 동안 산다.
struct AnimationGraphNodeContext {
    const nodegraph::GraphDocument& document;
    const nodegraph::GraphDocumentLayout& layout;
    const AnimationGraphCatalog& catalog;
    NamePool& names;
    Allocator& allocator;
};

// ---- 입력 묶음 ----

enum class AnimationInputEntryKind : uint8 {
    // 수가 변하는 입력이 없다.
    None,
    // pose와 그 시간이나 가중이다.
    Pose,
    // 커브의 값이다.
    Curve
};

// 번호로 늘어나는 입력 묶음의 수다.
struct AnimationInputEntries {
    AnimationInputEntryKind kind = AnimationInputEntryKind::None;
    uint32 count = 0;
    uint32 minimum = 0;
    uint32 maximum = 0;

    bool CanAdd() const noexcept {
        return kind != AnimationInputEntryKind::None && count < maximum;
    }

    bool CanRemove() const noexcept {
        return count > minimum;
    }
};

// place의 노드가 가진 입력 묶음이다. 그런 입력이 없는 노드면 kind가 None이다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<AnimationInputEntries>
ReadAnimationInputEntries(const AnimationGraphNodeContext& context,
                          const AnimationGraphMemberNode& place) noexcept;

// pin이 든 묶음의 번호다. 묶음의 핀이 아니면(고정 핀, 고아 핀) 비었다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<Optional<uint32>>
FindAnimationInputEntry(const AnimationGraphNodeContext& context,
                        const AnimationGraphMemberNode& place, Name pin) noexcept;

// 묶음 하나를 끝에 더한다. 이름으로 고르는 노드와 커브 고치기에는 빈 이름이 생긴다. 이름을 지을
// 때까지 컴파일이 진단한다. 전에 수를 줄여 그 번호의 고아 핀이 남아 있으면 선과 값이 돌아온다.
//
// 오류: 입력 묶음이 없는 노드 Unsupported, 상한 CapacityExceeded.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
AddAnimationInputEntry(const AnimationGraphNodeContext& context,
                       const AnimationGraphMemberNode& place,
                       nodegraph::GraphCommandList& out) noexcept;

// index번째 묶음을 뺀다. 뒤 묶음의 선과 핀 값은 한 칸씩 당긴다. 뺀 묶음의 선은 끊긴다.
//
// 오류: 입력 묶음이 없거나 더 줄일 수 없는 노드 Unsupported, index가 범위를 벗어남
// InvalidArgument.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
RemoveAnimationInputEntry(const AnimationGraphNodeContext& context,
                          const AnimationGraphMemberNode& place, uint32 index,
                          nodegraph::GraphCommandList& out) noexcept;

// ---- 종류 바꾸기 ----

// type의 노드를 바꿀 수 있는 종류다: 클립 재생과 클립 표본, 블렌드 재생과 블렌드 표본. 없으면 빈
// 이름이다.
ROCKS_ANIMATIONGRAPHTOOLS_API Name FindAnimationNodeConversion(const AnimationGraphCatalog& catalog,
                                                               Name type) noexcept;

// place의 노드를 FindAnimationNodeConversion의 종류로 바꾼다. id, 자리, 활성 상태와 이름과 타입이
// 같은 속성이 남는다. 키와 타입이 같은 핀은 선과 값도 남는다. 끊기는 선의 수를 돌려준다.
//
// 오류: 바꿀 종류가 없음 Unsupported.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<uint32>
BuildAnimationNodeConversion(const AnimationGraphNodeContext& context,
                             const AnimationGraphMemberNode& place,
                             nodegraph::GraphCommandList& out) noexcept;

// index번째 파라미터의 타입을 type으로 바꿀 때 그것을 읽는 노드를 새 타입의 노드로 바꾼다. 배열은
// 부르는 쪽이 고친다. 이미 그 타입인 노드는 그대로 둔다. 끊기는 선의 수를 돌려준다. 이름이 없거나
// 다른 파라미터와 겹치면 명령이 없다. 노드가 어느 것을 읽는지 알 수 없다.
//
// 오류: index가 범위를 벗어남 InvalidArgument, 그 타입의 노드가 없음 NotFound.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<uint32> BuildAnimationParameterTypeChange(
    const AnimationGraphMemberContext& context, const nodegraph::GraphDocumentLayout& layout,
    usize index, AnimationValueType type, nodegraph::GraphCommandList& out) noexcept;

// ---- 부르는 노드의 핀 ----

// 핀을 바꾸는 명령의 결과다.
struct AnimationPinChange {
    // 거짓이면 더한 명령이 없다.
    bool isChanged = false;
    uint32 lostConnections = 0;
};

// 부르는 노드의 핀을 signature에 맞춘다(SyncAnimationCallPins의 규칙). 없어지거나 타입이 바뀌는
// 핀의 선은 끊고 값은 지운다. 전에 남은 고아 핀은 서명에 같은 타입으로 다시 생겼으면 선과 값이
// 돌아오고, 아니면 지운다.
//
// 오류: 부르는 노드가 아님 InvalidArgument, 핀이 너무 많음 CapacityExceeded.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<AnimationPinChange> BuildAnimationCallSync(
    const AnimationGraphNodeContext& context, const AnimationGraphMemberNode& place,
    const AnimationGraphSignature& signature, nodegraph::GraphCommandList& out) noexcept;

// 부르는 노드가 부를 그래프를 바꿀 때 핀을 새 그래프의 signature에 맞춘다. properties는 그래프를
// 이미 바꾼 속성이고, 핀까지 맞춘 것으로 바뀐다. 속성을 쓰는 명령은 부르는 쪽이 만든다. 없어지는
// 핀의 선과 값은 고아 핀으로 남아, 앞의 그래프를 다시 고르면 돌아온다. 이름은 같고 타입이 바뀌는
// 핀만 선을 끊고 값을 지우는 명령을 out에 더한다. 그 명령은 속성을 쓰기 전에 실행한다. 끊기는 선의
// 수를 돌려준다.
//
// 사용 예(Details에서 그래프를 고름):
//   auto lost = BuildAnimationCallGraphChange(context, place, signature, edit.properties,
//                                             change.before);
//
// 오류: BuildAnimationCallSync와 같다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<uint32>
BuildAnimationCallGraphChange(const AnimationGraphNodeContext& context,
                              const AnimationGraphMemberNode& place,
                              const AnimationGraphSignature& signature, Array<uint8>& properties,
                              nodegraph::GraphCommandList& out) noexcept;

// 불린 그래프의 파라미터 하나와, 노드가 그것을 핀으로 내는지다.
struct AnimationCallParameterChoice {
    Name name;
    AnimationValueType type = AnimationValueType::Float;
    bool isPin = false;
};

// 핀으로 낼 수 있는 파라미터를 signature의 순서로 out에 모은다. 이름이 없거나 입력 pose나 앞의
// 파라미터와 겹치는 것은 뺀다. 노드에만 남은 옛 입력 pose와 겹치는 것도 뺀다. 핀을 맞추면
// 나온다. out은 먼저 비운다.
//
// 오류: 부르는 노드가 아님 InvalidArgument.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void> CollectAnimationCallParameters(
    const AnimationGraphNodeContext& context, const AnimationGraphMemberNode& place,
    const AnimationGraphSignature& signature, Array<AnimationCallParameterChoice>& out) noexcept;

// 부르는 노드의 파라미터 names를 핀으로 내거나(isPin) 핀에서 뺀다. 이미 그런 것은 그대로 둔다.
// 나머지 핀과 입력 pose도 그대로다. 핀은 signature의 순서로 놓고, 서명에서 없어진 것은 끝에 둔다.
// 낼 것이 모두 있어도 순서가 다르면 순서를 고친다(바뀐 것으로 센다).
// 이미 있는 핀의 타입이 서명과 달라도 바꾸지 않는다. 그것을 맞추는 일은 BuildAnimationCallSync가
// 한다. 빠지는 핀의 선은 끊는다. 더하는 핀과 이름이 같은 고아 핀은 타입이 같으면 선과 값이
// 돌아오고, 다르면 지운다.
//
// 오류: 부르는 노드가 아님 InvalidArgument, 더할 이름이 노드에도 핀으로 낼 수 있는 파라미터에도
// 없음 NotFound, 핀이 너무 많음 CapacityExceeded.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<AnimationPinChange>
BuildAnimationCallParameters(const AnimationGraphNodeContext& context,
                             const AnimationGraphMemberNode& place,
                             const AnimationGraphSignature& signature, Span<const Name> names,
                             bool isPin, nodegraph::GraphCommandList& out) noexcept;

} // namespace rocks
