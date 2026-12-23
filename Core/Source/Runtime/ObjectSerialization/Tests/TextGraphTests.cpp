#include <ReflectionTestFixtures/TextFieldFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/Loc.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextHistory.h>
#include <Object/FieldValueSame.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <Serialization/TextWire.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"

// 리플렉션 B9l Text PROPERTY 시험이다(Docs/Design/ReflectionExtensions.ko.md 13절, 17절 B9l 항목,
// fixture ReflectionTestFixtures/TextFieldFixture.h): 세 형태(비어 있음·Invariant·Localized)의
// 필드·Array 원소·정적 배열 원소·Map 값·struct 멤버 왕복과 다시 저장한 byte 같음, Text::Localized
// 거부 집합과 ReadTextWire·WriteTextWire 거부 집합의 대조, 조합 문구(Format·Integer — Docs/Design/
// Localization 4.9절 LZ7) 왕복, 메타데이터 문구 encode Unsupported, 원문 한도, 2단계 할당 실패
// rollback, FieldValue 읽기·Registry 사이 복사의 노드 공유(원래 allocator 해제 뒤에도 유효), 경로
// 쓰기.
using namespace rocks;
namespace text_graph_tests_file {

using reflection_fixture::TextFieldCaption;
using reflection_fixture::TextFieldHolder;

namespace {

constexpr TextId TitleId{0x7458, 1};
constexpr TextId LineId{0x7458, 2};
// 저장 hook이 바꿔 쓰는 id다.
constexpr TextId NewTitleId{0x7459, 1};
constexpr TextId NewLineId{0x7459, 2};

const FieldSchema& SchemaField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field;
        }
    }

    platform::Fatal("fixture field missing");
}

Guid FieldOf(StringView name) noexcept {
    return SchemaField(GeneratedType<TextFieldHolder>::Schema(), name).id;
}

bool RegisterFixture(TypeRegistry& types) noexcept {
    return GeneratedType<TextFieldCaption>::Register(types).IsOk() &&
           GeneratedType<TextFieldHolder>::Register(types).IsOk();
}

RootRef<TextFieldHolder> New(ObjectRegistry& objects) noexcept {
    auto created =
        objects.NewObject<TextFieldHolder>(objects.OwnerAccess(), TypeIdOf<TextFieldHolder>());
    if (!created) {
        platform::Fatal("test object creation failed");
    }

    return Move(created.Value());
}

template <class Edit>
void With(ObjectRegistry& objects, ObjectHandle handle, Edit&& edit) noexcept {
    auto borrowed = objects.Resolve<TextFieldHolder>(objects.OwnerAccess(), handle);
    REQUIRE(borrowed);
    auto value = borrowed.Value().Get();
    REQUIRE(value);
    edit(*value.Value());
}

// 시험 데이터 Text다. 노드는 문구 allocator에 있다(Docs/Design/Localization 4.8절) — allocator
// 인자는 부르는 자리의 형태를 맞추려고 받고 쓰지 않는다.
Text MakeInvariant(Allocator&, StringView source) noexcept {
    return Text::FromValue(source);
}

Text MakeLocalized(Allocator&, TextId id, uint64 revision, StringView source) noexcept {
    auto made = Text::Localized(id, revision, source);
    if (!made) {
        platform::Fatal("test text creation failed");
    }

    return Move(made.Value());
}

// text의 영속 형태가 기대와 같은지다.
bool HasForm(const Text& text, TextPersistentForm form, StringView source, TextId id = {},
             uint64 revision = 0) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.form == form && view.source == source &&
           view.id == id && view.sourceRevision == revision;
}

// 모든 Text 자리를 채운다: title = Localized(TitleId, 3, "Title"), note 비어 있음, lines =
// [Invariant "a", 비어 있음, Localized(LineId, 9, "b")], fixed = [Invariant "f", 비어 있음], byKey
// = {1: Invariant "x", 2: Localized(LineId, 9, "y")}, caption = {Invariant "cap", 4}.
void Fill(ObjectRegistry& objects, ObjectHandle holder) noexcept {
    Allocator& allocator = objects.ObjectAllocator();
    With(objects, holder, [&](TextFieldHolder& value) noexcept {
        value.title = MakeLocalized(allocator, TitleId, 3, "Title");
        REQUIRE(value.lines.TryPushBack(MakeInvariant(allocator, "a")));
        REQUIRE(value.lines.TryPushBack(Text()));
        REQUIRE(value.lines.TryPushBack(MakeLocalized(allocator, LineId, 9, "b")));
        value.fixed[0] = MakeInvariant(allocator, "f");
        REQUIRE(value.byKey.Insert(1u, MakeInvariant(allocator, "x")));
        REQUIRE(value.byKey.Insert(2u, MakeLocalized(allocator, LineId, 9, "y")));
        value.caption.label = MakeInvariant(allocator, "cap");
        value.caption.order = 4;
    });
}

