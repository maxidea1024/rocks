#include "../../../Runtime/NodeGraph/Tests/NodeGraphMutatorTestSupport.h"

#include <GraphView/GraphMutatorModel.h>
#include <GraphView/GraphViewStates.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphClone.h>
#include <TestSupport/Test.h>

// 독립 mutator 그래프 화면 모델 시험이다(Docs/Design/NodeGraph 11.4절 NG5a): 명령·거부 사유·undo·
// redo 바이트 왕복·redo 쪽 지우기, bracket 확정 하나·취소 불변·열린 bracket 거부, 통지 원인과 own,
// 콜백 안 변경 Busy, 등록표 재등록이 undo 목록을 비움. 그래프별 보기 상태 표도 본다.

using namespace rocks;

namespace graph_mutator_model_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::CommandIssue;
using editor::CommandStatus;
using editor::GraphEditResult;
using editor::GraphInteractionOwner;
using editor::GraphMutatorModel;
using editor::GraphViewModel;
using editor::GraphViewModelListener;
using editor::GraphViewStates;
using editor::GraphViewTransform;

namespace {

constexpr Guid AddedNode = Id(700);

Text Title() noexcept {
    return Text::FromValue("Edit Graph");
}

// 시험 bracket의 소유 표지다(캔버스가 this를 주는 자리).
const int MutatorTestOwnerTag = 0;

GraphInteractionOwner MutatorTestOwner() noexcept {
    return &MutatorTestOwnerTag;
}

// 모델 통지를 기록한다.
class ModelRecorder final : public GraphViewModelListener {
public:
    struct Entry {
        GraphChangeCause cause = GraphChangeCause::Edit;
        bool own = false;
        bool interactive = false;
    };

    explicit ModelRecorder(Allocator& allocator) noexcept : entries(allocator) {
    }

    void OnModelChanged(const GraphChangeBatch& batch, bool own) noexcept override {
        (void)entries.TryPushBack(Entry{batch.cause, own, batch.interactive});
    }

    void OnModelClosed() noexcept override {
        ++closed;
    }

    Array<Entry> entries;
    uint32 closed = 0;
};

// 통지 콜백 안에서 모델을 바꿔 본다(결과만 남긴다).
class ReentrantProbe final : public GraphViewModelListener {
public:
    ReentrantProbe(Allocator& allocator, GraphViewModel& model,
                   const GraphCommandList& list) noexcept
        : issues(allocator), model_(model), list_(list) {
    }

    void OnModelChanged(const GraphChangeBatch& batch, bool own) noexcept override {
        (void)batch;
        (void)own;
        (void)issues.TryPushBack(model_.Execute(list_, Title()).issue);
        (void)issues.TryPushBack(model_.Undo().issue);
        (void)issues.TryPushBack(model_.BeginInteraction(Title(), MutatorTestOwner()).issue);
    }

    Array<CommandIssue> issues;

private:
    GraphViewModel& model_;
    const GraphCommandList& list_;
};

// 표본 문서 위의 모델 장면이다.
struct Scene {
    Scene() noexcept : sample(env), ids(TestIdSeed, Id(0x6A11)) {
    }

    bool Start() noexcept {
        if (!env.ready || !sample.ok) {
            return false;
        }

        auto made = GraphMutatorModel::TryMake(env.allocator, sample.document, sample.layout,
                                               env.registry, ids);
        if (!made) {
            return false;
        }

        model = made.Value();
        return true;
    }

    Array<uint8> Bytes() noexcept {
        return DocumentBytes(env, sample.document, sample.layout);
    }

    GraphCommandList AddAndConnect(Guid node = AddedNode) noexcept {
        GraphCommandList list(env.allocator);
        (void)list.AddNode(SampleMain, MakeNode(env, node, env.typeAdd),
                           MakeLayout(env, node, 40, 80));
        (void)list.Connect(SampleMain, MakeEdge(SampleParamB, env.pinValue, node, env.pinA));
        return list;
    }

