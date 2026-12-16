#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../../Runtime/NodeGraph/Tests/NodeGraphMutatorTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphFold.h>
#include <NodeGraph/GraphValidation.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>

// 그래프 편집 세션·명령 시험이다(Docs/Design/NodeGraph 8.7절 NG4, Rocks Strata ST4f): 실제
// EditorPackageSet과 그래프 시험 에셋(EditableGraphAsset)으로 명령 기록 → undo·redo 바이트 왕복,
// 값 편집과 한 Transaction, 거부(Conflict·DocumentRule·InvalidTarget·ReadOnly·Remote·NotEditable·
// 인코딩 고정 Busy), 배타 bracket(확정·취소·바깥 묶음 보존·Busy·TransactionMismatch·문서 취소),
// 통지, 세션 수명(문서 창 닫기·패키지 닫기), 열 때 migration, 등록표 변경과 기록부 비우기, 접기·
// 펼치기를 섞은 무작위 명령열.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace graph_editing_tests_file {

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
using editor::CommandOrigin;
using editor::CommandResult;
using editor::CommandStatus;
using editor::DocumentId;
using editor::EditCommands;
using editor::EditDocuments;
using editor::GraphBinding;
using editor::GraphCommands;
using editor::GraphEditing;
using editor::GraphEditListener;
using editor::GraphEditSession;
using editor::MakeGraphBinding;
using editor::TransactionHistory;
using editor::TransactionLimits;

namespace {

constexpr uint64 HeroGraphId = 3150;
constexpr uint64 OtherGraphId = 3151;
constexpr int32 EditedLevel = 7;
// 시험이 더하는 노드 id다.
constexpr Guid AddedNode = Id(500);
constexpr Guid MigratedNode = Id(600);
// 무작위 명령열의 단계 수·seed와 기록부 한도다(끝에서 전부 undo하므로 버리지 않게 크다).
constexpr uint32 RandomSteps = 1000;
constexpr uint64 RandomSeed = 0x4e4734524e44ull;
constexpr usize RandomHistoryTransactions = 4096;

CommandIssue RejectedIssue(const CommandResult& result) noexcept {
    return result.status == CommandStatus::Rejected ? result.issue : CommandIssue::None;
}

FieldValue Int32Value(Allocator& allocator, int32 value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Int32;
    field.signedInteger = value;
    return field;
}

// 세션 통지 묶음을 기록한다.
class EditRecorder final : public GraphEditListener {
public:
    struct Entry {
        GraphChangeCause cause = GraphChangeCause::Edit;
        bool interactive = false;
        AssetId asset{};
        ObjectHandle object{};
        usize changes = 0;
    };

    explicit EditRecorder(Allocator& allocator) noexcept : entries(allocator) {
    }

    void OnGraphEdited(const GraphEditSession& session,
                       const GraphChangeBatch& batch) noexcept override {
        Entry entry;
        entry.cause = batch.cause;
        entry.interactive = batch.interactive;
        entry.asset = session.GetAssetId();
        entry.object = session.GetObject();
        entry.changes = batch.changes.Size();
        (void)entries.TryPushBack(entry);
    }

    Array<Entry> entries;
};

// 통지 콜백 안에서 같은 세션에 그래프 명령을 다시 넣어 본다(결과만 남긴다 — 8.7절 재진입).
class ReentrantProbe final : public GraphEditListener {
public:
    ReentrantProbe(Allocator& allocator, GraphCommands& commands, const CommandHeader& header,
                   ObjectHandle object, const GraphCommandList& list) noexcept
        : issues(allocator), commands_(commands), header_(header), object_(object), list_(list) {
    }

    void OnGraphEdited(const GraphEditSession& session,
                       const GraphChangeBatch& batch) noexcept override {
        (void)session;
        (void)batch;
        (void)issues.TryPushBack(RejectedIssue(commands_.Execute(header_, object_, list_)));
    }

    Array<CommandIssue> issues;

private:
    GraphCommands& commands_;
    CommandHeader header_;
    ObjectHandle object_;
    const GraphCommandList& list_;
};

// 그래프 편집 장면이다: 디스크 임시 루트(잠금), 메모리 Content, 그래프 시험 에셋 패키지 둘(Hero·
// Other), 시험 노드 종류(에셋 Registry의 Name pool), 문서 표·값 명령, AssetEditing·GraphEditing·
// 그래프 명령.
struct Scene {
    explicit Scene(AssetEnv& env) noexcept
        : allocator(env.allocator), root("graph-editing"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), nodes(env.names), documents(env.allocator),
          commands(env.allocator, documents) {
    }

    ~Scene() {
        // 그래프 명령·표를 AssetEditing보다 먼저 부순다(GraphEditing 수명 규칙).
        graphCommands = UniquePtr<GraphCommands>();
        graphs = UniquePtr<GraphEditing>();
    }

    bool Start(AssetEnv& env, TransactionLimits limits = {}) noexcept {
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

        auto editingMade =
            UniquePtr<AssetEditing>::TryMake(allocator, allocator, *set, documents, limits);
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

    AssetDocument* Open(uint64 id) noexcept {
        auto opened = editing->OpenDocument(FixedId(id));
        return opened ? opened.Value() : nullptr;
    }

    ObjectHandle Representative(uint64 id) noexcept {
        return RepresentativeOf(*set, id);
    }

    // 표본 문서(NodeGraph 시험 Sample)를 id 에셋의 그래프 필드에 넣는다(세션을 열기 전).
    bool Seed(uint64 id) noexcept {
        Sample sample(nodes);
        return WithBorrow<EditableGraphAsset>(
            set->Registry(), Representative(id), [&](EditableGraphAsset& asset) noexcept {
                return CloneGraphDocument(sample.document, asset.graph).IsOk() &&
                       CloneGraphDocumentLayout(sample.layout, asset.layout).IsOk();
            });
    }

    GraphEditSession* OpenSession(AssetDocument& document, uint64 id) noexcept {
        auto opened = graphs->Open(document.Id(), Representative(id), binding);
        return opened ? opened.Value() : nullptr;
    }

    // 세션 문서·배치의 바이트다(읽기 잡기 안에서).
    Array<uint8> Bytes(GraphEditSession& session) noexcept {
        auto read = session.Read();
        if (!read) {
            return Array<uint8>(nodes.allocator);
        }

        return DocumentBytes(nodes, read.Value().Document(), read.Value().Layout());
    }

    // 세션 문서가 불변식을 지키는지다.
    bool Valid(GraphEditSession& session) noexcept {
        auto read = session.Read();
        if (!read) {
            return false;
        }

        GraphViolationList violations(nodes.allocator);
        return Validate(nodes, read.Value().Document(), &read.Value().Layout(), violations)
                   .IsOk() &&
               violations.items.IsEmpty();
    }

    int32 Level(uint64 id) noexcept {
        int32 value = -1;
        (void)WithBorrow<EditableGraphAsset>(set->Registry(), Representative(id),
                                             [&](EditableGraphAsset& asset) noexcept {
                                                 value = asset.level;
                                                 return true;
                                             });
        return value;
    }

    CommandHeader Header(const AssetDocument& document, uint64 transaction = 0) noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document.Id();
        header.expectedRevision = AnyRevision;
        header.transactionId = transaction;
        return header;
    }