void CheckFilled(ObjectRegistry& objects, ObjectHandle holder) noexcept {
    With(objects, holder, [](TextFieldHolder& value) noexcept {
        CHECK(HasForm(value.title, TextPersistentForm::Localized, "Title", TitleId, 3));
        CHECK(!value.note.IsValid());
        REQUIRE(value.lines.Size() == 3);
        CHECK(HasForm(value.lines[0], TextPersistentForm::Invariant, "a"));
        CHECK(!value.lines[1].IsValid());
        CHECK(HasForm(value.lines[2], TextPersistentForm::Localized, "b", LineId, 9));
        CHECK(HasForm(value.fixed[0], TextPersistentForm::Invariant, "f"));
        CHECK(!value.fixed[1].IsValid());
        REQUIRE(value.byKey.Count() == 2);
        CHECK(value.byKey.Find(1u) &&
              HasForm(*value.byKey.Find(1u), TextPersistentForm::Invariant, "x"));
        CHECK(value.byKey.Find(2u) &&
              HasForm(*value.byKey.Find(2u), TextPersistentForm::Localized, "y", LineId, 9));
        CHECK(HasForm(value.caption.label, TextPersistentForm::Invariant, "cap"));
        CHECK(value.caption.order == 4u);
    });
}

// title 필드 payload가 content인 TextFieldHolder 그래프다.
Array<uint8> TitleGraph(Allocator& allocator, Span<const uint8> content) noexcept {
    RecordBuilder record(allocator, TypeIdOf<TextFieldHolder>(), TypeOf<TextFieldHolder>().version);
    if (!record.AddField(FieldOf("title"), static_cast<uint32>(WireType::Text), content)) {
        platform::Fatal("test record field add failed");
    }

    auto built = record.Build();
    if (!built) {
        platform::Fatal("test record build failed");
    }

    auto graph = test::graph::Single(allocator, TypeIdOf<TextFieldHolder>(), built.Value().View());
    if (!graph) {
        platform::Fatal("test graph build failed");
    }

    return Move(graph.Value());
}

// 원문 한도(TextCreateLimits 기본 maxSourceBytes)보다 1 byte 긴 ASCII 원문이다.
Array<char> OversizedSource(Allocator& allocator) noexcept {
    Array<char> big(allocator);
    if (!big.TryResize(TextCreateLimits{}.maxSourceBytes + 1)) {
        platform::Fatal("test buffer allocation failed");
    }

    for (usize index = 0; index < big.Size(); ++index) {
        big[index] = 'a';
    }

    return big;
}

FieldValue TextValue(Allocator& allocator, Text text) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Text;
    value.text = Move(text);
    return value;
}

// 지정한 할당 직전에 콜백을 한 번 부르는 allocator다(경로 쓰기 재진입 시험 — B9j–B9m 묶음 리뷰 I2).
class ReentryAllocator final : public Allocator {
public:
    explicit ReentryAllocator(Allocator& backing) noexcept : backing_(backing) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        if (hook) {
            auto run = hook;
            hook = nullptr;
            run(context);
        }

        return backing_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return backing_.Deallocate(address);
    }

    void (*hook)(void*) noexcept = nullptr;
    void* context = nullptr;

private:
    Allocator& backing_;
};

// 재진입 콜백이 같은 자리를 지우거나 쓰려 한 결과다.
struct Reentry {
    ObjectRegistry* objects = nullptr;
    ObjectHandle owner{};
    PropertyPath target{};
    PropertyPath container{};
    Allocator* scratch = nullptr;
    ErrorCode written = ErrorCode::None;
    ErrorCode removed = ErrorCode::None;
};

void Reenter(void* context) noexcept {
    Reentry& probe = *static_cast<Reentry*>(context);
    FieldValue other = TextValue(*probe.scratch, MakeInvariant(*probe.scratch, "intruder"));
    auto written =
        PathWrite(*probe.objects, probe.objects->OwnerAccess(), probe.owner, probe.target, other);
    probe.written = written ? ErrorCode::None : written.Error();
    if (probe.container.steps.Size() != 0) {
        auto removed = PathRemoveElement(*probe.objects, probe.objects->OwnerAccess(), probe.owner,
                                         probe.container);
        probe.removed = removed ? ErrorCode::None : removed.Error();
    }
}

} // namespace

