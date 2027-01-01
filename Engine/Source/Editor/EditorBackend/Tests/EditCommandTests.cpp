#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/ReversalPlan.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <Platform/Memory.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CommandExtraFixture.generated.h>
#include <WorldTestFixtures/CommandFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 편집 명령 시험이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.5·18.6·18.9절 ST4d3):
// SetProperty·Undo·Redo·Select·Transaction 명령, 검증 순서(문서·상태 → 대상 → 필드·값 → 문서 규칙 →
// revision)의 이유마다 음성 시험(거부 뒤 값·기록 수·revision이 그대로), Conflict의 지금 값, 범위
// 자르기(사용자)와 그대로 쓰기(스크립트), setter 있는 ReadOnly 필드 편집.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace edit_command_tests_file {

using editor::AnyRevision;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandOrigin;
using editor::CommandResult;
using editor::CommandStatus;
using editor::DocumentId;
using editor::EditCommands;
using editor::EditDocument;
using editor::EditDocuments;
using editor::RegistryEditing;
using editor::SelectionMode;
using editor::TransactionEvent;
using editor::TransactionHistory;
using editor::TransactionListener;
using editor::TransactionScope;
using editor::WorldCommands;
using editor::WorldDocument;
using world_fixture::CommandProbeComponent;
using world_fixture::CommandProbeExtraComponent;
using world_fixture::CommandProbeSettings;
using world_fixture::NativePayloadComponent;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
// float quiet NaN의 bit 모양이다.
constexpr uint32 QuietNaNBits = 0x7fc00000u;

class CommandActor final : public Actor {
    ROCKS_NATIVE_TYPE(CommandActor, Actor, 0x3b81c5e2f04d9a67ull, 0x92e46d0a5c1f7b38ull)

public:
    explicit CommandActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 구조 진입 hook 안 선택 시험의 탐침이다(HookSelectComponent::OnRegister가 commands로 Select를
// 부른다).
struct HookSelectProbe {
    EditCommands* commands = nullptr;
    CommandHeader header{};
    ObjectHandle target{};
    CommandResult result{};
    uint32 calls = 0;
};

// 시험 하나 동안만 건다(null이면 hook은 아무것도 않는다).
HookSelectProbe* activeHookProbe = nullptr;

// OnRegister(구조 진입 hook — 편집 World도 부른다)에서 Select를 부르는 Component다(18.9절 선택
// Busy — 구조 진입 hook 안).
class HookSelectComponent final : public Component {
    ROCKS_NATIVE_TYPE(HookSelectComponent, Component, 0x6c2e91b04f7a3d58ull, 0xa41d07e3c95b6f12ull)

public:
    explicit HookSelectComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    Result<void> OnRegister() noexcept override {
        if (HookSelectProbe* probe = activeHookProbe) {
            const ObjectHandle targets[] = {probe->target};
            probe->result =
                probe->commands->Select(probe->header, {SelectionMode::Replace, targets});
            ++probe->calls;
        }

        return Result<void>::Success();
    }
};

// 문서 규칙 시험 문서다(World 하나 — 모든 편집을 InvalidArgument로 거부).
class RuleDocument final : public EditDocument {
public:
    RuleDocument(Allocator& allocator, World& world) noexcept
        : EditDocument(allocator, editing_), world_(world),
          editing_(allocator, world.Objects(), world.Access()) {
    }

    ~RuleDocument() override {
        Stop();
    }

    Result<void> Start() noexcept override {
        if (!editing_.IsStarted()) {
            if (auto started = editing_.Start(); !started) {
                return started;
            }
        }

        return EditDocument::Start();
    }

    bool Contains(ObjectHandle object) const noexcept override {
        auto state = world_.Objects().InspectLifecycle(world_.Access(), object);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    EditScope TargetScope(ObjectHandle object) const noexcept override {
        (void)object;
        return EditScope::Instance;
    }

    Result<void> CheckEdit(Span<const ObjectHandle> targets, PropertyPath path,
                           const FieldValue& value) const noexcept override {
        (void)targets;
        (void)path;
        (void)value;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

private:
    World& world_;
    RegistryEditing editing_;
};

// 편집 World 하나와 그 문서·문서 표·명령이다(소멸: 명령 → 표 해제 → 문서 → World → 등록).
struct Fixture {
    explicit Fixture(StringView name = "EditCommands", uint32 context = 1,
                     bool ruleDocument = false) noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), worldCommands(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<CommandActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        auto hookToken = RegisterNativeClass<HookSelectComponent>(types);
        registered = registered && hookToken.IsOk();
        if (hookToken) {
            hookActorToken = hookToken.Value();
            hasHookToken = true;
        }

        WorldDesc desc;
        desc.name = name;
        desc.context = {0x434d4443ull, context};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        if (ruleDocument) {
            auto made = UniquePtr<RuleDocument>::TryMake(allocator, allocator, *world);
            if (made) {
                document = Move(made.Value());
            }
        } else {
            auto made = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
            if (made) {
                document = Move(made.Value());
            }
        }
    }

    ~Fixture() {
        if (document) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        if (hasHookToken) {
            CHECK(types.Unregister(hookActorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk()) {
            return false;
        }

        auto id = documents.Register(*document);
        return id.IsOk();
    }

    TransactionHistory& History() noexcept {
        return document->History();
    }

    CommandHeader Header(uint64 revision = AnyRevision) noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document->Id();
        header.expectedRevision = revision;
        return header;
    }

    // probe component 하나를 단 Actor를 만든다.
    ObjectHandle MakeProbe() noexcept {
        auto actor = world->SpawnActor<CommandActor>();
        if (!actor) {
            return {};
        }

        lastActor = actor.Value();
        auto added = world->AddComponent<CommandProbeComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    // 파생 probe component(CommandProbeExtraComponent) 하나를 단 Actor를 만든다.
    ObjectHandle MakeExtraProbe() noexcept {
        auto actor = world->SpawnActor<CommandActor>();
        if (!actor) {
            return {};
        }

        lastActor = actor.Value();
        auto added = world->AddComponent<CommandProbeExtraComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    bool Path(ObjectHandle target, StringView text, PropertyPathBuffer& out) noexcept {
        return ParsePropertyPath(world->Objects(), world->Access(), target, text, out).IsOk();
    }

    template <class Body>
    void WithProbe(ObjectHandle probe, Body&& body) noexcept {
        (void)world->With<CommandProbeComponent>(probe, [&](CommandProbeComponent& value) noexcept {
            body(value);
            return Result<void>::Success();
        });
    }

    int32 Count(ObjectHandle probe) noexcept {
        int32 value = -1;
        WithProbe(probe,
                  [&](CommandProbeComponent& component) noexcept { value = component.count; });
        return value;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    TypeRegistrationToken hookActorToken;
    bool hasHookToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<EditDocument> document;
    EditDocuments documents;
    EditCommands commands;
    WorldCommands worldCommands;
    uint64 requests = 0;
    // MakeProbe가 마지막으로 만든 Actor다.
    ObjectHandle lastActor{};
};

FieldValue Int32Value(Allocator& allocator, int32 value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Int32;
    field.signedInteger = value;
    return field;
}

FieldValue FloatValue(Allocator& allocator, float value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Float32;
    field.float32 = value;
    return field;
}

FieldValue BoolValue(Allocator& allocator, bool value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Bool;
    field.boolean = value;
    return field;
}

bool RejectedWith(const CommandResult& result, CommandIssue issue,
                  uint32 target = NoTargetIndex) noexcept {
    return result.status == CommandStatus::Rejected && result.issue == issue &&
           result.targetIndex == target;
}

// 편집 Before 안(열린 편집)에서 명령을 불러 본다(명령 진입 Busy — 18.6절 2단계).
class BeforeEditCommander final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        (void)batch;
        if (fixture == nullptr) {
            return;
        }

        Fixture& target = *fixture;
        fixture = nullptr;
        const ObjectHandle pick[] = {probe};
        selected = target.commands.Select(target.Header(), {SelectionMode::Replace, pick});
        set = target.commands.SetProperty(target.Header(), pick, path,
                                          Int32Value(target.allocator, 6));
        opened = target.History().Depth();
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    Fixture* fixture = nullptr;
    ObjectHandle probe{};
    PropertyPath path{};
    CommandResult selected{};
    CommandResult set{};
    uint32 opened = 0;
};

// 끌기 갱신의 After 안에서 같은 끌기의 Commit·Cancel을 불러 본다(재진입 Busy — ST4d4 리뷰 필수 1).
class AfterEditDragCaller final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        (void)batch;
        if (fixture == nullptr) {
            return;
        }

        Fixture& target = *fixture;
        fixture = nullptr;
        committed = target.commands.CommitInteractive(drag, FloatValue(target.allocator, 9.0f));
        canceled = target.commands.CancelInteractive(drag);
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    Fixture* fixture = nullptr;
    CommandHeader drag{};
    CommandResult committed{};
    CommandResult canceled{};
};

// armed일 때 받은 첫 편집 통지에서 한 번, 명령 표의 다른 끌기를 끝내거나(cancelDrag) 다른 문서의
// 끌기를 취소해 본다(ST4e2b1 리뷰 권장 1·2).
class DragCrossCaller final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        (void)batch;
        Fire();
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        (void)batch;
        Fire();
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        (void)batch;
        Fire();
    }

    EditCommands* commands = nullptr;
    bool armed = false;
    bool cancelDrag = false;
    CommandHeader drag{};
    DocumentId document{};
    CommandResult dragResult{};
    ErrorCode documentError = ErrorCode::None;

private:
    void Fire() noexcept {
        if (!armed || commands == nullptr) {
            return;
        }

        armed = false;
        if (cancelDrag) {
            dragResult = commands->CancelInteractive(drag);
            return;
        }

        auto canceled = commands->CancelDocumentDrags(document);
        documentError = canceled ? ErrorCode::None : canceled.Error();
    }
};

// 받은 Transaction 통지 수를 센다(바뀌지 않는 Select의 무통지 — ST4e2b2).
class TransactionCounter final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        (void)event;
        ++events;
    }

    usize events = 0;
};

// 다른 스레드에서 부르는 명령과 그 결과다(WrongThread — ST4e2b2).
struct ForeignCall {
    Fixture* fixture = nullptr;
    ObjectHandle probe{};
    PropertyPath path{};
    CommandResult set{};
    CommandResult selected{};
    CommandResult undone{};
    CommandResult dragged{};
};

void CallFromWorker(void* raw) noexcept {
    auto& call = *static_cast<ForeignCall*>(raw);
    Fixture& fixture = *call.fixture;
    const ObjectHandle targets[] = {call.probe};
    call.set = fixture.commands.SetProperty(fixture.Header(), targets, call.path,
                                            Int32Value(fixture.allocator, 9));
    call.selected = fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, targets});
    call.undone = fixture.commands.Undo(fixture.Header());
    call.dragged = fixture.commands.BeginInteractive(fixture.Header(), targets, call.path);
}

