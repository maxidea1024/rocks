#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../../Runtime/NodeGraph/Tests/NodeGraphMutatorTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphClone.h>
#include <TestSupport/Test.h>

// 에디터 세션 그래프 화면 모델 시험이다(Docs/Design/NodeGraph 11.4절 NG5a): 기록부 명령·undo·redo
// 바이트 왕복, 거부 사유, bracket 확정 하나·취소, 통지 원인과 own, 콜백 안 변경 Busy, 밖의
// CancelDocumentInteractions 뒤 InteractionOwner가 null, 패키지 닫기 → OnModelClosed·닫힌 뒤 Read
// NotFound·읽기 전용·소멸 안전, 만들기 거부.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace graph_session_model_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using asset_fixture::EditableGraphAsset;
using editor::AnyRevision;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::GraphBinding;
using editor::GraphCommands;
using editor::GraphEditing;
using editor::GraphEditResult;
using editor::GraphEditSession;
using editor::GraphInteractionOwner;
using editor::GraphSessionModel;
using editor::GraphViewModel;
using editor::GraphViewModelListener;
using editor::MakeGraphBinding;
using editor::TransactionHistory;

namespace {

constexpr uint64 HeroGraphId = 3160;
constexpr uint64 OtherGraphId = 3161;
constexpr Guid AddedNode = Id(800);

Text Title() noexcept {
    return Text::FromValue("Edit Graph");
}

// 시험 bracket의 소유 표지다(캔버스가 this를 주는 자리).
const int SessionTestOwnerTag = 0;

GraphInteractionOwner SessionTestOwner() noexcept {
    return &SessionTestOwnerTag;
}

// 모델 통지를 기록한다.
class SessionModelRecorder final : public GraphViewModelListener {
public:
    struct Entry {
        GraphChangeCause cause = GraphChangeCause::Edit;
        bool own = false;
    };

    explicit SessionModelRecorder(Allocator& allocator) noexcept : entries(allocator) {
    }

    void OnModelChanged(const GraphChangeBatch& batch, bool own) noexcept override {
        (void)entries.TryPushBack(Entry{batch.cause, own});
    }

    void OnModelClosed() noexcept override {
        ++closed;
    }

    Array<Entry> entries;
    uint32 closed = 0;
};

// 통지 콜백 안에서 모델을 바꿔 본다(결과만 남긴다).
class SessionReentrantProbe final : public GraphViewModelListener {
public:
    SessionReentrantProbe(Allocator& allocator, GraphViewModel& model,
                          const GraphCommandList& list) noexcept
        : issues(allocator), model_(model), list_(list) {
    }

    void OnModelChanged(const GraphChangeBatch& batch, bool own) noexcept override {
        (void)batch;
        (void)own;
        (void)issues.TryPushBack(model_.Execute(list_, Title()).issue);
        (void)issues.TryPushBack(model_.Redo().issue);
    }

    Array<CommandIssue> issues;

private:
    GraphViewModel& model_;
    const GraphCommandList& list_;
};

// 그래프 편집 장면이다(EditorBackend GraphEditingTests와 같은 구성): 디스크 임시 루트, 그래프 시험
// 에셋 패키지 둘, 시험 노드 종류(에셋 Registry pool), 문서 표·값 명령, AssetEditing·GraphEditing·
// 그래프 명령.
struct Scene {
    explicit Scene(AssetEnv& env) noexcept
        : allocator(env.allocator), root("graph-session-model"),
          project(env.allocator, root.Root()), hooks(env.allocator, env.types), nodes(env.names),
          documents(env.allocator), commands(env.allocator, documents) {
    }

    ~Scene() {
        // 모델이 세션·명령보다 먼저 사라진다(GraphEditing 수명 규칙).
        model = SharedPtr<GraphSessionModel>();
        graphCommands = UniquePtr<GraphCommands>();
        graphs = UniquePtr<GraphEditing>();
    }

