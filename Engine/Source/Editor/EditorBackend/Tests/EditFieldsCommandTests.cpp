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
#include <WorldTestFixtures/CommandFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 함수 편집 명령 시험이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령 표·18.9절
// ST4d6 — MeshEditor MXR7): 정렬 배열에 항목 넣기·여러 필드 함께 쓰기가 Transaction 하나·제목·undo,
// 바뀜 없음은 기록 없음, 필드 목록·노출·setter 있는 ReadOnly·canEdit·EnableIf·revision 거부, 한
// 대상 실패(나머지는 기록), apply 안의 명령 Busy. 거부 뒤 값·기록 수가 그대로인지 단언한다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace edit_fields_command_tests_file {

using editor::AnyRevision;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::TransactionHistory;
using editor::WorldDocument;
using world_fixture::CommandContainerEntry;
using world_fixture::CommandContainerProbeComponent;
using world_fixture::CommandProbeComponent;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

using ApplyDelegate = Delegate<Result<bool>(ObjectHandle, uint32)>;

class FieldsActor final : public Actor {
    ROCKS_NATIVE_TYPE(FieldsActor, Actor, 0x3e91c7a05b2d4f86ull, 0x9a07d4e2c18b6f35ull)

public:
    explicit FieldsActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 시험이 보는 컨테이너 값이다(명령 전후 비교).
struct FieldsSnapshot {
    usize entryCount = 0;
    int32 weights[6] = {};
    usize numberCount = 0;
    int32 firstNumber = 0;

    bool operator==(const FieldsSnapshot&) const = default;
};

// 편집 World 하나와 그 문서·문서 표·명령이다(소멸: 명령 → 표 해제 → 문서 → World → 등록).
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<FieldsActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "EditFieldsCommands";
        desc.context = {0x45464c44ull, 1};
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

