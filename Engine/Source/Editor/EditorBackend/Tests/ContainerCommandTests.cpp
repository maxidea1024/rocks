#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CommandContainerFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 컨테이너 명령 시험이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령 표·18.9절
// ST6b3b1, 29장 ST6b3b 세부 2): op마다 Transaction 하나·제목·undo, 새 원소 기본 값(struct 기본
// 생성·값 0 열거자 없는 enum·Name None 키), 대상마다의 거부(원소 번호·상한·키 있음·키 없음)와
// 모양·정적 배열·노출 거부. 거부 뒤 값·기록 수가 그대로인지 단언한다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace container_command_tests_file {

using editor::AnyRevision;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::ContainerOp;
using editor::EditCommands;
using editor::EditDocuments;
using editor::TransactionHistory;
using editor::WorldDocument;
using world_fixture::CommandContainerMode;
using world_fixture::CommandContainerProbeComponent;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

class ContainerActor final : public Actor {
    ROCKS_NATIVE_TYPE(ContainerActor, Actor, 0x5d07a3c91e6b4f28ull, 0xb8e24f6a03c95d17ull)

public:
    explicit ContainerActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 시험이 보는 컨테이너 값이다(명령 전후 비교).
struct ContainerSnapshot {
    usize numberCount = 0;
    int32 numbers[4] = {};
    usize entryCount = 0;
    int32 firstWeight = 0;
    usize modeCount = 0;
    CommandContainerMode firstMode = CommandContainerMode::Second;
    usize labelCount = 0;
    bool hasNoneLabel = false;
    usize scoreCount = 0;
    int32 noneScore = -1;
    usize slotCount = 0;
    int32 slotZeroWeight = -1;

