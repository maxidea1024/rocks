#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class MaterialCookCatalog;
class NamePool;

} // namespace rocks

namespace rocks::nodegraph {

struct GraphDocument;
struct GraphDocumentLayout;
class NodePropertyWriter;

} // namespace rocks::nodegraph

namespace rocks::editor {

// self-test가 검사할 머티리얼이나 함수의 그래프를 채우는 도구다. 새 에셋의 그래프(출력 노드가
// 있다)에 노드와 연결을 더한다. 기록은 없다.
//
// 사용 예:
//   MaterialCheckGraph graph(allocator, catalog, names, material.graph, material.layout);
//   (void)graph.AddNode("Material.Multiply", id, {-120, 60});
//   (void)graph.Connect(id, "Result", graph.FindNode("Material.Output"), "BaseColor");
//   return graph.Finish();
class MaterialCheckGraph {
public:
    // 노드의 속성을 쓴다. 속성이 없는 노드에서는 부르지 않는다.
    using PropertyWrite = Delegate<Result<void>(nodegraph::NodePropertyWriter&)>;

    MaterialCheckGraph(Allocator& allocator, const MaterialCookCatalog& catalog, NamePool& names,
                       nodegraph::GraphDocument& graph,
                       nodegraph::GraphDocumentLayout& layout) noexcept;

    // 오류: 그래프가 비었음 InvalidArgument, 모르는 종류 NotFound, write의 오류, 할당 실패.
    Result<void> AddNode(StringView type, Guid id, Vec2 place, const PropertyWrite& write) noexcept;
    // 이름과 파라미터 id(노드의 id와 같다)를 함께 쓴다.
    Result<void> AddParameter(StringView type, StringView name, Guid id, Vec2 place,
                              const PropertyWrite& write) noexcept;
    Result<void> Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept;

    Result<void> WriteColor(nodegraph::NodePropertyWriter& out, StringView field,
                            const LinearColor& color) const noexcept;
    Result<void> WriteAsset(nodegraph::NodePropertyWriter& out, StringView field,
                            AssetId asset) const noexcept;

    // 그 종류의 노드 가운데 가장 위에 놓인 것이다. isLowest면 가장 아래에 놓인 것이다. 없으면
    // null이다.
    Guid FindNode(StringView type, bool isLowest = false) const noexcept;

    // 저장할 수 있는 차례로 고친다. 마지막에 한 번 부른다.
    Result<void> Finish() noexcept;

private:
    Allocator& allocator_;
    const MaterialCookCatalog& catalog_;
    NamePool& names_;
    nodegraph::GraphDocument& graph_;
    nodegraph::GraphDocumentLayout& layout_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