ObjectHandle ParentOf(Fixture& fixture, ObjectHandle scene) noexcept {
    auto parent = fixture.world->With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

bool SelectionIs(Fixture& fixture, std::initializer_list<ObjectHandle> expected) noexcept {
    const Span<const ObjectHandle> elements = fixture.document->Selection().Elements();
    if (elements.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const ObjectHandle handle : expected) {
        if (elements[index++] != handle) {
            return false;
        }
    }

    return true;
}

bool IsAlive(Fixture& fixture, ObjectHandle object) noexcept {
    auto state = fixture.world->Objects().InspectLifecycle(fixture.world->Access(), object);
    return state && state.Value() == ObjectLifecycle::Alive;
}

float Intensity(Fixture& fixture, ObjectHandle probe) noexcept {
    float value = -1.0f;
    fixture.WithProbe(
        probe, [&](CommandProbeComponent& component) noexcept { value = component.intensity; });
    return value;
}

} // namespace

// SetProperty는 자기 범위로 undo 하나를 남기고 revision을 올린다. Undo·Redo 명령이 되돌린다. 같은
// 값이면 기록이 없다. 결과는 요청 번호를 돌려준다.
TEST(EditCommand_SetPropertyUndoRedo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(probe, "count", path));
    const ObjectHandle targets[] = {probe};
    const FieldValue five = Int32Value(fixture.allocator, 5);
    const uint64 start = fixture.document->Revision();
    const CommandHeader header = fixture.Header(start);
    auto set = fixture.commands.SetProperty(header, targets, path.View(), five);
    CHECK(set.IsSuccess());
    CHECK(set.requestId == header.requestId);
    CHECK(set.outcome.written == 1);
    CHECK(set.revision > start && set.revision == fixture.document->Revision());
    CHECK(fixture.Count(probe) == 5);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Property"));

    // 같은 값은 기록이 없다.
    auto same = fixture.commands.SetProperty(fixture.Header(), targets, path.View(), five);
    CHECK(same.IsSuccess() && same.outcome.unchanged == 1);
    CHECK(fixture.History().UndoCount() == 1);

    auto undone = fixture.commands.Undo(fixture.Header(fixture.document->Revision()));
    CHECK(undone.IsSuccess());
    CHECK(fixture.Count(probe) == 0);
    auto redone = fixture.commands.Redo(fixture.Header());
    CHECK(redone.IsSuccess());
    CHECK(fixture.Count(probe) == 5);

    // 되돌릴 것이 없으면 적용 전 거부(NoHistory)다.
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    auto nothing = fixture.commands.Undo(fixture.Header());
    CHECK(RejectedWith(nothing, CommandIssue::NoHistory));
    CHECK(nothing.error == ErrorCode::NotFound);
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(RejectedWith(fixture.commands.Redo(fixture.Header()), CommandIssue::NoHistory));

    // 제목을 주면 그 제목이다(Inspector "Edit {Name}" — 29장 STD110).
    const FieldValue six = Int32Value(fixture.allocator, 6);
    auto titled = fixture.commands.SetProperty(fixture.Header(), targets, path.View(), six, nullptr,
                                               "Edit Count");
    CHECK(titled.IsSuccess() && fixture.Count(probe) == 6);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Count"));
}

// 뒤의 거래를 남기고 고른 거래만 되돌린다(RocksStrata 15.16절).
TEST(EditCommand_ReverseKeepsLaterEdits) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe();
    const ObjectHandle second = fixture.MakeProbe();
    REQUIRE(!first.IsNull() && !second.IsNull());
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(first, "count", path));
    const ObjectHandle both[] = {first, second};
    const FieldValue five = Int32Value(fixture.allocator, 5);
    const auto chosen = fixture.commands.BeginTransaction(fixture.Header(), "Chosen");
    REQUIRE(chosen.IsSuccess() && chosen.transactionId != 0);
    CommandHeader inside = fixture.Header();
    inside.transactionId = chosen.transactionId;
    REQUIRE(fixture.commands.SetProperty(inside, both, path.View(), five).IsSuccess());
    REQUIRE(fixture.commands.EndTransaction(inside).IsSuccess());
    const ObjectHandle one[] = {second};
    const FieldValue six = Int32Value(fixture.allocator, 6);
    REQUIRE(fixture.commands.SetProperty(fixture.Header(), one, path.View(), six).IsSuccess());

    // 본 뒤에 바뀐 문서면 하지 않는다.
    const uint64 ids[] = {chosen.transactionId};
    const uint64 seen = fixture.document->Revision();
    rocks::editor::ReversalOutcome outcome;
    const auto stale =
        fixture.commands.Reverse(fixture.Header(seen - 1), ids, {}, "Undo Chosen", &outcome);
    CHECK(!stale.IsSuccess() && outcome.transaction == 0);
    CHECK(fixture.document->Revision() == seen && fixture.Count(first) == 5);

    const auto reversed =
        fixture.commands.Reverse(fixture.Header(seen), ids, {}, "Undo Chosen", &outcome);
    CHECK(reversed.IsSuccess());
    CHECK(reversed.transactionId != 0 && reversed.transactionId == outcome.transaction);
    CHECK(outcome.reversed == 1 && outcome.kept == 1);
    CHECK(reversed.revision == fixture.document->Revision() && reversed.revision > seen);
    CHECK(fixture.Count(first) == 0 && fixture.Count(second) == 6);
    CHECK(fixture.History().NextUndoTitle() == StringView("Undo Chosen"));

    // 되돌릴 것이 남지 않았으면 기록을 더하지 않는다.
    const usize undos = fixture.History().UndoCount();
    const auto again = fixture.commands.Reverse(fixture.Header(), ids, {}, "Undo Chosen", &outcome);
    CHECK(again.IsSuccess() && again.transactionId == 0);
    CHECK(fixture.History().UndoCount() == undos);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Count(first) == 5 && fixture.Count(second) == 6);
}

// 기대 revision이 다르면 아무것도 바꾸지 않고 지금 revision과 대상별 지금 값을 돌려준다.
// AnyRevision이면 검사하지 않는다. 검증 거부가 Conflict보다 먼저다. Undo도 revision을 검사한다.
TEST(EditCommand_ConflictReturnsCurrentValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe();
    const ObjectHandle second = fixture.MakeProbe();
    REQUIRE(!first.IsNull() && !second.IsNull());
    fixture.WithProbe(second, [](CommandProbeComponent& value) noexcept { value.count = 7; });
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(first, "count", path));
    const ObjectHandle targets[] = {first, second};
    const FieldValue three = Int32Value(fixture.allocator, 3);
    const uint64 stale = fixture.document->Revision();
    REQUIRE(
        fixture.commands.SetProperty(fixture.Header(), targets, path.View(), three).IsSuccess());
    const uint64 now = fixture.document->Revision();
    REQUIRE(now != stale);

    Array<FieldValue> current(fixture.allocator);
    const FieldValue nine = Int32Value(fixture.allocator, 9);
    auto conflict =
        fixture.commands.SetProperty(fixture.Header(stale), targets, path.View(), nine, &current);
    CHECK(conflict.status == CommandStatus::Conflict);
    CHECK(conflict.revision == now);
    REQUIRE(current.Size() == 2);
    CHECK(current[0].kind == ValueKind::Int32 && current[0].signedInteger == 3);
    CHECK(current[1].signedInteger == 3);
    CHECK(fixture.Count(first) == 3);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.document->Revision() == now);

    // 검증 거부가 먼저다.
    PropertyPathBuffer hidden;
    REQUIRE(fixture.Path(first, "hidden", hidden));
    auto rejected =
        fixture.commands.SetProperty(fixture.Header(stale), targets, hidden.View(), nine, &current);
    CHECK(RejectedWith(rejected, CommandIssue::NotEditable, 0));

    auto undo = fixture.commands.Undo(fixture.Header(stale));
    CHECK(undo.status == CommandStatus::Conflict);
    CHECK(fixture.Count(first) == 3);
    CHECK(fixture.commands.Undo(fixture.Header(now)).IsSuccess());
}

// 문서·상태 거부: 문서 없음, 읽기 전용, 원격 거부, Transaction 번호, 원격이 남의 Transaction에
// 섞임, 끌기 중 다른 명령·End(Busy). 거부 뒤 값·기록 수·revision이 그대로다.
TEST(EditCommand_DocumentAndStateRejections) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(probe, "count", path));
    const ObjectHandle targets[] = {probe};
    const FieldValue one = Int32Value(fixture.allocator, 1);
    const uint64 revision = fixture.document->Revision();
    auto unchanged = [&]() noexcept {
        return fixture.Count(probe) == 0 && fixture.History().UndoCount() == 0 &&
               fixture.document->Revision() == revision;
    };

    CommandHeader unknown = fixture.Header();
    unknown.document = DocumentId{999};
    CHECK(RejectedWith(fixture.commands.SetProperty(unknown, targets, path.View(), one),
                       CommandIssue::UnknownDocument));

    fixture.document->SetReadOnly(true);
    CHECK(RejectedWith(fixture.commands.SetProperty(fixture.Header(), targets, path.View(), one),
                       CommandIssue::ReadOnly));
    fixture.document->SetReadOnly(false);

    CommandHeader remote = fixture.Header();
    remote.origin = CommandOrigin::Remote;
    CHECK(RejectedWith(fixture.commands.SetProperty(remote, targets, path.View(), one),
                       CommandIssue::NotPermitted));
    fixture.document->SetAcceptsRemote(true);

    CommandHeader wrongId = fixture.Header();
    wrongId.transactionId = 12345;
    CHECK(RejectedWith(fixture.commands.SetProperty(wrongId, targets, path.View(), one),
                       CommandIssue::TransactionMismatch));
    {
        TransactionScope other(fixture.History(), "Other");
        CHECK(RejectedWith(fixture.commands.SetProperty(remote, targets, path.View(), one),
                           CommandIssue::TransactionMismatch));
    }

    CHECK(unchanged());

    // 끌기 중이면 다른 명령과 End가 Busy다.
    const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
    auto drag = InteractiveEdit::Begin(fixture.world->Objects(), fixture.world->Access(),
                                       EditRequest{targets, items, EditOrigin::User});
    REQUIRE(drag);
    auto begun = fixture.commands.BeginTransaction(fixture.Header(), "Batch");
    CHECK(RejectedWith(begun, CommandIssue::Busy));
    CHECK(RejectedWith(fixture.commands.SetProperty(fixture.Header(), targets, path.View(), one),
                       CommandIssue::Busy));
    {
        TransactionScope scope(fixture.History(), "Drag");
        CommandHeader end = fixture.Header();
        end.transactionId = scope.Id();
        CHECK(RejectedWith(fixture.commands.EndTransaction(end), CommandIssue::Busy));
        REQUIRE(drag.Value().Cancel());
    }

    CHECK(fixture.Count(probe) == 0);
}

