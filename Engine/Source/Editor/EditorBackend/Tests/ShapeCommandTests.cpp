#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 모양 명령 시험이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령 표·18.9절
// ST6b3c1, 29장 ST6b3c 세부 2): SetOptional(단일 값·값 0 열거자 없는 enum·값 struct, set은 이미
// set인 대상도 기본 값, clear는 set인 대상만)과 SetInstancedType(필드·Base 제한·배열 원소·Map 값,
// 같은 형도 기본 값, 비우기는 담긴 대상만)의 Transaction 하나·제목·undo, 그리고 모양·형·원소·노출
// 거부. 거부 뒤 값·기록 수가 그대로인지 단언한다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace shape_command_tests_file {

using editor::AnyRevision;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::TransactionHistory;
using editor::WorldDocument;
using world_fixture::CommandShapeBase;
using world_fixture::CommandShapeDerived;
using world_fixture::CommandShapeLevel;
using world_fixture::CommandShapeProbeComponent;
using world_fixture::CommandShapeSettings;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

class ShapeActor final : public Actor {
    ROCKS_NATIVE_TYPE(ShapeActor, Actor, 0x6a2c91e05d4b7f13ull, 0xc4e817b39a065d2full)

public:
    explicit ShapeActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

TypeId InstancedId(const InstancedStruct<>& value) noexcept {
    return value.IsEmpty() ? TypeId{} : value.Type().Id();
}

// 시험이 보는 모양 값이다(명령 전후 비교).
struct ShapeSnapshot {
    bool hasCount = false;
    int32 count = -1;
    bool hasLevel = false;
    CommandShapeLevel level = CommandShapeLevel::High;
    bool hasSettings = false;
    int32 width = -1;
    TypeId payload{};
    TypeId restricted{};
    usize payloadCount = 0;
    TypeId firstPayload{};
    usize rowCount = 0;
    TypeId rowZero{};

    bool operator==(const ShapeSnapshot&) const = default;
};

// 편집 World 하나와 그 문서·문서 표·명령이다(소멸: 명령 → 표 해제 → 문서 → World → 등록).
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<ShapeActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "ShapeCommands";
        desc.context = {0x53484150ull, 1};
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
        auto actor = world->SpawnActor<ShapeActor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<CommandShapeProbeComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    // target의 경로 글자를 풀어 path에 둔다.
    bool Path(ObjectHandle target, StringView text, PropertyPathBuffer& out) noexcept {
        return ParsePropertyPath(world->Objects(), world->Access(), target, text, out).IsOk();
    }

    CommandResult ToggleOptional(Span<const ObjectHandle> targets, StringView text,
                                 bool set) noexcept {
        PropertyPathBuffer path;
        if (!Path(targets[0], text, path)) {
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            return failed;
        }

        return commands.SetOptional(Header(), targets, path.View(), set);
    }

    CommandResult ToggleOptional(ObjectHandle target, StringView text, bool set) noexcept {
        const ObjectHandle targets[] = {target};
        return ToggleOptional(targets, text, set);
    }

    CommandResult Retype(Span<const ObjectHandle> targets, StringView text, TypeId type) noexcept {
        PropertyPathBuffer path;
        if (!Path(targets[0], text, path)) {
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            return failed;
        }

        return commands.SetInstancedType(Header(), targets, path.View(), type);
    }

    CommandResult Retype(ObjectHandle target, StringView text, TypeId type) noexcept {
        const ObjectHandle targets[] = {target};
        return Retype(targets, text, type);
    }

    template <class Body>
    void WithProbe(ObjectHandle probe, Body&& body) noexcept {
        (void)world->With<CommandShapeProbeComponent>(
            probe, [&](CommandShapeProbeComponent& value) noexcept {
                body(value);
                return Result<void>::Success();
            });
    }