// Text 경로 쓰기(Array 원소·struct 멤버·정적 배열 원소)는 노드를 공유해 객체 allocator에서 할당하지
// 않는다(Docs/Design/Localization 4.8절): 할당 콜백이 불리지 않아 재진입할 자리가 없고, 바깥 쓰기가
// 그대로 게시된다(옛 B9j–B9m 묶음 리뷰 I2의 재진입 경로가 사라졌다).
TEST(TextGraph_PathWritesDoNotAllocate) {
    SystemAllocator backing;
    ReentryAllocator hooked(backing);
    TypeRegistry types(backing);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(hooked, types, {0x5447, 9});
        RootRef<TextFieldHolder> holder = New(objects);
        const ObjectHandle handle = holder.Handle();
        PathStep line[] = {{FieldOf("lines"), 0, PathSelector::Index}};
        const FieldValue first = TextValue(backing, MakeInvariant(backing, "first"));
        REQUIRE(
            PathInsertElement(objects, objects.OwnerAccess(), handle, PropertyPath{line}, &first));
        const Guid captionLabel =
            SchemaField(GeneratedType<TextFieldCaption>::Schema(), "label").id;
        const PathStep label[] = {{FieldOf("caption")}, {captionLabel}};
        const PathStep fixed[] = {{FieldOf("fixed"), 1, PathSelector::Index}};
        const PropertyPath targets[] = {PropertyPath{line}, PropertyPath{label},
                                        PropertyPath{fixed}};
        for (const PropertyPath& target : targets) {
            Reentry probe;
            probe.objects = &objects;
            probe.owner = handle;
            probe.target = target;
            probe.container = target.steps.Data() == line ? PropertyPath{line} : PropertyPath{};
            probe.scratch = &backing;
            hooked.context = &probe;
            hooked.hook = &Reenter;
            const FieldValue replacement =
                TextValue(backing, MakeLocalized(backing, TitleId, 4, "outer"));
            REQUIRE(PathWrite(objects, objects.OwnerAccess(), handle, target, replacement));
            CHECK(hooked.hook != nullptr);
            CHECK(probe.written == ErrorCode::None && probe.removed == ErrorCode::None);
            hooked.hook = nullptr;
            FieldValue read(backing);
            REQUIRE(PathRead(objects, objects.OwnerAccess(), handle, target, read));
            CHECK(HasForm(read.text, TextPersistentForm::Localized, "outer", TitleId, 4));
        }

        With(objects, handle,
             [](TextFieldHolder& value) noexcept { CHECK(value.lines.Size() == 1); });
        holder.Reset();
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// 세 형태가 모든 자리에서 왕복하고 다시 저장한 byte가 같다.
TEST(TextGraph_FormsRoundTripInEveryPosition) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry source(allocator, types, {0x5447, 1});
        ObjectRegistry target(allocator, types, {0x5447, 2});
        {
            RootRef<TextFieldHolder> holder = New(source);
            Fill(source, holder.Handle());
            auto saved = SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle());
            REQUIRE(saved);
            auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(),
                                          saved.Value().View());
            REQUIRE(loaded);
            CheckFilled(target, loaded.Value().Handle());
            auto again =
                SaveObjectGraph(allocator, target, target.OwnerAccess(), loaded.Value().Handle());
            REQUIRE(again);
            CHECK(test::graph::SameBytes(saved.Value().View(), again.Value().View()));
        }

        REQUIRE(source.Shutdown(source.OwnerAccess()));
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// 저장 hook SubstituteTextId다(Docs/Design/Localization 6.4절 "LZ5c2 구현 규칙"): 에셋 문구 id만
// 모든 자리(필드·Array 원소·Map 값)에서 바뀌고 원문·revision은 그대로, Invariant·빈 Text는 hook을
// 부르지 않는다. 원본 객체는 바뀌지 않는다. hook이 null id를 주면 InvalidArgument, 실패를 주면 그
// 오류다.
TEST(TextGraph_SaveHookSubstitutesAssetTextIds) {
    struct Identity final : FieldCodecHooks {};

    struct Substitute final : FieldCodecHooks {
        Result<Guid> SubstituteTextId(Guid id) noexcept override {
            ++calls;
            if (failure != ErrorCode::None) {
                return Result<Guid>::Failure(failure);
            }

            if (giveNull) {
                return Result<Guid>::Success(Guid{});
            }

            if (id == TitleId) {
                return Result<Guid>::Success(NewTitleId);
            }

            return Result<Guid>::Success(id == LineId ? NewLineId : id);
        }

        uint32 calls = 0;
        bool giveNull = false;
        ErrorCode failure = ErrorCode::None;
    };

    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry source(allocator, types, {0x5447, 1});
        ObjectRegistry target(allocator, types, {0x5447, 2});
        {
            RootRef<TextFieldHolder> holder = New(source);
            Fill(source, holder.Handle());
            // 정적 배열 원소·struct 멤버의 에셋 문구와 코드 문구(note)를 더한다.
            Allocator& objectAllocator = source.ObjectAllocator();
            With(source, holder.Handle(), [&](TextFieldHolder& value) noexcept {
                value.note = Loc("GraphTest.HookNote", "Hook note");
                value.fixed[1] = MakeLocalized(objectAllocator, TitleId, 3, "Title");
                value.caption.label = MakeLocalized(objectAllocator, LineId, 9, "cap");
            });
            Substitute hooks;
            ObjectGraphSaveOptions options;
            options.hooks = &hooks;
            auto saved =
                SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle(), options);
            REQUIRE(saved);
            // Localized 자리는 title·lines[2]·fixed[1]·byKey[2]·caption.label 다섯이다(코드 문구·
            // Invariant·빈 Text는 부르지 않는다).
            CHECK(hooks.calls == 5u);
            // 원본 객체는 그대로다.
            With(source, holder.Handle(), [](TextFieldHolder& value) noexcept {
                CHECK(HasForm(value.title, TextPersistentForm::Localized, "Title", TitleId, 3));
                CHECK(HasForm(value.fixed[1], TextPersistentForm::Localized, "Title", TitleId, 3));
                CHECK(
                    HasForm(value.caption.label, TextPersistentForm::Localized, "cap", LineId, 9));
            });
            auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(),
                                          saved.Value().View());
            REQUIRE(loaded);
            With(target, loaded.Value().Handle(), [&](TextFieldHolder& value) noexcept {
                CHECK(HasForm(value.title, TextPersistentForm::Localized, "Title", NewTitleId, 3));
                TextPersistentView note;
                CHECK(value.note.TryGetPersistentForm(note) &&
                      note.form == TextPersistentForm::CodeLiteral &&
                      note.key == StringView("GraphTest.HookNote"));
                REQUIRE(value.lines.Size() == 3);
                CHECK(HasForm(value.lines[0], TextPersistentForm::Invariant, "a"));
                CHECK(!value.lines[1].IsValid());
                CHECK(HasForm(value.lines[2], TextPersistentForm::Localized, "b", NewLineId, 9));
                CHECK(HasForm(value.fixed[0], TextPersistentForm::Invariant, "f"));
                CHECK(
                    HasForm(value.fixed[1], TextPersistentForm::Localized, "Title", NewTitleId, 3));
                REQUIRE(value.byKey.Find(2u) != nullptr);
                CHECK(HasForm(*value.byKey.Find(2u), TextPersistentForm::Localized, "y", NewLineId,
                              9));
                CHECK(HasForm(value.caption.label, TextPersistentForm::Localized, "cap", NewLineId,
                              9));
            });

            // hook 없는 저장과 기본 hook은 id를 그대로 쓴다.
            Identity identity;
            ObjectGraphSaveOptions plainOptions;
            plainOptions.hooks = &identity;
            auto plain = SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle(),
                                         plainOptions);
            auto bare = SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle());
            REQUIRE(plain && bare);
            CHECK(test::graph::SameBytes(plain.Value().View(), bare.Value().View()));

            Substitute nullHooks;
            nullHooks.giveNull = true;
            options.hooks = &nullHooks;
            CHECK(SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle(), options)
                      .Error() == ErrorCode::InvalidArgument);
            Substitute failing;
            failing.failure = ErrorCode::OutOfMemory;
            options.hooks = &failing;
            CHECK(SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle(), options)
                      .Error() == ErrorCode::OutOfMemory);
        }

        REQUIRE(source.Shutdown(source.OwnerAccess()));
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// 코드 문구(Loc)는 모든 자리에서 키 참조(CodeLiteral)로 저장되고, 읽으면 키로 지금 원문을 찾는다
// (Docs/Design/Localization 4.9절): 이 프로세스의 Loc이면 그 intern 노드, 등록부에 있으면 등록부
// 원문, 둘 다 없으면 저장된 원문이다. 다시 저장하면 같은 byte다.
TEST(TextGraph_CodeLiteralsRoundTripByKey) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry source(allocator, types, {0x5447, 8});
        RootRef<TextFieldHolder> holder = New(source);
        With(source, holder.Handle(), [&](TextFieldHolder& value) noexcept {
            value.title = Loc("GraphTest.Title", "Graph title");
            REQUIRE(value.lines.TryPushBack(Loc("GraphTest.Line", "Graph line")));
            REQUIRE(value.byKey.Insert(1u, Loc("GraphTest.Value", "Graph value")));
            value.caption.label = Loc("GraphTest.Caption", "Graph caption");
            // 코드에 없는(등록부에도 없는) 키는 저장된 원문으로 읽힌 코드 문구다.
            auto removed = Text::CodeLiteral("GraphTest.Removed", "Stored note");
            REQUIRE(removed);
            value.note = Move(removed.Value());
        });

        auto saved = SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle());
        REQUIRE(saved);
        holder.Reset();
        REQUIRE(source.Shutdown(source.OwnerAccess()));

        auto check = [&](ObjectRegistry& target, ObjectHandle handle, StringView note) noexcept {
            With(target, handle, [&](TextFieldHolder& value) noexcept {
                const Text title = Loc("GraphTest.Title", "Graph title");
                CHECK(value.title.IsIdentical(title, {.maxDepth = 1, .maxWork = 0}));
                REQUIRE(value.lines.Size() == 1);
                const Text line = Loc("GraphTest.Line", "Graph line");
                CHECK(value.lines[0].IsIdentical(line, {.maxDepth = 1, .maxWork = 0}));
                const Text caption = Loc("GraphTest.Caption", "Graph caption");
                CHECK(value.caption.label.IsIdentical(caption, {.maxDepth = 1, .maxWork = 0}));
                const Text mapped = Loc("GraphTest.Value", "Graph value");
                CHECK(value.byKey.Find(1u) &&
                      value.byKey.Find(1u)->IsIdentical(mapped, {.maxDepth = 1, .maxWork = 0}));
                TextPersistentView view;
                REQUIRE(value.note.TryGetPersistentForm(view));
                CHECK(view.form == TextPersistentForm::CodeLiteral &&
                      view.key == StringView("GraphTest.Removed") && view.source == note);
            });
        };

        {
            ObjectRegistry target(allocator, types, {0x5447, 9});
            {
                auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(),
                                              saved.Value().View());
                REQUIRE(loaded);
                check(target, loaded.Value().Handle(), "Stored note");
                auto again = SaveObjectGraph(allocator, target, target.OwnerAccess(),
                                             loaded.Value().Handle());
                REQUIRE(again);
                CHECK(test::graph::SameBytes(saved.Value().View(), again.Value().View()));
            }

            REQUIRE(target.Shutdown(target.OwnerAccess()));
        }

        // 원문 언어 데이터가 지금 원문을 주면 저장된 옛 원문 대신 그것이 보인다.
        const CodeTextSource registered[] = {{"GraphTest.Removed", "Current note"}};
        REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(registered)));
        {
            ObjectRegistry target(allocator, types, {0x5447, 10});
            {
                auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(),
                                              saved.Value().View());
                REQUIRE(loaded);
                check(target, loaded.Value().Handle(), "Current note");
            }

            REQUIRE(target.Shutdown(target.OwnerAccess()));
        }

        ClearCodeTextRegistry();
    }

    CHECK(types.Shutdown());
}