// 대상 거부: 대상 없음, 세대가 다른(지운) 대상, 다른 문서(World)의 객체.
TEST(EditCommand_TargetRejections) {
    Fixture fixture;
    Fixture other("OtherCommands", 2);
    REQUIRE(fixture.Start());
    REQUIRE(other.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    const ObjectHandle gone = fixture.MakeProbe();
    const ObjectHandle foreign = other.MakeProbe();
    REQUIRE(!probe.IsNull() && !gone.IsNull() && !foreign.IsNull());
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(probe, "count", path));
    const FieldValue one = Int32Value(fixture.allocator, 1);
    CHECK(RejectedWith(fixture.commands.SetProperty(fixture.Header(), {}, path.View(), one),
                       CommandIssue::NoTargets));

    REQUIRE(fixture.world->DestroyComponent(gone));
    REQUIRE(fixture.world->Settle());
    const ObjectHandle stale[] = {probe, gone};
    CHECK(RejectedWith(fixture.commands.SetProperty(fixture.Header(), stale, path.View(), one),
                       CommandIssue::StaleTarget, 1));

    const ObjectHandle mixed[] = {foreign};
    CHECK(RejectedWith(fixture.commands.SetProperty(fixture.Header(), mixed, path.View(), one),
                       CommandIssue::NotInDocument, 0));
    CHECK(fixture.Count(probe) == 0);
    CHECK(fixture.History().UndoCount() == 0);
}

// 필드·값 거부: 모르는 경로, 노출 없음, DisplayOnly, setter 없는 ReadOnly, canEdit 거부, 하위
// struct 멤버 노출, 편집 위치, EnableIf False, 형식. 양성: EnableIf Indeterminate, struct 멤버
// Edit, 배치 인스턴스 전용 필드, setter 있는 ReadOnly 필드(absoluteLocation).
TEST(EditCommand_FieldRejections) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    const ObjectHandle owner = fixture.lastActor;
    const ObjectHandle peer = fixture.MakeProbe();
    REQUIRE(!probe.IsNull() && !peer.IsNull());
    const ObjectHandle targets[] = {probe};
    const FieldValue one = Int32Value(fixture.allocator, 1);
    auto set = [&](StringView text, Span<const ObjectHandle> objects,
                   const FieldValue& value) noexcept {
        PropertyPathBuffer path;
        if (!fixture.Path(objects[0], text, path)) {
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            return failed;
        }

        return fixture.commands.SetProperty(fixture.Header(), objects, path.View(), value);
    };

    // 모르는 경로 — 다른 타입의 경로를 probe에 준다.
    auto scene = fixture.world->AddComponent<SceneComponent>(owner);
    REQUIRE(scene);
    PropertyPathBuffer foreignPath;
    REQUIRE(fixture.Path(scene.Value(), "absoluteLocation", foreignPath));
    CHECK(RejectedWith(fixture.commands.SetProperty(fixture.Header(), targets, foreignPath.View(),
                                                    BoolValue(fixture.allocator, true)),
                       CommandIssue::UnknownField, 0));

    CHECK(RejectedWith(set("hidden", targets, one), CommandIssue::NotEditable, 0));
    CHECK(RejectedWith(set("shownOnly", targets, one), CommandIssue::NotEditable, 0));
    CHECK(RejectedWith(set("fixed", targets, one), CommandIssue::NotEditable, 0));
    CHECK(RejectedWith(set("settings.hidden", targets, one), CommandIssue::NotEditable, 0));
    CHECK(set("settings.shown", targets, one).IsSuccess());

    fixture.WithProbe(peer, [](CommandProbeComponent& value) noexcept { value.locked = true; });
    const ObjectHandle both[] = {probe, peer};
    CHECK(RejectedWith(set("count", both, one), CommandIssue::NotEditable, 1));
    fixture.WithProbe(peer, [](CommandProbeComponent& value) noexcept { value.locked = false; });

    CHECK(RejectedWith(set("archetypeOnly", targets, one), CommandIssue::WrongScope, 0));
    CHECK(set("instanceOnly", targets, one).IsSuccess());

    CHECK(RejectedWith(set("limit", targets, one), CommandIssue::Disabled));
    fixture.WithProbe(peer, [](CommandProbeComponent& value) noexcept { value.useLimit = true; });
    CHECK(set("limit", both, one).IsSuccess());

    CHECK(RejectedWith(set("count", targets, BoolValue(fixture.allocator, true)),
                       CommandIssue::TypeMismatch, 0));

    // setter 있는 ReadOnly 필드는 편집할 수 있다.
    const ObjectHandle sceneTargets[] = {scene.Value()};
    CHECK(fixture.commands
              .SetProperty(fixture.Header(), sceneTargets, foreignPath.View(),
                           BoolValue(fixture.allocator, true))
              .IsSuccess());
}

// 범위: 사용자 출처는 편집 범위로 자르고 알린다, NaN은 InvalidValue, 스크립트 출처는 그대로 쓴다.
// 문서 규칙 거부는 DocumentRule(오류 코드를 싣는다).
TEST(EditCommand_RangeAndDocumentRule) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(probe, "intensity", path));
    const ObjectHandle targets[] = {probe};
    auto intensity = [&]() noexcept {
        float value = -1.0f;
        fixture.WithProbe(
            probe, [&](CommandProbeComponent& component) noexcept { value = component.intensity; });
        return value;
    };

    auto user = fixture.commands.SetProperty(fixture.Header(), targets, path.View(),
                                             FloatValue(fixture.allocator, 500.0f));
    CHECK(user.IsSuccess() && user.clamped);
    CHECK(intensity() == 100.0f);

    auto nan = fixture.commands.SetProperty(
        fixture.Header(), targets, path.View(),
        FloatValue(fixture.allocator, platform::BitCast<float>(QuietNaNBits)));
    CHECK(RejectedWith(nan, CommandIssue::InvalidValue));
    CHECK(intensity() == 100.0f);

    CommandHeader script = fixture.Header();
    script.origin = CommandOrigin::Script;
    auto raw = fixture.commands.SetProperty(script, targets, path.View(),
                                            FloatValue(fixture.allocator, 500.0f));
    CHECK(raw.IsSuccess() && !raw.clamped);
    CHECK(intensity() == 500.0f);

    Fixture ruled("RuleCommands", 3, true);
    REQUIRE(ruled.Start());
    const ObjectHandle ruledProbe = ruled.MakeProbe();
    REQUIRE(!ruledProbe.IsNull());
    PropertyPathBuffer count;
    REQUIRE(ruled.Path(ruledProbe, "count", count));
    const ObjectHandle ruledTargets[] = {ruledProbe};
    auto rule = ruled.commands.SetProperty(ruled.Header(), ruledTargets, count.View(),
                                           Int32Value(ruled.allocator, 4));
    CHECK(RejectedWith(rule, CommandIssue::DocumentRule));
    CHECK(rule.error == ErrorCode::InvalidArgument);
    CHECK(ruled.Count(ruledProbe) == 0);
}

// Begin → SetProperty 둘 → End가 undo 하나다. Cancel은 묶음 전체를 되돌린다. 다른 쪽이 연
// Transaction 안의 범위는 취소할 수 없다.
TEST(EditCommand_TransactionGrouping) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    PropertyPathBuffer count;
    PropertyPathBuffer limit;
    REQUIRE(fixture.Path(probe, "count", count));
    REQUIRE(fixture.Path(probe, "instanceOnly", limit));
    const ObjectHandle targets[] = {probe};
    TransactionHistory& history = fixture.History();

    auto begun = fixture.commands.BeginTransaction(fixture.Header(), "Batch");
    REQUIRE(begun.IsSuccess());
    CommandHeader inside = fixture.Header();
    inside.transactionId = begun.transactionId;
    REQUIRE(fixture.commands
                .SetProperty(inside, targets, count.View(), Int32Value(fixture.allocator, 2))
                .IsSuccess());
    inside.requestId = ++fixture.requests;
    REQUIRE(fixture.commands
                .SetProperty(inside, targets, limit.View(), Int32Value(fixture.allocator, 3))
                .IsSuccess());
    CHECK(history.IsOpen());
    REQUIRE(fixture.commands.EndTransaction(inside).IsSuccess());
    CHECK(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.Count(probe) == 0);
    REQUIRE(history.Redo());
    CHECK(fixture.Count(probe) == 2);

    // Cancel.
    auto second = fixture.commands.BeginTransaction(fixture.Header(), "Discard");
    REQUIRE(second.IsSuccess());
    CommandHeader discard = fixture.Header();
    discard.transactionId = second.transactionId;
    REQUIRE(fixture.commands
                .SetProperty(discard, targets, count.View(), Int32Value(fixture.allocator, 8))
                .IsSuccess());
    REQUIRE(fixture.commands.CancelTransaction(discard).IsSuccess());
    CHECK(fixture.Count(probe) == 2);
    CHECK(history.UndoCount() == 1);

    // 다른 쪽이 연 Transaction 안.
    {
        TransactionScope outer(history, "Outer");
        CommandHeader nested = fixture.Header();
        nested.transactionId = outer.Id();
        auto inner = fixture.commands.BeginTransaction(nested, "Inner");
        REQUIRE(inner.IsSuccess());
        CHECK(inner.transactionId == outer.Id());
        CHECK(RejectedWith(fixture.commands.CancelTransaction(nested),
                           CommandIssue::TransactionMismatch));
        REQUIRE(fixture.commands.EndTransaction(nested).IsSuccess());
        CHECK(history.IsOpen());

        // 여러 명령의 범위도 실패하면 자기 것만 닫고 실패를 돌려준다. 취소는 바깥의 몫이다.
        inner = fixture.commands.BeginTransaction(nested, "Inner");
        REQUIRE(inner.IsSuccess());
        CommandResult failed;
        failed.status = CommandStatus::Failed;
        failed.error = ErrorCode::OutOfMemory;
        const CommandResult finished = FinishCommandScope(
            fixture.commands, nested.document, inner.transactionId, failed, "test a nested scope");
        CHECK(finished.status == CommandStatus::Failed && finished.error == ErrorCode::OutOfMemory);
        CHECK(history.IsOpen() && history.Depth() == 1);
    }
}