    ShapeSnapshot Snapshot(ObjectHandle probe) noexcept {
        ShapeSnapshot snapshot;
        WithProbe(probe, [&](CommandShapeProbeComponent& value) noexcept {
            snapshot.hasCount = value.maybeCount.HasValue();
            snapshot.count = snapshot.hasCount ? value.maybeCount.Value() : -1;
            snapshot.hasLevel = value.maybeLevel.HasValue();
            if (snapshot.hasLevel) {
                snapshot.level = value.maybeLevel.Value();
            }

            snapshot.hasSettings = value.maybeSettings.HasValue();
            snapshot.width = snapshot.hasSettings ? value.maybeSettings.Value().width : -1;
            snapshot.payload = InstancedId(value.payload);
            snapshot.restricted =
                value.restricted.IsEmpty() ? TypeId{} : value.restricted.Type().Id();
            snapshot.payloadCount = value.payloads.Size();
            if (!value.payloads.IsEmpty()) {
                snapshot.firstPayload = InstancedId(value.payloads[0]);
            }

            snapshot.rowCount = value.rows.Count();
            if (const auto* row = value.rows.Find(0)) {
                snapshot.rowZero = InstancedId(*row);
            }
        });
        return snapshot;
    }

    // maybeCount를 value로 쓴다(명령 — 기록이 하나 는다).
    bool SetCount(ObjectHandle probe, int32 value) noexcept {
        PropertyPathBuffer path;
        if (!Path(probe, "maybeCount", path)) {
            return false;
        }

        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        const ObjectHandle targets[] = {probe};
        return commands.SetProperty(Header(), targets, path.View(), field).IsSuccess();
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

// 단일 값 Optional: set은 기본 값(정수 0, 값 0 열거자 없는 enum은 첫 열거자)이고 이미 set인 대상도
// 기본 값으로 되돌린다(UE "Set all to Value"). clear는 unset이고 이미 unset이면 기록이 없다.
// 명령마다 Transaction 하나("Set Optional"·"Clear Optional")이고 undo가 앞 값으로 돌린다. 제목을
// 주면 그 제목이다.
TEST(SetOptional_SingleValueUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    const ShapeSnapshot empty = fixture.Snapshot(probe);
    CHECK(!empty.hasCount && !empty.hasLevel && !empty.hasSettings);

    auto set = fixture.ToggleOptional(probe, "maybeCount", true);
    CHECK(set.IsSuccess() && set.outcome.written == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Optional"));
    const ShapeSnapshot zero = fixture.Snapshot(probe);
    CHECK(zero.hasCount && zero.count == 0);

    REQUIRE(fixture.SetCount(probe, 4));
    const ShapeSnapshot four = fixture.Snapshot(probe);
    CHECK(four.count == 4);
    CHECK(fixture.ToggleOptional(probe, "maybeCount", true).IsSuccess());
    CHECK(fixture.Snapshot(probe) == zero);

    CHECK(fixture.ToggleOptional(probe, "maybeLevel", true).IsSuccess());
    const ShapeSnapshot level = fixture.Snapshot(probe);
    CHECK(level.hasLevel && level.level == CommandShapeLevel::Low);

    CHECK(fixture.ToggleOptional(probe, "maybeCount", false).IsSuccess());
    CHECK(fixture.History().NextUndoTitle() == StringView("Clear Optional"));
    const ShapeSnapshot cleared = fixture.Snapshot(probe);
    CHECK(!cleared.hasCount && cleared.hasLevel);
    const usize records = fixture.History().UndoCount();
    auto again = fixture.ToggleOptional(probe, "maybeCount", false);
    CHECK(again.IsSuccess() && again.outcome.unchanged == 1);
    CHECK(fixture.History().UndoCount() == records);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == level);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == four);
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == zero);

    PropertyPathBuffer path;
    REQUIRE(fixture.Path(probe, "maybeCount", path));
    const ObjectHandle targets[] = {probe};
    CHECK(fixture.commands.SetOptional(fixture.Header(), targets, path.View(), false, "Edit Count")
              .IsSuccess());
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Count"));
}