    bool operator==(const ContainerSnapshot&) const = default;
};

// 편집 World 하나와 그 문서·문서 표·명령이다(소멸: 명령 → 표 해제 → 문서 → World → 등록).
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<ContainerActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "ContainerCommands";
        desc.context = {0x434e5452ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
        if (made) {
            document = Move(made.Value());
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

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk()) {
            return false;
        }

        return documents.Register(*document).IsOk();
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

    ObjectHandle MakeProbe() noexcept {
        auto actor = world->SpawnActor<ContainerActor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<CommandContainerProbeComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    // target의 경로 글자를 풀어 path에 둔다.
    bool Path(ObjectHandle target, StringView text, PropertyPathBuffer& out) noexcept {
        return ParsePropertyPath(world->Objects(), world->Access(), target, text, out).IsOk();
    }

    CommandResult Edit(ObjectHandle target, StringView text, ContainerOp op) noexcept {
        PropertyPathBuffer path;
        if (!Path(target, text, path)) {
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            return failed;
        }

        const ObjectHandle targets[] = {target};
        return commands.EditContainer(Header(), targets, path.View(), op);
    }

    ContainerSnapshot Snapshot(ObjectHandle probe) noexcept {
        ContainerSnapshot snapshot;
        (void)world->With<CommandContainerProbeComponent>(
            probe, [&](CommandContainerProbeComponent& value) noexcept {
                snapshot.numberCount = value.numbers.Size();
                for (usize index = 0; index < value.numbers.Size() && index < 4; ++index) {
                    snapshot.numbers[index] = value.numbers[index];
                }

                snapshot.entryCount = value.entries.Size();
                if (!value.entries.IsEmpty()) {
                    snapshot.firstWeight = value.entries[0].weight;
                }

                snapshot.modeCount = value.modes.Size();
                if (!value.modes.IsEmpty()) {
                    snapshot.firstMode = value.modes[0];
                }

                snapshot.labelCount = value.labels.Count();
                snapshot.hasNoneLabel = value.labels.Contains(Name{});
                snapshot.scoreCount = value.scores.Count();
                if (const int32* score = value.scores.Find(Name{})) {
                    snapshot.noneScore = *score;
                }

                snapshot.slotCount = value.slots.Count();
                if (const auto* slot = value.slots.Find(0)) {
                    snapshot.slotZeroWeight = slot->weight;
                }

                return Result<void>::Success();
            });
        return snapshot;
    }

    // numbers[index]를 value로 쓴다(명령 — 기록이 하나 는다).
    bool SetNumber(ObjectHandle probe, uint32 index, int32 value) noexcept {
        const PathStep steps[] = {{NumbersId(probe), index, PathSelector::Index}};
        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        const ObjectHandle targets[] = {probe};
        return commands.SetProperty(Header(), targets, PropertyPath{steps}, field).IsSuccess();
    }

    // 문자열 경로에 int32를 쓴다(명령 — 기록이 하나 는다).
    bool SetInt(ObjectHandle probe, StringView text, int32 value) noexcept {
        PropertyPathBuffer path;
        if (!Path(probe, text, path)) {
            return false;
        }

        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        const ObjectHandle targets[] = {probe};
        return commands.SetProperty(Header(), targets, path.View(), field).IsSuccess();
    }

    Guid NumbersId(ObjectHandle probe) noexcept {
        PropertyPathBuffer path;
        return Path(probe, "numbers", path) ? path.View().steps[0].fieldId : Guid{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    EditDocuments documents;
    EditCommands commands;
    uint64 requests = 0;
};

bool RejectedWith(const CommandResult& result, CommandIssue issue, ErrorCode error,
                  uint32 target = NoTargetIndex) noexcept {
    return result.status == CommandStatus::Rejected && result.issue == issue &&
           result.error == error && result.targetIndex == target;
}

} // namespace

// 배열 op마다 Transaction 하나(기본 제목)이고 undo가 앞 값으로 돌린다. Duplicate는 그 원소 값을
// 다음 자리에, Insert는 그 번호 앞에 기본 원소를 넣는다. 상한(3)에 닿으면 Add가 거부된다. 이미 빈
// 배열의 Clear는 기록을 남기지 않는다.
TEST(EditContainer_ArrayOpsUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());

    const uint64 start = fixture.document->Revision();
    auto added = fixture.Edit(probe, "numbers", ContainerOp::Add);
    CHECK(added.IsSuccess() && added.outcome.written == 1);
    CHECK(added.revision > start);
    CHECK(fixture.History().NextUndoTitle() == StringView("Add Element"));
    REQUIRE(fixture.SetNumber(probe, 0, 5));

    CHECK(fixture.Edit(probe, "numbers[0]", ContainerOp::Duplicate).IsSuccess());
    CHECK(fixture.History().NextUndoTitle() == StringView("Duplicate Element"));
    ContainerSnapshot two = fixture.Snapshot(probe);
    CHECK(two.numberCount == 2 && two.numbers[0] == 5 && two.numbers[1] == 5);

    CHECK(fixture.Edit(probe, "numbers[0]", ContainerOp::Insert).IsSuccess());
    CHECK(fixture.History().NextUndoTitle() == StringView("Insert Element"));
    const ContainerSnapshot full = fixture.Snapshot(probe);
    CHECK(full.numberCount == 3 && full.numbers[0] == 0 && full.numbers[1] == 5);

    // 상한 3: 늘리는 op는 모두 거부되고 아무것도 바뀌지 않는다.
    const usize records = fixture.History().UndoCount();
    CHECK(RejectedWith(fixture.Edit(probe, "numbers", ContainerOp::Add), CommandIssue::InvalidValue,
                       ErrorCode::CapacityExceeded, 0));
    CHECK(RejectedWith(fixture.Edit(probe, "numbers[1]", ContainerOp::Duplicate),
                       CommandIssue::InvalidValue, ErrorCode::CapacityExceeded, 0));
    CHECK(fixture.Snapshot(probe) == full);
    CHECK(fixture.History().UndoCount() == records);

    CHECK(fixture.Edit(probe, "numbers[1]", ContainerOp::Delete).IsSuccess());
    CHECK(fixture.History().NextUndoTitle() == StringView("Delete Element"));
    const ContainerSnapshot deleted = fixture.Snapshot(probe);
    CHECK(deleted.numberCount == 2 && deleted.numbers[0] == 0 && deleted.numbers[1] == 5);

    CHECK(fixture.Edit(probe, "numbers", ContainerOp::Clear).IsSuccess());
    CHECK(fixture.History().NextUndoTitle() == StringView("Clear Elements"));
    CHECK(fixture.Snapshot(probe).numberCount == 0);
    const usize cleared = fixture.History().UndoCount();
    auto again = fixture.Edit(probe, "numbers", ContainerOp::Clear);
    CHECK(again.IsSuccess() && again.outcome.unchanged == 1);
    CHECK(fixture.History().UndoCount() == cleared);

    // undo는 op 하나씩 돌린다.
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == deleted);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == full);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == two);
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == full);

    // 제목을 주면 그 제목이다(Inspector — 29장 STD110).
    PropertyPathBuffer path;
    REQUIRE(fixture.Path(probe, "numbers[0]", path));
    const ObjectHandle targets[] = {probe};
    CHECK(fixture.commands
              .EditContainer(fixture.Header(), targets, path.View(), ContainerOp::Delete,
                             "Delete Numbers Element")
              .IsSuccess());
    CHECK(fixture.History().NextUndoTitle() == StringView("Delete Numbers Element"));
}