    CommandResult SetLevel(AssetDocument& document, uint64 id, int32 value,
                           uint64 transaction = 0) noexcept {
        PropertyPathBuffer path;
        if (!ParsePropertyPath(set->Registry(), set->Access(), Representative(id), "level", path)
                 .IsOk()) {
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            return failed;
        }

        const ObjectHandle targets[] = {Representative(id)};
        return commands.SetProperty(Header(document, transaction), targets, path.View(),
                                    Int32Value(allocator, value));
    }

    // 주 그래프에 Add 노드를 더하고 ParamB.Value → Add.A로 잇는 목록이다.
    GraphCommandList AddAndConnect(Guid node = AddedNode) noexcept {
        GraphCommandList list(nodes.allocator);
        (void)list.AddNode(SampleMain, MakeNode(nodes, node, nodes.typeAdd),
                           MakeLayout(nodes, node, 40, 80));
        (void)list.Connect(SampleMain, MakeEdge(SampleParamB, nodes.pinValue, node, nodes.pinA));
        return list;
    }

    // 노드 배치를 옮기는 목록이다.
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
    SeededGraphIdSource ids{TestIdSeed, Id(0x47E)};
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    EditDocuments documents;
    EditCommands commands;
    // 집합보다 먼저 부순다(멤버 역순). 그래프 표·명령은 소멸자가 먼저 부순다.
    UniquePtr<AssetEditing> editing;
    UniquePtr<GraphEditing> graphs;
    UniquePtr<GraphCommands> graphCommands;
    GraphBinding binding;
    uint64 requests = 0;
};

} // namespace

// 명령 목록 하나가 기록 하나가 되고 EditCommands::Undo·Redo가 그래프 바이트를 되돌린다. 패키지가
// dirty가 되고 문서 revision이 기록·undo·redo마다 오르며 다른 문서 revision은 그대로다.
TEST(GraphEditing_ExecuteUndoRedo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    AssetDocument* other = scene.Open(OtherGraphId);
    REQUIRE(hero != nullptr && other != nullptr);
    GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
    REQUIRE(session != nullptr);
    CHECK(session->GetAssetId() == FixedId(HeroGraphId));
    CHECK(scene.OpenSession(*hero, HeroGraphId) == session);
    CHECK(scene.graphs->SessionCount() == 1);

    const Array<uint8> before = scene.Bytes(*session);
    const uint64 start = hero->Revision();
    const uint64 otherStart = other->Revision();
    CHECK(!scene.set->Find(FixedId(HeroGraphId))->dirty);

    GraphCommandFailure failure;
    const CommandResult done =
        scene.graphCommands->Execute(scene.Header(*hero), scene.Representative(HeroGraphId),
                                     scene.AddAndConnect(), "Add Node", &failure);
    REQUIRE(done.IsSuccess());
    const Array<uint8> after = scene.Bytes(*session);
    CHECK(!SameBytes(before, after));
    CHECK(done.revision == hero->Revision() && hero->Revision() > start);
    CHECK(other->Revision() == otherStart);
    CHECK(scene.set->Find(FixedId(HeroGraphId))->dirty);
    CHECK(scene.History().UndoCount() == 1 && scene.History().NextUndoTitle() == "Add Node");
    CHECK(scene.set->FindOverrides(scene.Representative(HeroGraphId)) != nullptr);
    CHECK(scene.Valid(*session));

    const uint64 recorded = hero->Revision();
    REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
    CHECK(SameBytes(scene.Bytes(*session), before));
    CHECK(hero->Revision() > recorded);
    const uint64 undone = hero->Revision();
    REQUIRE(scene.commands.Redo(scene.Header(*hero)).IsSuccess());
    CHECK(SameBytes(scene.Bytes(*session), after));
    CHECK(hero->Revision() > undone);
    CHECK(other->Revision() == otherStart);

    // 바꾼 것이 없는 목록은 기록하지 않는다.
    GraphCommandList empty(scene.nodes.allocator);
    REQUIRE(
        scene.graphCommands->Execute(scene.Header(*hero), scene.Representative(HeroGraphId), empty)
            .IsSuccess());
    CHECK(scene.History().UndoCount() == 1);
}

// 바깥 Transaction 안의 값 편집과 그래프 편집이 undo 하나로 함께 되돌아간다.
TEST(GraphEditing_MixedTransaction) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    REQUIRE(hero != nullptr);
    GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
    REQUIRE(session != nullptr);
    const Array<uint8> before = scene.Bytes(*session);

    const CommandResult begun = scene.commands.BeginTransaction(scene.Header(*hero), "Mixed");
    REQUIRE(begun.IsSuccess() && begun.transactionId != 0);
    REQUIRE(scene.SetLevel(*hero, HeroGraphId, EditedLevel, begun.transactionId).IsSuccess());
    REQUIRE(scene.graphCommands
                ->Execute(scene.Header(*hero, begun.transactionId),
                          scene.Representative(HeroGraphId), scene.AddAndConnect())
                .IsSuccess());
    REQUIRE(scene.commands.EndTransaction(scene.Header(*hero, begun.transactionId)).IsSuccess());
    CHECK(scene.History().UndoCount() == 1 && scene.History().NextUndoTitle() == "Mixed");
    CHECK(scene.Level(HeroGraphId) == EditedLevel);

    REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
    CHECK(scene.Level(HeroGraphId) == 0);
    CHECK(SameBytes(scene.Bytes(*session), before));
    REQUIRE(scene.commands.Redo(scene.Header(*hero)).IsSuccess());
    CHECK(scene.Level(HeroGraphId) == EditedLevel);
    CHECK(!SameBytes(scene.Bytes(*session), before));
}