// Select는 revision을 올리지 않고 undo 하나를 남긴다(같으면 기록 없음). 읽기 전용 문서에서도 된다.
TEST(EditCommand_SelectKeepsRevision) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    fixture.document->SetReadOnly(true);
    const uint64 revision = fixture.document->Revision();
    const ObjectHandle pick[] = {probe};
    auto selected =
        fixture.commands.Select(fixture.Header(revision + 100), {SelectionMode::Replace, pick});
    CHECK(selected.IsSuccess());
    CHECK(selected.selection.added == 1);
    CHECK(fixture.document->Selection().Contains(probe));
    CHECK(fixture.document->Revision() == revision);
    CHECK(fixture.History().UndoCount() == 1);
    // 제목 인자가 비면 "Select"다.
    CHECK(fixture.History().NextUndoTitle() == StringView("Select"));

    auto again = fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, pick});
    CHECK(again.IsSuccess() && again.selection.added == 0);
    CHECK(fixture.History().UndoCount() == 1);

    REQUIRE(fixture.History().Undo());
    CHECK(fixture.document->Selection().Count() == 0);

    // 부르는 쪽이 준 제목으로 기록한다(18.6절 개정 23 — viewport 클릭 "Clicking on Elements").
    auto titled = fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, pick},
                                          "Clicking on Elements");
    CHECK(titled.IsSuccess());
    CHECK(fixture.History().NextUndoTitle() == StringView("Clicking on Elements"));
}

// 명령 진입 Busy: 편집 관찰자 Before 안(열린 편집)의 Select·SetProperty는 범위를 열기 전에
// 거부되고 Transaction이 남지 않는다(ST4d3 리뷰 필수 1). 열린 Transaction 안의 Undo는 Busy다.
// 원격 출처의 End·Cancel은 열린 번호를 줘야 한다.
TEST(EditCommand_EntryAndHistoryRejections) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    PropertyPathBuffer count;
    PropertyPathBuffer limit;
    REQUIRE(fixture.Path(probe, "count", count));
    REQUIRE(fixture.Path(probe, "instanceOnly", limit));
    const ObjectHandle targets[] = {probe};
    TransactionHistory& history = fixture.History();
    auto& document = static_cast<WorldDocument&>(*fixture.document);

    BeforeEditCommander commander;
    commander.fixture = &fixture;
    commander.probe = probe;
    commander.path = limit.View();
    REQUIRE(document.Editing().Observers().Add(commander));
    auto outer = fixture.commands.SetProperty(fixture.Header(), targets, count.View(),
                                              Int32Value(fixture.allocator, 2));
    document.Editing().Observers().Remove(commander);
    CHECK(outer.IsSuccess());
    CHECK(RejectedWith(commander.selected, CommandIssue::Busy));
    CHECK(RejectedWith(commander.set, CommandIssue::Busy));
    CHECK(commander.opened == 1);
    CHECK(!history.IsOpen());
    CHECK(document.Selection().Count() == 0);
    CHECK(history.UndoCount() == 1);
    CHECK(fixture.Count(probe) == 2);

    // 열린 Transaction 안의 Undo·Redo는 Busy다(적용 전 거부).
    auto begun = fixture.commands.BeginTransaction(fixture.Header(), "Batch");
    REQUIRE(begun.IsSuccess());
    CommandHeader inside = fixture.Header();
    inside.transactionId = begun.transactionId;
    auto undo = fixture.commands.Undo(inside);
    CHECK(RejectedWith(undo, CommandIssue::Busy));
    CHECK(undo.error == ErrorCode::Busy);
    CHECK(fixture.Count(probe) == 2);
    REQUIRE(fixture.commands.EndTransaction(inside).IsSuccess());

    // 원격 End·Cancel.
    fixture.document->SetAcceptsRemote(true);
    CommandHeader remote = fixture.Header();
    remote.origin = CommandOrigin::Remote;
    auto remoteBegun = fixture.commands.BeginTransaction(remote, "Remote");
    REQUIRE(remoteBegun.IsSuccess());
    CommandHeader remoteZero = fixture.Header();
    remoteZero.origin = CommandOrigin::Remote;
    CHECK(RejectedWith(fixture.commands.EndTransaction(remoteZero),
                       CommandIssue::TransactionMismatch));
    CommandHeader remoteInside = remoteZero;
    remoteInside.transactionId = remoteBegun.transactionId;
    REQUIRE(fixture.commands
                .SetProperty(remoteInside, targets, count.View(), Int32Value(fixture.allocator, 9))
                .IsSuccess());
    REQUIRE(fixture.commands.CancelTransaction(remoteInside).IsSuccess());
    CHECK(fixture.Count(probe) == 2);
    CHECK(!history.IsOpen());
    CHECK(history.UndoCount() == 1);
}

// 끌기: Update 여러 번 → Commit이 undo 하나다. Update 값은 사용자 출처면 자른다, 거부된 갱신은
// Rejected이고 끌기는 계속된다. 끌기 중 다른 명령(선택 포함)은 Busy, 다른 번호는
// TransactionMismatch다. 끝난 끌기 번호도 TransactionMismatch다.
TEST(EditCommand_InteractiveCommitIsOneUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(probe, "intensity", path));
    const ObjectHandle targets[] = {probe};
    TransactionHistory& history = fixture.History();
    const float initial = Intensity(fixture, probe);
    const uint64 start = fixture.document->Revision();

    // 값 없이 필드를 본다(숨긴 필드는 NotEditable).
    PropertyPathBuffer hidden;
    REQUIRE(fixture.Path(probe, "hidden", hidden));
    CHECK(RejectedWith(fixture.commands.BeginInteractive(fixture.Header(), targets, hidden.View()),
                       CommandIssue::NotEditable, 0));
    CHECK(
        fixture.commands.BeginInteractive(fixture.Header(start + 7), targets, path.View()).status ==
        CommandStatus::Conflict);
    CHECK(!history.IsOpen());

    auto begun = fixture.commands.BeginInteractive(fixture.Header(start), targets, path.View(),
                                                   "Edit Intensity");
    REQUIRE(begun.IsSuccess());
    CHECK(begun.transactionId != 0);
    CHECK(history.IsOpen());
    CommandHeader drag = fixture.Header();
    drag.transactionId = begun.transactionId;

    CHECK(RejectedWith(fixture.commands.SetProperty(fixture.Header(), targets, path.View(),
                                                    FloatValue(fixture.allocator, 2.0f)),
                       CommandIssue::Busy));
    CHECK(RejectedWith(fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, targets}),
                       CommandIssue::Busy));
    CHECK(fixture.document->Selection().Count() == 0);
    CHECK(RejectedWith(fixture.commands.BeginInteractive(fixture.Header(), targets, path.View()),
                       CommandIssue::Busy));
    CommandHeader end = drag;
    CHECK(RejectedWith(fixture.commands.EndTransaction(end), CommandIssue::Busy));
    CommandHeader wrong = drag;
    wrong.transactionId += 1000;
    CHECK(
        RejectedWith(fixture.commands.UpdateInteractive(wrong, FloatValue(fixture.allocator, 3.0f)),
                     CommandIssue::TransactionMismatch));

    auto first = fixture.commands.UpdateInteractive(drag, FloatValue(fixture.allocator, 10.0f));
    CHECK(first.IsSuccess() && !first.clamped);
    CHECK(Intensity(fixture, probe) == 10.0f);
    auto clamped = fixture.commands.UpdateInteractive(drag, FloatValue(fixture.allocator, 500.0f));
    CHECK(clamped.IsSuccess() && clamped.clamped);
    CHECK(Intensity(fixture, probe) == 100.0f);
    auto nan = fixture.commands.UpdateInteractive(
        drag, FloatValue(fixture.allocator, platform::BitCast<float>(QuietNaNBits)));
    CHECK(RejectedWith(nan, CommandIssue::InvalidValue));
    CHECK(RejectedWith(fixture.commands.UpdateInteractive(drag, Int32Value(fixture.allocator, 4)),
                       CommandIssue::TypeMismatch, 0));
    CHECK(Intensity(fixture, probe) == 100.0f);
    CHECK(history.UndoCount() == 0);

    auto committed = fixture.commands.CommitInteractive(drag, FloatValue(fixture.allocator, 30.0f));
    CHECK(committed.IsSuccess());
    CHECK(committed.outcome.written == 1);
    CHECK(Intensity(fixture, probe) == 30.0f);
    CHECK(history.UndoCount() == 1);
    CHECK(history.NextUndoTitle() == StringView("Edit Intensity"));
    CHECK(!history.IsOpen());
    CHECK(committed.revision > start && committed.revision == fixture.document->Revision());
    CHECK(
        RejectedWith(fixture.commands.UpdateInteractive(drag, FloatValue(fixture.allocator, 5.0f)),
                     CommandIssue::TransactionMismatch));

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(Intensity(fixture, probe) == initial);
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(Intensity(fixture, probe) == 30.0f);
}