// 대상 여럿은 Transaction 하나다. 원소 번호는 대상마다 보고 거부한 대상 색인을 알린다.
TEST(EditContainer_MultipleTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe();
    const ObjectHandle second = fixture.MakeProbe();
    REQUIRE(!first.IsNull() && !second.IsNull());
    PropertyPathBuffer numbers;
    REQUIRE(fixture.Path(first, "numbers", numbers));
    const ObjectHandle both[] = {first, second};
    auto added =
        fixture.commands.EditContainer(fixture.Header(), both, numbers.View(), ContainerOp::Add);
    CHECK(added.IsSuccess() && added.outcome.written == 2);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.Snapshot(first).numberCount == 1 && fixture.Snapshot(second).numberCount == 1);

    // first만 원소 둘 — numbers[1]은 second에 없다.
    REQUIRE(fixture.Edit(first, "numbers", ContainerOp::Add).IsSuccess());
    PropertyPathBuffer element;
    REQUIRE(fixture.Path(first, "numbers[1]", element));
    const usize records = fixture.History().UndoCount();
    auto missing =
        fixture.commands.EditContainer(fixture.Header(), both, element.View(), ContainerOp::Delete);
    CHECK(RejectedWith(missing, CommandIssue::InvalidValue, ErrorCode::InvalidArgument, 1));
    CHECK(fixture.Snapshot(first).numberCount == 2);
    CHECK(fixture.History().UndoCount() == records);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(first).numberCount == 0 && fixture.Snapshot(second).numberCount == 0);
}

// 새 원소 기본 값: struct 원소는 기본 생성(weight 1), 값 0 열거자가 없는 enum은 첫 열거자다. struct
// 원소 Duplicate는 원소 값을 깊게 복사해 바로 뒤에 넣고(ST6b3b4 — UE DuplicateArrayEntry), undo가
// 되돌린다.
TEST(EditContainer_ElementDefaults) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());

    CHECK(fixture.Edit(probe, "entries", ContainerOp::Add).IsSuccess());
    CHECK(fixture.Edit(probe, "entries[0]", ContainerOp::Insert).IsSuccess());
    ContainerSnapshot snapshot = fixture.Snapshot(probe);
    CHECK(snapshot.entryCount == 2 && snapshot.firstWeight == 1);
    REQUIRE(fixture.SetInt(probe, "entries[0].weight", 7));
    const usize records = fixture.History().UndoCount();
    CHECK(fixture.Edit(probe, "entries[0]", ContainerOp::Duplicate).IsSuccess());
    CHECK(fixture.History().UndoCount() == records + 1);
    const auto weights = [&](int32 first, int32 second, int32 third) noexcept {
        bool same = false;
        (void)fixture.world->With<CommandContainerProbeComponent>(
            probe, [&](CommandContainerProbeComponent& value) noexcept {
                same = value.entries.Size() == 3 && value.entries[0].weight == first &&
                       value.entries[1].weight == second && value.entries[2].weight == third;
                return Result<void>::Success();
            });
        return same;
    };
    CHECK(weights(7, 7, 1));
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    snapshot = fixture.Snapshot(probe);
    CHECK(snapshot.entryCount == 2 && snapshot.firstWeight == 7);

    CHECK(fixture.Edit(probe, "modes", ContainerOp::Add).IsSuccess());
    snapshot = fixture.Snapshot(probe);
    CHECK(snapshot.modeCount == 1 && snapshot.firstMode == CommandContainerMode::First);
    CHECK(fixture.Edit(probe, "modes[0]", ContainerOp::Duplicate).IsSuccess());
    CHECK(fixture.Snapshot(probe).modeCount == 2);
}