// 거부는 아무것도 바꾸지 않는다: 낡은 revision Conflict, 명령 검증 실패 DocumentRule(명령 번호·
// 사유), 세션 없는 객체 InvalidTarget, 읽기 전용 ReadOnly, 원격 NotPermitted, 그래프 필드
// SetProperty NotEditable, 인코딩 고정 중 Busy.
TEST(GraphEditing_Rejections) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    REQUIRE(hero != nullptr);
    GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
    REQUIRE(session != nullptr);
    const ObjectHandle object = scene.Representative(HeroGraphId);
    const Array<uint8> before = scene.Bytes(*session);
    const uint64 start = hero->Revision();

    CommandHeader stale = scene.Header(*hero);
    stale.expectedRevision = hero->Revision() + 1;
    const CommandResult conflict =
        scene.graphCommands->Execute(stale, object, scene.AddAndConnect());
    CHECK(conflict.status == CommandStatus::Conflict && conflict.revision == hero->Revision());

    // 둘째 명령이 없는 노드에 잇는다.
    GraphCommandList bad(scene.nodes.allocator);
    REQUIRE(bad.AddNode(SampleMain, MakeNode(scene.nodes, AddedNode, scene.nodes.typeAdd),
                        MakeLayout(scene.nodes, AddedNode, 0, 0)));
    REQUIRE(bad.Connect(SampleMain,
                        MakeEdge(Id(999), scene.nodes.pinValue, AddedNode, scene.nodes.pinA)));
    GraphCommandFailure failure;
    const CommandResult rejected =
        scene.graphCommands->Execute(scene.Header(*hero), object, bad, {}, &failure);
    CHECK(RejectedIssue(rejected) == CommandIssue::DocumentRule);
    CHECK(rejected.targetIndex == 1 && failure.command == 1);
    CHECK(failure.reason != GraphCommandReason::None);
    CHECK(rejected.error == ErrorCode::InvalidArgument);

    const CommandResult unknown = scene.graphCommands->Execute(
        scene.Header(*hero), scene.Representative(OtherGraphId), scene.AddAndConnect());
    CHECK(RejectedIssue(unknown) == CommandIssue::InvalidTarget && unknown.targetIndex == 0);

    CommandHeader remote = scene.Header(*hero);
    remote.origin = CommandOrigin::Remote;
    CHECK(RejectedIssue(scene.graphCommands->Execute(remote, object, scene.AddAndConnect())) ==
          CommandIssue::NotPermitted);

    hero->SetReadOnly(true);
    CHECK(RejectedIssue(scene.graphCommands->Execute(
              scene.Header(*hero), object, scene.AddAndConnect())) == CommandIssue::ReadOnly);
    hero->SetReadOnly(false);

    PropertyPathBuffer graphPath;
    REQUIRE(
        ParsePropertyPath(scene.set->Registry(), scene.set->Access(), object, "graph", graphPath));
    const ObjectHandle targets[] = {object};
    CHECK(RejectedIssue(scene.commands.SetProperty(scene.Header(*hero), targets, graphPath.View(),
                                                   Int32Value(scene.allocator, 1))) ==
          CommandIssue::NotEditable);

    {
        auto pinned = scene.set->Registry().PinForEncode(scene.set->Access(), object);
        REQUIRE(pinned);
        const CommandResult busy =
            scene.graphCommands->Execute(scene.Header(*hero), object, scene.AddAndConnect());
        CHECK(RejectedIssue(busy) == CommandIssue::Busy);
    }

    CHECK(SameBytes(scene.Bytes(*session), before));
    CHECK(hero->Revision() == start && scene.History().UndoCount() == 0);
    CHECK(scene.History().Depth() == 0);
}

