#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Documents/FieldSuggestions.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditListener.h>
#include <EditorBackend/GraphEditing/GraphEditSession.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorBackend/GraphEditing/GraphEditingListener.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <EditorBackend/InspectorDefaultsProvider.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace detail {
class GraphNodeDocument;
struct GraphNodeValue;
struct GraphNodeWrite;
} // namespace detail

// 그래프 노드의 속성과 설명, 주석 상자를 객체처럼 편집하게 한다(Docs/Design/MaterialEditor 7장
// ME2). 노드 속성은 Record 바이트라 Inspector가 바로 볼 수 없다. 이 클래스는 보일 노드마다 대리
// 객체(GraphNodeObject)를 자기 문서에 만들고 그래프 세션과 잇는다. 그래프 도메인을 모르므로 그래프
// 편집기면 어디서나 쓴다.
//
// 흐름:
//   - Show가 고른 노드의 대리 객체를 만든다. Inspector는 Document·Commands·Targets로 편집한다.
//   - 대리 편집이 확정될 때마다 바뀐 노드를 모아 그래프 명령 하나로 쓴다. 되돌리기는 에셋 기록이
//     한다(여러 노드를 한 번에 고쳐도 undo 하나 — MED21).
//   - 대리 값을 끄는 동안(EditCommands 끌기)에는 Flush가 지금 값을 그래프 bracket으로 쓴다. 노드가
//     바로 따라 바뀌고, 놓으면 undo 하나가 남고, 취소하면 문서도 끌기 전 값이다(MED22). bracket
//     동안 에셋의 다른 명령·저장은 Busy다. bracket을 열 수 없으면 놓을 때 한 번에 쓴다. 끌기
//     명령(BeginInteractive)만 따라 바뀐다. Transaction으로 묶는 끌기(Inspector의 회전·비율
//     유지)는 끝날 때 한 번 쓴다.
//   - 그래프가 다른 길로 바뀌면(undo·redo·붙여넣기·캔버스) 다시 읽기를 미뤄 두고 SetOnPending으로
//     알린다. 부른 쪽이 다음 프레임에 Flush를 부른다.
//   - 문서가 명령을 거절하면(읽기 전용·끌기 중·한도) Error 로그와 SetOnRejected 통지를 내고 대리
//     값을 문서 값으로 되돌린다(MED25 — 화면에만 바뀐 값이 남지 않는다).
//   - 되돌리기 화살표의 기준은 새 노드의 값이다(MED23 — InspectorDefaultsProvider). 도메인 schema의
//     WriteNewNodeProperties가 쓴다. 쓰지 못하는 종류는 화살표가 없고 Warning을 남긴다.
//
// 세션이 닫히면(패키지 닫기) 대리 객체를 비우고 IsOpen이 거짓이 된다. 다시 열린 세션에는 새로
// 만든다.
//
// 수명: graphs·commands보다 먼저 부순다(세션이 먼저 닫혔으면 순서가 없다). 소유 스레드 전용이다.
//
// 사용 예(그래프 창):
//   GraphNodeEditing nodes(allocator, graphs, graphCommands);
//   if (auto started = nodes.Start(document.Id(), material); !started) { return started; }
//   if (auto shown = nodes.Show(graphId, selectedNodes); shown) {
//       (void)view.SetTargets({.document = &nodes.Document(), .commands = &nodes.Commands(),
//                              .objects = nodes.Targets(), .defaults = &nodes});
//   }
//   ... 프레임마다 nodes.Flush();
class ROCKS_EDITORBACKEND_API GraphNodeEditing final : public InspectorDefaultsProvider,
                                                       private TransactionListener,
                                                       private GraphEditListener,
                                                       private GraphEditingListener {
public:
    using PendingHandler = Delegate<void()>;
    // 거절된 편집의 이름과 그래프 명령의 결과다(통지 동안만 유효하다).
    using RejectedHandler = Delegate<void(StringView title, const CommandResult& result)>;
    // 문서에 쓰기 전에 속성과 명령을 더 고친다. 실패를 돌려주면 그 편집을 쓰지 않는다.
    using PropertyChangeHandler = Delegate<Result<void>(GraphNodePropertyChange& change)>;

    GraphNodeEditing(Allocator& allocator, GraphEditing& graphs, GraphCommands& commands) noexcept;
    ~GraphNodeEditing() noexcept override;

    GraphNodeEditing(const GraphNodeEditing&) = delete;
    GraphNodeEditing& operator=(const GraphNodeEditing&) = delete;

    // document(에셋 문서)의 object 세션에 잇는다(GraphEditing::Open으로 먼저 연다). 오류: 두 번째
    // 호출 AlreadyExists, 문서나 세션이 없음 NotFound, 에셋 Registry에 Name pool이 없음
    // InvalidArgument, 할당·구독 실패. 실패하면 시작하지 않은 상태다.
    Result<void> Start(DocumentId document, ObjectHandle object) noexcept;

    // 시작했고 세션이 살아 있는지다.
    bool IsOpen() const noexcept {
        return session_ != nullptr;
    }

    // graph의 nodes를 보인다(순서 그대로 대리 객체 하나씩 — 비우면 없앤다). 문서에 없는 노드는
    // 건너뛴다. 지금 보이는 것과 같은 목록이면 아무것도 하지 않는다. 다른 목록이면 앞의 Targets는
    // 사라진다.
    //
    // 오류: 세션이 없음 NotReady, 대리 편집 중(끌기·통지) Busy, 문서 읽기·할당 실패. 실패하면
    // 지금 보이는 것이 그대로다.
    Result<void> Show(Guid graph, Span<const Guid> nodes) noexcept;

    // 여러 그래프의 노드를 함께 보인다(목록에 겹친 노드를 넣지 않는다). 나머지는 Show와 같다.
    Result<void> ShowNodes(Span<const GraphNodePlace> nodes) noexcept;
    // 설명 행 없이 속성만 보인다(그래프가 아니라 노드가 뜻하는 것을 고른 화면 — 예: 사운드 그래프의
    // 멤버 목록). 나머지는 Show와 같다.
    Result<void> ShowProperties(Guid graph, Span<const Guid> nodes) noexcept;

    // graph의 주석 상자를 보인다(노드 대신 — NodeGraph 11.4.12절 GD-V100). 값은 CommentBox의 편집
    // 필드이고 되돌리기 기준은 새 주석의 값이다. 나머지는 Show와 같다. 비운 목록은 Show의 빈
    // 목록과 같다.
    Result<void> ShowComments(Guid graph, Span<const Guid> comments) noexcept;

    // 보이는 노드의 대리 객체다(Show 순서). 다음 Show까지 유효하다.
    Span<const ObjectHandle> Targets() const noexcept;

    // 대리 객체 target이 나타내는 노드의 자리다(주석이면 node가 주석 id). 보이지 않는 객체면
    // 비었다. 배치 함수가 고른 노드의 핀처럼 속성에 없는 것을 읽을 때 쓴다.
    //
    // 사용 예(배치 함수):
    //   if (const auto place = nodes.FindPlace(layout.Targets()[0])) { ... place->node ... }
    Optional<GraphNodePlace> FindPlace(ObjectHandle target) const noexcept;

    // 보이는 노드의 종류가 Show 없이 바뀐 횟수다(같은 id로 다시 만든 노드 — Flush가 센다). 바뀌면
    // 대상을 다시 준다: 종류마다 보이는 행이 다를 수 있다.
    uint32 TypeRevision() const noexcept {
        return typeRevision_;
    }

    // 대리 객체의 문서다(Start 성공 뒤).
    EditDocument& Document() const noexcept;

    // 대리 객체를 고치는 명령이다(Start 성공 뒤).
    EditCommands& Commands() const noexcept {
        return *editCommands_;
    }

    // 미룬 일을 한다. 끌기 중이면 지금 대리 값을 그래프에 쓴다(MED22). 아니면 문서와 달라진 노드의
    // 대리 값을 문서 값으로 바꾸고 문서 revision을 올린다. 기록부 통지 중이면 그대로 미룬다.
    void Flush() noexcept;

    // 미룬 일이 있는지다(끌기 중에는 늘 참이다 — 프레임마다 Flush를 부른다).
    bool HasPending() const noexcept;

    // 다시 읽기가 미뤄지거나 대리 편집이 시작될 때마다 부른다. 이미 미룬 것이 있어도 부르므로 부른
    // 쪽이 겹친 예약을 거른다. 그래프·기록부 통지 안이다 — 거기서 Flush를 부르지 않는다.
    void SetOnPending(PendingHandler&& handler) noexcept {
        onPending_ = Move(handler);
    }

    // 문서나 속성 처리기가 편집을 거절했을 때 부른다(로그는 이미 남겼다 — 화면 알림용).
    // result.error가 원인이다(문서의 거절이면 result.issue도 있다).
    void SetOnRejected(RejectedHandler&& handler) noexcept {
        onRejected_ = Move(handler);
    }

    // 노드 속성이나 설명을 문서에 쓰기 전마다 부른다(고치기·되돌리기 — 주석은 빼고). 한 값이 다른
    // 값과 핀을 정하거나, 여러 노드가 한 값을 나누는 종류에 쓴다. 처리기의 명령과 더한 노드도 같은
    // undo에 든다. 처리기가 속성을 고쳤거나 보이는 노드를 더했으면 대리 값을 다시 읽는다. 끄는 동안
    // 고치려 하면 그 끌기는 놓을 때 한 번에 쓴다(노드를 더하는 것은 끄는 동안에도 된다). 처리기
    // 안에서 이 객체와 그래프를 바꾸지 않는다.
    //
    // 사용 예(에셋을 바꾸면 핀 목록도 다시 만든다):
    //   nodes.SetOnPropertyChange(GraphNodeEditing::PropertyChangeHandler::CreateLambda(
    //       [assets](GraphNodePropertyChange& change) noexcept { return assets->Adjust(change);
    //       }));
    void SetOnPropertyChange(PropertyChangeHandler&& handler) noexcept {
        onPropertyChange_ = Move(handler);
    }

    // 노드의 글 필드에 제안할 값을 정한다(null이면 없음 — 이 객체보다 오래 산다). Start 앞뒤 아무
    // 때나 부른다. 이미 지은 칸은 다음에 지을 때 바뀐다.
    //
    // 사용 예(그래프에 이미 있는 묶음 이름):
    //   nodes.SetSuggestions(&groupNames);
    void SetSuggestions(const FieldSuggestions* suggestions) noexcept;

    // target의 path 값이 새 노드의 값과 다른지다. 설명은 비어 있지 않으면 다르다. 보이지 않는
    // 객체거나 기준이 없거나 노드마다 따로 정하는 필드(GraphSchema::NodeIdentityFields)면 거짓이다.
    bool Differs(ObjectHandle target, const PropertyPath& path) noexcept override;

    // targets의 path 값을 새 노드의 값으로 되돌린다(다른 노드만 — 그래프 명령 하나, undo 하나).
    // 돌아오면 대리 값도 바뀌어 있다. 오류: 세션이 없음 NotReady, 읽기 전용 PermissionDenied, 대리
    // 편집 중(끌기·통지) Busy, 보이지 않는 객체·모르는 필드 NotFound, 그래프 명령의 거절(통지도
    // 한다).
    Result<void> Reset(Span<const ObjectHandle> targets,
                       const PropertyPath& path) noexcept override;

private:
    // 보이는 것의 종류다.
    enum class ItemKind : uint8 {
        Nodes,
        // 설명 행이 없는 노드다.
        NodeProperties,
        Comments
    };

    void OnTransactionEvent(const TransactionEvent& event) noexcept override;
    void OnGraphEdited(const GraphEditSession& session,
                       const nodegraph::GraphChangeBatch& batch) noexcept override;
    void OnSessionClosing(GraphEditSession& session) noexcept override;

    // 되돌리기 기준을 정하지 않은 노드의 기준을 읽는다.
    void ReadBaselines(const GraphSessionRead& read) noexcept;
    // 바뀐 대리 값을 그래프 명령 하나로 쓴다. 끌기 중에 연 bracket이 있으면 거기에 쓰고 닫는다(undo
    // 하나).
    void WriteChanged(StringView title) noexcept;
    // 문서와 다른 대리 값을 writes에 모으고 그 명령을 list에 넣는다. 만들지 못한 노드는 로그를
    // 남기고 다시 읽기에 맡기며 결과는 거짓이다(failure는 첫 원인). live(끌기 중)면 로그 없이 바로
    // 거짓이다 — 놓을 때 다시 한다.
    bool CollectWrites(StringView title, bool live, Array<detail::GraphNodeWrite>& writes,
                       nodegraph::GraphCommandList& list, ErrorCode& failure) noexcept;
    // 문서에 쓴 값을 노드의 맞춘 값으로 둔다.
    void AcceptWrites(StringView title, Array<detail::GraphNodeWrite>& writes) noexcept;
    // 만들지 못한 편집을 알리고 노드를 다시 읽기에 맡긴다.
    void Abandon(StringView title, usize entry, ErrorCode error) noexcept;
    // 끄는 중인 대리 값을 bracket으로 쓴다(첫 변경 때 연다).
    void WriteLive() noexcept;
    // bracket을 취소해 문서를 끌기 전 값으로 되돌리고 대리 값은 다시 읽기에 맡긴다. 취소하지
    // 못하면 Flush가 다시 한다.
    void CancelLive() noexcept;
    // 자기 bracket이 열려 있는지다(문서를 닫는 쪽이 밖에서 취소할 수 있다).
    bool LiveOpen() const noexcept;
    // 모든 노드를 다시 읽기에 맡긴다.
    void MarkAllStale() noexcept;
    // 쓰지 못한 편집을 알린다. 대리 값은 stale로 표시한 뒤 다시 읽기에 맡긴다.
    void Reject(StringView title, const CommandResult& result) noexcept;
    void MarkPending() noexcept;
    // batch가 보이는 노드의 값이나 종류를 바꿨는지다.
    bool Concerns(const nodegraph::GraphChangeBatch& batch) const noexcept;
    bool IsShowing(Span<const GraphNodePlace> items, ItemKind kind) const noexcept;
    // Show, ShowProperties, ShowComments의 공통이다.
    Result<void> ShowIn(Guid graph, Span<const Guid> items, ItemKind kind) noexcept;
    Result<void> ShowItems(Span<const GraphNodePlace> items, ItemKind kind) noexcept;
    // 문서에서 item(노드나 주석)의 보일 값을 읽는다. 주석의 바이트는 storage에 만든다(out이
    // 빌린다). 없으면 거짓이다. 오류: 주석 Record 쓰기 실패.
    Result<bool> ReadItem(const GraphSessionRead& read, const GraphNodePlace& item, ItemKind kind,
                          Array<uint8>& storage, detail::GraphNodeValue& out) const noexcept;
    // 새 노드나 새 주석의 속성 바이트와, 하나마다 따로 정하는 필드다.
    Result<void> WriteDefaults(const GraphSessionRead& read, Name nodeType, Array<uint8>& out,
                               Span<const StringView>& identity) const noexcept;
    // edits와 descriptions를 쓰는 명령을 list에 넣는다. 처리기가 edits를 고치고 둘 다 뒤에 더할 수
    // 있다. 주석의 자리와 크기는 문서의 것이다. 실패하면 list에 일부만 들어 있을 수 있다.
    Result<void> AppendEdits(const GraphSessionRead& read, nodegraph::GraphCommandList& list,
                             Array<GraphNodePropertyEdit>& edits,
                             Array<GraphNodeDescriptionEdit>& descriptions) noexcept;
    // 주석 하나의 속성을 바꾸는 명령을 list에 넣는다.
    Result<void> AppendComment(const GraphSessionRead& read, nodegraph::GraphCommandList& list,
                               const GraphNodePlace& comment,
                               Span<const uint8> properties) const noexcept;
    // writes의 명령을 list에 넣는다. live면 처리기가 고친 속성은 Busy다.
    Result<void> AppendWrites(const GraphSessionRead& read, bool live,
                              Span<detail::GraphNodeWrite> writes,
                              nodegraph::GraphCommandList& list) noexcept;
    // 구독을 모두 뗀다.
    void Detach() noexcept;
    void Stop() noexcept;

    Allocator& allocator_;
    GraphEditing& graphs_;
    GraphCommands& commands_;
    DocumentId owner_{};
    ObjectHandle object_{};
    GraphEditSession* session_ = nullptr;
    UniquePtr<ObjectRegistry> objects_;
    UniquePtr<detail::GraphNodeDocument> document_;
    UniquePtr<EditDocuments> documents_;
    UniquePtr<EditCommands> editCommands_;
    // 부른 쪽이 준 노드 목록이다.
    Array<GraphNodePlace> nodes_;
    // nodes_가 무엇인지다(Comments면 주석 id다).
    ItemKind kind_ = ItemKind::Nodes;
    uint32 typeRevision_ = 0;
    // 자기 그래프 명령을 실행하는 중이다(그 통지는 다시 읽을 까닭이 아니다).
    bool writing_ = false;
    bool pending_ = false;
    // 끌기 중에 연 그래프 bracket의 transaction id다(없으면 0).
    uint64 live_ = 0;
    // 열린 대리 편집의 이름이다(bracket의 undo 이름).
    String liveTitle_;
    // 이 끌기는 놓을 때 한 번에 쓴다(bracket을 열지 못했거나 값이 거절됐다).
    bool liveBlocked_ = false;
    // bracket을 취소하지 못했다(다음 Flush가 다시 한다).
    bool cancelRetry_ = false;
    PendingHandler onPending_{};
    RejectedHandler onRejected_{};
    PropertyChangeHandler onPropertyChange_{};
    const FieldSuggestions* suggestions_ = nullptr;
};

} // namespace rocks::editor