    GraphCommandList MoveTo(Guid node, float x) noexcept {
        GraphCommandList list(env.allocator);
        (void)list.SetLayout(SampleMain, node, MakeLayout(env, node, x, 10));
        return list;
    }

    TestEnv env;
    Sample sample;
    SeededGraphIdSource ids;
    SharedPtr<GraphMutatorModel> model;
};

} // namespace

// 명령 하나가 undo 하나가 되고 undo·redo가 바이트를 되돌린다. undo 뒤 새 명령은 redo 쪽을 지운다.
// 통지는 own이고 원인은 Edit·Undo·Redo다.
TEST(GraphView_MutatorModelExecuteUndoRedo) {
    Scene scene;
    REQUIRE(scene.Start());
    GraphMutatorModel& model = *scene.model;
    ModelRecorder recorder(scene.env.allocator);
    REQUIRE(model.AddListener(recorder));
    auto again = model.AddListener(recorder);
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);

    const Array<uint8> before = scene.Bytes();
    CHECK(!model.CanUndo() && !model.CanRedo() && !model.IsReadOnly());
    REQUIRE(model.Execute(scene.AddAndConnect(), Title()).IsSuccess());
    const Array<uint8> after = scene.Bytes();
    CHECK(!SameBytes(before, after));
    CHECK(model.UndoCount() == 1 && model.CanUndo());

    REQUIRE(model.Undo().IsSuccess());
    CHECK(SameBytes(scene.Bytes(), before));
    CHECK(model.UndoCount() == 0 && model.RedoCount() == 1 && model.CanRedo());
    REQUIRE(model.Redo().IsSuccess());
    CHECK(SameBytes(scene.Bytes(), after));

    // 빈 결과(바꾼 것 없음)는 성공이고 기록하지 않는다(통지는 온다 — revision이 오른다).
    GraphCommandList empty(scene.env.allocator);
    REQUIRE(model.Execute(empty, Title()).IsSuccess());
    CHECK(model.UndoCount() == 1);

    REQUIRE(model.Undo().IsSuccess());
    REQUIRE(model.Execute(scene.MoveTo(SampleAdd, 5), Title()).IsSuccess());
    CHECK(model.UndoCount() == 1 && model.RedoCount() == 0);
    const GraphEditResult noRedo = model.Redo();
    CHECK(noRedo.status == CommandStatus::Rejected && noRedo.issue == CommandIssue::NoHistory);

    REQUIRE(recorder.entries.Size() == 6);
    CHECK(recorder.entries[0].cause == GraphChangeCause::Edit && recorder.entries[0].own);
    CHECK(recorder.entries[1].cause == GraphChangeCause::Undo && recorder.entries[1].own);
    CHECK(recorder.entries[2].cause == GraphChangeCause::Redo && recorder.entries[2].own);
    CHECK(recorder.entries[3].cause == GraphChangeCause::Edit && recorder.entries[3].own);
    model.RemoveListener(recorder);
}

// 명령 검증 실패는 DocumentRule 거부(명령 번호·사유)이고 문서는 그대로다.
TEST(GraphView_MutatorModelRejects) {
    Scene scene;
    REQUIRE(scene.Start());
    GraphMutatorModel& model = *scene.model;
    const Array<uint8> before = scene.Bytes();

    GraphCommandList list(scene.env.allocator);
    REQUIRE(list.Connect(SampleMain,
                         MakeEdge(Id(9999), scene.env.pinValue, SampleAdd, scene.env.pinA)));
    const GraphEditResult rejected = model.Execute(list, Title());
    CHECK(rejected.status == CommandStatus::Rejected);
    CHECK(rejected.issue == CommandIssue::DocumentRule);
    CHECK(rejected.error == ErrorCode::InvalidArgument);
    CHECK(rejected.failure.command == 0);
    CHECK(rejected.failure.reason != GraphCommandReason::None);
    CHECK(SameBytes(scene.Bytes(), before));
    CHECK(model.UndoCount() == 0);

    const GraphEditResult noUndo = model.Undo();
    CHECK(noUndo.status == CommandStatus::Rejected && noUndo.issue == CommandIssue::NoHistory);
    const GraphEditResult noBracket =
        model.UpdateInteraction(MutatorTestOwner(), scene.MoveTo(SampleAdd, 3));
    CHECK(noBracket.issue == CommandIssue::TransactionMismatch);
    CHECK(model.CommitInteraction(MutatorTestOwner()).issue == CommandIssue::TransactionMismatch);
    CHECK(model.CancelInteraction(MutatorTestOwner()).issue == CommandIssue::TransactionMismatch);
}