// 값 struct Optional과 여러 대상: set은 struct 기본 생성 값(width 7)이고, clear는 set인 대상만
// 바꾼다(unset 대상은 unchanged). undo는 대상 모두를 함께 돌린다.
TEST(SetOptional_StructAndTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe();
    const ObjectHandle second = fixture.MakeProbe();
    REQUIRE(!first.IsNull() && !second.IsNull());
    const ObjectHandle both[] = {first, second};

    CHECK(fixture.ToggleOptional(first, "maybeSettings", true).IsSuccess());
    CHECK(fixture.Snapshot(first).hasSettings && fixture.Snapshot(first).width == 7);
    fixture.WithProbe(first, [](CommandShapeProbeComponent& value) noexcept {
        value.maybeSettings.Value().width = 9;
    });

    auto set = fixture.ToggleOptional(both, "maybeSettings", true);
    CHECK(set.IsSuccess() && set.outcome.written == 2);
    CHECK(fixture.Snapshot(first).width == 7 && fixture.Snapshot(second).width == 7);
    const ShapeSnapshot setFirst = fixture.Snapshot(first);

    CHECK(fixture.ToggleOptional(second, "maybeSettings", false).IsSuccess());
    auto cleared = fixture.ToggleOptional(both, "maybeSettings", false);
    CHECK(cleared.IsSuccess() && cleared.outcome.written == 1 && cleared.outcome.unchanged == 1);
    CHECK(!fixture.Snapshot(first).hasSettings && !fixture.Snapshot(second).hasSettings);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(first) == setFirst);
    CHECK(!fixture.Snapshot(second).hasSettings);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(second).hasSettings && fixture.Snapshot(second).width == 7);
}

// SetInstancedType: 필드 형 바꾸기·같은 형 다시 고르기(기본 값으로)·비우기(이미 비면 기록 없음),
// Base 제한 필드는 파생 struct를 받고, 배열 원소·Map 값도 바꾼다. 명령마다 Transaction 하나("Set
// Struct")이고 undo가 돌린다.
TEST(SetInstancedType_FieldsElementsUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    const TypeId settings = GeneratedType<CommandShapeSettings>::Id();
    const TypeId base = GeneratedType<CommandShapeBase>::Id();
    const TypeId derived = GeneratedType<CommandShapeDerived>::Id();

    auto set = fixture.Retype(probe, "payload", settings);
    CHECK(set.IsSuccess() && set.outcome.written == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Struct"));
    CHECK(fixture.Snapshot(probe).payload == settings);

    // 같은 형도 기본 값으로 바꾼다(UE InitializeAs).
    fixture.WithProbe(probe, [](CommandShapeProbeComponent& value) noexcept {
        value.payload.Get<CommandShapeSettings>()->width = 11;
    });
    CHECK(fixture.Retype(probe, "payload", settings).IsSuccess());
    int32 width = -1;
    fixture.WithProbe(probe, [&](CommandShapeProbeComponent& value) noexcept {
        width = value.payload.Get<CommandShapeSettings>()->width;
    });
    CHECK(width == 7);

    CHECK(fixture.Retype(probe, "restricted", derived).IsSuccess());
    CHECK(fixture.Snapshot(probe).restricted == derived);
    CHECK(fixture.Retype(probe, "restricted", base).IsSuccess());
    CHECK(fixture.Snapshot(probe).restricted == base);

    bool prepared = true;
    fixture.WithProbe(probe, [&](CommandShapeProbeComponent& value) noexcept {
        prepared = value.payloads.TryPushBack(InstancedStruct<>{}).IsOk();
        auto inserted = value.rows.Insert(0, InstancedStruct<>{});
        prepared = prepared && inserted.IsOk();
    });
    REQUIRE(prepared);
    CHECK(fixture.Retype(probe, "payloads[0]", base).IsSuccess());
    CHECK(fixture.Retype(probe, "rows[0]", derived).IsSuccess());
    const ShapeSnapshot filled = fixture.Snapshot(probe);
    CHECK(filled.firstPayload == base && filled.rowZero == derived);

    CHECK(fixture.Retype(probe, "payload", TypeId{}).IsSuccess());
    CHECK(fixture.Snapshot(probe).payload == TypeId{});
    const usize records = fixture.History().UndoCount();
    auto again = fixture.Retype(probe, "payload", TypeId{});
    CHECK(again.IsSuccess() && again.outcome.unchanged == 1);
    CHECK(fixture.History().UndoCount() == records);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == filled);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe).rowZero == TypeId{});
}