// Set·Map: Add는 기본 키(Name None·0)와 기본 값, 같은 키가 있으면 거부(UE와 같다), Delete는 키
// 경로, 없는 키는 NotFound, Insert·Duplicate·Index 선택자는 TypeMismatch다. undo가 돌린다.
TEST(EditContainer_SetMapOps) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());

    CHECK(fixture.Edit(probe, "labels", ContainerOp::Add).IsSuccess());
    ContainerSnapshot snapshot = fixture.Snapshot(probe);
    CHECK(snapshot.labelCount == 1 && snapshot.hasNoneLabel);
    CHECK(RejectedWith(fixture.Edit(probe, "labels", ContainerOp::Add), CommandIssue::InvalidValue,
                       ErrorCode::AlreadyExists, 0));

    CHECK(fixture.Edit(probe, "scores", ContainerOp::Add).IsSuccess());
    CHECK(fixture.Edit(probe, "slots", ContainerOp::Add).IsSuccess());
    snapshot = fixture.Snapshot(probe);
    CHECK(snapshot.scoreCount == 1 && snapshot.noneScore == 0);
    CHECK(snapshot.slotCount == 1 && snapshot.slotZeroWeight == 1);

    const ContainerSnapshot filled = snapshot;
    const usize records = fixture.History().UndoCount();
    CHECK(RejectedWith(fixture.Edit(probe, "labels[None]", ContainerOp::Insert),
                       CommandIssue::TypeMismatch, ErrorCode::TypeMismatch));
    CHECK(RejectedWith(fixture.Edit(probe, "scores[None]", ContainerOp::Duplicate),
                       CommandIssue::TypeMismatch, ErrorCode::TypeMismatch));
    CHECK(RejectedWith(fixture.Edit(probe, "slots[7]", ContainerOp::Delete),
                       CommandIssue::InvalidValue, ErrorCode::NotFound, 0));
    CHECK(fixture.Snapshot(probe) == filled);
    CHECK(fixture.History().UndoCount() == records);

    CHECK(fixture.Edit(probe, "labels[None]", ContainerOp::Delete).IsSuccess());
    CHECK(fixture.Edit(probe, "scores", ContainerOp::Clear).IsSuccess());
    snapshot = fixture.Snapshot(probe);
    CHECK(snapshot.labelCount == 0 && snapshot.scoreCount == 0 && snapshot.slotCount == 1);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == filled);
}

// 모양·노출 거부와 revision: 정적 배열·DisplayOnly는 NotEditable, 컨테이너가 아니거나 선택자가 op에
// 맞지 않으면 TypeMismatch, 원소 번호가 원소 수 이상이면 InvalidValue, 빈 경로는 UnknownField,
// 기대 revision이 다르면 Conflict다(검증 거부가 먼저).
TEST(EditContainer_Rejections) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    REQUIRE(fixture.Edit(probe, "entries", ContainerOp::Add).IsSuccess());
    const ContainerSnapshot before = fixture.Snapshot(probe);
    const usize records = fixture.History().UndoCount();

    CHECK(RejectedWith(fixture.Edit(probe, "fixed", ContainerOp::Add), CommandIssue::NotEditable,
                       ErrorCode::Unsupported));
    CHECK(RejectedWith(fixture.Edit(probe, "fixed[0]", ContainerOp::Delete),
                       CommandIssue::NotEditable, ErrorCode::Unsupported));
    auto shown = fixture.Edit(probe, "shownOnly", ContainerOp::Add);
    CHECK(shown.status == CommandStatus::Rejected && shown.issue == CommandIssue::NotEditable);
    CHECK(RejectedWith(fixture.Edit(probe, "entries[0].weight", ContainerOp::Add),
                       CommandIssue::TypeMismatch, ErrorCode::TypeMismatch));
    CHECK(RejectedWith(fixture.Edit(probe, "entries[0]", ContainerOp::Add),
                       CommandIssue::TypeMismatch, ErrorCode::TypeMismatch));
    CHECK(RejectedWith(fixture.Edit(probe, "entries", ContainerOp::Delete),
                       CommandIssue::TypeMismatch, ErrorCode::TypeMismatch));
    CHECK(RejectedWith(fixture.Edit(probe, "entries[1]", ContainerOp::Delete),
                       CommandIssue::InvalidValue, ErrorCode::InvalidArgument, 0));

    const ObjectHandle targets[] = {probe};
    auto empty =
        fixture.commands.EditContainer(fixture.Header(), targets, PropertyPath{}, ContainerOp::Add);
    CHECK(empty.status == CommandStatus::Rejected && empty.issue == CommandIssue::UnknownField);

    PropertyPathBuffer entries;
    REQUIRE(fixture.Path(probe, "entries", entries));
    const uint64 stale = fixture.document->Revision() - 1;
    auto conflict = fixture.commands.EditContainer(fixture.Header(stale), targets, entries.View(),
                                                   ContainerOp::Clear);
    CHECK(conflict.status == CommandStatus::Conflict);
    CHECK(conflict.revision == fixture.document->Revision());

    CHECK(fixture.Snapshot(probe) == before);
    CHECK(fixture.History().UndoCount() == records);
}

} // namespace container_command_tests_file

#endif