// 끌기 취소: 기록 없이 시작 값으로 돌아가고 revision이 오른다(OnEditCancelled). 묶음 안에서
// 취소하면 앞 SetProperty는 남는다(범위는 End로 닫는다). 끝나지 않은 끌기는 명령 객체 소멸 때
// 취소된다.
TEST(EditCommand_InteractiveCancel) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    PropertyPathBuffer path;
    PropertyPathBuffer count;
    REQUIRE(fixture.Path(probe, "intensity", path));
    REQUIRE(fixture.Path(probe, "count", count));
    const ObjectHandle targets[] = {probe};
    TransactionHistory& history = fixture.History();
    const float initial = Intensity(fixture, probe);

    auto begun = fixture.commands.BeginInteractive(fixture.Header(), targets, path.View());
    REQUIRE(begun.IsSuccess());
    CommandHeader drag = fixture.Header();
    drag.transactionId = begun.transactionId;
    REQUIRE(
        fixture.commands.UpdateInteractive(drag, FloatValue(fixture.allocator, 40.0f)).IsSuccess());
    CHECK(Intensity(fixture, probe) == 40.0f);
    const uint64 during = fixture.document->Revision();
    auto canceled = fixture.commands.CancelInteractive(drag);
    CHECK(canceled.IsSuccess());
    CHECK(Intensity(fixture, probe) == initial);
    CHECK(history.UndoCount() == 0);
    CHECK(!history.IsOpen());
    CHECK(fixture.document->Revision() > during);
    CHECK(canceled.revision == fixture.document->Revision());
    CHECK(
        RejectedWith(fixture.commands.CancelInteractive(drag), CommandIssue::TransactionMismatch));

    // 묶음 안.
    auto batch = fixture.commands.BeginTransaction(fixture.Header(), "Batch");
    REQUIRE(batch.IsSuccess());
    CommandHeader inside = fixture.Header();
    inside.transactionId = batch.transactionId;
    REQUIRE(fixture.commands
                .SetProperty(inside, targets, count.View(), Int32Value(fixture.allocator, 2))
                .IsSuccess());
    auto nested = fixture.commands.BeginInteractive(inside, targets, path.View());
    REQUIRE(nested.IsSuccess());
    CHECK(nested.transactionId == batch.transactionId);
    CommandHeader nestedDrag = fixture.Header();
    nestedDrag.transactionId = nested.transactionId;
    REQUIRE(fixture.commands.UpdateInteractive(nestedDrag, FloatValue(fixture.allocator, 50.0f))
                .IsSuccess());
    REQUIRE(fixture.commands.CancelInteractive(nestedDrag).IsSuccess());
    CHECK(Intensity(fixture, probe) == initial);
    CHECK(fixture.Count(probe) == 2);
    CHECK(history.IsOpen());
    REQUIRE(fixture.commands.EndTransaction(inside).IsSuccess());
    CHECK(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.Count(probe) == 0);
    REQUIRE(history.Redo());

    // 끝나지 않은 끌기는 명령 객체 소멸 때 시작 값으로 돌아가고 범위가 닫힌다.
    {
        EditCommands local(fixture.allocator, fixture.documents);
        auto left = local.BeginInteractive(fixture.Header(), targets, path.View());
        REQUIRE(left.IsSuccess());
        CommandHeader leftDrag = fixture.Header();
        leftDrag.transactionId = left.transactionId;
        REQUIRE(
            local.UpdateInteractive(leftDrag, FloatValue(fixture.allocator, 70.0f)).IsSuccess());
    }

    CHECK(Intensity(fixture, probe) == initial);
    CHECK(!history.IsOpen());
    CHECK(history.UndoCount() == 1);
}

// 끌기 재진입·즉시 끝: 갱신의 After 안에서 같은 끌기의 Commit·Cancel은 Busy이고 끌기는 계속된다.
// 끌기 중 Undo는 Busy다. Commit 값이 거부되면 끌기가 남는다. Begin 직후 Commit은 undo 하나(값이
// 같으면 없음), Begin 직후 Cancel은 기록이 없다.
TEST(EditCommand_InteractiveReentryAndImmediateEnd) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(probe, "intensity", path));
    const ObjectHandle targets[] = {probe};
    TransactionHistory& history = fixture.History();
    auto& document = static_cast<WorldDocument&>(*fixture.document);
    const float initial = Intensity(fixture, probe);

    // 편집은 시작 때의 관찰자 목록에만 알린다 — 끌기 전에 건다.
    AfterEditDragCaller caller;
    REQUIRE(document.Editing().Observers().Add(caller));
    auto begun = fixture.commands.BeginInteractive(fixture.Header(), targets, path.View());
    REQUIRE(begun.IsSuccess());
    CommandHeader drag = fixture.Header();
    drag.transactionId = begun.transactionId;
    CHECK(RejectedWith(fixture.commands.Undo(fixture.Header()), CommandIssue::Busy));

    caller.fixture = &fixture;
    caller.drag = drag;
    auto updated = fixture.commands.UpdateInteractive(drag, FloatValue(fixture.allocator, 20.0f));
    document.Editing().Observers().Remove(caller);
    CHECK(updated.IsSuccess());
    CHECK(RejectedWith(caller.committed, CommandIssue::Busy));
    CHECK(RejectedWith(caller.canceled, CommandIssue::Busy));
    CHECK(Intensity(fixture, probe) == 20.0f);
    CHECK(history.IsOpen());

    auto rejected = fixture.commands.CommitInteractive(
        drag, FloatValue(fixture.allocator, platform::BitCast<float>(QuietNaNBits)));
    CHECK(RejectedWith(rejected, CommandIssue::InvalidValue));
    CHECK(history.IsOpen());
    REQUIRE(
        fixture.commands.CommitInteractive(drag, FloatValue(fixture.allocator, 25.0f)).IsSuccess());
    CHECK(history.UndoCount() == 1);
    CHECK(Intensity(fixture, probe) == 25.0f);

    // Begin 직후 Commit.
    auto quick = fixture.commands.BeginInteractive(fixture.Header(), targets, path.View());
    REQUIRE(quick.IsSuccess());
    CommandHeader quickDrag = fixture.Header();
    quickDrag.transactionId = quick.transactionId;
    auto quickCommit =
        fixture.commands.CommitInteractive(quickDrag, FloatValue(fixture.allocator, 40.0f));
    CHECK(quickCommit.IsSuccess() && quickCommit.outcome.written == 1);
    CHECK(history.UndoCount() == 2);
    CHECK(!history.IsOpen());

    // Begin 직후 Cancel.
    auto idle = fixture.commands.BeginInteractive(fixture.Header(), targets, path.View());
    REQUIRE(idle.IsSuccess());
    CommandHeader idleDrag = fixture.Header();
    idleDrag.transactionId = idle.transactionId;
    CHECK(fixture.commands.CancelInteractive(idleDrag).IsSuccess());
    CHECK(Intensity(fixture, probe) == 40.0f);
    CHECK(history.UndoCount() == 2);
    CHECK(!history.IsOpen());
    REQUIRE(history.Undo());
    REQUIRE(history.Undo());
    CHECK(Intensity(fixture, probe) == initial);
}

// SpawnActor: 생성과 선택이 undo 하나다(선택 단계가 생성 뒤 — undo는 선택을 되돌리고 없앤다). World
// 문서가 아니면 UnsupportedDocument, 기대 revision이 다르면 Conflict다.
// 한 명령 표가 두 Registry 문서의 끌기를 쥔다. 다른 문서 끌기의 갱신 관찰자 안에서 부른
// CancelDocumentDrags는 Busy이고 아무것도 바꾸지 않는다. 취소의 관찰자가 앞 칸의 다른 끌기를
// 끝내도 지금 끌기를 포인터로 지운다(ST4e2b1 리뷰 권장 1·2).
TEST(EditCommand_CancelDocumentDragsAcrossDocuments) {
    Fixture first("DragsFirst", 1);
    Fixture second("DragsSecond", 2);
    REQUIRE(first.Start());
    REQUIRE(second.Start());
    // 두 번째 문서를 첫 명령 표로 옮긴다.
    second.documents.Unregister(*second.document);
    REQUIRE(first.documents.Register(*second.document).IsOk());
    const ObjectHandle one = first.MakeProbe();
    const ObjectHandle two = second.MakeProbe();
    REQUIRE(!one.IsNull() && !two.IsNull());
    PropertyPathBuffer onePath;
    PropertyPathBuffer twoPath;
    REQUIRE(first.Path(one, "intensity", onePath));
    REQUIRE(second.Path(two, "intensity", twoPath));
    const ObjectHandle oneTargets[] = {one};
    const ObjectHandle twoTargets[] = {two};
    const float oneInitial = Intensity(first, one);
    const float twoInitial = Intensity(second, two);
    auto headerOf = [&first](EditDocument& document, uint64 transaction) noexcept {
        CommandHeader header = first.Header();
        header.document = document.Id();
        header.transactionId = transaction;
        return header;
    };

    // 관찰자는 끌기 시작 전에 건다(Before를 받은 관찰자만 갱신·취소 통지를 받는다).
    DragCrossCaller onFirst;
    onFirst.commands = &first.commands;
    onFirst.document = second.document->Id();
    DragCrossCaller onSecond;
    onSecond.commands = &first.commands;
    onSecond.cancelDrag = true;
    REQUIRE(first.document->Editing().Observers().Add(onFirst));
    REQUIRE(second.document->Editing().Observers().Add(onSecond));
    auto oneBegun =
        first.commands.BeginInteractive(headerOf(*first.document, 0), oneTargets, onePath.View());
    REQUIRE(oneBegun.IsSuccess());
    auto twoBegun =
        first.commands.BeginInteractive(headerOf(*second.document, 0), twoTargets, twoPath.View());
    REQUIRE(twoBegun.IsSuccess());
    const CommandHeader oneDrag = headerOf(*first.document, oneBegun.transactionId);
    const CommandHeader twoDrag = headerOf(*second.document, twoBegun.transactionId);
    REQUIRE(
        first.commands.UpdateInteractive(twoDrag, FloatValue(first.allocator, 30.0f)).IsSuccess());

    // 첫 문서 끌기의 갱신 관찰자 안: 다른 문서의 끌기 취소도 Busy다.
    onFirst.armed = true;
    REQUIRE(
        first.commands.UpdateInteractive(oneDrag, FloatValue(first.allocator, 20.0f)).IsSuccess());
    CHECK(onFirst.documentError == ErrorCode::Busy);
    CHECK(second.document->OpenDrags() == 1 && Intensity(second, two) == 30.0f);

    // 두 번째 문서 끌기 취소의 관찰자가 앞 칸(첫 문서)의 끌기를 끝낸다.
    onSecond.drag = oneDrag;
    onSecond.armed = true;
    auto canceled = first.commands.CancelDocumentDrags(second.document->Id());
    first.document->Editing().Observers().Remove(onFirst);
    second.document->Editing().Observers().Remove(onSecond);
    REQUIRE(canceled);
    CHECK(canceled.Value() == 1);
    CHECK(onSecond.dragResult.IsSuccess());
    CHECK(first.document->OpenDrags() == 0 && second.document->OpenDrags() == 0);
    CHECK(Intensity(first, one) == oneInitial && Intensity(second, two) == twoInitial);
    CHECK(!first.History().IsOpen() && !second.History().IsOpen());
    CHECK(RejectedWith(first.commands.CommitInteractive(twoDrag, FloatValue(first.allocator, 5.0f)),
                       CommandIssue::TransactionMismatch));
    first.documents.Unregister(*second.document);
}

