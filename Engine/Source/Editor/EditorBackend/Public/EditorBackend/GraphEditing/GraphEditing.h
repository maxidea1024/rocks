#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <EditorBackend/GraphEditing/GraphEditSession.h>
#include <EditorBackend/GraphEditing/GraphEditingListener.h>

namespace rocks::editor {

namespace detail {
class GraphRegistryWatch;
} // namespace detail

// 열린 그래프 편집 세션 표다(Docs/Design/NodeGraph 8.7절). 한 AssetEditing(에셋 문서 집합 — 기록부
// 하나)에 하나 둔다. AssetEditing의 구독자로 패키지가 닫히면 그 패키지 세션을 지우고, 세션이 쓰는
// 등록표마다 노드 종류 변경을 구독해 mutator에 반영한다(RefreshNodeTypes). 등록표 변경은 그
// 세션들의 undo 이력을 낡게 하므로 세션 이력 세대를 올리고 기록부를 비운다(STD27과 같은 정책 —
// 기록부가 쉬지 않으면 TransactionHistory::RequestReset이 쉬게 될 때 비운다).
//
// 재진입: 등록표 변경 반영 중(세션 통지 콜백 포함)과 세션 닫힘 통지 중 Open은 Busy다. 세션 통지
// 콜백 안에서 그 세션의 패키지를 닫으면 계약 위반이다(Fatal).
//
// 세션을 부수기 직전에 구독자에게 OnSessionClosing을 보낸다(패키지 닫기·소멸 — 그래프 화면 모델이
// 세션에서 손을 뗀다, 11.4절 NG5a).
//
// 수명: assets·documents보다 먼저 부순다. 세션이 남은 채 부수면(열린 패키지가 있는 종료) 기록부를
// 비운 뒤 세션을 부순다 — 비우지 못하면(열린 Transaction·적용·통지 중) Fatal이다. 셸은 열린
// Transaction을 닫은 뒤 부순다. 소유 스레드 전용이다.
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
    // 오류: 문서 없음 NotFound, 에셋 문서가 아님·이 AssetEditing의 문서가 아님 Unsupported, Start
    // 전 NotReady, 소유 스레드·문맥이 아님 그 오류, 기록부가 쉬지 않음·등록표 변경 반영 중 Busy,
    // 결합이 유효하지 않음·있는 세션과 결합이 다름·객체가 그
    // 문서의 것이 아님·타입이 다름·Name pool이 다름 InvalidArgument, 인코딩 고정 중 Busy, 문서가
    // 불변식을 어김(GraphMutator::Initialize의 오류), 할당 실패.
    Result<GraphEditSession*> Open(DocumentId document, ObjectHandle object,
                                   const GraphBinding& binding) noexcept;

    // 세션 수명 구독이다. 발행 중 추가는 다음 발행부터, 제거는 즉시다. 오류: 이미 있음
    // AlreadyExists, 할당 실패 OutOfMemory.
    Result<void> AddListener(GraphEditingListener& listener) noexcept;
    void RemoveListener(GraphEditingListener& listener) noexcept;

    // registry를 쓰는 세션을 모두 닫고 닫은 수를 돌려준다(Docs/Design/MaterialEditor 5.5절 —
    // 편집기 모듈이 Shutdown에서 자기 등록부를 부수기 전에 부른다). 닫을 세션이 있으면 기록부를
    // 먼저 비우고(세션 이력이 그 등록부를 가리킨다), 세션마다 OnSessionClosing을 보내 부순 뒤
    // 마지막에 등록부 구독을 뗀다. 세션이 쓰던 패키지는 열린 채(dirty 그대로) 남는다 — 다시 열면 새
    // 등록부로 세션을 만든다. 오류: 기록부를 비울 수 없음(열린 Transaction·적용·통지 중)·세션
    // 통지·등록표 변경 반영 중 Busy(아무것도 닫지 않는다).
    //
    // 사용 예(편집기 모듈 Shutdown):
    //   auto closed = graphs.CloseSessions(*registry_);
    //   if (!closed) {
    //       // Error 로그 — 등록부를 부수지 않고 남긴다.
    //   }
    Result<usize> CloseSessions(const nodegraph::NodeTypeRegistry& registry) noexcept;

    // (패키지, 객체)의 세션이다(없으면 null).
    GraphEditSession* Find(AssetId package, ObjectHandle object) const noexcept;

    usize SessionCount() const noexcept {
        return sessions_.Size();
    }

    TransactionHistory& History() noexcept {
        return assets_.History();
    }

    EditDocuments& Documents() noexcept {
        return documents_;
    }

    // 이 세션 표가 붙은 에셋 편집 기반이다. 화면 없이 그래프를 고치는 쪽이 문서를 여는 데 쓴다.
    AssetEditing& Assets() noexcept {
        return assets_;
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

    // 구독자에게 session이 곧 사라진다고 알린다(그동안 Open Busy).
    void NotifySessionClosing(GraphEditSession& session) noexcept;

    Allocator& allocator_;
    AssetEditing& assets_;
    EditDocuments& documents_;
    Array<UniquePtr<GraphEditSession>> sessions_;
    Array<UniquePtr<detail::GraphRegistryWatch>> watches_;
    // 세션 수명 구독자다(발행 중 뺀 칸은 null — 발행이 끝나면 지운다).
    Array<GraphEditingListener*> listeners_;
    uint32 notifyingListeners_ = 0;
    bool removedWhileNotifying_ = false;
    bool started_ = false;
    // 등록표 변경을 반영하는 깊이다(그동안 Open Busy, 세션 표를 바꾸지 않는다).
    uint32 dispatching_ = 0;
};

} // namespace rocks::editor