    bool Start(AssetEnv& env) noexcept {
        if (!nodes.ready || !project.ready || !project.files.Ready() || !project.Rebuild() ||
            !root.made) {
            return false;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(made.Value());
        if (!CreateSaved(env, "/Game/Graph/Hero", HeroGraphId) ||
            !CreateSaved(env, "/Game/Graph/Other", OtherGraphId)) {
            return false;
        }

        auto editingMade = UniquePtr<AssetEditing>::TryMake(allocator, allocator, *set, documents,
                                                            editor::TransactionLimits{});
        if (!editingMade || !editingMade.Value()->Start()) {
            return false;
        }

        editing = Move(editingMade.Value());
        auto graphsMade =
            UniquePtr<GraphEditing>::TryMake(allocator, allocator, *editing, documents);
        if (!graphsMade || !graphsMade.Value()->Start()) {
            return false;
        }

        graphs = Move(graphsMade.Value());
        auto commandsMade = UniquePtr<GraphCommands>::TryMake(allocator, *graphs);
        if (!commandsMade) {
            return false;
        }

        graphCommands = Move(commandsMade.Value());
        binding =
            MakeGraphBinding<EditableGraphAsset, &EditableGraphAsset::graph,
                             &EditableGraphAsset::layout>(nodes.registry, "graph", "layout", &ids);
        return binding.IsValid();
    }

    bool CreateSaved(AssetEnv& env, StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(env.allocator, text);
        return path &&
               set->Create(path.Value(), GeneratedType<EditableGraphAsset>::Id(), FixedId(id)) &&
               set->Save(FixedId(id), lock, EditorSaveOptions{});
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    ObjectHandle Representative(uint64 id) noexcept {
        return RepresentativeOf(*set, id);
    }

    // 표본 문서를 넣고 문서·세션·모델을 연다.
    bool OpenModel(uint64 id) noexcept {
        Sample sample(nodes);
        const bool seeded = WithBorrow<EditableGraphAsset>(
            set->Registry(), Representative(id), [&](EditableGraphAsset& asset) noexcept {
                return CloneGraphDocument(sample.document, asset.graph).IsOk() &&
                       CloneGraphDocumentLayout(sample.layout, asset.layout).IsOk();
            });
        auto opened = editing->OpenDocument(FixedId(id));
        if (!seeded || !opened) {
            return false;
        }

        document = opened.Value();
        auto session = graphs->Open(document->Id(), Representative(id), binding);
        if (!session) {
            return false;
        }

        auto made = GraphSessionModel::TryMake(allocator, *graphs, *session.Value(), *graphCommands,
                                               commands, document->Id());
        if (!made) {
            return false;
        }

        model = made.Value();
        return true;
    }

    Array<uint8> Bytes() noexcept {
        auto read = model->Read();
        if (!read) {
            return Array<uint8>(nodes.allocator);
        }

        return DocumentBytes(nodes, read.Value().Document(), read.Value().Layout());
    }

    CommandHeader Header() noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document->Id();
        header.expectedRevision = AnyRevision;
        return header;
    }

    GraphCommandList AddAndConnect(Guid node = AddedNode) noexcept {
        GraphCommandList list(nodes.allocator);
        (void)list.AddNode(SampleMain, MakeNode(nodes, node, nodes.typeAdd),
                           MakeLayout(nodes, node, 40, 80));
        (void)list.Connect(SampleMain, MakeEdge(SampleParamB, nodes.pinValue, node, nodes.pinA));
        return list;
    }

    GraphCommandList MoveTo(Guid node, float x) noexcept {
        GraphCommandList list(nodes.allocator);
        (void)list.SetLayout(SampleMain, node, MakeLayout(nodes, node, x, 10));
        return list;
    }

    Allocator& allocator;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    TestEnv nodes;
    SeededGraphIdSource ids{TestIdSeed, Id(0x5E55)};
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    EditDocuments documents;
    EditCommands commands;
    // 집합보다 먼저 부순다(멤버 역순). 모델·그래프 표·명령은 소멸자가 먼저 부순다.
    UniquePtr<AssetEditing> editing;
    UniquePtr<GraphEditing> graphs;
    UniquePtr<GraphCommands> graphCommands;
    SharedPtr<GraphSessionModel> model;
    GraphBinding binding;
    AssetDocument* document = nullptr;
    uint64 requests = 0;
};

} // namespace

// 모델 명령은 기록부 Transaction 하나가 되고 모델 Undo·Redo(EditCommands)가 바이트를 되돌린다.
// 통지는 own이다. 다른 쪽(GraphCommands 직접)의 편집 통지는 own이 아니다.
TEST(GraphView_SessionModelExecuteUndoRedo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.OpenModel(HeroGraphId));
    GraphSessionModel& model = *scene.model;
    SessionModelRecorder recorder(scene.allocator);
    REQUIRE(model.AddListener(recorder));