// InstancedStruct 원소·Map 값은 aggregate라 EditContainer Add·Insert가 빈 값을 넣는다(값을 주지
// 않는다 — 리플렉션 B9j). Duplicate는 담긴 struct까지 깊게 복사해 바로 뒤에 넣는다(29장 ST6b3b4).
// undo가 되돌린다.
TEST(EditContainer_InstancedElements) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    const ObjectHandle targets[] = {probe};
    const auto edit = [&](StringView text, editor::ContainerOp op) noexcept {
        PropertyPathBuffer path;
        if (!fixture.Path(probe, text, path)) {
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            return failed;
        }

        return fixture.commands.EditContainer(fixture.Header(), targets, path.View(), op);
    };

    CHECK(edit("payloads", editor::ContainerOp::Add).IsSuccess());
    CHECK(fixture.Retype(probe, "payloads[0]", GeneratedType<CommandShapeBase>::Id()).IsSuccess());
    CHECK(edit("payloads[0]", editor::ContainerOp::Insert).IsSuccess());
    ShapeSnapshot snapshot = fixture.Snapshot(probe);
    CHECK(snapshot.payloadCount == 2u && snapshot.firstPayload == TypeId{});
    const usize records = fixture.History().UndoCount();
    CHECK(edit("payloads[1]", editor::ContainerOp::Duplicate).IsSuccess());
    CHECK(fixture.History().UndoCount() == records + 1);
    usize count = 0;
    TypeId copied{};
    fixture.WithProbe(probe, [&](CommandShapeProbeComponent& value) noexcept {
        count = value.payloads.Size();
        if (count > 2) {
            copied = InstancedId(value.payloads[2]);
        }
    });
    CHECK(count == 3u && copied == GeneratedType<CommandShapeBase>::Id());
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe).payloadCount == 2u);

    CHECK(edit("rows", editor::ContainerOp::Add).IsSuccess());
    snapshot = fixture.Snapshot(probe);
    CHECK(snapshot.rowCount == 1u && snapshot.rowZero == TypeId{});
}

// 거부: Optional이 아닌 필드·끝 선택자·InstancedStruct가 아닌 값 TypeMismatch, DisplayOnly
// NotEditable, 미등록 형 InvalidValue(NotFound), Base 파생이 아닌 형·담을 수 없는 형(클래스)
// InvalidValue(InvalidArgument), 원소 번호·Map 키 없음 InvalidValue(대상 색인), 빈 경로
// UnknownField, 기대 revision이 다르면 Conflict다.
TEST(ShapeCommands_Rejections) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    const ShapeSnapshot before = fixture.Snapshot(probe);
    const usize records = fixture.History().UndoCount();
    const TypeId settings = GeneratedType<CommandShapeSettings>::Id();

    CHECK(RejectedWith(fixture.ToggleOptional(probe, "payload", true), CommandIssue::TypeMismatch,
                       ErrorCode::TypeMismatch));
    auto shown = fixture.ToggleOptional(probe, "shownOnly", true);
    CHECK(shown.status == CommandStatus::Rejected && shown.issue == CommandIssue::NotEditable);
    CHECK(RejectedWith(fixture.Retype(probe, "maybeCount", settings), CommandIssue::TypeMismatch,
                       ErrorCode::TypeMismatch));
    CHECK(RejectedWith(fixture.Retype(probe, "payload", Guid{0x1234ull, 0x5678ull}),
                       CommandIssue::InvalidValue, ErrorCode::NotFound));
    CHECK(RejectedWith(fixture.Retype(probe, "restricted", settings), CommandIssue::InvalidValue,
                       ErrorCode::InvalidArgument));
    CHECK(RejectedWith(
        fixture.Retype(probe, "payload", GeneratedType<CommandShapeProbeComponent>::Id()),
        CommandIssue::InvalidValue, ErrorCode::InvalidArgument));
    CHECK(RejectedWith(fixture.Retype(probe, "payloads[0]", settings), CommandIssue::InvalidValue,
                       ErrorCode::InvalidArgument, 0));
    CHECK(RejectedWith(fixture.Retype(probe, "rows[3]", settings), CommandIssue::InvalidValue,
                       ErrorCode::NotFound, 0));

    const ObjectHandle targets[] = {probe};
    auto empty = fixture.commands.SetOptional(fixture.Header(), targets, PropertyPath{}, true);
    CHECK(empty.status == CommandStatus::Rejected && empty.issue == CommandIssue::UnknownField);

    PropertyPathBuffer payload;
    REQUIRE(fixture.Path(probe, "payload", payload));
    const uint64 stale = fixture.document->Revision() + 1;
    auto conflict =
        fixture.commands.SetInstancedType(fixture.Header(stale), targets, payload.View(), settings);
    CHECK(conflict.status == CommandStatus::Conflict);

    CHECK(fixture.Snapshot(probe) == before);
    CHECK(fixture.History().UndoCount() == records);
}

