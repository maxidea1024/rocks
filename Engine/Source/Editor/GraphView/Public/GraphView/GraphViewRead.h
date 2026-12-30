#pragma once

#include <Core/Optional.h>
#include <EditorBackend/GraphEditing/GraphSessionRead.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

// 그래프 화면 모델의 읽기 잡기다(Docs/Design/NodeGraph 11.4절 NG5a). 문서·배치·등록표를 이 값이
// 사는 동안만 읽는다. 세션 모델은 객체 Borrow(GraphSessionRead)를 쥐므로 프레임을 넘겨 쥐지
// 않는다(활성 Borrow는 전체 GC를 막는다). GraphViewModel::Read가 만든다.
//
// 사용 예(전체 보기 상자 모으기):
//   auto read = model.Read();
//   if (!read) { return; }
//   for (const nodegraph::GraphLayout& graph : read.Value().Layout().graphs) { ... }
class ROCKS_GRAPHVIEW_API GraphViewRead {
public:
    GraphViewRead(GraphViewRead&&) noexcept = default;
    GraphViewRead& operator=(GraphViewRead&&) noexcept = default;
    GraphViewRead(const GraphViewRead&) = delete;
    GraphViewRead& operator=(const GraphViewRead&) = delete;

    const nodegraph::GraphDocument& Document() const noexcept {
        return *document_;
    }

    const nodegraph::GraphDocumentLayout& Layout() const noexcept {
        return *layout_;
    }

    const nodegraph::NodeTypeRegistry& Registry() const noexcept {
        return *registry_;
    }

    // 읽기 view다(이 잡기보다 오래 쓰지 않는다).
    nodegraph::GraphReadView View() const noexcept {
        return nodegraph::GraphReadView(*document_, *registry_);
    }

private:
    friend class GraphSessionModel;
    friend class GraphMutatorModel;

    GraphViewRead(const nodegraph::GraphDocument& document,
                  const nodegraph::GraphDocumentLayout& layout,
                  const nodegraph::NodeTypeRegistry& registry) noexcept
        : document_(&document), layout_(&layout), registry_(&registry) {
    }

    GraphViewRead(GraphSessionRead&& session, const nodegraph::NodeTypeRegistry& registry) noexcept
        : document_(&session.Document()), layout_(&session.Layout()), registry_(&registry),
          session_(Move(session)) {
    }

    const nodegraph::GraphDocument* document_ = nullptr;
    const nodegraph::GraphDocumentLayout* layout_ = nullptr;
    const nodegraph::NodeTypeRegistry* registry_ = nullptr;
    Optional<GraphSessionRead> session_;
};

} // namespace rocks::editor
