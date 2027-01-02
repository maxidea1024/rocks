#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <TextureGraphTools/TextureGraphCallMap.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <TextureGraphTools/TextureGraphProblem.h>
#include <TextureGraphTools/TextureImageLoader.h>

namespace rocks::texturegraph {

// main의 부르는 노드를 모두 펴 out에 쓴다(Docs/Design/TextureGraph.ko.md 6.1절). main은 out이어도
// 된다. 부르는 노드가 없으면 out을 쓰지 않고 거짓이다.
//
// 부른 그래프의 노드는 새 id로 더한다. 부르는 쪽이 이은 입력과 고친 값은 입력 노드의 Default 핀으로
// 가고, Output 노드는 받은 그림을 그대로 내는 노드가 된다. 에셋을 고르지 않은 노드는 그대로 둔다.
//
// 오류: 에셋을 읽을 수 없거나, 그래프가 자기 자신을 부르거나, 노드가 너무 많으면 InvalidArgument와
// problem(문서에 있는 부르는 노드)이다. 할당 실패.
Result<bool> ExpandTextureGraphCalls(Allocator& allocator, const TextureGraphNodeRegistry& nodes,
                                     TextureImageLoader* loader, const nodegraph::Graph& main,
                                     nodegraph::Graph& out, TextureGraphCallMap& calls,
                                     TextureGraphProblem& problem) noexcept;

} // namespace rocks::texturegraph