    template <typename T>
    ObjectHandle MakeComponent() noexcept {
        auto actor = world->SpawnActor<FieldsActor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<T>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    // 정렬된 entries(무게 weights)를 가진 컨테이너 probe다(기록 없이 — 시작 값).
    ObjectHandle MakeSorted(Span<const int32> weights) noexcept {
        const ObjectHandle probe = MakeComponent<CommandContainerProbeComponent>();
        if (probe.IsNull()) {
            return {};
        }

        auto filled = world->With<CommandContainerProbeComponent>(
            probe, [&](CommandContainerProbeComponent& value) noexcept -> Result<void> {
                for (const int32 weight : weights) {
                    auto pushed = value.entries.TryEmplaceBack();
                    if (!pushed) {
                        return Result<void>::Failure(pushed.Error());
                    }

                    pushed.Value()->weight = weight;
                }

                return Result<void>::Success();
            });
        return filled ? probe : ObjectHandle{};
    }

    // 최상위 필드 이름의 ID다(없으면 영 ID).
    Guid FieldId(ObjectHandle target, StringView name) noexcept {
        PropertyPathBuffer path;
        if (!ParsePropertyPath(world->Objects(), world->Access(), target, name, path).IsOk()) {
            return Guid{};
        }

        return path.View().steps[0].fieldId;
    }

    FieldsSnapshot Snapshot(ObjectHandle probe) noexcept {
        FieldsSnapshot snapshot;
        (void)world->With<CommandContainerProbeComponent>(
            probe, [&](CommandContainerProbeComponent& value) noexcept {
                snapshot.entryCount = value.entries.Size();
                for (usize index = 0; index < value.entries.Size() && index < 6; ++index) {
                    snapshot.weights[index] = value.entries[index].weight;
                }

                snapshot.numberCount = value.numbers.Size();
                if (!value.numbers.IsEmpty()) {
                    snapshot.firstNumber = value.numbers[0];
                }

                return Result<void>::Success();
            });
        return snapshot;
    }

    // weight를 정렬 자리에 넣는 apply다(같은 무게가 있으면 바꾸지 않는다 — 거짓).
    ApplyDelegate InsertSorted(int32 weight) noexcept {
        return ApplyDelegate::CreateLambda(
            [this, weight](ObjectHandle object, uint32) noexcept -> Result<bool> {
                bool changed = false;
                auto done = world->With<CommandContainerProbeComponent>(
                    object, [&](CommandContainerProbeComponent& value) noexcept -> Result<void> {
                        usize at = 0;
                        while (at < value.entries.Size() && value.entries[at].weight < weight) {
                            ++at;
                        }

                        if (at < value.entries.Size() && value.entries[at].weight == weight) {
                            return Result<void>::Success();
                        }

                        auto placed = value.entries.TryEmplaceAt(at);
                        if (!placed) {
                            return Result<void>::Failure(placed.Error());
                        }

                        placed.Value()->weight = weight;
                        changed = true;
                        return Result<void>::Success();
                    });
                if (!done) {
                    return Result<bool>::Failure(done.Error());
                }

                return Result<bool>::Success(changed);
            });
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

// 정렬 자리 넣기가 Transaction 하나(기본 제목 "Edit Fields", 준 제목은 그것)이고 undo·redo가 필드
// 값 전체를 돌린다. 바뀜 없는 apply는 기록을 남기지 않는다. 필드 둘을 함께 고치면 undo 하나가 둘
// 다 돌린다.
TEST(EditFields_FunctionWriteUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const int32 start[] = {1, 3, 7};
    const ObjectHandle probe = fixture.MakeSorted(start);
    REQUIRE(!probe.IsNull());
    const Guid entries = fixture.FieldId(probe, "entries");
    const Guid numbers = fixture.FieldId(probe, "numbers");
    REQUIRE(entries != Guid{});
    REQUIRE(numbers != Guid{});

    const FieldsSnapshot before = fixture.Snapshot(probe);
    const ObjectHandle targets[] = {probe};
    const Guid onlyEntries[] = {entries};
    const uint64 revision = fixture.document->Revision();
    auto inserted = fixture.commands.EditFields(fixture.Header(revision), targets, onlyEntries,
                                                fixture.InsertSorted(5));
    CHECK(inserted.IsSuccess() && inserted.outcome.written == 1);
    CHECK(inserted.revision > revision);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Fields"));
    const FieldsSnapshot after = fixture.Snapshot(probe);
    CHECK(after.entryCount == 4 && after.weights[0] == 1 && after.weights[1] == 3 &&
          after.weights[2] == 5 && after.weights[3] == 7);

    // 같은 무게는 바꾸지 않는다 — 기록 없음.
    const usize records = fixture.History().UndoCount();
    auto same = fixture.commands.EditFields(fixture.Header(), targets, onlyEntries,
                                            fixture.InsertSorted(5), "Insert Weight");
    CHECK(same.IsSuccess() && same.outcome.unchanged == 1);
    CHECK(fixture.History().UndoCount() == records);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == before);
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == after);

    // 필드 둘: entries에 넣고 numbers에 더한다(제목을 주면 그것 — UE 글).
    const Guid both[] = {entries, numbers};
    auto two = fixture.commands.EditFields(
        fixture.Header(), targets, both,
        ApplyDelegate::CreateLambda(
            [&fixture](ObjectHandle object, uint32) noexcept -> Result<bool> {
                auto done = fixture.world->With<CommandContainerProbeComponent>(
                    object, [](CommandContainerProbeComponent& value) noexcept -> Result<void> {
                        auto placed = value.entries.TryEmplaceAt(0);
                        if (!placed) {
                            return Result<void>::Failure(placed.Error());
                        }

                        placed.Value()->weight = 0;
                        return value.numbers.TryPushBack(42);
                    });
                if (!done) {
                    return Result<bool>::Failure(done.Error());
                }

                return Result<bool>::Success(true);
            }),
        "Persona editor: Set Shadow Casting For Section");
    CHECK(two.IsSuccess());
    CHECK(fixture.History().NextUndoTitle() ==
          StringView("Persona editor: Set Shadow Casting For Section"));
    const FieldsSnapshot bothAfter = fixture.Snapshot(probe);
    CHECK(bothAfter.entryCount == 5 && bothAfter.weights[0] == 0);
    CHECK(bothAfter.numberCount == 1 && bothAfter.firstNumber == 42);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == after);
}