// 배타 bracket: 갱신 여러 번 뒤 확정은 undo 하나다. bracket 동안 다른 명령·undo·문서 닫기는
// Busy이고 다른 transactionId는 TransactionMismatch다. 갱신 검증 실패 뒤에도 bracket은 열려 있다.
// 취소는 문서를 되돌리고 기록하지 않는다. 바깥 묶음 안 bracket의 취소는 바깥 값 편집을 남긴다. 문서
// 취소(CancelDocumentInteractions)도 같다.
TEST(GraphEditing_Interaction) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    AssetDocument* other = scene.Open(OtherGraphId);
    REQUIRE(hero != nullptr && other != nullptr);
    GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
    REQUIRE(session != nullptr);
    const ObjectHandle object = scene.Representative(HeroGraphId);
    const Array<uint8> before = scene.Bytes(*session);

    const CommandResult begun =
        scene.graphCommands->BeginInteraction(scene.Header(*hero), object, "Move Node");
    REQUIRE(begun.IsSuccess() && begun.transactionId != 0);
    CHECK(session->InteractionOpen() && hero->OpenDrags() == 1);
    const uint64 during = hero->Revision();
    const CommandHeader bracket = scene.Header(*hero, begun.transactionId);
    REQUIRE(
        scene.graphCommands->UpdateInteraction(bracket, scene.MoveTo(SampleAdd, 100)).IsSuccess());
    REQUIRE(
        scene.graphCommands->UpdateInteraction(bracket, scene.MoveTo(SampleAdd, 200)).IsSuccess());
    CHECK(hero->Revision() == during);

    CHECK(RejectedIssue(scene.graphCommands->Execute(scene.Header(*hero), object,
                                                     scene.AddAndConnect())) == CommandIssue::Busy);
    CHECK(RejectedIssue(scene.SetLevel(*other, OtherGraphId, EditedLevel)) == CommandIssue::Busy);
    CHECK(RejectedIssue(scene.commands.Undo(scene.Header(*hero))) == CommandIssue::Busy);
    CHECK(!scene.editing->CloseDocument(*hero));
    CHECK(RejectedIssue(scene.graphCommands->UpdateInteraction(
              scene.Header(*hero, begun.transactionId + 1), scene.MoveTo(SampleAdd, 300))) ==
          CommandIssue::TransactionMismatch);
    GraphCommandList bad(scene.nodes.allocator);
    REQUIRE(bad.SetLayout(SampleMain, Id(999), MakeLayout(scene.nodes, Id(999), 0, 0)));
    CHECK(RejectedIssue(scene.graphCommands->UpdateInteraction(bracket, bad)) ==
          CommandIssue::DocumentRule);
    CHECK(session->InteractionOpen());

    REQUIRE(scene.graphCommands->CommitInteraction(bracket).IsSuccess());
    CHECK(!session->InteractionOpen() && hero->OpenDrags() == 0);
    CHECK(hero->Revision() > during);
    CHECK(scene.History().UndoCount() == 1 && scene.History().NextUndoTitle() == "Move Node");
    const Array<uint8> moved = scene.Bytes(*session);
    REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
    CHECK(SameBytes(scene.Bytes(*session), before));
    REQUIRE(scene.commands.Redo(scene.Header(*hero)).IsSuccess());
    CHECK(SameBytes(scene.Bytes(*session), moved));

    // 취소는 되돌리고 기록하지 않는다.
    const CommandResult again = scene.graphCommands->BeginInteraction(scene.Header(*hero), object);
    REQUIRE(again.IsSuccess());
    REQUIRE(scene.graphCommands
                ->UpdateInteraction(scene.Header(*hero, again.transactionId),
                                    scene.MoveTo(SampleAdd, 999))
                .IsSuccess());
    REQUIRE(scene.graphCommands->CancelInteraction(scene.Header(*hero, again.transactionId))
                .IsSuccess());
    CHECK(SameBytes(scene.Bytes(*session), moved));
    CHECK(scene.History().UndoCount() == 1 && hero->OpenDrags() == 0);

    // 바깥 묶음 안 bracket의 취소는 바깥 값 편집을 남긴다.
    const CommandResult outer = scene.commands.BeginTransaction(scene.Header(*hero), "Outer");
    REQUIRE(outer.IsSuccess());
    REQUIRE(scene.SetLevel(*hero, HeroGraphId, EditedLevel, outer.transactionId).IsSuccess());
    const CommandResult nested =
        scene.graphCommands->BeginInteraction(scene.Header(*hero, outer.transactionId), object);
    REQUIRE(nested.IsSuccess() && nested.transactionId == outer.transactionId);
    REQUIRE(scene.graphCommands
                ->UpdateInteraction(scene.Header(*hero, outer.transactionId),
                                    scene.MoveTo(SampleAdd, 5))
                .IsSuccess());
    REQUIRE(scene.graphCommands->CancelInteraction(scene.Header(*hero, outer.transactionId))
                .IsSuccess());
    REQUIRE(scene.commands.EndTransaction(scene.Header(*hero, outer.transactionId)).IsSuccess());
    CHECK(scene.Level(HeroGraphId) == EditedLevel);
    CHECK(SameBytes(scene.Bytes(*session), moved));
    CHECK(scene.History().UndoCount() == 2);

    // 문서 취소.
    const CommandResult third = scene.graphCommands->BeginInteraction(scene.Header(*hero), object);
    REQUIRE(third.IsSuccess());
    REQUIRE(scene.graphCommands
                ->UpdateInteraction(scene.Header(*hero, third.transactionId),
                                    scene.MoveTo(SampleAdd, 77))
                .IsSuccess());
    auto canceled = scene.graphCommands->CancelDocumentInteractions(other->Id());
    REQUIRE(canceled);
    CHECK(canceled.Value() == 0 && session->InteractionOpen());
    canceled = scene.graphCommands->CancelDocumentInteractions(hero->Id());
    REQUIRE(canceled);
    CHECK(canceled.Value() == 1 && !session->InteractionOpen());
    CHECK(SameBytes(scene.Bytes(*session), moved));
    CHECK(scene.History().Depth() == 0 && !scene.History().ExclusiveInteractionOpen());
}

// 세션 구독자가 편집·undo·redo·bracket(interactive·확정·취소) 묶음을 원인대로 받고 세션에서
// AssetId·객체를 읽는다.
TEST(GraphEditing_Notifications) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    REQUIRE(hero != nullptr);
    GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
    REQUIRE(session != nullptr);
    const ObjectHandle object = scene.Representative(HeroGraphId);
    EditRecorder recorder(scene.allocator);
    REQUIRE(session->AddListener(recorder));

    REQUIRE(scene.graphCommands->Execute(scene.Header(*hero), object, scene.AddAndConnect())
                .IsSuccess());
    REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
    REQUIRE(scene.commands.Redo(scene.Header(*hero)).IsSuccess());
    const CommandResult begun = scene.graphCommands->BeginInteraction(scene.Header(*hero), object);
    REQUIRE(begun.IsSuccess());
    REQUIRE(scene.graphCommands
                ->UpdateInteraction(scene.Header(*hero, begun.transactionId),
                                    scene.MoveTo(SampleAdd, 3))
                .IsSuccess());
    REQUIRE(scene.graphCommands->CancelInteraction(scene.Header(*hero, begun.transactionId))
                .IsSuccess());

    REQUIRE(recorder.entries.Size() == 5);
    CHECK(recorder.entries[0].cause == GraphChangeCause::Edit && !recorder.entries[0].interactive);
    CHECK(recorder.entries[1].cause == GraphChangeCause::Undo);
    CHECK(recorder.entries[2].cause == GraphChangeCause::Redo);
    CHECK(recorder.entries[3].cause == GraphChangeCause::Edit && recorder.entries[3].interactive);
    CHECK(recorder.entries[4].cause == GraphChangeCause::Cancel);
    for (const EditRecorder::Entry& entry : recorder.entries) {
        CHECK(entry.asset == FixedId(HeroGraphId) && entry.object == object && entry.changes > 0);
    }

    session->RemoveListener(recorder);
    REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
    CHECK(recorder.entries.Size() == 5);
}

