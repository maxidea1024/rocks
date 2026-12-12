#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <EditorBackend/GraphEditing/GraphEditSession.h>

namespace rocks::editor {

namespace detail {
class GraphRegistryWatch;
} // namespace detail

// 열린 그래프 편집 세션 표다(Docs/Design/NodeGraph 8.7절). 한 AssetEditing(에셋 문서 집합 — 기록부
// 하나)에 하나 둔다. AssetEditing의 구독자로 패키지가 닫히면 그 패키지 세션을 지우고, 세션이 쓰는
// 등록표마다 노드 종류 변경을 구독해 mutator에 반영한다(RefreshNodeTypes). 등록표 변경은 그
// 세션들의 undo 이력을 낡게 하므로 기록부를 비운다(STD27과 같은 정책 — 기록부가 쉬지 않으면
// 미뤘다가 다음 Open·GraphCommands 호출 앞에서 비운다).
//
// 수명: assets·documents보다 먼저 부순다. 세션이 남은 채 부수면(열린 패키지가 있는 종료) 기록부를
// 비운 뒤 세션을 부순다 — 비우지 못하면(기록부 적용·통지 중) Fatal이다. 소유 스레드 전용이다.
//
// 사용 예:
//   GraphEditing graphs(allocator, assets, documents);
//   if (auto started = graphs.Start(); !started) { return started; }
//   auto session = graphs.Open(document.Id(), material, binding);
class ROCKS_EDITORBACKEND_API GraphEditing final : private AssetEditingListener {
public:
    GraphEditing(Allocator& allocator, AssetEditing& assets, EditDocuments& documents) noexcept;
    ~GraphEditing();

    GraphEditing(const GraphEditing&) = delete;
    GraphEditing& operator=(const GraphEditing&) = delete;

    // AssetEditing 구독을 건다. 오류: 두 번째 호출 AlreadyExists, 할당 실패.
    Result<void> Start() noexcept;

    // document(에셋 문서)의 object 세션을 연다. 같은 (패키지, 객체) 세션이 있으면 그것을 돌려준다.
    //
    // 오류: 문서 없음 NotFound, 에셋 문서가 아님 Unsupported, Start 전 NotReady, 소유 스레드·문맥이
    // 아님 그 오류, 기록부가 쉬지 않음 Busy, 결합이 유효하지 않음·있는 세션과 결합이 다름·객체가 그
    // 문서의 것이 아님·타입이 다름·Name pool이 다름 InvalidArgument, 인코딩 고정 중 Busy, 문서가
    // 불변식을 어김(GraphMutator::Initialize의 오류), 할당 실패.
    Result<GraphEditSession*> Open(DocumentId document, ObjectHandle object,
                                   const GraphBinding& binding) noexcept;

    // (패키지, 객체)의 세션이다(없으면 null).
    GraphEditSession* Find(AssetId package, ObjectHandle object) const noexcept;

    usize SessionCount() const noexcept {
        return sessions_.Size();
    }

    // 미룬 기록부 비우기를 한다(기록부가 쉬면). Open·GraphCommands가 앞에서 부른다. 비우지 못하면
    // 미룬 채 둔다.
    void FlushPendingReset() noexcept;

    // 미룬 기록부 비우기가 있는지다.
    bool ResetPending() const noexcept {
        return resetPending_;
    }

    TransactionHistory& History() noexcept {
        return assets_.History();
    }

    EditDocuments& Documents() noexcept {
        return documents_;
    }

private:
    friend class detail::GraphRegistryWatch;

    void OnDocumentClosing(AssetDocument& document) noexcept override;
    void OnPackagesClosed(Span<const AssetId> ids) noexcept override;

    // registry의 노드 종류 변경을 그 등록표 세션에 반영한다(GraphRegistryWatch가 부른다).
    void OnNodeTypesChanged(nodegraph::NodeTypeRegistry& registry,
                            Span<const nodegraph::NodeTypeKey> keys) noexcept;

    // registry 구독을 건다(이미 있으면 아무것도 하지 않는다)·세션이 더 쓰지 않으면 뗀다.
    Result<void> Watch(nodegraph::NodeTypeRegistry& registry) noexcept;
    void Unwatch(nodegraph::NodeTypeRegistry& registry) noexcept;

    Allocator& allocator_;
    AssetEditing& assets_;
    EditDocuments& documents_;
    Array<UniquePtr<GraphEditSession>> sessions_;
    Array<UniquePtr<detail::GraphRegistryWatch>> watches_;
    bool started_ = false;
    bool resetPending_ = false;
};

} // namespace rocks::editor