// 조건 필드와 값을 함께 고치면 지금 꺼져 있어도 받는다(켜면서 값을 쓴다). undo 하나가 둘 다
// 돌린다.
TEST(EditFields_EnablesWithTheCondition) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeComponent<CommandProbeComponent>();
    REQUIRE(!probe.IsNull());
    const ObjectHandle targets[] = {probe};
    const Guid fields[] = {fixture.FieldId(probe, "limit"), fixture.FieldId(probe, "useLimit")};
    REQUIRE(fields[0] != Guid{});
    REQUIRE(fields[1] != Guid{});
    const auto isOn = [&]() noexcept {
        bool on = false;
        CHECK(fixture.world
                  ->With<CommandProbeComponent>(probe,
                                                [&](CommandProbeComponent& value) noexcept {
                                                    on = value.useLimit;
                                                    return Result<void>::Success();
                                                })
                  .IsOk());
        return on;
    };
    REQUIRE(!isOn());
    const CommandResult edited = fixture.commands.EditFields(
        fixture.Header(), targets, fields,
        ApplyDelegate::CreateLambda(
            [&fixture](ObjectHandle object, uint32) noexcept -> Result<bool> {
                auto done = fixture.world->With<CommandProbeComponent>(
                    object, [](CommandProbeComponent& value) noexcept {
                        value.useLimit = true;
                        return Result<void>::Success();
                    });
                return done ? Result<bool>::Success(true) : Result<bool>::Failure(done.Error());
            }));
    CHECK(edited.IsSuccess());
    CHECK(isOn());
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(!isOn());
}

// 필드 목록·노출·ReadOnly(setter가 있어도)·canEdit·EnableIf·revision 거부는 아무것도 바꾸지 않고
// apply를 부르지 않는다.
// 화면에 내놓지 않은 필드도 함수로 고치고 undo로 돌린다. 경로 쓰기는 거부한다(대조).
TEST(EditFields_WritesHiddenFields) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeComponent<CommandProbeComponent>();
    REQUIRE(!probe.IsNull());
    const auto read = [&]() noexcept {
        int32 hidden = 0;
        CHECK(fixture.world
                  ->With<CommandProbeComponent>(probe,
                                                [&](CommandProbeComponent& value) noexcept {
                                                    hidden = value.hidden;
                                                    return Result<void>::Success();
                                                })
                  .IsOk());
        return hidden;
    };
    const int32 before = read();
    const ObjectHandle targets[] = {probe};
    const Guid fields[] = {fixture.FieldId(probe, "hidden")};
    REQUIRE(fields[0] != Guid{});
    const PathStep steps[] = {{fields[0]}};
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = before + 5;
    CHECK(
        fixture.commands.SetProperty(fixture.Header(), targets, PropertyPath{steps}, value).issue ==
        CommandIssue::NotEditable);

    const CommandResult edited = fixture.commands.EditFields(
        fixture.Header(), targets, fields,
        ApplyDelegate::CreateLambda([&](ObjectHandle object, uint32) noexcept -> Result<bool> {
            auto wrote = fixture.world->With<CommandProbeComponent>(
                object, [&](CommandProbeComponent& component) noexcept {
                    component.hidden = before + 5;
                    return Result<void>::Success();
                });
            return wrote ? Result<bool>::Success(true) : Result<bool>::Failure(wrote.Error());
        }));
    CHECK(edited.IsSuccess() && edited.outcome.written == 1);
    CHECK(read() == before + 5);
    CHECK(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(read() == before);
}