// 문서 창만 닫으면 세션이 남고 다시 연 문서에서 undo가 그래프를 되돌린다. 패키지를 닫으면 세션이
// 사라지고 기록부가 빈다. 다시 연 패키지에서 새 세션이 선다.
TEST(GraphEditing_SessionLifetime) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    REQUIRE(hero != nullptr);
    GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
    REQUIRE(session != nullptr);
    const Array<uint8> before = scene.Bytes(*session);
    REQUIRE(
        scene.graphCommands
            ->Execute(scene.Header(*hero), scene.Representative(HeroGraphId), scene.AddAndConnect())
            .IsSuccess());

    REQUIRE(scene.editing->CloseDocument(*hero));
    CHECK(scene.graphs->SessionCount() == 1 && scene.History().UndoCount() == 1);
    AssetDocument* reopened = scene.Open(HeroGraphId);
    REQUIRE(reopened != nullptr);
    CHECK(scene.OpenSession(*reopened, HeroGraphId) == session);
    REQUIRE(scene.commands.Undo(scene.Header(*reopened)).IsSuccess());
    CHECK(SameBytes(scene.Bytes(*session), before));
    REQUIRE(scene.commands.Redo(scene.Header(*reopened)).IsSuccess());

    REQUIRE(scene.editing->ClosePackage(FixedId(HeroGraphId), true));
    CHECK(scene.graphs->SessionCount() == 0);
    CHECK(scene.History().UndoCount() == 0 && scene.History().RedoCount() == 0);

    // 디스크의 그래프는 비어 있다(표본은 저장하지 않았다) — 패키지를 다시 연 뒤 넣는다.
    REQUIRE(scene.set->Open(FixedId(HeroGraphId)));
    AssetDocument* fresh = scene.Open(HeroGraphId);
    REQUIRE(fresh != nullptr);
    REQUIRE(scene.Seed(HeroGraphId));
    GraphEditSession* renewed = scene.OpenSession(*fresh, HeroGraphId);
    REQUIRE(renewed != nullptr);
    CHECK(scene.graphs->SessionCount() == 1);
    REQUIRE(scene.graphCommands
                ->Execute(scene.Header(*fresh), scene.Representative(HeroGraphId),
                          scene.AddAndConnect())
                .IsSuccess());
    CHECK(scene.History().UndoCount() == 1);
}

// 열 때 옛 버전 노드를 옮긴다: revision이 오르고 dirty·undo 기록은 없다.
TEST(GraphEditing_OpenMigrates) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    // 버전 1 Param 노드(서술은 TestParamVersion)를 더한다.
    REQUIRE(WithBorrow<EditableGraphAsset>(
        scene.set->Registry(), scene.Representative(HeroGraphId),
        [&](EditableGraphAsset& asset) noexcept {
            bool added = false;
            for (Graph& graph : asset.graph.graphs) {
                if (graph.id == SampleMain) {
                    GraphNode old = MakeNode(scene.nodes, MigratedNode, scene.nodes.typeParam, 1);
                    added = FillRecord(old.properties.bytes, TestParamStruct, 1, 4) &&
                            graph.nodes.TryPushBack(Move(old)).IsOk();
                }
            }

            bool placed = false;
            for (GraphLayout& entry : asset.layout.graphs) {
                if (entry.graph == SampleMain) {
                    NodeLayout position(scene.nodes.allocator);
                    position.node = MigratedNode;
                    placed = entry.nodes.TryPushBack(Move(position)).IsOk();
                }
            }

            // 문서는 정규 순서여야 한다(Initialize 검증).
            return added && placed &&
                   CanonicalizeGraphDocument(asset.graph, &asset.layout, scene.nodes.names,
                                             scene.nodes.allocator)
                       .IsOk();
        }));
    AssetDocument* hero = scene.Open(HeroGraphId);
    REQUIRE(hero != nullptr);
    const uint64 start = hero->Revision();
    GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
    REQUIRE(session != nullptr);
    CHECK(hero->Revision() > start);
    CHECK(!scene.set->Find(FixedId(HeroGraphId))->dirty);
    CHECK(scene.History().UndoCount() == 0);
    auto read = session->Read();
    REQUIRE(read);
    const Graph* main = read.Value().View().FindGraph(SampleMain);
    REQUIRE(main != nullptr);
    const GraphNode* migrated = read.Value().View().FindNode(*main, MigratedNode);
    REQUIRE(migrated != nullptr);
    CHECK(migrated->typeSchemaVersion == TestParamVersion);
}

// 등록표에 문서 도메인 종류가 더해지면 기록부를 비우고 명령은 계속된다. 열린 Transaction 동안
// 바뀌면 비우기를 예약하고(RequestReset), 그 전에 기록한 그래프 단계는 쓰기 전에 거부된다 — 값
// 편집과 섞인 묶음의 취소가 아무것도 쓰지 않는다. 변경 뒤에 기록한 단계는 막지 않고, 묶음을 닫으면
// 기록부가 빈다.
TEST(GraphEditing_RegistryChangeResetsHistory) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    REQUIRE(hero != nullptr);
    GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
    REQUIRE(session != nullptr);
    const ObjectHandle object = scene.Representative(HeroGraphId);
    REQUIRE(scene.graphCommands->Execute(scene.Header(*hero), object, scene.AddAndConnect())
                .IsSuccess());
    CHECK(scene.History().UndoCount() == 1);

    auto extraName = scene.nodes.names.TryIntern("Test.Extra");
    REQUIRE(extraName);
    const PinDescriptor extraPins[] = {OutputPin(scene.nodes.pinValue, TestFloatType, "Value")};
    NodeTypeDescriptor extra;
    extra.type = extraName.Value();
    extra.staticPins = extraPins;
    REQUIRE(scene.nodes.registry.RegisterNodeType(scene.nodes.domain, extra, ModuleLease()));
    CHECK(scene.History().UndoCount() == 0 && !scene.History().ResetRequested());
    REQUIRE(scene.graphCommands->Execute(scene.Header(*hero), object, scene.MoveTo(SampleAdd, 9))
                .IsSuccess());
    CHECK(scene.History().UndoCount() == 1);

    // 열린 Transaction 동안의 변경은 미룬다.
    const CommandResult outer = scene.commands.BeginTransaction(scene.Header(*hero), "Outer");
    REQUIRE(outer.IsSuccess());
    REQUIRE(scene.SetLevel(*hero, HeroGraphId, EditedLevel, outer.transactionId).IsSuccess());
    REQUIRE(scene.graphCommands
                ->Execute(scene.Header(*hero, outer.transactionId), object,
                          scene.AddAndConnect(Id(501)))
                .IsSuccess());
    const Array<uint8> staged = scene.Bytes(*session);
    const uint64 epoch = session->HistoryEpoch();
    auto laterName = scene.nodes.names.TryIntern("Test.Later");
    REQUIRE(laterName);
    NodeTypeDescriptor later;
    later.type = laterName.Value();
    later.staticPins = extraPins;
    REQUIRE(scene.nodes.registry.RegisterNodeType(scene.nodes.domain, later, ModuleLease()));
    CHECK(scene.History().ResetRequested() && session->HistoryEpoch() == epoch + 1);
    const CommandResult refused =
        scene.commands.CancelTransaction(scene.Header(*hero, outer.transactionId));
    CHECK(!refused.IsSuccess());
    CHECK(scene.Level(HeroGraphId) == EditedLevel && SameBytes(scene.Bytes(*session), staged));
    REQUIRE(
        scene.graphCommands
            ->Execute(scene.Header(*hero, outer.transactionId), object, scene.MoveTo(SampleAdd, 19))
            .IsSuccess());
    REQUIRE(scene.commands.EndTransaction(scene.Header(*hero, outer.transactionId)).IsSuccess());
    CHECK(!scene.History().ResetRequested() && scene.History().UndoCount() == 0);
    REQUIRE(scene.graphCommands->Execute(scene.Header(*hero), object, scene.MoveTo(SampleAdd, 29))
                .IsSuccess());
    CHECK(scene.History().UndoCount() == 1);
}