// wire가 받는 CodeLiteral 키(길이만 본다)라도 키 문법(Localization IsValidTextKey) 밖이면 복원
// 1단계가 CorruptData로 거부한다(2단계 적용이 실패하지 않게).
TEST(TextGraph_CodeLiteralRejectsKeysOutsideTheGrammar) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry target(allocator, types, {0x5447, 11});
        const StringView keys[] = {"Bad Key", "A..B", "\xED\x95\x9C"};
        for (const StringView key : keys) {
            ArchiveWriter content(allocator);
            REQUIRE(content.WriteU8(static_cast<uint8>(TextWireForm::CodeLiteral)));
            REQUIRE(content.WriteString(key));
            REQUIRE(content.WriteString("x"));
            const Array<uint8> graph = TitleGraph(allocator, content.View());
            auto loaded =
                LoadObjectGraph(allocator, target, types, target.OwnerAccess(), graph.View());
            CHECK(!loaded && loaded.Error() == ErrorCode::CorruptData);
            CHECK(target.Stats().liveObjects == 0);
        }

        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// Text::Localized의 거부 집합(textId 0·sourceRevision 0)과 Serialization ReadTextWire·
// WriteTextWire의 거부 집합이 같다(1.2절 B9a3 wire 규칙 — 의존 없이 두 곳에 둔 같은 규칙의 표류
// 방지).
TEST(TextGraph_LocalizedRejectionMatchesWireRules) {
    SystemAllocator allocator;
    const TextId ids[] = {TextId{}, TitleId};
    const uint64 revisions[] = {0, 1, NumericLimits<uint64>::Max()};
    for (const TextId id : ids) {
        for (const uint64 revision : revisions) {
            const bool created = Text::Localized(id, revision, "a").IsOk();

            ArchiveWriter written(allocator);
            TextWireValue wire;
            wire.form = TextWireForm::Localized;
            wire.source = "a";
            wire.textId = id;
            wire.sourceRevision = revision;
            const bool writes = WriteTextWire(written, wire).IsOk();

            ArchiveWriter raw(allocator);
            REQUIRE(raw.WriteU8(static_cast<uint8>(TextWireForm::Localized)));
            REQUIRE(raw.WriteGuid(id));
            REQUIRE(raw.WriteU64(revision));
            REQUIRE(raw.WriteString("a"));
            auto reader = ArchiveReader::Create(raw.View());
            REQUIRE(reader);
            const bool reads = ReadTextWire(reader.Value()).IsOk();

            CHECK(created == writes);
            CHECK(created == reads);
            CHECK(created == (id != TextId{} && revision != 0));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 조합 문구(Format·Integer 이력)는 모든 자리에서 이력째 왕복하고 다시 저장한 byte가 같다. 이력 안
// 에셋 문구의 id는 저장 hook이 바꾸지 않는다(다른 자리 문구의 참조다).
TEST(TextGraph_ComposedTextsRoundTripInEveryPosition) {
    struct CountingHooks final : FieldCodecHooks {
        Result<Guid> SubstituteTextId(Guid) noexcept override {
            ++calls;
            return Result<Guid>::Success(NewTitleId);
        }

        uint32 calls = 0;
    };

    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry source(allocator, types, {0x5447, 12});
        ObjectRegistry target(allocator, types, {0x5447, 13});
        {
            const Text pattern = Loc("GraphTest.Joined", "{Player} joined ({Count, number})");
            const Text player = MakeLocalized(allocator, TitleId, 3, "Player One");
            const Text joined = Text::Format(pattern, {{"Player", player}, {"Count", 1200}});
            RootRef<TextFieldHolder> holder = New(source);
            With(source, holder.Handle(), [&](TextFieldHolder& value) noexcept {
                value.title = joined.Clone();
                value.note = Text::Integer(-7);
                REQUIRE(value.lines.TryPushBack(MakeInvariant(allocator, "a")));
                REQUIRE(value.lines.TryPushBack(joined.Clone()));
                value.fixed[1] = joined.Clone();
                REQUIRE(value.byKey.Insert(1u, joined.Clone()));
                value.caption.label = joined.Clone();
            });
            CountingHooks hooks;
            ObjectGraphSaveOptions options;
            options.hooks = &hooks;
            auto saved =
                SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle(), options);
            REQUIRE(saved);
            CHECK(hooks.calls == 0u);
            auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(),
                                          saved.Value().View());
            REQUIRE(loaded);
            With(target, loaded.Value().Handle(), [&](TextFieldHolder& value) noexcept {
                CHECK(value.title.IsIdentical(joined));
                CHECK(value.note.IsIdentical(Text::Integer(-7)));
                REQUIRE(value.lines.Size() == 2);
                CHECK(HasForm(value.lines[0], TextPersistentForm::Invariant, "a"));
                CHECK(value.lines[1].IsIdentical(joined));
                CHECK(value.fixed[1].IsIdentical(joined));
                REQUIRE(value.byKey.Find(1u) != nullptr);
                CHECK(value.byKey.Find(1u)->IsIdentical(joined));
                CHECK(value.caption.label.IsIdentical(joined));
            });
            auto again =
                SaveObjectGraph(allocator, target, target.OwnerAccess(), loaded.Value().Handle());
            REQUIRE(again);
            CHECK(test::graph::SameBytes(saved.Value().View(), again.Value().View()));
        }

        REQUIRE(source.Shutdown(source.OwnerAccess()));
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// wire가 받는 이력(길이만 본다)이라도 안이 손상됐으면 복원 1단계가 CorruptData로 거부하고 객체를
// 남기지 않는다. 손상되지 않은 이력의 2단계 할당 실패는 그래프 전체를 되돌린다.
TEST(TextGraph_ComposedHistoryIsCheckedBeforeApplying) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry target(allocator, types, {0x5447, 14});
        const uint8 leafRoot[] = {1, 0, 0, 0, 0};
        const uint8 trailing[] = {5, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        const Span<const uint8> damaged[] = {leafRoot, trailing};
        const auto graphOf = [&](Span<const uint8> history) noexcept {
            ArchiveWriter content(allocator);
            TextWireValue wire;
            wire.form = TextWireForm::Composed;
            wire.history = history;
            if (!WriteTextWire(content, wire)) {
                platform::Fatal("test text wire write failed");
            }

            return TitleGraph(allocator, content.View());
        };
        for (const Span<const uint8> history : damaged) {
            const Array<uint8> graph = graphOf(history);
            auto loaded =
                LoadObjectGraph(allocator, target, types, target.OwnerAccess(), graph.View());
            CHECK(!loaded && loaded.Error() == ErrorCode::CorruptData);
            CHECK(target.Stats().liveObjects == 0);
        }

        const Text pattern = MakeInvariant(allocator, "{N} and {M}");
        Array<uint8> history(allocator);
        REQUIRE(WriteTextHistory(Text::Format(pattern, {{"N", 1}, {"M", 2}}), history));
        const Array<uint8> graph = graphOf(history.View());
        SystemAllocator textBacking;
        test::NFailAllocator textFailing(textBacking);
        bool succeeded = false;
        uint64 failures = 0;
        for (uint64 attempt = 1; attempt <= 256 && !succeeded; ++attempt) {
            ScopedTextAllocatorOverride scope(textFailing);
            textFailing.FailOnAttempt(attempt);
            auto loaded =
                LoadObjectGraph(allocator, target, types, target.OwnerAccess(), graph.View());
            textFailing.DisableFailure();
            if (loaded) {
                succeeded = true;
            } else {
                ++failures;
                CHECK(loaded.Error() == ErrorCode::OutOfMemory);
                CHECK(target.Stats().liveObjects == 0);
            }
        }

        CHECK(succeeded && failures > 0);
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// 단일 값 비교(대입 묶음의 바뀜 없음 판정)는 조합 문구를 이력 구조로 견준다.
TEST(TextGraph_SameFieldValueComparesComposedHistories) {
    SystemAllocator allocator;
    const Text pattern = MakeInvariant(allocator, "{N}");
    const FieldValue one = TextValue(allocator, Text::Format(pattern, {{"N", 1}}));
    const FieldValue oneAgain = TextValue(allocator, Text::Format(pattern, {{"N", 1}}));
    const FieldValue two = TextValue(allocator, Text::Format(pattern, {{"N", 2}}));
    const FieldValue leaf = TextValue(allocator, MakeInvariant(allocator, "{N}"));
    CHECK(SameFieldValue(one, oneAgain));
    CHECK(!SameFieldValue(one, two));
    // 저장 byte가 다른 숫자 종류는 보이는 글자가 같아도 다른 값이다.
    const FieldValue unsignedOne = TextValue(allocator, Text::Format(pattern, {{"N", uint32{1}}}));
    CHECK(!SameFieldValue(one, unsignedOne));
    CHECK(!SameFieldValue(one, leaf) && !SameFieldValue(leaf, one));
}

// 메타데이터 문구는 단독으로도 조합 문구 안에서도 저장하지 않는다(encode Unsupported). 원문 한도
// (1 MiB)를 넘는 Text는 저장도(CapacityExceeded) 복원도(CapacityExceeded) 하지 않는다.
TEST(TextGraph_MetadataTextsAndSourceLimit) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x5447, 3});
        {
            RootRef<TextFieldHolder> holder = New(objects);
            auto metadata = Text::Metadata(TitleId, "Health");
            REQUIRE(metadata);
            With(objects, holder.Handle(),
                 [&](TextFieldHolder& value) noexcept { value.title = metadata.Value().Clone(); });
            auto alone =
                SaveObjectGraph(allocator, objects, objects.OwnerAccess(), holder.Handle());
            CHECK(!alone && alone.Error() == ErrorCode::Unsupported);

            With(objects, holder.Handle(), [&](TextFieldHolder& value) noexcept {
                const Text pattern = MakeInvariant(allocator, "{N}");
                value.title.Reset();
                REQUIRE(value.lines.TryPushBack(Text::Format(pattern, {{"N", metadata.Value()}})));
            });
            auto inside =
                SaveObjectGraph(allocator, objects, objects.OwnerAccess(), holder.Handle());
            CHECK(!inside && inside.Error() == ErrorCode::Unsupported);

            // 저장 한도(TextCreateLimits 기본값)를 넘는 값이다. FromValue는 MaxTextSourceBytes까지
            // 받는다.
            const Array<char> big = OversizedSource(allocator);
            With(objects, holder.Handle(), [&](TextFieldHolder& value) noexcept {
                value.lines.Clear();
                Text large = Text::FromValue(StringView(big.Data(), big.Size()));
                value.title = Move(large);
            });
            auto tooLong =
                SaveObjectGraph(allocator, objects, objects.OwnerAccess(), holder.Handle());
            CHECK(!tooLong && tooLong.Error() == ErrorCode::CapacityExceeded);
        }

        // 복원 쪽: wire가 맞아도 원문이 한도를 넘으면 CapacityExceeded다.
        const Array<char> big = OversizedSource(allocator);
        ArchiveWriter payload(allocator);
        TextWireValue wire;
        wire.form = TextWireForm::Invariant;
        wire.source = StringView(big.Data(), big.Size());
        REQUIRE(WriteTextWire(payload, wire));
        auto graph = TitleGraph(allocator, payload.View());
        auto loaded =
            LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(), graph.View());
        CHECK(!loaded && loaded.Error() == ErrorCode::CapacityExceeded);
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// 2단계(게시)에서 Text 노드 할당이 실패하면 그래프 전체가 rollback된다(객체를 남기지 않는다).
TEST(TextGraph_ApplyAllocationFailureRollsBack) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry source(allocator, types, {0x5447, 4});
        RootRef<TextFieldHolder> holder = New(source);
        Fill(source, holder.Handle());
        auto saved = SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle());
        REQUIRE(saved);
        holder.Reset();
        REQUIRE(source.Shutdown(source.OwnerAccess()));

        // 객체 allocator의 할당 시도마다 한 번씩 실패시킨다: 실패는 OutOfMemory이고 객체를 남기지
        // 않으며, 실패 지점을 지나면 성공한다.
        test::NFailAllocator failing(allocator);
        bool succeeded = false;
        for (uint64 attempt = 1; attempt <= 4096 && !succeeded; ++attempt) {
            ObjectRegistry target(failing, types, {0x5447, 5});
            {
                failing.FailOnAttempt(attempt);
                auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(),
                                              saved.Value().View());
                failing.DisableFailure();
                if (loaded) {
                    CheckFilled(target, loaded.Value().Handle());
                    succeeded = true;
                } else {
                    CHECK(loaded.Error() == ErrorCode::OutOfMemory);
                    CHECK(target.Stats().liveObjects == 0);
                }
            }

            REQUIRE(target.Shutdown(target.OwnerAccess()));
        }

        CHECK(succeeded);
    }

    CHECK(types.Shutdown());
}

