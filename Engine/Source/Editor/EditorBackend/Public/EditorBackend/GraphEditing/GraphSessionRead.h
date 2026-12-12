#pragma once

#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/ObjectRefs.h>

namespace rocks::editor {

// 그래프 세션의 읽기 잡기다(Docs/Design/NodeGraph 8.7절). 객체 Borrow를 쥐는 동안만 문서·배치를
// 읽는다(Borrow 밖에서 객체 주소를 쓰지 않는다 — Registry 계약). 활성 Borrow는 전체 GC를 막으므로
// 프레임을 넘겨 쥐지 않는다. GraphEditSession::Read가 만든다.
//
// 사용 예(화면 그리기):
//   auto read = session.Read();
//   if (!read) { return; }
//   for (const nodegraph::Graph& graph : read.Value().Document().graphs) { ... }
class ROCKS_EDITORBACKEND_API GraphSessionRead {
public:
    GraphSessionRead(GraphSessionRead&&) noexcept = default;
    GraphSessionRead& operator=(GraphSessionRead&&) noexcept = default;
    GraphSessionRead(const GraphSessionRead&) = delete;
    GraphSessionRead& operator=(const GraphSessionRead&) = delete;

    const nodegraph::GraphDocument& Document() const noexcept {
        return *fields_.document;
    }

    const nodegraph::GraphDocumentLayout& Layout() const noexcept {
        return *fields_.layout;
    }

    // 읽기 view다(노드·핀·간선 조회 — 이 잡기보다 오래 쓰지 않는다).
    nodegraph::GraphReadView View() const noexcept {
        return nodegraph::GraphReadView(*fields_.document, *registry_);
    }

private:
    friend class GraphEditSession;

    GraphSessionRead(Borrow<Object>&& borrow, GraphFields fields,
                     const nodegraph::NodeTypeRegistry& registry) noexcept
        : borrow_(Move(borrow)), fields_(fields), registry_(&registry) {
    }

    Borrow<Object> borrow_;
    GraphFields fields_;
    const nodegraph::NodeTypeRegistry* registry_ = nullptr;
};

} // namespace rocks::editor