// 등록표 반영이 실패하면(같은 버전인데 핀이 사라진 재등록 — TypeMismatch) 세션이 고장이 되고
// 기록부가 비며 명령은 DocumentRule·DependencyFailed다. bracket 동안 바뀌어 미룬 반영이 확정 때
// 실패해도 같다.
TEST(GraphEditing_BrokenSessionResetsHistory) {
    for (const bool duringBracket : {false, true}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        Scene scene(env);
        REQUIRE(scene.Start(env));
        PinDescriptor pins[] = {InputPin(scene.nodes.pinIn, TestFloatType, "In"),
                                OutputPin(scene.nodes.pinOut, TestFloatType, "Out")};
        auto extraName = scene.nodes.names.TryIntern("Test.Extra");
        REQUIRE(extraName);
        NodeTypeDescriptor extra;
        extra.type = extraName.Value();
        extra.staticPins = Span<const PinDescriptor>(pins, 2);
        auto registered =
            scene.nodes.registry.RegisterNodeType(scene.nodes.domain, extra, ModuleLease());
        REQUIRE(registered);
        REQUIRE(scene.Seed(HeroGraphId));
        AssetDocument* hero = scene.Open(HeroGraphId);
        REQUIRE(hero != nullptr);
        GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
        REQUIRE(session != nullptr);
        const ObjectHandle object = scene.Representative(HeroGraphId);
        GraphCommandList add(scene.nodes.allocator);
        REQUIRE(add.AddNode(SampleMain, MakeNode(scene.nodes, AddedNode, extra.type),
                            MakeLayout(scene.nodes, AddedNode, 0, 0)));
        REQUIRE(add.Connect(SampleMain, MakeEdge(SampleParamA, scene.nodes.pinValue, AddedNode,
                                                 scene.nodes.pinIn)));
        REQUIRE(scene.graphCommands->Execute(scene.Header(*hero), object, add).IsSuccess());

        CommandResult begun;
        if (duringBracket) {
            begun = scene.graphCommands->BeginInteraction(scene.Header(*hero), object);
            REQUIRE(begun.IsSuccess());
            REQUIRE(scene.graphCommands
                        ->UpdateInteraction(scene.Header(*hero, begun.transactionId),
                                            scene.MoveTo(SampleAdd, 3))
                        .IsSuccess());
        }

        REQUIRE(scene.nodes.registry.UnregisterNodeType(registered.Value()));
        NodeTypeDescriptor broken = extra;
        broken.staticPins = Span<const PinDescriptor>(pins + 1, 1);
        REQUIRE(scene.nodes.registry.RegisterNodeType(scene.nodes.domain, broken, ModuleLease()));
        if (duringBracket) {
            CHECK(!session->IsBroken());
            REQUIRE(scene.graphCommands->CommitInteraction(scene.Header(*hero, begun.transactionId))
                        .IsSuccess());
        }

        CHECK(session->IsBroken());
        CHECK(scene.History().UndoCount() == 0 && !scene.History().ResetRequested());
        const CommandResult refused =
            scene.graphCommands->Execute(scene.Header(*hero), object, scene.MoveTo(SampleAdd, 9));
        CHECK(RejectedIssue(refused) == CommandIssue::DocumentRule &&
              refused.error == ErrorCode::DependencyFailed);
    }
}

// 통지 콜백 안에서 같은 세션에 넣은 명령은 Busy다(편집·확정 통지 모두 — 바깥 patch보다 먼저
// 기록되면 undo 순서가 어긋난다). 바깥 명령은 하나로 기록된다.
TEST(GraphEditing_ReentrantCommandsBusy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    REQUIRE(hero != nullptr);
    GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
    REQUIRE(session != nullptr);
    const ObjectHandle object = scene.Representative(HeroGraphId);
    const GraphCommandList inner = scene.MoveTo(SampleAdd, 55);
    ReentrantProbe probe(scene.allocator, *scene.graphCommands, scene.Header(*hero), object, inner);
    REQUIRE(session->AddListener(probe));

    REQUIRE(scene.graphCommands->Execute(scene.Header(*hero), object, scene.AddAndConnect())
                .IsSuccess());
    const CommandResult begun = scene.graphCommands->BeginInteraction(scene.Header(*hero), object);
    REQUIRE(begun.IsSuccess());
    REQUIRE(scene.graphCommands
                ->UpdateInteraction(scene.Header(*hero, begun.transactionId),
                                    scene.MoveTo(SampleAdd, 3))
                .IsSuccess());
    REQUIRE(scene.graphCommands->CommitInteraction(scene.Header(*hero, begun.transactionId))
                .IsSuccess());
    session->RemoveListener(probe);

    // 편집·갱신(interactive)·확정 통지 셋.
    REQUIRE(probe.issues.Size() == 3);
    for (const CommandIssue issue : probe.issues) {
        CHECK(issue == CommandIssue::Busy);
    }

    CHECK(scene.History().UndoCount() == 2);
    REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
    REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
}