// 2단계(게시)에서 Text 노드 할당(문구 allocator)이 실패해도 그래프 전체가 rollback된다. 문구
// allocator 실패는 제품에서 Fatal이므로 시험 override 아래에서만 실패로 돌아온다(Docs/Design/
// Localization 4.8절).
TEST(TextGraph_TextAllocationFailureRollsBack) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry source(allocator, types, {0x5447, 6});
        RootRef<TextFieldHolder> holder = New(source);
        Fill(source, holder.Handle());
        auto saved = SaveObjectGraph(allocator, source, source.OwnerAccess(), holder.Handle());
        REQUIRE(saved);
        holder.Reset();
        REQUIRE(source.Shutdown(source.OwnerAccess()));

        // 문구 allocator의 할당 시도마다 한 번씩 실패시킨다. 바탕 allocator는 파괴 때 남은 할당을
        // 잡으므로 실패·성공 모두 노드를 남기지 않음을 함께 본다.
        SystemAllocator textBacking;
        test::NFailAllocator textFailing(textBacking);
        bool succeeded = false;
        uint64 failures = 0;
        for (uint64 attempt = 1; attempt <= 4096 && !succeeded; ++attempt) {
            ScopedTextAllocatorOverride scope(textFailing);
            ObjectRegistry target(allocator, types, {0x5447, 7});
            {
                textFailing.FailOnAttempt(attempt);
                auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(),
                                              saved.Value().View());
                textFailing.DisableFailure();
                if (loaded) {
                    CheckFilled(target, loaded.Value().Handle());
                    succeeded = true;
                } else {
                    ++failures;
                    CHECK(loaded.Error() == ErrorCode::OutOfMemory);
                    CHECK(target.Stats().liveObjects == 0);
                }
            }

            REQUIRE(target.Shutdown(target.OwnerAccess()));
        }

        CHECK(succeeded);
        // 실패 주입이 실제로 Text 할당에 닿았다(Fill이 Text 필드를 채운다).
        CHECK(failures > 0);
    }

    CHECK(types.Shutdown());
}