// 기본값 되돌리기(18.6절 명령 표, 29장 ST6c2 세부 3): 기준과 다른 대상만 노드 기준 값으로 쓰고
// Transaction 하나("Reset to Default")다. undo가 앞 값으로 돌린다. 모두 기준과 같으면 기록이 없다.
// InstancedStruct 필드는 빈 값으로 돌아가고, 컨테이너(InstancedStruct 원소 배열)도 통째로 돌아가며
// undo·redo가 된다. 선택자 있는 경로는 TypeMismatch(Unsupported)다.
TEST(ResetToDefault_TargetsUndoAndRejections) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe();
    const ObjectHandle second = fixture.MakeProbe();
    REQUIRE(!first.IsNull() && !second.IsNull());
    const ObjectHandle both[] = {first, second};
    const ShapeSnapshot empty = fixture.Snapshot(second);

    REQUIRE(fixture.ToggleOptional(first, "maybeCount", true).IsSuccess());
    REQUIRE(fixture.SetCount(first, 4));
    const ShapeSnapshot four = fixture.Snapshot(first);
    PropertyPathBuffer count;
    REQUIRE(fixture.Path(first, "maybeCount", count));
    auto reset = fixture.commands.ResetToDefault(fixture.Header(), both, count.View());
    CHECK(reset.IsSuccess());
    CHECK(reset.outcome.written == 1 && reset.outcome.unchanged == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Reset to Default"));
    CHECK(fixture.Snapshot(first) == empty);
    CHECK(fixture.Snapshot(second) == empty);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(first) == four);
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    const usize records = fixture.History().UndoCount();
    auto same = fixture.commands.ResetToDefault(fixture.Header(), both, count.View());
    CHECK(same.IsSuccess() && same.outcome.unchanged == 2);
    CHECK(fixture.History().UndoCount() == records);

    REQUIRE(fixture.Retype(first, "payload", TypeIdOf<CommandShapeSettings>()).IsSuccess());
    CHECK(fixture.Snapshot(first).payload == TypeIdOf<CommandShapeSettings>());
    PropertyPathBuffer payload;
    REQUIRE(fixture.Path(first, "payload", payload));
    const ObjectHandle one[] = {first};
    CHECK(fixture.commands.ResetToDefault(fixture.Header(), one, payload.View(), "Clear Payload")
              .IsSuccess());
    CHECK(fixture.History().NextUndoTitle() == StringView("Clear Payload"));
    CHECK(fixture.Snapshot(first).payload == TypeId{});

    PropertyPathBuffer payloads;
    REQUIRE(fixture.Path(first, "payloads", payloads));
    const PathStep element[] = {{payloads.steps[0].fieldId, 0, PathSelector::Index}};
    const usize before = fixture.History().UndoCount();
    CHECK(
        RejectedWith(fixture.commands.ResetToDefault(fixture.Header(), one, PropertyPath{element}),
                     CommandIssue::TypeMismatch, ErrorCode::Unsupported));
    REQUIRE(fixture.commands
                .EditContainer(fixture.Header(), one, payloads.View(), editor::ContainerOp::Add)
                .IsSuccess());
    const usize added = fixture.History().UndoCount();
    CHECK(added == before + 1);
    auto container = fixture.commands.ResetToDefault(fixture.Header(), one, payloads.View());
    CHECK(container.IsSuccess() && container.outcome.written == 1);
    CHECK(fixture.History().UndoCount() == added + 1);
    CHECK(fixture.Snapshot(first).payloadCount == 0);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(first).payloadCount == 1);
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(first).payloadCount == 0);
}

} // namespace shape_command_tests_file

#endif
