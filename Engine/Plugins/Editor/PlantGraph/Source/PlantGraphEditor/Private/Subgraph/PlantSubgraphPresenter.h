#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <GraphView/GraphPinPresenter.h>

namespace rocks::editor {

class EditorAssetSession;

} // namespace rocks::editor

namespace rocks::plant {

class PlantGraphNodeRegistry;

// Subgraph에 쓰는 노드의 제목이다(Docs/Design/Foliage 21.10절): Subgraph는 가리키는 그래프의 이름,
// Graph Input과 Graph Output은 핀의 이름이고 그 아래 줄이 노드의 종류다.
//
// 사용 예:
//   canvas->SetPinPresenter(presenter);
//   ... 에셋의 목록이 바뀌면 canvas->RefreshPinPresentation() ...
//   presenter->Stop();   // 캔버스가 더 오래 살 수 있다
//
// UI 스레드 전용이다.
class PlantSubgraphPresenter final : public editor::GraphPinPresenter {
public:
    PlantSubgraphPresenter(Allocator& allocator, editor::EditorAssetSession& session,
                           const PlantGraphNodeRegistry& nodes) noexcept
        : allocator_(allocator), session_(&session), nodes_(&nodes), titles_(allocator) {
    }

    void Stop() noexcept {
        session_ = nullptr;
        nodes_ = nullptr;
    }

    bool Update(const nodegraph::GraphReadView& view, Guid graph) noexcept override;
    void Present(const editor::GraphPinPresentationQuery&,
                 editor::GraphPinPresentation&) const noexcept override {
    }
    Result<void> AdjustTitle(const nodegraph::GraphReadView& view, const nodegraph::GraphNode& node,
                             nodegraph::GraphNodeTitle& title) const noexcept override;

private:
    struct Title {
        explicit Title(Allocator& allocator) noexcept : name(allocator) {
        }

        Guid node{};
        String name;
    };

    Result<void> Collect(const nodegraph::GraphReadView& view, Array<Title>& out) const noexcept;
    // 제목을 바꿀 노드면 그 이름이다. 아니면 비운다.
    Result<void> ReadName(const nodegraph::GraphNode& node, String& out) const noexcept;

    Allocator& allocator_;
    editor::EditorAssetSession* session_ = nullptr;
    const PlantGraphNodeRegistry* nodes_ = nullptr;
    Array<Title> titles_;
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