// bracket: 여러 번 갱신해도 확정은 undo 하나, 취소는 문서를 되돌리고 기록이 없다. 열린 동안 다른
// 명령·undo·두 번째 bracket은 Busy, 남의 소유자는 TransactionMismatch다.
TEST(GraphView_MutatorModelInteraction) {
    Scene scene;
    REQUIRE(scene.Start());
    GraphMutatorModel& model = *scene.model;
    ModelRecorder recorder(scene.env.allocator);
    REQUIRE(model.AddListener(recorder));
    const Array<uint8> before = scene.Bytes();

    REQUIRE(model.BeginInteraction(Title(), MutatorTestOwner()).IsSuccess());
    CHECK(model.InteractionOwner() == MutatorTestOwner() && !model.CanUndo());
    REQUIRE(model.UpdateInteraction(MutatorTestOwner(), scene.MoveTo(SampleAdd, 3)).IsSuccess());
    REQUIRE(model.UpdateInteraction(MutatorTestOwner(), scene.MoveTo(SampleAdd, 9)).IsSuccess());
    CHECK(model.Execute(scene.AddAndConnect(), Title()).issue == CommandIssue::Busy);
    CHECK(model.Undo().issue == CommandIssue::Busy);
    CHECK(model.BeginInteraction(Title(), MutatorTestOwner()).issue == CommandIssue::Busy);
    // 남의 소유자는 TransactionMismatch이고 bracket·문서는 그대로다(GD-V70).
    const int otherOwner = 0;
    const Array<uint8> owned = scene.Bytes();
    CHECK(model.UpdateInteraction(&otherOwner, scene.MoveTo(SampleAdd, 5)).issue ==
          CommandIssue::TransactionMismatch);
    CHECK(model.CommitInteraction(&otherOwner).issue == CommandIssue::TransactionMismatch);
    CHECK(model.CancelInteraction(&otherOwner).issue == CommandIssue::TransactionMismatch);
    CHECK(model.CommitInteraction(nullptr).issue == CommandIssue::TransactionMismatch);
    CHECK(model.InteractionOwner() == MutatorTestOwner() && SameBytes(scene.Bytes(), owned));
    REQUIRE(model.CommitInteraction(MutatorTestOwner()).IsSuccess());
    CHECK(model.InteractionOwner() == nullptr && model.UndoCount() == 1);
    // 소유자 없는 bracket은 열지 않는다.
    const GraphEditResult unowned = model.BeginInteraction(Title(), nullptr);
    CHECK(unowned.status == CommandStatus::Failed && unowned.error == ErrorCode::InvalidArgument);
    CHECK(model.InteractionOwner() == nullptr);
    const Array<uint8> moved = scene.Bytes();
    CHECK(!SameBytes(moved, before));
    for (const ModelRecorder::Entry& entry : recorder.entries) {
        CHECK(entry.own);
    }

    REQUIRE(model.Undo().IsSuccess());
    CHECK(SameBytes(scene.Bytes(), before));
    REQUIRE(model.Redo().IsSuccess());
    CHECK(SameBytes(scene.Bytes(), moved));

    REQUIRE(model.BeginInteraction(Title(), MutatorTestOwner()).IsSuccess());
    REQUIRE(model.UpdateInteraction(MutatorTestOwner(), scene.MoveTo(SampleAdd, 44)).IsSuccess());
    REQUIRE(model.CancelInteraction(MutatorTestOwner()).IsSuccess());
    CHECK(SameBytes(scene.Bytes(), moved));
    CHECK(model.UndoCount() == 1 && model.InteractionOwner() == nullptr);
    model.RemoveListener(recorder);
}