// Open 거부: 없는 문서 NotFound, 열린 Transaction Busy, 유효하지 않은 결합·있는 세션과 다른 결합·
// 다른 Name pool의 등록표 InvalidArgument.
TEST(GraphEditing_OpenRejections) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    REQUIRE(hero != nullptr);
    const ObjectHandle object = scene.Representative(HeroGraphId);

    auto missing = scene.graphs->Open(DocumentId{}, object, scene.binding);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);

    GraphBinding invalid = scene.binding;
    invalid.documentField = Guid{};
    auto invalidOpen = scene.graphs->Open(hero->Id(), object, invalid);
    CHECK(!invalidOpen && invalidOpen.Error() == ErrorCode::InvalidArgument);

    TestEnv foreign;
    REQUIRE(foreign.ready);
    const GraphBinding foreignBinding =
        MakeGraphBinding<EditableGraphAsset, &EditableGraphAsset::graph,
                         &EditableGraphAsset::layout>(foreign.registry, "graph", "layout");
    auto foreignOpen = scene.graphs->Open(hero->Id(), object, foreignBinding);
    CHECK(!foreignOpen && foreignOpen.Error() == ErrorCode::InvalidArgument);

    const CommandResult outer = scene.commands.BeginTransaction(scene.Header(*hero), "Outer");
    REQUIRE(outer.IsSuccess());
    auto busy = scene.graphs->Open(hero->Id(), object, scene.binding);
    CHECK(!busy && busy.Error() == ErrorCode::Busy);
    REQUIRE(scene.commands.EndTransaction(scene.Header(*hero, outer.transactionId)).IsSuccess());

    REQUIRE(scene.OpenSession(*hero, HeroGraphId) != nullptr);
    GraphBinding different = scene.binding;
    different.ids = nullptr;
    auto mismatch = scene.graphs->Open(hero->Id(), object, different);
    CHECK(!mismatch && mismatch.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.graphs->SessionCount() == 1);
}