TEST(EditFields_Rejections) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeComponent<CommandProbeComponent>();
    REQUIRE(!probe.IsNull());
    const ObjectHandle targets[] = {probe};
    uint32 calls = 0;
    const ApplyDelegate counting =
        ApplyDelegate::CreateLambda([&calls](ObjectHandle, uint32) noexcept -> Result<bool> {
            ++calls;
            return Result<bool>::Success(true);
        });
    const usize records = fixture.History().UndoCount();
    const Guid count = fixture.FieldId(probe, "count");
    REQUIRE(count != Guid{});

    // 필드 목록: 빈 목록·영 ID·같은 필드 둘·묶이지 않은 apply.
    CHECK(RejectedWith(
        fixture.commands.EditFields(fixture.Header(), targets, Span<const Guid>{}, counting),
        CommandIssue::InvalidValue, ErrorCode::InvalidArgument));
    const Guid zero[] = {Guid{}};
    CHECK(RejectedWith(fixture.commands.EditFields(fixture.Header(), targets, zero, counting),
                       CommandIssue::InvalidValue, ErrorCode::InvalidArgument));
    const Guid twice[] = {count, count};
    CHECK(RejectedWith(fixture.commands.EditFields(fixture.Header(), targets, twice, counting),
                       CommandIssue::InvalidValue, ErrorCode::InvalidArgument));
    const Guid once[] = {count};
    CHECK(
        RejectedWith(fixture.commands.EditFields(fixture.Header(), targets, once, ApplyDelegate{}),
                     CommandIssue::InvalidValue, ErrorCode::InvalidArgument));

    // DisplayOnly와 setter 없는 ReadOnly.
    const StringView notEditable[] = {"shownOnly", "fixed"};
    for (const StringView name : notEditable) {
        const Guid field[] = {fixture.FieldId(probe, name)};
        REQUIRE(field[0] != Guid{});
        const CommandResult result =
            fixture.commands.EditFields(fixture.Header(), targets, field, counting);
        CHECK(result.status == CommandStatus::Rejected &&
              result.issue == CommandIssue::NotEditable);
    }

    // EnableIf 거짓(useLimit 기본 거짓).
    const Guid limit[] = {fixture.FieldId(probe, "limit")};
    CHECK(fixture.commands.EditFields(fixture.Header(), targets, limit, counting).issue ==
          CommandIssue::Disabled);

    // revision이 다르면 Conflict.
    const CommandResult stale = fixture.commands.EditFields(
        fixture.Header(fixture.document->Revision() + 7), targets, once, counting);
    CHECK(stale.status == CommandStatus::Conflict);

    // canEdit 거부.
    REQUIRE(fixture.world
                ->With<CommandProbeComponent>(probe,
                                              [](CommandProbeComponent& value) noexcept {
                                                  value.locked = true;
                                                  return Result<void>::Success();
                                              })
                .IsOk());
    const CommandResult locked =
        fixture.commands.EditFields(fixture.Header(), targets, once, counting);
    CHECK(locked.status == CommandStatus::Rejected && locked.issue == CommandIssue::NotEditable);

    CHECK(calls == 0);
    CHECK(fixture.History().UndoCount() == records);

    // setter 필드(SceneComponent::absoluteLocation — ReadOnly + setter + Apply)는 SetProperty가
    // 받지만(대조) apply는 setter를 지나지 않으므로 거부한다.
    const ObjectHandle scene = fixture.MakeComponent<SceneComponent>();
    REQUIRE(!scene.IsNull());
    const Guid absolute[] = {fixture.FieldId(scene, "absoluteLocation")};
    REQUIRE(absolute[0] != Guid{});
    const ObjectHandle sceneTargets[] = {scene};
    const PathStep steps[] = {{absolute[0]}};
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Bool;
    value.boolean = true;
    CHECK(fixture.commands.SetProperty(fixture.Header(), sceneTargets, PropertyPath{steps}, value)
              .IsSuccess());
    const usize afterSet = fixture.History().UndoCount();
    const CommandResult setter =
        fixture.commands.EditFields(fixture.Header(), sceneTargets, absolute, counting);
    CHECK(setter.status == CommandStatus::Rejected && setter.issue == CommandIssue::NotEditable);
    CHECK(calls == 0);
    CHECK(fixture.History().UndoCount() == afterSet);
}

// 한 대상의 apply가 실패하면 그 대상만의 실패다(Failed, outcome.partial — 일부를 썼을 수 있어
// 기록에 남는다). 나머지 대상은 기록에 남고 undo가 모두 돌린다.
TEST(EditFields_PartialFailure) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const int32 start[] = {2, 4};
    const ObjectHandle first = fixture.MakeSorted(start);
    const ObjectHandle second = fixture.MakeSorted(start);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    const Guid fields[] = {fixture.FieldId(first, "entries")};
    const FieldsSnapshot before = fixture.Snapshot(first);
    const ApplyDelegate insert = fixture.InsertSorted(3);
    const ApplyDelegate failSecond = ApplyDelegate::CreateLambda(
        [&insert](ObjectHandle object, uint32 index) noexcept -> Result<bool> {
            if (index == 1) {
                // 일부를 쓴 뒤 실패한다(넣은 뒤 — undo가 돌려야 한다).
                (void)insert.Execute(object, index);
                return Result<bool>::Failure(ErrorCode::CorruptData);
            }

            return insert.Execute(object, index);
        });

    const ObjectHandle targets[] = {first, second};
    const CommandResult result =
        fixture.commands.EditFields(fixture.Header(), targets, fields, failSecond);
    CHECK(result.status == CommandStatus::Failed);
    CHECK(result.error == ErrorCode::CorruptData);
    CHECK(result.outcome.written == 1 && result.outcome.partial == 1 && result.outcome.failed == 0);
    CHECK(fixture.Snapshot(first).entryCount == 3);
    CHECK(fixture.Snapshot(second).entryCount == 3);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(first) == before);
    CHECK(fixture.Snapshot(second) == before);
}