// 대상 하나의 String 필드만 실패 allocator를 쓰면 다른 대상은 쓰이고 결과는 Failed다(쓰인 수·실패
// 수·첫 오류). 쓴 것은 기록에 남아 undo가 되돌린다(18.6절 범위 규칙 — ST4e2b2).
TEST(EditCommand_PartialFailureKeepsWritten) {
    // 실패 allocator는 그 String을 담은 World보다 오래 산다.
    SystemAllocator parent;
    test::NFailAllocator refusing(parent);
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle good = fixture.MakeProbe();
    const ObjectHandle bad = fixture.MakeProbe();
    REQUIRE(!good.IsNull() && !bad.IsNull());
    fixture.WithProbe(bad, [&](CommandProbeComponent& component) noexcept {
        component.label = String(refusing);
    });
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(good, "label", path));
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Utf8String;
    const StringView Text = "a label long enough to allocate";
    REQUIRE(value.string.TryAssign(Text));
    auto label = [&fixture](ObjectHandle probe) noexcept {
        String copy(fixture.allocator);
        fixture.WithProbe(probe, [&](CommandProbeComponent& component) noexcept {
            (void)copy.TryAssign(component.label.View());
        });
        return copy;
    };

    refusing.FailOnAttempt(1);
    const ObjectHandle targets[] = {good, bad};
    auto set = fixture.commands.SetProperty(fixture.Header(), targets, path.View(), value);
    refusing.DisableFailure();
    CHECK(set.status == CommandStatus::Failed && set.error == ErrorCode::OutOfMemory);
    CHECK(set.outcome.written == 1 && set.outcome.failed == 1 &&
          set.outcome.firstError == ErrorCode::OutOfMemory);
    CHECK(label(good).View() == Text && label(bad).IsEmpty());
    CHECK(fixture.History().UndoCount() == 1);
    REQUIRE(fixture.History().Undo());
    CHECK(label(good).IsEmpty() && label(bad).IsEmpty());
}

// 경로 모양: 배열 원소(범위 밖은 쓸 때만 알아 Failed — 쓴 것·기록 없음, PathCheckWrite 계약), 단일
// 값 Optional 넣기·비우기, InstancedStruct 멤버 쓰기와 노출 없는 멤버 NotEditable(ST4e2b2).
TEST(EditCommand_PathShapes) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    constexpr int32 ElementCount = 3;
    bool prepared = true;
    fixture.WithProbe(probe, [&](CommandProbeComponent& component) noexcept {
        for (int32 index = 0; index < ElementCount; ++index) {
            prepared = prepared && component.values.TryPushBack(0).IsOk();
        }

        prepared = prepared &&
                   component.payload.Emplace<CommandProbeSettings>(fixture.types, fixture.allocator)
                       .IsOk();
    });
    REQUIRE(prepared);
    const ObjectHandle targets[] = {probe};
    auto set = [&](StringView text, const FieldValue& value) noexcept {
        PropertyPathBuffer path;
        if (!fixture.Path(probe, text, path)) {
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            return failed;
        }

        return fixture.commands.SetProperty(fixture.Header(), targets, path.View(), value);
    };

    int32 element = -1;
    bool hasMaybe = false;
    int32 maybe = -1;
    int32 shown = -1;
    auto read = [&]() noexcept {
        fixture.WithProbe(probe, [&](CommandProbeComponent& component) noexcept {
            element = component.values[1];
            hasMaybe = component.maybe.HasValue();
            maybe = hasMaybe ? component.maybe.Value() : -1;
            const CommandProbeSettings* settings = component.payload.Get<CommandProbeSettings>();
            shown = settings != nullptr ? settings->shown : -1;
        });
    };

    CHECK(set("values[1]", Int32Value(fixture.allocator, 7)).IsSuccess());
    auto outside = set("values[5]", Int32Value(fixture.allocator, 1));
    CHECK(outside.status == CommandStatus::Failed && outside.outcome.failed == 1 &&
          outside.outcome.written == 0 && outside.error == ErrorCode::InvalidArgument);
    CHECK(set("maybe", Int32Value(fixture.allocator, 4)).IsSuccess());
    CHECK(set("payload.shown", Int32Value(fixture.allocator, 3)).IsSuccess());
    CHECK(RejectedWith(set("payload.hidden", Int32Value(fixture.allocator, 1)),
                       CommandIssue::NotEditable, 0));
    read();
    CHECK(element == 7 && hasMaybe && maybe == 4 && shown == 3);

    FieldValue unset = Int32Value(fixture.allocator, 0);
    unset.present = false;
    CHECK(set("maybe", unset).IsSuccess());
    read();
    CHECK(!hasMaybe);
    CHECK(fixture.History().UndoCount() == 4);
    REQUIRE(fixture.History().Undo());
    read();
    CHECK(hasMaybe && maybe == 4);
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Undo());
    read();
    CHECK(element == 0 && !hasMaybe && shown == 0);
}

// 파생 타입이 섞인 다중 대상: 기반 필드는 둘 다 쓰이고, 파생 필드는 기반 대상의 색인으로
// UnknownField다(대상마다 자기 스키마로 푼다 — 18.6절 6단계, ST4e2b2).
TEST(EditCommand_MixedDerivedTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle base = fixture.MakeProbe();
    const ObjectHandle derived = fixture.MakeExtraProbe();
    REQUIRE(!base.IsNull() && !derived.IsNull());
    PropertyPathBuffer count;
    PropertyPathBuffer extra;
    REQUIRE(fixture.Path(derived, "count", count));
    REQUIRE(fixture.Path(derived, "extra", extra));
    const ObjectHandle both[] = {base, derived};
    const ObjectHandle reversed[] = {derived, base};
    auto set = fixture.commands.SetProperty(fixture.Header(), both, count.View(),
                                            Int32Value(fixture.allocator, 5));
    CHECK(set.IsSuccess() && set.outcome.written == 2);
    CHECK(fixture.Count(base) == 5 && fixture.Count(derived) == 5);
    CHECK(RejectedWith(fixture.commands.SetProperty(fixture.Header(), both, extra.View(),
                                                    Int32Value(fixture.allocator, 1)),
                       CommandIssue::UnknownField, 0));
    CHECK(RejectedWith(fixture.commands.SetProperty(fixture.Header(), reversed, extra.View(),
                                                    Int32Value(fixture.allocator, 1)),
                       CommandIssue::UnknownField, 1));
    CHECK(fixture.History().UndoCount() == 1);
}

// 소유 스레드가 아닌 곳의 명령은 WrongThread이고 아무것도 바꾸지 않는다(18.6절 1단계 — ST4e2b2).
// Join이 순서를 정한다.
TEST(EditCommand_WrongThread) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    PropertyPathBuffer count;
    REQUIRE(fixture.Path(probe, "count", count));
    const ObjectHandle targets[] = {probe};
    REQUIRE(
        fixture.commands
            .SetProperty(fixture.Header(), targets, count.View(), Int32Value(fixture.allocator, 2))
            .IsSuccess());
    const uint64 revision = fixture.document->Revision();

    ForeignCall call;
    call.fixture = &fixture;
    call.probe = probe;
    call.path = count.View();
    platform::Thread thread;
    REQUIRE(thread.Start(&CallFromWorker, &call) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(RejectedWith(call.set, CommandIssue::WrongThread));
    CHECK(RejectedWith(call.selected, CommandIssue::WrongThread));
    CHECK(RejectedWith(call.undone, CommandIssue::WrongThread));
    CHECK(RejectedWith(call.dragged, CommandIssue::WrongThread));
    CHECK(fixture.document->OpenDrags() == 0);
    CHECK(fixture.Count(probe) == 2 && fixture.document->Selection().Count() == 0);
    CHECK(fixture.History().UndoCount() == 1 && fixture.document->Revision() == revision);
}

// 바뀌지 않는 Select는 범위를 열지 않아 Transaction 통지가 없다(WouldChange — ST4e2b2). 바뀌는
// Select는 통지가 나간다.
TEST(EditCommand_SelectUnchangedIsSilent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    const ObjectHandle other = fixture.MakeProbe();
    REQUIRE(!probe.IsNull() && !other.IsNull());
    const ObjectHandle pick[] = {probe};
    const ObjectHandle absent[] = {other};
    REQUIRE(fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, pick}).IsSuccess());
    TransactionCounter counter;
    REQUIRE(fixture.History().AddListener(counter));
    auto same = fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, pick});
    auto added = fixture.commands.Select(fixture.Header(), {SelectionMode::Add, pick});
    auto removed = fixture.commands.Select(fixture.Header(), {SelectionMode::Remove, absent});
    const usize silent = counter.events;
    // 열린 사용자 Transaction 안의 바뀌지 않는 Select는 선택 단계를 더하지 않는다(빈 묶음은 End가
    // 버린다).
    auto batch = fixture.commands.BeginTransaction(fixture.Header(), "Batch");
    REQUIRE(batch.IsSuccess());
    CommandHeader inside = fixture.Header();
    inside.transactionId = batch.transactionId;
    CHECK(fixture.commands.Select(inside, {SelectionMode::Add, pick}).IsSuccess());
    CHECK(fixture.commands.EndTransaction(inside).IsSuccess());
    CHECK(fixture.History().UndoCount() == 1);
    auto toggled = fixture.commands.Select(fixture.Header(), {SelectionMode::Toggle, pick});
    fixture.History().RemoveListener(counter);
    CHECK(same.IsSuccess() && same.selection.added == 0 && same.selection.removed == 0);
    CHECK(added.IsSuccess() && removed.IsSuccess());
    CHECK(silent == 0);
    CHECK(toggled.IsSuccess() && toggled.selection.removed == 1 && counter.events > 0);
    CHECK(fixture.document->Selection().Count() == 0 && fixture.History().UndoCount() == 2);

    // 빈 선택의 Clear도 통지가 없다.
    REQUIRE(fixture.History().AddListener(counter));
    const usize before = counter.events;
    CHECK(fixture.commands.Select(fixture.Header(), {SelectionMode::Clear, {}}).IsSuccess());
    fixture.History().RemoveListener(counter);
    CHECK(counter.events == before && fixture.History().UndoCount() == 2);
}

TEST(WorldCommand_SpawnSelectUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const TypeId actorType = ObjectTypeIdOf<CommandActor>();
    const uint64 start = fixture.document->Revision();
    CHECK(fixture.worldCommands.SpawnActor(fixture.Header(start + 5), actorType).status ==
          CommandStatus::Conflict);
    CHECK(history.UndoCount() == 0);

    auto spawned = fixture.worldCommands.SpawnActor(fixture.Header(start), actorType, {}, true);
    REQUIRE(spawned.IsSuccess());
    REQUIRE(!spawned.created.IsNull());
    CHECK(spawned.selection.added == 1);
    CHECK(SelectionIs(fixture, {spawned.created}));
    CHECK(spawned.revision > start);
    CHECK(history.UndoCount() == 1);
    CHECK(!history.IsOpen());

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(!IsAlive(fixture, spawned.created));
    CHECK(fixture.document->Selection().Count() == 0);
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(IsAlive(fixture, spawned.created));
    CHECK(SelectionIs(fixture, {spawned.created}));

    Fixture ruled("RuleWorldCommands", 4, true);
    REQUIRE(ruled.Start());
    CHECK(RejectedWith(ruled.worldCommands.SpawnActor(ruled.Header(), actorType),
                       CommandIssue::UnsupportedDocument));
}

