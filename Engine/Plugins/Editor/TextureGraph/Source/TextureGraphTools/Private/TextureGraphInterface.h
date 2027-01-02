#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <TextureGraphTools/TextureGraphProblem.h>
#include <TextureGraphTools/TexturePinType.h>

// 그래프를 노드로 부를 때의 핀이다(Docs/Design/TextureGraph.ko.md 5.7절).
namespace rocks::texturegraph {

// 부르는 그래프의 입력 노드나 Output 노드 하나다.
struct TextureGraphInterfacePin {
    // 부르는 노드의 핀 키다.
    Name key;
    // 문서나 노드 종류 표의 글이다. 문서보다 오래 쓰지 않는다.
    StringView name;
    TexturePinType type = TexturePinType::Image;
    bool output = false;
    // 이 핀을 만든 노드의 색인이다.
    usize node = 0;
};

// 핀 키다. 방향과 형식이 키에 들어 있어 같은 이름의 입력과 출력이 겹치지 않고, 형식이 바뀐 핀은
// 다른 핀이 된다. 오류: 할당 실패.
Result<Name> TextureGraphCallKey(NamePool& names, TexturePinType type, bool output,
                                 StringView name) noexcept;

// 접힌 노드를 편 graph의 입력 노드와 Output 노드를 노드 순서대로 out에 쓴다(앞 내용은 지운다).
// 이름이 비었거나 읽을 수 없는 노드는 뺀다. 이름과 형식이 같은 입력은 모두 넣는다(키가 같다).
// 오류: 할당 실패.
Result<void> CollectTextureGraphInterface(Allocator& allocator,
                                          const TextureGraphNodeRegistry& nodes,
                                          const nodegraph::Graph& graph,
                                          Array<TextureGraphInterfacePin>& out) noexcept;

// document의 주 그래프를 접힌 노드 없이 연다. 접힌 노드가 없으면 문서의 것이고, 있으면 flat이다.
// 오류: 문서의 문제는 InvalidArgument와 problem, 할당 실패.
Result<const nodegraph::Graph*> OpenTextureGraph(Allocator& allocator,
                                                 const TextureGraphNodeRegistry& nodes,
                                                 const nodegraph::GraphDocument& document,
                                                 nodegraph::Graph& flat,
                                                 TextureGraphProblem& problem) noexcept;

// 부르는 노드의 핀을 속성의 사본에서 만든다(nodegraph::DynamicPinsFn).
Result<void> CollectTextureGraphCallPins(const nodegraph::DynamicPinsInput& input,
                                         nodegraph::PinList& out) noexcept;

// node 속성의 사본에서 key 입력의 기본값을 out에 읽는다. 사본에 없으면 거짓이고 out은 그대로다.
// 오류: 할당 실패.
Result<bool> ReadTextureGraphCallDefault(Allocator& allocator, NamePool& names,
                                         const nodegraph::GraphNode& node, Name key,
                                         nodegraph::GraphPinValue& out) noexcept;

} // namespace rocks::texturegraph
