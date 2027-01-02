#pragma once

#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::plant {

// PlantGraph의 그래프를 편집 세션에 잇는 값이다.
editor::GraphBinding BindPlantGraph(nodegraph::NodeTypeRegistry& registry) noexcept;

// 새 PlantGraph의 문서를 도메인의 기본 노드로 채운다(Docs/Design/Foliage 15.4절). registry는 args의
// Registry와 같은 NamePool을 써야 한다. 오류: 이름 pool이 다름 InvalidArgument, 문서 만들기의 오류.
// 까닭은 args.failure에도 남는다.
Result<void> FillNewPlantGraph(const nodegraph::NodeTypeRegistry& registry,
                               const editor::AssetCreateInitArgs& args) noexcept;

} // namespace rocks::plant
