#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/CodeTextId.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/Text.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CommandTextFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Text 쓰기 명령 시험이다(Docs/Design/Localization 6.4절 "LZ5c1 구현 규칙", 10장 "인스펙터 Text
// 편집(LZ5c1)"): 처음 확정의 새 id, 원문 편집은 id 유지, 같은 패키지 안 같은 id의 다른 자리·여러
// 대상의 같은 id면 뒤 자리 새 id, 서식 오류 거부, Invariant·Code, 같은 값 기록 없음, undo.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace text_command_tests_file {

using editor::AnyRevision;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::TextEditForm;
using editor::TextEditRequest;
using editor::TransactionHistory;
using editor::WorldDocument;
using world_fixture::CommandTextProbeComponent;

namespace {

constexpr double TextFrameSeconds = 1.0 / 60.0;

class TextProbeActor final : public Actor {
    ROCKS_NATIVE_TYPE(TextProbeActor, Actor, 0x2f81c6a49d3e7b05ull, 0x9e04b7d1c58a36f2ull)

public:
    explicit TextProbeActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// Text 하나의 저장 형태다(비교용 사본).
struct TextShape {
    TextPersistentForm form = TextPersistentForm::Empty;
    String source;
    TextId id{};
    uint64 revision = 0;
    String key;

    explicit TextShape(Allocator& allocator) noexcept : source(allocator), key(allocator) {
    }
};

TextShape ShapeOf(const Text& text, Allocator& allocator) noexcept {
    TextShape shape(allocator);
    TextPersistentView view;
    if (text.TryGetPersistentForm(view)) {
        shape.form = view.form;
        (void)shape.source.TryAssign(view.source);
        shape.id = view.id;
        shape.revision = view.sourceRevision;
        (void)shape.key.TryAssign(view.key);
    }

    return shape;
}

// 시험이 등록부를 바꾸면 끝에 비운다.
struct TextRegistryScope {
    ~TextRegistryScope() noexcept {
        ClearCodeTextRegistry();
    }
};

// 편집 World 하나와 그 문서·문서 표·명령이다(소멸: 명령 → 표 해제 → 문서 → World → 등록).
struct TextFixture {
    TextFixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<TextProbeActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "TextCommands";
        desc.context = {0x54455854ull, 1};
        desc.timeStep = {TextFrameSeconds, 0.25, 8};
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

    ~TextFixture() {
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

    CommandHeader Header() noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document->Id();
        header.expectedRevision = AnyRevision;
        return header;
    }