// 쓴 대상이 하나도 없는 실패는 일부 쓴 값을 되돌리고 기록을 남기지 않는다(다시 실행할 것도 그대로).
// 바깥 범위가 열려 있으면 바깥 편집을 지키려고 기록에 남긴다.
TEST(EditFields_FailureLeavesNoRecord) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const int32 start[] = {2, 4};
    const ObjectHandle probe = fixture.MakeSorted(start);
    REQUIRE(!probe.IsNull());
    const Guid fields[] = {fixture.FieldId(probe, "entries")};
    const ObjectHandle targets[] = {probe};
    const FieldsSnapshot before = fixture.Snapshot(probe);
    const ApplyDelegate insert = fixture.InsertSorted(3);
    const ApplyDelegate insertAndFail = ApplyDelegate::CreateLambda(
        [&insert](ObjectHandle object, uint32 index) noexcept -> Result<bool> {
            (void)insert.Execute(object, index);
            return Result<bool>::Failure(ErrorCode::CorruptData);
        });

    REQUIRE(fixture.commands.EditFields(fixture.Header(), targets, fields, insert).IsSuccess());
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    const usize records = fixture.History().UndoCount();
    const CommandResult failed =
        fixture.commands.EditFields(fixture.Header(), targets, fields, insertAndFail);
    CHECK(failed.status == CommandStatus::Failed && failed.error == ErrorCode::CorruptData);
    CHECK(failed.outcome.partial == 1 && failed.outcome.written == 0);
    CHECK(fixture.Snapshot(probe) == before);
    CHECK(fixture.History().UndoCount() == records);
    CHECK(!fixture.History().IsOpen());
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe).entryCount == 3);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());

    auto outer = fixture.History().Begin("Outer");
    REQUIRE(outer);
    CHECK(fixture.commands.EditFields(fixture.Header(), targets, fields, insertAndFail).status ==
          CommandStatus::Failed);
    CHECK(fixture.History().IsOpen());
    CHECK(fixture.Snapshot(probe).entryCount == 3);
    REQUIRE(fixture.History().End(outer.Value()));
    CHECK(fixture.History().UndoCount() == records + 1);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Snapshot(probe) == before);
}

// apply 안의 명령은 Busy다(편집 관찰자 Before·After 사이 — 18.6절 2단계). apply는 계속되고 바깥
// 명령은 성공한다.
TEST(EditFields_NestedBusy) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const int32 start[] = {1};
    const ObjectHandle probe = fixture.MakeSorted(start);
    REQUIRE(!probe.IsNull());
    const Guid fields[] = {fixture.FieldId(probe, "entries")};
    const ObjectHandle targets[] = {probe};
    const ApplyDelegate insert = fixture.InsertSorted(2);
    CommandResult nested;
    const ApplyDelegate reentrant = ApplyDelegate::CreateLambda(
        [&](ObjectHandle object, uint32 index) noexcept -> Result<bool> {
            nested = fixture.commands.EditFields(fixture.Header(), targets, fields, insert);
            return insert.Execute(object, index);
        });

    const CommandResult outer =
        fixture.commands.EditFields(fixture.Header(), targets, fields, reentrant);
    CHECK(outer.IsSuccess());
    CHECK(nested.status == CommandStatus::Rejected && nested.issue == CommandIssue::Busy);
    CHECK(fixture.Snapshot(probe).entryCount == 2);
    CHECK(fixture.History().UndoCount() == 1);
}

} // namespace edit_fields_command_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
