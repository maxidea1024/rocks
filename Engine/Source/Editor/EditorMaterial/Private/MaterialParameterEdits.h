#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorMaterial/MaterialParameterEditor.h>

namespace rocks::nodegraph {

class NodeTypeRegistry;

} // namespace rocks::nodegraph

namespace rocks::editor {

class GraphEditing;

// 셸의 그래프 편집으로 머티리얼의 파라미터를 고친다(Docs/Design/MeshEditor 17.12절 MX9h3 5). 소유
// 스레드 전용이다.
//
// 사용 예:
//   MaterialParameterEdits edits(allocator, {.graphs = ..., .nodeTypes = ...});
//   auto opened = edits.Open(material);
class MaterialParameterEdits final : public MaterialParameterEditor {
public:
    // 부를 때마다 묻는다: 셸의 에셋 편집은 모듈보다 늦게 붙고 먼저 사라진다.
    struct Host {
        // 없으면 null을 준다.
        Delegate<GraphEditing*()> graphs{};
        // 머티리얼 편집기 창과 같은 노드 종류 등록부다. 세션이 결합을 함께 쓴다.
        Delegate<Result<nodegraph::NodeTypeRegistry*>()> nodeTypes{};
    };

    MaterialParameterEdits(Allocator& allocator, Host&& host) noexcept;

    MaterialParameterEdits(const MaterialParameterEdits&) = delete;
    MaterialParameterEdits& operator=(const MaterialParameterEdits&) = delete;

    Result<void> Open(AssetId material) noexcept override;
    Result<void> Change(AssetId material, Span<const MaterialParameterChange> changes,
                        StringView title) noexcept override;

private:
    Allocator& allocator_;
    Host host_;
};

} // namespace rocks::editor