// AddComponent·Attach·Detach: 각자 undo 하나다. Actor가 아닌 대상에 AddComponent, SceneComponent가
// 아닌 대상의 부착은 InvalidTarget(그 색인)이다. 끌기 중 구조 명령은 Busy다.
TEST(WorldCommand_AddComponentAttachDetach) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    auto spawned =
        fixture.worldCommands.SpawnActor(fixture.Header(), ObjectTypeIdOf<CommandActor>());
    REQUIRE(spawned.IsSuccess());
    const ObjectHandle actor = spawned.created;
    const TypeId sceneType = ObjectTypeIdOf<SceneComponent>();
    auto root = fixture.worldCommands.AddComponent(fixture.Header(), actor, sceneType);
    REQUIRE(root.IsSuccess());
    auto child = fixture.worldCommands.AddComponent(fixture.Header(), actor, sceneType, true);
    REQUIRE(child.IsSuccess());
    CHECK(SelectionIs(fixture, {child.created}));
    CHECK(history.UndoCount() == 3);

    auto attached = fixture.worldCommands.Attach(fixture.Header(), child.created, root.created);
    CHECK(attached.IsSuccess());
    CHECK(ParentOf(fixture, child.created) == root.created);
    CHECK(history.UndoCount() == 4);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(ParentOf(fixture, child.created).IsNull());
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(ParentOf(fixture, child.created) == root.created);
    auto detached = fixture.worldCommands.Detach(fixture.Header(), child.created);
    CHECK(detached.IsSuccess());
    CHECK(ParentOf(fixture, child.created).IsNull());
    CHECK(history.UndoCount() == 5);

    // 대상 거부.
    CHECK(
        RejectedWith(fixture.worldCommands.AddComponent(fixture.Header(), child.created, sceneType),
                     CommandIssue::InvalidTarget, 0));
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    CHECK(RejectedWith(fixture.worldCommands.Attach(fixture.Header(), child.created, probe),
                       CommandIssue::InvalidTarget, 1));
    CHECK(RejectedWith(fixture.worldCommands.Detach(fixture.Header(), probe),
                       CommandIssue::InvalidTarget, 0));
    CHECK(RejectedWith(
        fixture.worldCommands.AddComponent(fixture.Header(), ObjectHandle{}, sceneType),
        CommandIssue::NotInDocument, 0));

    // 끌기 중 구조 명령은 Busy다.
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(probe, "intensity", path));
    const ObjectHandle targets[] = {probe};
    auto drag = fixture.commands.BeginInteractive(fixture.Header(), targets, path.View());
    REQUIRE(drag.IsSuccess());
    CHECK(RejectedWith(fixture.worldCommands.Attach(fixture.Header(), child.created, root.created),
                       CommandIssue::Busy));
    CHECK(RejectedWith(
        fixture.worldCommands.SpawnActor(fixture.Header(), ObjectTypeIdOf<CommandActor>()),
        CommandIssue::Busy));
    CommandHeader dragHeader = fixture.Header();
    dragHeader.transactionId = drag.transactionId;
    REQUIRE(fixture.commands.CancelInteractive(dragHeader).IsSuccess());
}

// DestroyObjects: 지울 Actor의 Component와 중복은 빠지고, 선택 해제와 삭제가 undo 하나다. undo는
// 같은 handle로 되살리고 선택을 같은 순서로 되돌린다. 루트 Component는 InvalidTarget이고 선택은
// 그대로다. 삭제가 실패하면 깊이 0 범위는 Cancel(선택 복원·기록 없음), 묶음 안이면 선택을 되돌린다.
TEST(WorldCommand_DestroyObjectsSelection) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    World& world = *fixture.world;
    const TypeId actorType = ObjectTypeIdOf<CommandActor>();
    auto a = fixture.worldCommands.SpawnActor(fixture.Header(), actorType);
    auto b = fixture.worldCommands.SpawnActor(fixture.Header(), actorType);
    auto c = fixture.worldCommands.SpawnActor(fixture.Header(), actorType);
    REQUIRE(a.IsSuccess() && b.IsSuccess() && c.IsSuccess());
    auto part = fixture.worldCommands.AddComponent(fixture.Header(), a.created,
                                                   ObjectTypeIdOf<SceneComponent>());
    REQUIRE(part.IsSuccess());
    auto root = fixture.worldCommands.AddComponent(fixture.Header(), c.created,
                                                   ObjectTypeIdOf<SceneComponent>());
    REQUIRE(root.IsSuccess());
    REQUIRE(world.With<Actor>(
        c.created, [&](Actor& value) noexcept { return value.SetRootComponent(root.created); }));
    const ObjectHandle pick[] = {a.created, b.created, c.created};
    REQUIRE(fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, pick}).IsSuccess());
    const usize before = history.UndoCount();

    // 루트 Component는 미리 거부한다.
    const ObjectHandle rootOnly[] = {b.created, root.created};
    CHECK(RejectedWith(fixture.worldCommands.DestroyObjects(fixture.Header(), rootOnly),
                       CommandIssue::InvalidTarget, 1));
    CHECK(SelectionIs(fixture, {a.created, b.created, c.created}));
    CHECK(history.UndoCount() == before);

    // Actor와 그 루트를 함께 주면 루트는 검사 없이 빠진다.
    const ObjectHandle withRoot[] = {c.created, root.created};
    auto rooted = fixture.worldCommands.DestroyObjects(fixture.Header(), withRoot);
    REQUIRE(rooted.IsSuccess());
    CHECK(!IsAlive(fixture, c.created) && !IsAlive(fixture, root.created));
    CHECK(SelectionIs(fixture, {a.created, b.created}));
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(IsAlive(fixture, c.created) && IsAlive(fixture, root.created));
    CHECK(SelectionIs(fixture, {a.created, b.created, c.created}));
    CHECK(history.UndoCount() == before);

    const ObjectHandle doomed[] = {a.created, part.created, b.created, a.created};
    auto deleted = fixture.worldCommands.DestroyObjects(fixture.Header(), doomed);
    REQUIRE(deleted.IsSuccess());
    CHECK(deleted.selection.removed == 2);
    CHECK(!IsAlive(fixture, a.created) && !IsAlive(fixture, part.created) &&
          !IsAlive(fixture, b.created));
    CHECK(SelectionIs(fixture, {c.created}));
    CHECK(history.UndoCount() == before + 1);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(IsAlive(fixture, a.created) && IsAlive(fixture, part.created) &&
          IsAlive(fixture, b.created));
    CHECK(SelectionIs(fixture, {a.created, b.created, c.created}));
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(!IsAlive(fixture, a.created));
    CHECK(SelectionIs(fixture, {c.created}));
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());

    // 실패(Borrow 안 — 회수할 수 없어 Busy): 깊이 0 범위는 Cancel한다.
    const ObjectHandle onlyA[] = {a.created};
    auto failed = world.With<Actor>(c.created, [&](Actor&) noexcept {
        return fixture.worldCommands.DestroyObjects(fixture.Header(), onlyA);
    });
    REQUIRE(failed);
    CHECK(failed.Value().status == CommandStatus::Failed);
    CHECK(failed.Value().error == ErrorCode::Busy);
    CHECK(IsAlive(fixture, a.created));
    CHECK(SelectionIs(fixture, {a.created, b.created, c.created}));
    CHECK(history.UndoCount() == before);
    CHECK(!history.IsOpen());

    // 묶음 안이면 선택을 되돌리고 묶음은 열린 채다.
    auto batch = fixture.commands.BeginTransaction(fixture.Header(), "Batch");
    REQUIRE(batch.IsSuccess());
    CommandHeader inside = fixture.Header();
    inside.transactionId = batch.transactionId;
    auto nested = world.With<Actor>(c.created, [&](Actor&) noexcept {
        return fixture.worldCommands.DestroyObjects(inside, onlyA);
    });
    REQUIRE(nested);
    CHECK(nested.Value().status == CommandStatus::Failed);
    CHECK(nested.Value().selection.removed == 0);
    CHECK(SelectionIs(fixture, {a.created, b.created, c.created}));
    CHECK(history.IsOpen());
    REQUIRE(fixture.commands.EndTransaction(inside).IsSuccess());
    // 합쳐져 순변경이 없는 선택 단계는 빼지 않는다(18.4절 기록 4항) — 묶음이 기록 하나를 남긴다.
    CHECK(history.UndoCount() == before + 1);
    // 그 기록을 undo해도 선택·revision이 바뀌지 않는다.
    const uint64 revision = fixture.document->Revision();
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(SelectionIs(fixture, {a.created, b.created, c.created}));
    CHECK(fixture.document->Revision() == revision);
    CHECK(history.UndoCount() == before);
}

// 18장이 미룬 시험(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.10절 — ST4e5c).

// 구조 진입 hook 안 선택 거부: Component의 OnRegister(World hook 안 — World::CheckSettle 거부)에서
// Select를 부르면 Busy이고 선택·기록은 그대로다(생성 단계보다 앞에 선택 단계가 기록되지 않게 —
// 18.4절 기록 3항). hook 밖에서는 같은 Select가 된다.
TEST(WorldCommand_SelectInsideStructuralHookIsBusy) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    auto first = fixture.worldCommands.SpawnActor(fixture.Header(), ObjectTypeIdOf<CommandActor>(),
                                                  {}, true);
    REQUIRE(first.IsSuccess());
    auto other = fixture.worldCommands.SpawnActor(fixture.Header(), ObjectTypeIdOf<CommandActor>());
    REQUIRE(other.IsSuccess());
    CHECK(SelectionIs(fixture, {first.created}));
    const usize records = history.UndoCount();
    const uint64 revision = fixture.document->Revision();

    HookSelectProbe probe;
    probe.commands = &fixture.commands;
    probe.header = fixture.Header();
    probe.target = other.created;
    activeHookProbe = &probe;
    auto hooked = fixture.world->AddComponent<HookSelectComponent>(first.created);
    activeHookProbe = nullptr;
    REQUIRE(hooked);
    CHECK(probe.calls == 1);
    CHECK(probe.result.status == CommandStatus::Rejected &&
          probe.result.issue == CommandIssue::Busy && probe.result.error == ErrorCode::Busy);
    CHECK(SelectionIs(fixture, {first.created}));
    CHECK(history.UndoCount() == records && fixture.document->Revision() == revision);

    const ObjectHandle targets[] = {other.created};
    CHECK(fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, targets}).IsSuccess());
    CHECK(SelectionIs(fixture, {other.created}));
}

