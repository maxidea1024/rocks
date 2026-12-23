#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

// 새 그래프에 도메인 schema의 기본 노드(GraphSchema::CreateDefaultNodes)를 둘지다.
enum class NewGraphContent : uint8 {
    Empty,
    DefaultNodes
};

// 빈 document·layout을 도메인 domain의 새 그래프로 채운다: Main 그래프 하나와 같은 id의 배치,
// 그리고 content가 DefaultNodes면 schema의 기본 노드다. 그래프 id와 노드 id는 무작위다. 새 에셋을
// 만드는 편집기(머티리얼·SoundGraph)가 AssetCreateInitializer에서 쓴다. 편집 기록은 남기지 않는다.
//
// 오류: document나 layout이 비어 있지 않음 InvalidArgument(손대지 않는다), domain의 schema가
// registry에 없음 NotReady, id 발급·기본 노드·mutator·할당 오류. 실패하면 둘 다 빈 상태다.
//
// 사용 예:
//   (void)FillNewGraphDocument(registry, material::MaterialDomainName,
//                              NewGraphContent::DefaultNodes, material.graph, material.layout);
ROCKS_EDITORBACKEND_API Result<void>
FillNewGraphDocument(const nodegraph::NodeTypeRegistry& registry, StringView domain,
                     NewGraphContent content, nodegraph::GraphDocument& document,
                     nodegraph::GraphDocumentLayout& layout) noexcept;

} // namespace rocks::editor