    const Array<uint8> before = scene.Bytes();
    CHECK(!model.CanUndo() && !model.IsReadOnly() && !model.IsClosed());
    REQUIRE(model.Execute(scene.AddAndConnect(), Title()).IsSuccess());
    const Array<uint8> after = scene.Bytes();
    CHECK(!SameBytes(before, after));
    CHECK(scene.History().UndoCount() == 1 && model.CanUndo());
    CHECK(scene.History().NextUndoTitle() == "Edit Graph");

    REQUIRE(model.Undo().IsSuccess());
    CHECK(SameBytes(scene.Bytes(), before) && model.CanRedo());
    REQUIRE(model.Redo().IsSuccess());
    CHECK(SameBytes(scene.Bytes(), after));

    // 다른 쪽 명령의 통지는 own이 아니다.
    REQUIRE(
        scene.graphCommands
            ->Execute(scene.Header(), scene.Representative(HeroGraphId), scene.MoveTo(SampleAdd, 3))
            .IsSuccess());
    REQUIRE(recorder.entries.Size() == 4);
    CHECK(recorder.entries[0].cause == GraphChangeCause::Edit && recorder.entries[0].own);
    CHECK(recorder.entries[1].cause == GraphChangeCause::Undo && recorder.entries[1].own);
    CHECK(recorder.entries[2].cause == GraphChangeCause::Redo && recorder.entries[2].own);
    CHECK(recorder.entries[3].cause == GraphChangeCause::Edit && !recorder.entries[3].own);

    // 명령 검증 실패는 DocumentRule 거부다(명령 번호·사유).
    GraphCommandList bad(scene.nodes.allocator);
    REQUIRE(bad.Connect(SampleMain,
                        MakeEdge(Id(9999), scene.nodes.pinValue, SampleAdd, scene.nodes.pinA)));
    const GraphEditResult rejected = model.Execute(bad, Title());
    CHECK(rejected.status == CommandStatus::Rejected);
    CHECK(rejected.issue == CommandIssue::DocumentRule);
    CHECK(rejected.failure.reason != GraphCommandReason::None);
    model.RemoveListener(recorder);
}