// FieldValue 읽기와 다른 Registry로의 쓰기는 노드를 공유한다(문구 allocator가 프로세스 수명 —
// Docs/Design/Localization 4.8절) — 원래 Registry(와 그 allocator)를 해제한 뒤에도 값이 유효하다.
TEST(TextGraph_FieldValueReadAndCrossRegistryCopyShareNodes) {
    SystemAllocator types_allocator;
    TypeRegistry types(types_allocator);
    REQUIRE(RegisterFixture(types));
    SystemAllocator reader;
    SystemAllocator targetObjects;
    {
        ObjectRegistry target(targetObjects, types, {0x5447, 7});
        RootRef<TextFieldHolder> copy = New(target);
        FieldValue read(reader);
        {
            SystemAllocator sourceObjects;
            {
                ObjectRegistry source(sourceObjects, types, {0x5447, 6});
                RootRef<TextFieldHolder> holder = New(source);
                Fill(source, holder.Handle());
                const PathStep title[] = {{FieldOf("title")}};
                REQUIRE(PathRead(source, source.OwnerAccess(), holder.Handle(), PropertyPath{title},
                                 read));
                holder.Reset();
                REQUIRE(source.Shutdown(source.OwnerAccess()));
            }

            CHECK(sourceObjects.Stats().liveAllocations == 0);
        }

        CHECK(read.kind == ValueKind::Text);
        CHECK(HasForm(read.text, TextPersistentForm::Localized, "Title", TitleId, 3));
        const PathStep title[] = {{FieldOf("title")}};
        REQUIRE(PathWrite(target, target.OwnerAccess(), copy.Handle(), PropertyPath{title}, read));
        read.text.Reset();
        CHECK(reader.Stats().liveAllocations == 0);
        With(target, copy.Handle(), [](TextFieldHolder& value) noexcept {
            CHECK(HasForm(value.title, TextPersistentForm::Localized, "Title", TitleId, 3));
        });
        copy.Reset();
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// 경로 쓰기: 필드·struct 멤버·Array 원소·정적 배열 원소·Map 값에 세 형태를 쓰고 읽는다. Text가
// 아닌 FieldValue는 TypeMismatch다.
TEST(TextGraph_PathWritesEveryPosition) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x5447, 8});
        RootRef<TextFieldHolder> holder = New(objects);
        const ObjectHandle handle = holder.Handle();
        const Guid captionLabel =
            SchemaField(GeneratedType<TextFieldCaption>::Schema(), "label").id;
        const PathStep note[] = {{FieldOf("note")}};
        const PathStep label[] = {{FieldOf("caption")}, {captionLabel}};
        const PathStep fixed[] = {{FieldOf("fixed"), 1, PathSelector::Index}};
        PathStep line[] = {{FieldOf("lines"), 0, PathSelector::Index}};
        // 단일 값 원소의 삽입은 값을 받는다(원소 allocator로 다시 만든다).
        const FieldValue inserted = TextValue(allocator, MakeInvariant(allocator, "i"));
        REQUIRE(PathInsertElement(objects, objects.OwnerAccess(), handle, PropertyPath{line},
                                  &inserted));
        With(objects, handle, [](TextFieldHolder& value) noexcept {
            REQUIRE(value.lines.Size() == 1);
            CHECK(HasForm(value.lines[0], TextPersistentForm::Invariant, "i"));
        });
        REQUIRE(PathWrite(objects, objects.OwnerAccess(), handle, PropertyPath{note},
                          TextValue(allocator, MakeInvariant(allocator, "n"))));
        REQUIRE(PathWrite(objects, objects.OwnerAccess(), handle, PropertyPath{label},
                          TextValue(allocator, MakeLocalized(allocator, TitleId, 2, "l"))));
        REQUIRE(PathWrite(objects, objects.OwnerAccess(), handle, PropertyPath{fixed},
                          TextValue(allocator, MakeInvariant(allocator, "s"))));
        REQUIRE(PathWrite(objects, objects.OwnerAccess(), handle, PropertyPath{line},
                          TextValue(allocator, MakeLocalized(allocator, LineId, 5, "e"))));
        With(objects, handle, [](TextFieldHolder& value) noexcept {
            CHECK(HasForm(value.note, TextPersistentForm::Invariant, "n"));
            CHECK(HasForm(value.caption.label, TextPersistentForm::Localized, "l", TitleId, 2));
            CHECK(HasForm(value.fixed[1], TextPersistentForm::Invariant, "s"));
            REQUIRE(value.lines.Size() == 1);
            CHECK(HasForm(value.lines[0], TextPersistentForm::Localized, "e", LineId, 5));
        });

        // 비어 있음 쓰기와 종류 불일치.
        REQUIRE(PathWrite(objects, objects.OwnerAccess(), handle, PropertyPath{note},
                          TextValue(allocator, Text())));
        With(objects, handle,
             [](TextFieldHolder& value) noexcept { CHECK(!value.note.IsValid()); });
        FieldValue wrong(allocator);
        wrong.kind = ValueKind::Utf8String;
        CHECK(!PathWrite(objects, objects.OwnerAccess(), handle, PropertyPath{note}, wrong));

        FieldValue read(allocator);
        REQUIRE(PathRead(objects, objects.OwnerAccess(), handle, PropertyPath{label}, read));
        CHECK(HasForm(read.text, TextPersistentForm::Localized, "l", TitleId, 2));
        holder.Reset();
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}
} // namespace text_graph_tests_file