// 무작위 명령열(seed 고정): 명령·접기·펼치기·undo·redo를 섞는다. 단계마다 문서가 불변식을 지키고,
// 끝에서 모두 undo한 바이트가 처음과 같고 모두 redo한 바이트가 마지막과 같다.
TEST(GraphEditing_RandomSequence) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    TransactionLimits limits;
    limits.maxTransactions = RandomHistoryTransactions;
    REQUIRE(scene.Start(env, limits));
    REQUIRE(scene.Seed(HeroGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    REQUIRE(hero != nullptr);
    GraphEditSession* session = scene.OpenSession(*hero, HeroGraphId);
    REQUIRE(session != nullptr);
    const ObjectHandle object = scene.Representative(HeroGraphId);
    const Array<uint8> start = scene.Bytes(*session);
    RandomStream random(RandomSeed);
    SeededGraphIdSource ids(RandomSeed, Id(0x7A9));
    uint32 recorded = 0;
    uint32 folds = 0;
    uint32 expands = 0;
    uint32 invalid = 0;

    for (uint32 step = 0; step < RandomSteps; ++step) {
        GraphCommandList list(scene.nodes.allocator);
        Array<Guid> mainNodes(scene.nodes.allocator);
        Guid collapsed{};
        {
            auto read = session->Read();
            REQUIRE(read);
            const Graph* main = read.Value().View().FindGraph(SampleMain);
            REQUIRE(main != nullptr);
            for (const GraphNode& node : main->nodes) {
                REQUIRE(mainNodes.TryPushBack(node.id));
                if (node.type == scene.nodes.registry.CollapsedType()) {
                    collapsed = node.id;
                }
            }

            const uint32 kind = random.NextUInt32Below(10);
            const Guid pick =
                mainNodes.IsEmpty()
                    ? Id(1)
                    : mainNodes[random.NextUInt32Below(static_cast<uint32>(mainNodes.Size()))];
            if (kind == 0 && !mainNodes.IsEmpty()) {
                const Guid fold[] = {pick};
                if (BuildCollapseCommands(read.Value().View(), &read.Value().Layout(), SampleMain,
                                          fold, ids, list)
                        .IsOk()) {
                    ++folds;
                }
            } else if (kind == 1 && collapsed != Guid{}) {
                if (BuildExpandCommands(read.Value().View(), SampleMain, collapsed, list).IsOk()) {
                    ++expands;
                }
            } else if (kind <= 4) {
                auto id = ids.Next();
                REQUIRE(id);
                REQUIRE(list.AddNode(SampleMain,
                                     MakeNode(scene.nodes, id.Value(), scene.nodes.typeAdd),
                                     MakeLayout(scene.nodes, id.Value(), 1, 1)));
                REQUIRE(list.Connect(SampleMain, MakeEdge(pick, scene.nodes.pinResult, id.Value(),
                                                          scene.nodes.pinA)));
            } else if (kind == 5) {
                const Guid doomed[] = {pick};
                REQUIRE(list.RemoveNodes(SampleMain, doomed));
            } else if (kind == 6) {
                REQUIRE(
                    list.SetLayout(SampleMain, pick,
                                   MakeLayout(scene.nodes, pick,
                                              static_cast<float>(random.NextUInt32Below(900)), 3)));
            }
        }

        const uint32 action = random.NextUInt32Below(10);
        if (action == 0 && scene.History().UndoCount() > 0) {
            REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
        } else if (action == 1 && scene.History().RedoCount() > 0) {
            REQUIRE(scene.commands.Redo(scene.Header(*hero)).IsSuccess());
        } else if (list.Size() != 0) {
            const usize undoBefore = scene.History().UndoCount();
            const CommandResult done =
                scene.graphCommands->Execute(scene.Header(*hero), object, list);
            if (done.IsSuccess()) {
                recorded += scene.History().UndoCount() > undoBefore ? 1u : 0u;
            } else {
                REQUIRE(RejectedIssue(done) == CommandIssue::DocumentRule);
                ++invalid;
            }
        }

        REQUIRE(scene.Valid(*session));
    }

    CHECK(recorded > 0 && folds > 0 && expands > 0 && invalid > 0);
    const Array<uint8> last = scene.Bytes(*session);
    const usize redoAtEnd = scene.History().RedoCount();
    // 이 시점의 redo를 먼저 끝까지 한 바이트가 "마지막"이 되도록 redo 수를 기록해 둔다.
    while (scene.History().UndoCount() > 0) {
        REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
    }

    CHECK(SameBytes(scene.Bytes(*session), start));
    const usize total = scene.History().RedoCount();
    for (usize index = 0; index + redoAtEnd < total; ++index) {
        REQUIRE(scene.commands.Redo(scene.Header(*hero)).IsSuccess());
    }

    CHECK(SameBytes(scene.Bytes(*session), last));
}

namespace {

// 세션 닫힘 통지를 센다.
class SessionClosingCounter final : public editor::GraphEditingListener {
public:
    void OnSessionClosing(GraphEditSession&) noexcept override {
        ++count;
    }

    usize count = 0;
};

// 세션 닫힘 통지 안에서 다시 CloseSessions를 부른다(통지 중 Busy — MaterialEditor 5.5절).
class ReentrantSessionCloser final : public editor::GraphEditingListener {
public:
    void OnSessionClosing(GraphEditSession&) noexcept override {
        auto nested = graphs->CloseSessions(*registry);
        nestedError = nested ? ErrorCode::None : nested.Error();
        ++calls;
    }

    GraphEditing* graphs = nullptr;
    const nodegraph::NodeTypeRegistry* registry = nullptr;
    ErrorCode nestedError = ErrorCode::None;
    usize calls = 0;
};

} // namespace

// 등록부를 쓰는 세션 닫기(Docs/Design/MaterialEditor 5.5절): 세션 없는 등록부는 0, 열린
// Transaction이면 Busy(아무것도 닫지 않음), 닫힘 통지 안의 다시 부르기도 Busy, 닫으면 그 등록부
// 세션만 통지·닫힘(다른 등록부 세션은 남음)·기록부 비움·패키지는 열린 채 dirty, 등록부 구독이
// 떨어져 등록표가 바뀌어도 기록부가 그대로다. 다시 열면 새 세션이다.
TEST(GraphEditing_CloseSessionsByRegistry) {
    AssetEnv env;
    REQUIRE(env.Ready());
    // 세션 통지·두 번째 등록부는 표가 부서질 때도 쓰이므로 장면보다 먼저 만든다(늦게 부서진다).
    SessionClosingCounter counter;
    ReentrantSessionCloser reentrant;
    TestEnv second(env.names);
    REQUIRE(second.ready);
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Seed(HeroGraphId));
    REQUIRE(scene.Seed(OtherGraphId));
    AssetDocument* hero = scene.Open(HeroGraphId);
    AssetDocument* other = scene.Open(OtherGraphId);
    REQUIRE(hero != nullptr && other != nullptr);
    REQUIRE(scene.OpenSession(*hero, HeroGraphId) != nullptr);
    // Other는 같은 노드 종류를 가진 두 번째 등록부로 연다.
    const GraphBinding secondBinding =
        MakeGraphBinding<EditableGraphAsset, &EditableGraphAsset::graph,
                         &EditableGraphAsset::layout>(second.registry, "graph", "layout",
                                                      &scene.ids);
    REQUIRE(secondBinding.IsValid());
    REQUIRE(scene.graphs->Open(other->Id(), scene.Representative(OtherGraphId), secondBinding));
    REQUIRE(scene.graphs->AddListener(counter));
    reentrant.graphs = scene.graphs.Get();
    reentrant.registry = &scene.nodes.registry;
    REQUIRE(scene.graphs->AddListener(reentrant));
    REQUIRE(
        scene.graphCommands
            ->Execute(scene.Header(*hero), scene.Representative(HeroGraphId), scene.AddAndConnect())
            .IsSuccess());
    CHECK(scene.History().UndoCount() == 1 && scene.set->Find(FixedId(HeroGraphId))->dirty);

    TestEnv foreign;
    REQUIRE(foreign.ready);
    auto none = scene.graphs->CloseSessions(foreign.registry);
    CHECK(none && none.Value() == 0);
    CHECK(scene.graphs->SessionCount() == 2 && scene.History().UndoCount() == 1);

    const CommandResult outer = scene.commands.BeginTransaction(scene.Header(*hero), "Outer");
    REQUIRE(outer.IsSuccess());
    auto busy = scene.graphs->CloseSessions(scene.nodes.registry);
    CHECK(!busy && busy.Error() == ErrorCode::Busy);
    CHECK(scene.graphs->SessionCount() == 2 && counter.count == 0);
    REQUIRE(scene.commands.EndTransaction(scene.Header(*hero, outer.transactionId)).IsSuccess());

    auto closed = scene.graphs->CloseSessions(scene.nodes.registry);
    REQUIRE(closed);
    CHECK(closed.Value() == 1 && counter.count == 1);
    CHECK(reentrant.calls == 1 && reentrant.nestedError == ErrorCode::Busy);
    scene.graphs->RemoveListener(reentrant);
    CHECK(scene.graphs->SessionCount() == 1);
    CHECK(scene.graphs->Find(FixedId(OtherGraphId), scene.Representative(OtherGraphId)) != nullptr);
    CHECK(scene.History().UndoCount() == 0 && scene.History().RedoCount() == 0);
    CHECK(scene.set->Find(FixedId(HeroGraphId)) != nullptr);
    CHECK(scene.set->Find(FixedId(HeroGraphId))->dirty);
    CHECK(scene.editing->DocumentCount() == 2);
    // 닫을 것이 없으면 0이다.
    auto again = scene.graphs->CloseSessions(scene.nodes.registry);
    CHECK(again && again.Value() == 0);

    // 구독이 떨어졌다: 등록표가 바뀌어도 다른 기록이 지워지지 않는다.
    REQUIRE(scene.SetLevel(*hero, HeroGraphId, 3).IsSuccess());
    CHECK(scene.History().UndoCount() == 1);
    auto extraName = scene.nodes.names.TryIntern("Test.CloseExtra");
    REQUIRE(extraName);
    const PinDescriptor extraPins[] = {OutputPin(scene.nodes.pinValue, TestFloatType, "Value")};
    NodeTypeDescriptor extra;
    extra.type = extraName.Value();
    extra.staticPins = extraPins;
    REQUIRE(scene.nodes.registry.RegisterNodeType(scene.nodes.domain, extra, ModuleLease()));
    CHECK(scene.History().UndoCount() == 1);

    // 다시 열면 새 세션이다.
    REQUIRE(scene.OpenSession(*hero, HeroGraphId) != nullptr);
    CHECK(scene.graphs->SessionCount() == 2);
    scene.graphs->RemoveListener(counter);
}

} // namespace graph_editing_tests_file

#endif