// bracket: 확정은 기록 하나, 취소는 바이트 불변. 열린 동안 다른 명령·undo는 Busy, 남의 소유자는
// TransactionMismatch다. 밖에서
// CancelDocumentInteractions로 취소하면 InteractionOwner가 null이고 통지는 own이 아니다.
TEST(GraphView_SessionModelInteraction) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.OpenModel(HeroGraphId));
    GraphSessionModel& model = *scene.model;
    SessionModelRecorder recorder(scene.allocator);
    REQUIRE(model.AddListener(recorder));
    const Array<uint8> before = scene.Bytes();

    REQUIRE(model.BeginInteraction(Title(), SessionTestOwner()).IsSuccess());
    CHECK(model.InteractionOwner() == SessionTestOwner() && !model.CanUndo());
    REQUIRE(model.UpdateInteraction(SessionTestOwner(), scene.MoveTo(SampleAdd, 3)).IsSuccess());
    REQUIRE(model.UpdateInteraction(SessionTestOwner(), scene.MoveTo(SampleAdd, 9)).IsSuccess());
    CHECK(model.Execute(scene.AddAndConnect(), Title()).issue == CommandIssue::Busy);
    CHECK(model.Undo().issue == CommandIssue::Busy);
    CHECK(model.BeginInteraction(Title(), SessionTestOwner()).issue == CommandIssue::Busy);
    // 남의 소유자는 TransactionMismatch이고 bracket·문서는 그대로다(GD-V70).
    const int otherOwner = 0;
    const Array<uint8> owned = scene.Bytes();
    CHECK(model.UpdateInteraction(&otherOwner, scene.MoveTo(SampleAdd, 5)).issue ==
          CommandIssue::TransactionMismatch);
    CHECK(model.CommitInteraction(&otherOwner).issue == CommandIssue::TransactionMismatch);
    CHECK(model.CancelInteraction(&otherOwner).issue == CommandIssue::TransactionMismatch);
    CHECK(model.CommitInteraction(nullptr).issue == CommandIssue::TransactionMismatch);
    CHECK(model.InteractionOwner() == SessionTestOwner() && SameBytes(scene.Bytes(), owned));
    REQUIRE(model.CommitInteraction(SessionTestOwner()).IsSuccess());
    CHECK(model.InteractionOwner() == nullptr && scene.History().UndoCount() == 1);
    // 소유자 없는 bracket은 열지 않는다.
    const GraphEditResult unowned = model.BeginInteraction(Title(), nullptr);
    CHECK(unowned.status == CommandStatus::Failed && unowned.error == ErrorCode::InvalidArgument);
    CHECK(model.InteractionOwner() == nullptr);
    const Array<uint8> moved = scene.Bytes();
    CHECK(!SameBytes(moved, before));

    REQUIRE(model.BeginInteraction(Title(), SessionTestOwner()).IsSuccess());
    REQUIRE(model.UpdateInteraction(SessionTestOwner(), scene.MoveTo(SampleAdd, 40)).IsSuccess());
    REQUIRE(model.CancelInteraction(SessionTestOwner()).IsSuccess());
    CHECK(SameBytes(scene.Bytes(), moved) && scene.History().UndoCount() == 1);

    // 밖의 문서 취소(셸 문서 닫기 흐름).
    REQUIRE(model.BeginInteraction(Title(), SessionTestOwner()).IsSuccess());
    REQUIRE(model.UpdateInteraction(SessionTestOwner(), scene.MoveTo(SampleAdd, 55)).IsSuccess());
    const usize seen = recorder.entries.Size();
    auto cancelled = scene.graphCommands->CancelDocumentInteractions(scene.document->Id());
    REQUIRE(cancelled);
    CHECK(cancelled.Value() == 1);
    CHECK(model.InteractionOwner() == nullptr);
    REQUIRE(recorder.entries.Size() == seen + 1);
    CHECK(recorder.entries[seen].cause == GraphChangeCause::Cancel && !recorder.entries[seen].own);
    CHECK(model.UpdateInteraction(SessionTestOwner(), scene.MoveTo(SampleAdd, 1)).issue ==
          CommandIssue::TransactionMismatch);
    CHECK(SameBytes(scene.Bytes(), moved));
    // 새 bracket을 다시 열 수 있다.
    REQUIRE(model.BeginInteraction(Title(), SessionTestOwner()).IsSuccess());
    REQUIRE(model.CancelInteraction(SessionTestOwner()).IsSuccess());

    // 갱신 없는 빈 bracket을 밖에서 취소하면 Cancel 통지가 없어도 닫힌 것으로 본다.
    REQUIRE(model.BeginInteraction(Title(), SessionTestOwner()).IsSuccess());
    auto emptyCancelled = scene.graphCommands->CancelDocumentInteractions(scene.document->Id());
    REQUIRE(emptyCancelled);
    CHECK(emptyCancelled.Value() == 1);
    CHECK(model.InteractionOwner() == nullptr && model.CanUndo());
    REQUIRE(model.Execute(scene.MoveTo(SampleAdd, 2), Title()).IsSuccess());
    CHECK(scene.History().UndoCount() == 2);
    model.RemoveListener(recorder);
}