// [Spawn, Select] undo 중 Spawn 실패("쓴 뒤 실패" — 18.9절): Spawn(select)의 undo는 뒤
// 단계(선택)부터 되돌린다. 할당을 하나씩 실패시켜 undo하면, 선택을 되돌린 뒤 Spawn 되돌리기가
// 실패하는 회차가 있다 — 그때 명령은 Failed(OutOfMemory)이고 선택은 비었고(쓴 것) Actor는 살아
// 있다. Borrow는 적용 전 검사(SubtreeRecord::CheckApply)가 먼저 거부해 쓰기 전 실패라 이 장면을
// 만들지 못한다.
TEST(WorldCommand_SpawnSelectUndoFailsAfterSelection) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    TypeRegistry types(system);
    ModuleRegistration modules(types, system);
    REQUIRE(RegisterWorldTypes(modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(modules));
    auto token = RegisterNativeClass<CommandActor>(types);
    REQUIRE(token);
    uint32 afterWrite = 0;
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        WorldDesc desc;
        desc.name = "UndoAfterWrite";
        desc.context = {0x55415752ull, attempt};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(failing, failing, types, desc);
        REQUIRE(created && created.Value()->Initialize());
        World& world = *created.Value();
        bool done = false;
        {
            WorldDocument document(failing, world);
            EditDocuments documents(failing);
            EditCommands commands(failing, documents);
            WorldCommands worldCommands(failing, documents);
            REQUIRE(document.Start());
            REQUIRE(documents.Register(document));
            uint64 requests = 0;
            auto header = [&]() noexcept {
                CommandHeader made;
                made.requestId = ++requests;
                made.document = document.Id();
                made.expectedRevision = AnyRevision;
                return made;
            };
            auto spawned =
                worldCommands.SpawnActor(header(), ObjectTypeIdOf<CommandActor>(), {}, true);
            REQUIRE(spawned.IsSuccess());
            const CommandHeader undoHeader = header();
            failing.FailOnAttempt(attempt);
            const CommandResult undone = commands.Undo(undoHeader);
            const bool failed = failing.Attempts() >= attempt;
            failing.DisableFailure();
            auto state = world.Objects().InspectLifecycle(world.Access(), spawned.created);
            const bool alive =
                state && state.Value() == ObjectLifecycle::Alive &&
                world.HasActor(spawned.created) &&
                world.GetActorState(spawned.created).Value() != ActorState::PendingDestroy;
            if (!failed) {
                CHECK(undone.IsSuccess() && !alive);
                done = true;
            } else {
                ++failures;
                // 실패한 회차는 실패로 알린다(쓴 뒤 실패를 Success로 숨기지 않는다 — Actor가
                // 남았으면 Success일 수 없다).
                CHECK(!(undone.IsSuccess() && alive));
                if (!undone.IsSuccess() && alive && document.Selection().Count() == 0) {
                    CHECK(undone.status == CommandStatus::Failed &&
                          undone.error == ErrorCode::OutOfMemory);
                    ++afterWrite;
                }
            }

            documents.Unregister(document);
        }

        created.Value().Reset();
        if (done) {
            break;
        }
    }

    CHECK(failures > 0);
    CHECK(afterWrite > 0);
    CHECK(types.Unregister(token.Value()).IsOk());
    CHECK(modules.Unregister().IsOk());
}

// 묶음 안 Actor 삭제 뒤 Component 삭제 실패: 같은 묶음에서 Actor 하나를 지운 뒤 다른 Actor의
// Component 삭제가 실패하면(Borrow 안) 그 명령의 선택만 되돌리고 앞 삭제와 묶음은 그대로다. End가
// 기록 하나를 남기고, 그 undo가 앞 삭제와 선택을 되돌린다.
TEST(WorldCommand_BatchDestroyThenComponentFailure) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    World& world = *fixture.world;
    const TypeId actorType = ObjectTypeIdOf<CommandActor>();
    auto a = fixture.worldCommands.SpawnActor(fixture.Header(), actorType);
    auto b = fixture.worldCommands.SpawnActor(fixture.Header(), actorType);
    REQUIRE(a.IsSuccess() && b.IsSuccess());
    // 첫 SceneComponent는 b의 루트가 된다(17.11절 c3 개정 20) — 지울 수 있는 둘째를 쓴다.
    REQUIRE(fixture.worldCommands
                .AddComponent(fixture.Header(), b.created, ObjectTypeIdOf<SceneComponent>())
                .IsSuccess());
    auto part = fixture.worldCommands.AddComponent(fixture.Header(), b.created,
                                                   ObjectTypeIdOf<SceneComponent>());
    REQUIRE(part.IsSuccess());
    const ObjectHandle pick[] = {a.created, part.created};
    REQUIRE(fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, pick}).IsSuccess());
    const usize before = history.UndoCount();

    auto batch = fixture.commands.BeginTransaction(fixture.Header(), "Batch");
    REQUIRE(batch.IsSuccess());
    CommandHeader inside = fixture.Header();
    inside.transactionId = batch.transactionId;
    const ObjectHandle onlyA[] = {a.created};
    auto removed = fixture.worldCommands.DestroyObjects(inside, onlyA);
    REQUIRE(removed.IsSuccess());
    CHECK(!IsAlive(fixture, a.created));
    CHECK(SelectionIs(fixture, {part.created}));

    const ObjectHandle onlyPart[] = {part.created};
    auto failed = world.With<Actor>(b.created, [&](Actor&) noexcept {
        inside.requestId = ++fixture.requests;
        return fixture.worldCommands.DestroyObjects(inside, onlyPart);
    });
    REQUIRE(failed);
    CHECK(failed.Value().status == CommandStatus::Failed);
    CHECK(failed.Value().selection.removed == 0);
    CHECK(IsAlive(fixture, part.created) && !IsAlive(fixture, a.created));
    CHECK(SelectionIs(fixture, {part.created}));
    CHECK(history.IsOpen());

    inside.requestId = ++fixture.requests;
    REQUIRE(fixture.commands.EndTransaction(inside).IsSuccess());
    CHECK(history.UndoCount() == before + 1);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(IsAlive(fixture, a.created) && IsAlive(fixture, part.created));
    CHECK(SelectionIs(fixture, {a.created, part.created}));
    CHECK(history.UndoCount() == before);
}

// 되살린 객체의 native 편집 데이터를 읽지 못하면 Undo 명령이 그 오류로 Failed를 알린다(구조 실패가
// 없을 때 — 40장 40.6절 3 개정 7). 객체는 되살아나고 기록은 redo 쪽으로 옮겨진다.
TEST(WorldCommand_UndoReportsNativeDataFailure) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    World& world = *fixture.world;
    auto actor = fixture.worldCommands.SpawnActor(fixture.Header(), ObjectTypeIdOf<CommandActor>());
    REQUIRE(actor.IsSuccess());
    auto native = fixture.worldCommands.AddComponent(fixture.Header(), actor.created,
                                                     ObjectTypeIdOf<NativePayloadComponent>());
    REQUIRE(native.IsSuccess());
    REQUIRE(world.With<NativePayloadComponent>(
        native.created, [](NativePayloadComponent& value) noexcept {
            return value.payload.TryPushBack(world_fixture::NativePayloadPoison);
        }));
    const usize before = history.UndoCount();
    const ObjectHandle doomed[] = {actor.created};
    REQUIRE(fixture.worldCommands.DestroyObjects(fixture.Header(), doomed).IsSuccess());
    CHECK(!IsAlive(fixture, actor.created));

    const CommandResult undone = fixture.commands.Undo(fixture.Header());
    CHECK(undone.status == CommandStatus::Failed);
    CHECK(undone.error == ErrorCode::CorruptData);
    CHECK(IsAlive(fixture, actor.created) && IsAlive(fixture, native.created));
    CHECK(history.UndoCount() == before);
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(!IsAlive(fixture, actor.created));
}

// EQ1(Docs/Design/RocksStrata 40.11절): 명령 검증의 canEdit 질문은 명령 머리 출처다 — 도구 출처를
// 잠그는 형은 같은 명령을 Script(→ Tool)로 보내면 쓰기 전 검증에서 NotEditable(아무것도 쓰지 않고
// 기록도 없다), User로 보내면 쓴다. SetProperty·BeginInteractive(끌기도 생기지 않는다)·
// ResetToDefault가 같다.
TEST(EditCommand_CanEditAsksWithHeaderOrigin) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    fixture.WithProbe(probe,
                      [](CommandProbeComponent& value) noexcept { value.lockToolEdits = true; });
    const ObjectHandle targets[] = {probe};
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(probe, "count", path));
    const FieldValue one = Int32Value(fixture.allocator, 1);
    CommandHeader scripted = fixture.Header();
    scripted.origin = CommandOrigin::Script;
    CHECK(RejectedWith(fixture.commands.SetProperty(scripted, targets, path.View(), one),
                       CommandIssue::NotEditable, 0));
    CHECK(fixture.Count(probe) == 0 && fixture.History().UndoCount() == 0);
    CommandHeader dragged = fixture.Header();
    dragged.origin = CommandOrigin::Script;
    CHECK(RejectedWith(fixture.commands.BeginInteractive(dragged, targets, path.View()),
                       CommandIssue::NotEditable, 0));
    CHECK(fixture.History().UndoCount() == 0);
    // 끌기가 남았으면 아래 명령이 Busy다.
    CHECK(fixture.commands.SetProperty(fixture.Header(), targets, path.View(), one).IsSuccess());
    CHECK(fixture.Count(probe) == 1);

    CommandHeader reset = fixture.Header();
    reset.origin = CommandOrigin::Script;
    CHECK(RejectedWith(fixture.commands.ResetToDefault(reset, targets, path.View()),
                       CommandIssue::NotEditable, 0));
    CHECK(fixture.Count(probe) == 1);
    CHECK(fixture.commands.ResetToDefault(fixture.Header(), targets, path.View()).IsSuccess());
    CHECK(fixture.Count(probe) == 0);
}

} // namespace edit_command_tests_file

#endif