// 통지 콜백 안의 변경 호출은 Busy다(콜백 안 patch가 바깥 patch보다 먼저 쌓이지 않게).
TEST(GraphView_MutatorModelReentrantBusy) {
    Scene scene;
    REQUIRE(scene.Start());
    GraphMutatorModel& model = *scene.model;
    const GraphCommandList inner = scene.MoveTo(SampleAdd, 77);
    ReentrantProbe probe(scene.env.allocator, model, inner);
    REQUIRE(model.AddListener(probe));
    REQUIRE(model.Execute(scene.AddAndConnect(), Title()).IsSuccess());
    REQUIRE(probe.issues.Size() == 3);
    for (const CommandIssue issue : probe.issues) {
        CHECK(issue == CommandIssue::Busy);
    }

    CHECK(model.UndoCount() == 1);
    model.RemoveListener(probe);
}

// 문서 도메인 종류를 다시 등록하면 undo 목록을 비우고(Registry 통지 — own 아님), 다른 도메인
// 등록은 그대로 둔다. 열린 bracket 중 바뀌면 그 확정은 기록하지 않는다.
TEST(GraphView_MutatorModelRegistryChange) {
    Scene scene;
    REQUIRE(scene.Start());
    GraphMutatorModel& model = *scene.model;
    ModelRecorder recorder(scene.env.allocator);
    REQUIRE(model.AddListener(recorder));
    REQUIRE(model.Execute(scene.AddAndConnect(), Title()).IsSuccess());
    REQUIRE(model.UndoCount() == 1);

    auto otherDomain = scene.env.names.TryIntern("Test.OtherDomain");
    auto extraName = scene.env.names.TryIntern("Test.ModelExtra");
    REQUIRE(otherDomain && extraName);
    const PinDescriptor extraPins[] = {OutputPin(scene.env.pinValue, TestFloatType, "Value")};
    NodeTypeDescriptor extra;
    extra.type = extraName.Value();
    extra.staticPins = extraPins;
    // 다른 도메인(그 schema를 잠깐 등록)의 종류 변경은 이 문서에 닿지 않는다.
    TestSchema otherSchema;
    otherSchema.domain = otherDomain.Value();
    auto otherSchemaId = scene.env.registry.RegisterSchema(otherSchema, ModuleLease());
    REQUIRE(otherSchemaId);
    auto otherType = scene.env.registry.RegisterNodeType(otherDomain.Value(), extra, ModuleLease());
    REQUIRE(otherType);
    CHECK(model.UndoCount() == 1);
    REQUIRE(scene.env.registry.UnregisterNodeType(otherType.Value()));
    REQUIRE(scene.env.registry.UnregisterSchema(otherSchemaId.Value()));
    CHECK(model.UndoCount() == 1);

    REQUIRE(scene.env.registry.RegisterNodeType(scene.env.domain, extra, ModuleLease()));
    CHECK(model.UndoCount() == 0 && model.RedoCount() == 0);
    REQUIRE(!recorder.entries.IsEmpty());
    const ModelRecorder::Entry& refresh = recorder.entries[recorder.entries.Size() - 1];
    CHECK(refresh.cause == GraphChangeCause::Registry && !refresh.own);

    // bracket 중 등록표 변경: 확정은 되지만 undo 단계가 없다.
    auto laterName = scene.env.names.TryIntern("Test.ModelLater");
    REQUIRE(laterName);
    NodeTypeDescriptor later = extra;
    later.type = laterName.Value();
    REQUIRE(model.BeginInteraction(Title(), MutatorTestOwner()).IsSuccess());
    REQUIRE(model.UpdateInteraction(MutatorTestOwner(), scene.MoveTo(SampleAdd, 12)).IsSuccess());
    REQUIRE(scene.env.registry.RegisterNodeType(scene.env.domain, later, ModuleLease()));
    REQUIRE(model.CommitInteraction(MutatorTestOwner()).IsSuccess());
    CHECK(model.UndoCount() == 0 && model.InteractionOwner() == nullptr);
    // 확정 안에서 미뤄 둔 반영이 나가도 그 묶음은 own이 아니다.
    const ModelRecorder::Entry& deferred = recorder.entries[recorder.entries.Size() - 1];
    CHECK(deferred.cause == GraphChangeCause::Registry && !deferred.own);
    model.RemoveListener(recorder);
}

