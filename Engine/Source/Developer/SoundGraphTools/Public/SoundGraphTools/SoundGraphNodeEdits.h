#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <SoundGraph/SoundGraphTypes.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>
#include <SoundGraphTools/SoundGraphMembers.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// Details에서 노드 속성을 고칠 때 함께 실행할 명령이다(Docs/Design/AudioSystem 3.60a.9절). 함수는
// 문서를 바꾸지 않고 명령을 list에 더한다. 부르는 쪽이 한 번에 실행한다(되돌리기 한 번).
//
// 스레드: 문서 소유 lane이다.
namespace rocks::soundgraph {

// 노드 하나에 쓰려는 속성 Record다.
struct SoundNodePropertyEdit {
    Guid node;
    Span<const uint8> properties;
};

// graph의 노드들에 쓰려는 edits를 멤버 규칙에 맞춘다. 문서는 edits를 쓰기 전의 것이다.
//   - 이름이 바뀌면 CheckSoundGraphMemberName으로 본다. edits 안의 다른 멤버와도 겹치지 않아야
//     한다.
//   - 고치는 노드와 같은 멤버(IsSameSoundMember)이면서 edits에 없는 노드에도 같은 속성을 쓰는
//     SetNodeProperties를 list에 더한다. 하위 그래프의 노드도 넣는다. 그래서 멤버가 갈라지지
//     않는다.
// 멤버가 아닌 노드의 edit는 보지 않는다. edits 자체를 쓰는 명령은 더하지 않는다.
// 오류: 받지 않는 이름은 InvalidArgument와 reject, 그래프나 노드가 없음 NotFound, 읽을 수 없는
// Record, 할당 실패. 실패하면 list에 일부만 들어 있을 수 있다.
//
// 사용 예(GraphNodeEditing의 속성 처리기):
//   SoundGraphMemberNameReject reject = SoundGraphMemberNameReject::None;
//   return ShareSoundGraphMemberEdits(context, change.graph, edits, change.after, reject);
ROCKS_SOUNDGRAPHTOOLS_API Result<void> ShareSoundGraphMemberEdits(
    const SoundGraphMemberEditContext& context, Guid graph, Span<const SoundNodePropertyEdit> edits,
    nodegraph::GraphCommandList& list, SoundGraphMemberNameReject& reject) noexcept;

// kind 멤버가 될 수 있는 값 타입이다(노드 종류 테이블 순서). Patch에서만 쓰는 종류는 patch일 때만
// 넣는다. out은 먼저 비운다. 오류: 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
CollectSoundGraphMemberTypes(SoundGraphMemberKind kind, bool patch,
                             Array<SoundPinType>& out) noexcept;

// nodes 멤버의 값 타입을 type으로 바꾼다. 노드마다 지우고 같은 id로 새 종류의 노드를 만든다.
// 이름, 배치(자리, 설명), 활성 상태는 남는다. 기본값은 새 노드의 값이 되고 간선은 끊긴다(UE와
// 같다). 이미 그 타입이면 명령이 없다. layout은 문서의 배치다. 오류: nodes가 비었거나 노드가 없음
// NotFound, 멤버가 될 수 없는 타입 InvalidArgument, 읽을 수 없는 Record, 할당 실패.
//
// 사용 예:
//   (void)ChangeSoundGraphMemberType(context, members.NodesOf(member), SoundPinType::Int, layout,
//                                    list);
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
ChangeSoundGraphMemberType(const SoundGraphMemberEditContext& context,
                           Span<const SoundGraphMemberNode> nodes, SoundPinType type,
                           const nodegraph::GraphDocumentLayout& layout,
                           nodegraph::GraphCommandList& list) noexcept;

// Patch 노드의 속성 Record가 부르는 SoundGraphPatch 에셋 id다. 고르지 않았거나 읽을 수 없는
// Record면 0이다. 오류: 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<Guid> ReadSoundPatchId(Span<const uint8> properties,
                                                        Allocator& allocator) noexcept;

// Patch 노드 node가 patch를 부르게 하는 속성 Record를 돌려준다(핀 사본과 기본값은 patch의 실제
// interface다). patch가 0이면 핀이 없다. 키는 같고 방향이나 타입이 바뀌는 핀의 정리 명령은 list에
// 더한다. 속성보다 먼저 실행한다(RefreshSoundGraphPatchNodes와 같은 규칙). 나머지 사라지는 핀의
// 간선은 고아 핀으로 남는다. 재귀는 부르는 쪽이 먼저 막는다.
// 오류: 노드가 없거나 Patch 노드가 아니거나 provider에 patch가 없음 NotFound, patch의 interface에
// 문제가 있음 InvalidArgument, Record 저장, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<Array<uint8>>
ChangeSoundGraphPatch(const SoundGraphMemberEditContext& context, Guid graph, Guid node, Guid patch,
                      const SoundGraphPatchProvider& provider,
                      nodegraph::GraphCommandList& list) noexcept;

} // namespace rocks::soundgraph
