#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>
#include <SoundGraphTools/SoundGraphPromote.h>

// 멤버 편집, 핀 올리기, 에셋 놓기가 함께 쓰는 내부 도구다(Docs/Design/AudioSystem
// 3.60a.7–3.60a.8절).
namespace rocks::soundgraph {

// 문서의 핀 하나다. name은 핀 서술의 글(노드 종류 data나 노드 속성 byte)을 빌린다.
struct SoundGraphPin {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
    Name key;
    StringView name;
    SoundPinType value = SoundPinType::Float;
};

// 서술에 있는 핀을 찾는다. 없거나(고아 핀 포함) 방향이 다르거나 값 타입을 모르면 거짓이다. 오류:
// 핀 목록을 읽을 수 없음, 할당 실패.
Result<bool> FindSoundGraphPin(const SoundGraphMemberEditContext& context,
                               const SoundGraphPinRef& ref, SoundGraphPin& out) noexcept;

// Patch 문서에서 이을 수 없는 핀인지다. 출력 노드의 On Finished는 원본 그래프에만 있다(3.57.46절
// SourceOnlyNode).
bool IsSourceOnlySoundPin(const SoundGraphMemberEditContext& context,
                          const nodegraph::GraphNode& node, StringView pin) noexcept;

// node의 입력 핀에 간선이 있는지다.
bool IsSoundPinConnected(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                         const nodegraph::GraphNode& node, Name pin) noexcept;

// base에서 시작하는, 문서의 멤버와 Patch 채널 핀을 피한 새 이름을 out에 쓴다. 오류는
// CollectSoundMemberNames와 같다.
Result<void> MakeSoundMemberName(const SoundGraphMemberEditContext& context, SoundDocumentRole role,
                                 StringView base, StringBuilder<>& out) noexcept;

// type 노드를 properties로 spot에 놓고, spot.pin이 있으면 잇는다. 돌려주는 값은 새 노드 id다.
// 오류는 BuildPlaceNodeCommands와 같다.
Result<Guid> PlaceSoundNode(const SoundGraphMemberEditContext& context, Name type,
                            Span<const uint8> properties, const SoundGraphMemberSpot& spot,
                            nodegraph::GraphIdSource& ids,
                            nodegraph::GraphCommandList& list) noexcept;

} // namespace rocks::soundgraph