// 모델 호출의 통지 콜백 안에서 등록표가 바뀌면 그 호출이 끝난 뒤 undo 목록을 비운다(그 호출의
// patch도 기록하지 않고, undo·redo 수가 어긋나지 않는다).
TEST(GraphView_MutatorModelRegistryInsideOwnCall) {
    Scene scene;
    REQUIRE(scene.Start());
    GraphMutatorModel& model = *scene.model;
    auto extraName = scene.env.names.TryIntern("Test.ModelInside");
    REQUIRE(extraName);
    const PinDescriptor extraPins[] = {OutputPin(scene.env.pinValue, TestFloatType, "Value")};
    NodeTypeDescriptor extra;
    extra.type = extraName.Value();
    extra.staticPins = extraPins;

    // 처음 받은 묶음에서 한 번 등록한다.
    class Registrar final : public GraphViewModelListener {
    public:
        Registrar(Scene& scene, const NodeTypeDescriptor& type) noexcept
            : scene_(scene), type_(type) {
        }

        void OnModelChanged(const GraphChangeBatch& batch, bool own) noexcept override {
            (void)own;
            if (armed && batch.cause != GraphChangeCause::Registry) {
                armed = false;
                auto made =
                    scene_.env.registry.RegisterNodeType(scene_.env.domain, type_, ModuleLease());
                registered = static_cast<bool>(made);
                if (registered) {
                    id = made.Value();
                }
            }
        }

        bool armed = false;
        bool registered = false;
        NodeTypeRegistrationId id{};

    private:
        Scene& scene_;
        const NodeTypeDescriptor& type_;
    };

    REQUIRE(model.Execute(scene.AddAndConnect(), Title()).IsSuccess());
    REQUIRE(model.Execute(scene.MoveTo(SampleAdd, 5), Title()).IsSuccess());
    REQUIRE(model.UndoCount() == 2);
    Registrar registrar(scene, extra);
    ModelRecorder recorder(scene.env.allocator);
    REQUIRE(model.AddListener(registrar));
    REQUIRE(model.AddListener(recorder));

    registrar.armed = true;
    REQUIRE(model.Undo().IsSuccess());
    CHECK(registrar.registered);
    CHECK(model.UndoCount() == 0 && model.RedoCount() == 0);
    REQUIRE(!recorder.entries.IsEmpty());
    CHECK(recorder.entries[0].cause == GraphChangeCause::Undo && recorder.entries[0].own);
    const ModelRecorder::Entry& refresh = recorder.entries[recorder.entries.Size() - 1];
    CHECK(refresh.cause == GraphChangeCause::Registry && !refresh.own);
    CHECK(model.Undo().issue == CommandIssue::NoHistory);

    // 새 명령 중 바뀌면 그 명령도 기록하지 않는다.
    REQUIRE(scene.env.registry.UnregisterNodeType(registrar.id));
    registrar.registered = false;
    registrar.armed = true;
    REQUIRE(model.Execute(scene.MoveTo(SampleAdd, 8), Title()).IsSuccess());
    CHECK(registrar.registered && model.UndoCount() == 0 && !model.IsReadOnly());
    model.RemoveListener(recorder);
    model.RemoveListener(registrar);
}