// 통지 콜백 안의 모델 변경 호출은 Busy다.
TEST(GraphView_SessionModelReentrantBusy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.OpenModel(HeroGraphId));
    const GraphCommandList inner = scene.MoveTo(SampleAdd, 77);
    SessionReentrantProbe probe(scene.allocator, *scene.model, inner);
    REQUIRE(scene.model->AddListener(probe));
    REQUIRE(scene.model->Execute(scene.AddAndConnect(), Title()).IsSuccess());
    REQUIRE(probe.issues.Size() == 2);
    CHECK(probe.issues[0] == CommandIssue::Busy && probe.issues[1] == CommandIssue::Busy);
    CHECK(scene.History().UndoCount() == 1);
    scene.model->RemoveListener(probe);
}

// 패키지를 닫으면 모델이 닫힌다: OnModelClosed 한 번, Read NotFound, 읽기 전용, 변경 거부. 닫힌
// 모델은 세션·표보다 오래 살아도 안전하게 부서진다.
TEST(GraphView_SessionModelPackageClose) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.OpenModel(HeroGraphId));
    SharedPtr<GraphSessionModel> model = scene.model;
    SessionModelRecorder recorder(scene.allocator);
    REQUIRE(model->AddListener(recorder));
    REQUIRE(model->Execute(scene.AddAndConnect(), Title()).IsSuccess());
    // 열린 모델의 id 발급기는 세션 것이다(노드 메뉴 — 11.4.7절 GD-V49). 닫히면 null이다.
    nodegraph::GraphIdSource* ids = model->Ids();
    REQUIRE(ids != nullptr);
    auto issued = ids->Next();
    REQUIRE(issued);
    CHECK(!(issued.Value() == Guid{}));

    REQUIRE(scene.editing->ClosePackage(FixedId(HeroGraphId), true));
    CHECK(recorder.closed == 1);
    CHECK(model->IsClosed() && model->IsReadOnly());
    CHECK(model->Ids() == nullptr);
    CHECK(!model->CanUndo() && !model->CanRedo() && model->InteractionOwner() == nullptr);
    auto read = model->Read();
    CHECK(!read && read.Error() == ErrorCode::NotFound);
    const GraphEditResult refused = model->Execute(scene.AddAndConnect(Id(801)), Title());
    CHECK(refused.status == CommandStatus::Rejected && refused.issue == CommandIssue::ReadOnly);
    CHECK(model->Undo().issue == CommandIssue::ReadOnly);

    // 장면의 참조를 먼저 놓아도 닫힌 모델은 세션 없이 안전하게 부서진다.
    scene.model = SharedPtr<GraphSessionModel>();
    model->RemoveListener(recorder);
    model = SharedPtr<GraphSessionModel>();
}

// 표가 사라지면(열린 패키지가 있는 종료) 모델도 닫힌다.
TEST(GraphView_SessionModelGraphsDestroyed) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.OpenModel(HeroGraphId));
    SharedPtr<GraphSessionModel> model = scene.model;
    scene.model = SharedPtr<GraphSessionModel>();
    SessionModelRecorder recorder(scene.allocator);
    REQUIRE(model->AddListener(recorder));
    scene.graphCommands = UniquePtr<GraphCommands>();
    scene.graphs = UniquePtr<GraphEditing>();
    CHECK(recorder.closed == 1 && model->IsClosed());
    model->RemoveListener(recorder);
}

// 만들기 거부: 문서 없음 NotFound, 다른 패키지 문서 InvalidArgument.
TEST(GraphView_SessionModelMakeRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.OpenModel(HeroGraphId));
    GraphEditSession* session =
        scene.graphs->Find(FixedId(HeroGraphId), scene.Representative(HeroGraphId));
    REQUIRE(session != nullptr);

    editor::DocumentId missing{};
    missing.value = 0xDEAD;
    auto noDocument = GraphSessionModel::TryMake(scene.allocator, *scene.graphs, *session,
                                                 *scene.graphCommands, scene.commands, missing);
    CHECK(!noDocument && noDocument.Error() == ErrorCode::NotFound);

    auto other = scene.editing->OpenDocument(FixedId(OtherGraphId));
    REQUIRE(other);
    auto wrong =
        GraphSessionModel::TryMake(scene.allocator, *scene.graphs, *session, *scene.graphCommands,
                                   scene.commands, other.Value()->Id());
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
}

} // namespace graph_session_model_tests_file

#endif
