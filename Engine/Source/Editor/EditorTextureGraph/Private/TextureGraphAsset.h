#pragma once

#include <Core/Result.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>

namespace rocks::editor {

// TextureGraph의 그래프를 편집 세션에 잇는 값이다.
GraphBinding BindTextureGraph(nodegraph::NodeTypeRegistry& registry) noexcept;

// 새 TextureGraph의 문서를 채운다: 도메인의 기본 노드(Output 하나)다(Docs/Design/TextureGraph.ko.md
// 7.1절). registry는 args의 Registry와 같은 NamePool을 써야 한다. 오류: 이름 pool이 다름
// InvalidArgument, 문서 만들기의 오류. 까닭은 args.failure에도 남는다.
Result<void> FillNewTextureGraph(const nodegraph::NodeTypeRegistry& registry,
                                 const AssetCreateInitArgs& args) noexcept;

} // namespace rocks::editor
