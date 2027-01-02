#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <TextureGraphTools/TextureImageLoader.h>

// 다른 그래프를 부르는 노드(`Texture.Graph`)를 고치는 도구다(Docs/Design/TextureGraph.ko.md 5.7절).
// 부르는 그래프의 입력 노드와 Output 노드가 이 노드의 핀이 된다. 핀은 노드 속성의 사본에서
// 만들므로, 부를 에셋을 고르거나 그 에셋이 바뀌면 사본을 다시 써야 한다.
//
// 스레드: 문서의 소유 스레드다.
namespace rocks::texturegraph {

// node가 부르는 TextureGraph 에셋이다. 부르는 노드가 아니거나 고르지 않았으면 0이다. 오류: 할당
// 실패.
ROCKS_TEXTUREGRAPHTOOLS_API Result<AssetId>
ReadTextureGraphCall(Allocator& allocator, const TextureGraphNodeRegistry& nodes,
                     const nodegraph::GraphNode& node) noexcept;

// graph의 부르는 노드 node가 called의 핀을 갖게 하는 명령을 out에 더한다. called가 null이면 핀을
// 비운다. 이미 같은 핀이면 명령이 없다. 사라지는 핀의 연결은 고아 핀으로 남는다. 오류: called의
// 접힌 노드를 펼 수 없으면 InvalidArgument, 할당 실패.
//
// 사용 예(에셋을 고른 때, 핀 값 명령과 함께 실행한다):
//   (void)AddTextureGraphCallCommands(allocator, nodes, graph, node, &called.document, list);
ROCKS_TEXTUREGRAPHTOOLS_API Result<void>
AddTextureGraphCallCommands(Allocator& allocator, const TextureGraphNodeRegistry& nodes, Guid graph,
                            const nodegraph::GraphNode& node,
                            const nodegraph::GraphDocument* called,
                            nodegraph::GraphCommandList& out) noexcept;

// document의 모든 부르는 노드를 지금 에셋의 핀에 맞추는 명령을 out에 더한다. 읽을 수 없는 에셋의
// 노드는 그대로 둔다. 오류: 할당 실패.
ROCKS_TEXTUREGRAPHTOOLS_API Result<void>
RefreshTextureGraphCalls(Allocator& allocator, const TextureGraphNodeRegistry& nodes,
                         const nodegraph::GraphDocument& document, TextureImageLoader& loader,
                         nodegraph::GraphCommandList& out) noexcept;

} // namespace rocks::texturegraph