// 통지 콜백 안에서 마지막 참조를 놓아도 모델은 호출이 끝난 뒤 부서진다.
TEST(GraphView_MutatorModelReleasedInCallback) {
    Scene scene;
    REQUIRE(scene.Start());

    class Releaser final : public GraphViewModelListener {
    public:
        explicit Releaser(SharedPtr<GraphMutatorModel>& model) noexcept : model_(model) {
        }

        void OnModelChanged(const GraphChangeBatch& batch, bool own) noexcept override {
            (void)batch;
            (void)own;
            model_ = SharedPtr<GraphMutatorModel>();
            ++calls;
        }

        uint32 calls = 0;

    private:
        SharedPtr<GraphMutatorModel>& model_;
    };

    Releaser releaser(scene.model);
    REQUIRE(scene.model->AddListener(releaser));
    GraphMutatorModel* raw = scene.model.Get();
    const GraphEditResult done = raw->Execute(scene.AddAndConnect(), Title());
    CHECK(done.IsSuccess());
    CHECK(releaser.calls == 1 && scene.model.Get() == nullptr);
}

// 모델을 bracket이 열린 채 부수면 취소해 문서를 되돌린다.
TEST(GraphView_MutatorModelDestroyCancels) {
    Scene scene;
    REQUIRE(scene.Start());
    const Array<uint8> before = scene.Bytes();
    REQUIRE(scene.model->BeginInteraction(Title(), MutatorTestOwner()).IsSuccess());
    REQUIRE(scene.model->UpdateInteraction(MutatorTestOwner(), scene.MoveTo(SampleAdd, 31))
                .IsSuccess());
    scene.model = SharedPtr<GraphMutatorModel>();
    CHECK(SameBytes(scene.Bytes(), before));
}

// 그래프별 보기 상태: 저장·꺼내기 왕복, 지금 그래프가 사라지면 기록한 부모 → 주 그래프.
TEST(GraphView_ViewStates) {
    TestEnv env;
    REQUIRE(env.ready);
    Sample sample(env);
    REQUIRE(sample.ok);
    GraphViewStates states(env.allocator);
    CHECK(!states.Find(SampleMain));

    GraphViewTransform mainView;
    mainView.viewOffset = {10, 20};
    mainView.zoomLevel = 7;
    GraphViewTransform innerView;
    innerView.viewOffset = {-5, 3};
    innerView.zoomLevel = 15;
    REQUIRE(states.Store(SampleMain, mainView));
    REQUIRE(states.Store(SampleCollapsed, innerView));
    REQUIRE(states.SetParent(SampleCollapsed, SampleMain));
    auto foundMain = states.Find(SampleMain);
    auto foundInner = states.Find(SampleCollapsed);
    REQUIRE(foundMain && foundInner);
    CHECK(*foundMain == mainView && *foundInner == innerView);
    REQUIRE(states.Store(SampleMain, innerView));
    CHECK(*states.Find(SampleMain) == innerView && states.Size() == 2);

    CHECK(states.Resolve(sample.document, SampleCollapsed) == SampleCollapsed);
    // 하위 그래프를 지운 문서: 부모(주 그래프)로 돌아간다.
    GraphDocument removed(env.allocator);
    REQUIRE(CloneGraphDocument(sample.document, removed));
    for (usize index = 0; index < removed.graphs.Size(); ++index) {
        if (removed.graphs[index].id == SampleCollapsed) {
            REQUIRE(removed.graphs.TryRemoveAt(index, 1));
            break;
        }
    }

    CHECK(states.Resolve(removed, SampleCollapsed) == SampleMain);
    // 기록 없는 그래프는 주 그래프다.
    CHECK(states.Resolve(removed, Id(4242)) == SampleMain);

    // 부모가 주 그래프가 아닌 2단 중첩: 사라진 C·B를 건너 남은 A(하위 그래프)로 간다.
    GraphViewStates nested(env.allocator);
    constexpr Guid MiddleGraph = Id(5001);
    constexpr Guid LeafGraph = Id(5002);
    REQUIRE(nested.SetParent(LeafGraph, MiddleGraph));
    REQUIRE(nested.SetParent(MiddleGraph, SampleCollapsed));
    CHECK(nested.Resolve(sample.document, LeafGraph) == SampleCollapsed);
    CHECK(nested.Resolve(removed, LeafGraph) == SampleMain);

    states.Remove(SampleCollapsed);
    CHECK(!states.Find(SampleCollapsed) && states.Size() == 1);
    states.Clear();
    CHECK(states.Size() == 0);
}

} // namespace graph_mutator_model_tests_file