    ObjectHandle MakeProbe() noexcept {
        auto actor = world->SpawnActor<TextProbeActor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<CommandTextProbeComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    CommandResult Set(Span<const ObjectHandle> targets, StringView text,
                      Span<const TextEditRequest> each) noexcept {
        PropertyPathBuffer path;
        if (!ParsePropertyPath(world->Objects(), world->Access(), targets[0], text, path)) {
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            return failed;
        }

        return commands.SetText(Header(), targets, path.View(), each);
    }

    CommandResult Set(Span<const ObjectHandle> targets, StringView text,
                      const TextEditRequest& request) noexcept {
        return Set(targets, text, Span<const TextEditRequest>(&request, 1));
    }

    CommandResult Set(ObjectHandle target, StringView text,
                      const TextEditRequest& request) noexcept {
        const ObjectHandle targets[] = {target};
        return Set(targets, text, request);
    }

    template <class Body>
    void WithProbe(ObjectHandle probe, Body&& body) noexcept {
        (void)world->With<CommandTextProbeComponent>(
            probe, [&](CommandTextProbeComponent& value) noexcept {
                body(value);
                return Result<void>::Success();
            });
    }

    TextShape Label(ObjectHandle probe) noexcept {
        TextShape shape(allocator);
        WithProbe(probe, [&](CommandTextProbeComponent& value) noexcept {
            shape = ShapeOf(value.label, allocator);
        });
        return shape;
    }

    TextShape Caption(ObjectHandle probe) noexcept {
        TextShape shape(allocator);
        WithProbe(probe, [&](CommandTextProbeComponent& value) noexcept {
            shape = ShapeOf(value.caption, allocator);
        });
        return shape;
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

TextEditRequest AssetRequest(StringView source) noexcept {
    return TextEditRequest{.form = TextEditForm::Asset, .source = source, .key = {}};
}

bool RejectedAs(const CommandResult& result, CommandIssue issue, ErrorCode error) noexcept {
    return result.status == CommandStatus::Rejected && result.issue == issue &&
           result.error == error;
}

} // namespace

// 처음 확정은 새 무작위 id와 원문 파생 revision이고, 원문 편집은 id를 둔다. 같은 값은 기록이
// 없고, undo는 이전 Text(id 포함)로 돌린다. 빈 원문은 빈 Text다.
TEST(EditCommandsText_IssuesAndKeepsIds) {
    TextFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    CHECK(fixture.Label(probe).form == TextPersistentForm::Empty);

    auto first = fixture.Set(probe, "label", AssetRequest("Hello {Name}"));
    CHECK(first.IsSuccess() && first.outcome.written == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Text"));
    const TextShape hello = fixture.Label(probe);
    CHECK(hello.form == TextPersistentForm::Localized);
    CHECK(hello.id != TextId{});
    CHECK(hello.source.View() == "Hello {Name}");
    CHECK(hello.revision == CodeTextSourceRevision("Hello {Name}"));

    CHECK(fixture.Set(probe, "label", AssetRequest("Hi {Name}")).IsSuccess());
    const TextShape hi = fixture.Label(probe);
    CHECK(hi.id == hello.id);
    CHECK(hi.source.View() == "Hi {Name}");
    CHECK(hi.revision == CodeTextSourceRevision("Hi {Name}"));

    const usize records = fixture.History().UndoCount();
    CHECK(fixture.Set(probe, "label", AssetRequest("Hi {Name}")).IsSuccess());
    CHECK(fixture.History().UndoCount() == records);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    const TextShape undone = fixture.Label(probe);
    CHECK(undone.id == hello.id && undone.source.View() == "Hello {Name}");

    CHECK(fixture.Set(probe, "label", AssetRequest("")).IsSuccess());
    CHECK(fixture.Label(probe).form == TextPersistentForm::Empty);

    // 다른 형태에서 바꾸면 새 id다(Invariant → Asset).
    const TextEditRequest plain{.form = TextEditForm::Invariant, .source = "Plain", .key = {}};
    CHECK(fixture.Set(probe, "label", plain).IsSuccess());
    CHECK(fixture.Set(probe, "label", AssetRequest("Plain")).IsSuccess());
    const TextShape localized = fixture.Label(probe);
    CHECK(localized.form == TextPersistentForm::Localized && localized.id != hello.id);
}

// 같은 패키지 안에서 같은 id를 쓰는 다른 자리가 있으면 고친 자리가 새 id를 받고(다른 자리는
// 그대로), 여러 대상이 같은 id면 앞 대상이 id를 둔다. 배열 원소 자리도 같다.
TEST(EditCommandsText_SharedIdsGetNewIds) {
    TextFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe();
    const ObjectHandle second = fixture.MakeProbe();
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(fixture.Set(first, "label", AssetRequest("Start")).IsSuccess());
    const TextShape start = fixture.Label(first);

    // 같은 객체 안 복사본(caption = label).
    fixture.WithProbe(first, [](CommandTextProbeComponent& value) noexcept {
        value.caption = value.label.Clone();
    });
    REQUIRE(fixture.Caption(first).id == start.id);
    CHECK(fixture.Set(first, "label", AssetRequest("Edited")).IsSuccess());
    CHECK(fixture.Label(first).id != start.id);
    CHECK(fixture.Caption(first).id == start.id);
    CHECK(fixture.Caption(first).source.View() == "Start");

    // 두 대상이 같은 id: 앞 대상이 둔다.
    const TextShape shared = fixture.Caption(first);
    fixture.WithProbe(first, [](CommandTextProbeComponent& value) noexcept {
        value.label = value.caption.Clone();
        value.caption = Text{};
    });
    Text copy;
    fixture.WithProbe(
        first, [&](CommandTextProbeComponent& value) noexcept { copy = value.label.Clone(); });
    fixture.WithProbe(
        second, [&](CommandTextProbeComponent& value) noexcept { value.label = copy.Clone(); });
    const ObjectHandle both[] = {first, second};
    auto together = fixture.Set(both, "label", AssetRequest("Together"));
    CHECK(together.IsSuccess() && together.outcome.written == 2);
    CHECK(fixture.Label(first).id == shared.id);
    CHECK(fixture.Label(second).id != shared.id);
    CHECK(fixture.Label(second).id != TextId{});
    CHECK(fixture.Label(second).source.View() == "Together");

    // 같은 패키지(한 actor의 두 컴포넌트)에서 같은 id를 쥔 Keep 대상의 자리는 남으므로 고친
    // 대상이 새 id를 받는다.
    auto owner = fixture.world->SpawnActor<TextProbeActor>();
    REQUIRE(owner.IsOk());
    auto left = fixture.world->AddComponent<CommandTextProbeComponent>(owner.Value());
    auto right = fixture.world->AddComponent<CommandTextProbeComponent>(owner.Value());
    REQUIRE(left.IsOk() && right.IsOk());
    const TextShape held = fixture.Label(first);
    fixture.WithProbe(
        first, [&](CommandTextProbeComponent& value) noexcept { copy = value.label.Clone(); });
    fixture.WithProbe(left.Value(), [&](CommandTextProbeComponent& value) noexcept {
        value.label = copy.Clone();
    });
    fixture.WithProbe(right.Value(), [&](CommandTextProbeComponent& value) noexcept {
        value.label = copy.Clone();
    });
    const ObjectHandle pair[] = {left.Value(), right.Value()};
    const TextEditRequest keepRight[] = {
        AssetRequest("Mine"),
        {.form = TextEditForm::Keep, .source = {}, .key = {}},
    };
    auto kept = fixture.Set(pair, "label", Span<const TextEditRequest>(keepRight));
    CHECK(kept.IsSuccess() && kept.outcome.written == 1);
    CHECK(fixture.Label(left.Value()).id != held.id);
    CHECK(fixture.Label(left.Value()).source.View() == "Mine");
    CHECK(fixture.Label(right.Value()).id == held.id);
    // 둘 다 고치면 앞 대상이 id를 둔다(같은 패키지의 자리가 모두 이번 명령의 자리).
    fixture.WithProbe(left.Value(), [&](CommandTextProbeComponent& value) noexcept {
        value.label = copy.Clone();
    });
    const TextEditRequest editBoth[] = {AssetRequest("Left"), AssetRequest("Right")};
    CHECK(fixture.Set(pair, "label", Span<const TextEditRequest>(editBoth)).IsSuccess());
    CHECK(fixture.Label(left.Value()).id == held.id);
    CHECK(fixture.Label(right.Value()).id != held.id);

    // 배열 원소.
    fixture.WithProbe(second, [](CommandTextProbeComponent& value) noexcept {
        CHECK(value.lines.TryEmplaceBack().IsOk());
    });
    CHECK(fixture.Set(second, "lines[0]", AssetRequest("Line")).IsSuccess());
    fixture.WithProbe(second, [&](CommandTextProbeComponent& value) noexcept {
        const TextShape line = ShapeOf(value.lines[0], fixture.allocator);
        CHECK(line.form == TextPersistentForm::Localized && line.source.View() == "Line");
    });
}

// 물려받은 Text(Docs/Design/Localization 6.4절 "LZ5c2b"): World 문서 hook이 지금 id를 물려받은
// id로 답하면 혼자 쥔 id라도 새 id, 다른 id로 답하면 id 유지, hook 오류는 명령 실패(그 오류)·값
// 그대로, hook을 떼면 LZ5c1 판정 그대로다. 새 id를 받을 대상(처음 확정·여러 대상 중 같은 id의 뒤
// 대상·같은 패키지의 다른 자리가 같은 id를 쥔 대상)과 Invariant·Code 요청에는 hook을 부르지 않는다.
TEST(EditCommandsText_InheritedIdsGetNewIds) {
    struct Inherited {
        static Result<Guid> Query(void* context, const World&, ObjectHandle target,
                                  PropertyPath path) noexcept {
            auto* self = static_cast<Inherited*>(context);
            ++self->calls;
            self->target = target;
            self->steps = path.steps.Size();
            if (self->failure != ErrorCode::None) {
                return Result<Guid>::Failure(self->failure);
            }

            return Result<Guid>::Success(self->answer);
        }

        Guid answer{};
        ErrorCode failure = ErrorCode::None;
        uint32 calls = 0;
        ObjectHandle target;
        usize steps = 0;
    };

    // 물려받은 값과 무관한 id다(유지 판정의 음성).
    constexpr Guid UnrelatedId{0x1d, 0x2c};
    // hook 수명이 문서보다 길게 fixture 앞에 둔다.
    Inherited inherited;
    TextRegistryScope registryScope;
    TextFixture fixture;
    REQUIRE(fixture.Start());
    const CodeTextSource entries[] = {{"TextCommand.Ok", "OK"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    fixture.document->SetInheritedTextHook({&Inherited::Query, &inherited});

    // 처음 확정은 새 id라 묻지 않는다.
    REQUIRE(fixture.Set(probe, "label", AssetRequest("Hello")).IsSuccess());
    CHECK(inherited.calls == 0u);
    const TextShape hello = fixture.Label(probe);
    REQUIRE(hello.id != TextId{});

    // 지금 id가 물려받은 id면 혼자 쥐어도 새 id다.
    inherited.answer = hello.id;
    CHECK(fixture.Set(probe, "label", AssetRequest("Hello again")).IsSuccess());
    CHECK(inherited.calls == 1u && inherited.target == probe && inherited.steps == 1u);
    const TextShape again = fixture.Label(probe);
    CHECK(again.id != TextId{} && again.id != hello.id && again.source.View() == "Hello again");

    // 다른 id로 답하면 둔다.
    inherited.answer = UnrelatedId;
    CHECK(fixture.Set(probe, "label", AssetRequest("Third")).IsSuccess());
    CHECK(inherited.calls == 2u && fixture.Label(probe).id == again.id);

    // 질의 오류는 명령 실패(hook의 오류 그대로)이고 값·기록은 그대로다.
    inherited.failure = ErrorCode::NotFound;
    const usize records = fixture.History().UndoCount();
    auto failed = fixture.Set(probe, "label", AssetRequest("Fourth"));
    CHECK(inherited.calls == 3u);
    CHECK(failed.status == CommandStatus::Failed && failed.error == ErrorCode::NotFound);
    CHECK(fixture.Label(probe).source.View() == "Third" && fixture.Label(probe).id == again.id);
    CHECK(fixture.History().UndoCount() == records);
    inherited.failure = ErrorCode::None;

    // Invariant·Code 요청은 묻지 않는다(hook이 지금 id로 답하게 둬도).
    inherited.answer = again.id;
    const TextEditRequest plain{.form = TextEditForm::Invariant, .source = "Plain", .key = {}};
    const TextEditRequest code{.form = TextEditForm::Code, .source = {}, .key = "TextCommand.Ok"};
    CHECK(fixture.Set(probe, "caption", plain).IsSuccess());
    CHECK(fixture.Set(probe, "caption", code).IsSuccess());
    CHECK(inherited.calls == 3u);
    inherited.answer = UnrelatedId;

    // 여러 대상 중 같은 id의 뒤 대상은 묻지 않고 새 id다(앞 대상만 묻는다).
    const ObjectHandle other = fixture.MakeProbe();
    REQUIRE(!other.IsNull());
    Text copy;
    fixture.WithProbe(
        probe, [&](CommandTextProbeComponent& value) noexcept { copy = value.label.Clone(); });
    fixture.WithProbe(
        other, [&](CommandTextProbeComponent& value) noexcept { value.label = copy.Clone(); });
    const ObjectHandle both[] = {probe, other};
    CHECK(fixture.Set(both, "label", AssetRequest("Both")).IsSuccess());
    CHECK(inherited.calls == 4u && inherited.target == probe);
    CHECK(fixture.Label(probe).id == again.id && fixture.Label(other).id != again.id);

    // 같은 패키지(같은 객체의 caption)의 다른 자리가 같은 id를 쥐면 묻지 않고 새 id다.
    fixture.WithProbe(probe, [](CommandTextProbeComponent& value) noexcept {
        value.caption = value.label.Clone();
    });
    CHECK(fixture.Set(probe, "label", AssetRequest("Shared")).IsSuccess());
    CHECK(inherited.calls == 4u);
    CHECK(fixture.Label(probe).id != again.id && fixture.Caption(probe).id == again.id);
    const TextShape shared = fixture.Label(probe);

    // hook을 떼면 묻지 않는다(LZ5c1 판정 그대로 — 혼자 쥔 id는 둔다).
    fixture.document->SetInheritedTextHook({});
    inherited.answer = shared.id;
    CHECK(fixture.Set(probe, "label", AssetRequest("Detached")).IsSuccess());
    CHECK(inherited.calls == 4u && fixture.Label(probe).id == shared.id);
}

// Invariant·Code 형태와 거부: 서식 오류·없는 키·키 문법·Text가 아닌 자리·편집할 수 없는 자리는
// 쓰지 않는다(기록 수 그대로).
TEST(EditCommandsText_FormsAndRejections) {
    TextRegistryScope registryScope;
    TextFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    REQUIRE(!probe.IsNull());
    const CodeTextSource entries[] = {{"TextCommand.Ok", "OK"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));

    const TextEditRequest plain{.form = TextEditForm::Invariant, .source = "{raw", .key = {}};
    CHECK(fixture.Set(probe, "label", plain).IsSuccess());
    const TextShape invariant = fixture.Label(probe);
    CHECK(invariant.form == TextPersistentForm::Invariant && invariant.source.View() == "{raw");

    const TextEditRequest code{.form = TextEditForm::Code, .source = {}, .key = "TextCommand.Ok"};
    CHECK(fixture.Set(probe, "caption", code).IsSuccess());
    const TextShape picked = fixture.Caption(probe);
    CHECK(picked.form == TextPersistentForm::CodeLiteral);
    CHECK(picked.key.View() == "TextCommand.Ok" && picked.source.View() == "OK");

    const usize records = fixture.History().UndoCount();
    CHECK(RejectedAs(fixture.Set(probe, "label", AssetRequest("Broken {")),
                     CommandIssue::InvalidValue, ErrorCode::InvalidArgument));
    const TextEditRequest missing{.form = TextEditForm::Code, .source = {}, .key = "Text.Gone"};
    CHECK(RejectedAs(fixture.Set(probe, "label", missing), CommandIssue::InvalidValue,
                     ErrorCode::NotFound));
    const TextEditRequest badKey{.form = TextEditForm::Code, .source = {}, .key = "bad key"};
    CHECK(RejectedAs(fixture.Set(probe, "label", badKey), CommandIssue::InvalidValue,
                     ErrorCode::InvalidArgument));
    const TextEditRequest badForm{.form = static_cast<TextEditForm>(9), .source = "x", .key = {}};
    CHECK(RejectedAs(fixture.Set(probe, "label", badForm), CommandIssue::InvalidValue,
                     ErrorCode::InvalidArgument));
    CHECK(RejectedAs(fixture.Set(probe, "count", AssetRequest("Number")),
                     CommandIssue::TypeMismatch, ErrorCode::TypeMismatch));
    CHECK(fixture.Set(probe, "shownOnly", AssetRequest("Shown")).status == CommandStatus::Rejected);
    CHECK(fixture.History().UndoCount() == records);
    CHECK(fixture.Label(probe).source.View() == "{raw");
}

// 대상마다 요청을 주면 형태가 섞인 선택을 한 번에 고친다(기록 하나). 요청 수가 1도 대상 수도
// 아니면 거부하고, 대상별 요청의 거부는 그 대상 번호를 담는다.
TEST(EditCommandsText_PerTargetRequests) {
    TextRegistryScope registryScope;
    TextFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe();
    const ObjectHandle second = fixture.MakeProbe();
    const ObjectHandle third = fixture.MakeProbe();
    REQUIRE(!first.IsNull() && !second.IsNull() && !third.IsNull());
    const CodeTextSource entries[] = {{"TextCommand.Ok", "OK"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));

    const ObjectHandle all[] = {first, second, third};
    const TextEditRequest mixed[] = {
        {.form = TextEditForm::Invariant, .source = "Raw", .key = {}},
        AssetRequest("Hello"),
        {.form = TextEditForm::Code, .source = {}, .key = "TextCommand.Ok"},
    };
    const usize before = fixture.History().UndoCount();
    auto set = fixture.Set(all, "label", Span<const TextEditRequest>(mixed));
    CHECK(set.IsSuccess() && set.outcome.written == 3);
    CHECK(fixture.History().UndoCount() == before + 1);
    CHECK(fixture.Label(first).form == TextPersistentForm::Invariant);
    CHECK(fixture.Label(first).source.View() == "Raw");
    CHECK(fixture.Label(second).form == TextPersistentForm::Localized);
    CHECK(fixture.Label(second).source.View() == "Hello");
    CHECK(fixture.Label(third).form == TextPersistentForm::CodeLiteral);
    CHECK(fixture.Label(third).key.View() == "TextCommand.Ok");

    // 같은 값을 되풀이하는 대상과 Keep 대상은 쓰지 않는다(written은 바뀐 대상만).
    const TextEditRequest again[] = {
        {.form = TextEditForm::Invariant, .source = "Raw", .key = {}},
        AssetRequest("Hello again"),
        {.form = TextEditForm::Keep, .source = {}, .key = {}},
    };
    auto partial = fixture.Set(all, "label", Span<const TextEditRequest>(again));
    CHECK(partial.IsSuccess() && partial.outcome.written == 1);
    CHECK(fixture.Label(second).source.View() == "Hello again");
    CHECK(fixture.Label(third).form == TextPersistentForm::CodeLiteral);

    // 모두 Keep이면 기록이 없다.
    const usize kept = fixture.History().UndoCount();
    const TextEditRequest keep{.form = TextEditForm::Keep, .source = {}, .key = {}};
    CHECK(fixture.Set(all, "label", keep).IsSuccess());
    CHECK(fixture.History().UndoCount() == kept);

    const usize records = fixture.History().UndoCount();
    const TextEditRequest two[] = {AssetRequest("A"), AssetRequest("B")};
    auto counted = fixture.Set(all, "label", Span<const TextEditRequest>(two));
    CHECK(RejectedAs(counted, CommandIssue::InvalidValue, ErrorCode::InvalidArgument));
    CHECK(counted.targetIndex == NoTargetIndex);

    const TextEditRequest broken[] = {
        AssetRequest("Fine"),
        {.form = TextEditForm::Code, .source = {}, .key = "Text.Gone"},
        AssetRequest("Fine"),
    };
    auto missing = fixture.Set(all, "label", Span<const TextEditRequest>(broken));
    CHECK(RejectedAs(missing, CommandIssue::InvalidValue, ErrorCode::NotFound));
    CHECK(missing.targetIndex == 1);

    auto shared = fixture.Set(all, "label", AssetRequest("Broken {"));
    CHECK(RejectedAs(shared, CommandIssue::InvalidValue, ErrorCode::InvalidArgument));
    CHECK(shared.targetIndex == NoTargetIndex);
    CHECK(fixture.History().UndoCount() == records);
    CHECK(fixture.Label(first).source.View() == "Raw");
}

} // namespace text_command_tests_file

#endif
