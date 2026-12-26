#include "TextAssignTestSupport.h"

#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/TextFieldFixture.generated.h>
#include <Localization/Loc.h>
#include <ReflectionText/TextJson.h>

// 리플렉션 B9l Text 값의 텍스트·JSON 시험이다(Docs/Design/ReflectionExtensions.ko.md 10.4·13절,
// fixture ReflectionTestFixtures/TextFieldFixture.h): 명령행은 Invariant 원문만(빈 텍스트는 비어
// 있음, Localized 출력은 Unsupported), JSON은 문자열 = Invariant·객체 {"id","revision","source"} =
// Localized·null = 비어 있음의 export·import 왕복과 거부 진단.
using namespace rocks;
namespace text_field_text_tests_file {

using namespace rocks::reflection_text;
using namespace rocks::test::assign;
using reflection_fixture::TextFieldHolder;

namespace {

constexpr TextId CaptionId{0x5446, 7};

// TextFieldHolder 객체 Registry다(소멸: Registry → 등록 → 타입).
struct TextObjects {
    TextObjects() noexcept
        : types(system), registration(types, system), objects(system, types, {0x5446, 1}),
          access(objects.OwnerAccess()), diagnostics(system) {
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    ~TextObjects() noexcept {
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    RootRef<TextFieldHolder> Make() noexcept {
        auto created =
            objects.NewObject<TextFieldHolder>(access, GeneratedType<TextFieldHolder>::Schema().id);
        CHECK(created);
        return created ? Move(created.Value()) : RootRef<TextFieldHolder>{};
    }

    Result<void> Apply(ObjectHandle object, Span<const TextAssignment> inputs) noexcept {
        diagnostics.Clear();
        auto prepared = PrepareAssignments(AssignmentTarget::Live(objects, access, object), inputs,
                                           options, diagnostics);
        if (!prepared) {
            return Result<void>::Failure(prepared.Error());
        }

        auto published = prepared.Value().Publish();
        return published ? Result<void>::Success() : Result<void>::Failure(published.Error());
    }

    template <class Edit>
    void With(ObjectHandle object, Edit&& edit) noexcept {
        auto borrowed = objects.Resolve<TextFieldHolder>(access, object);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        edit(*value.Value());
    }

    SystemAllocator system;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry objects;
    ObjectAccessContext access;
    reflection_text::TextDiagnostics diagnostics;
    TextCodecOptions options;
};

Result<void> Export(const AssignmentTarget& target, const TextCodecOptions& options,
                    StringBuilderBase& out) noexcept {
    out.Clear();
    JsonWriter writer(out);
    if (auto written = ExportJson(target, writer, options); !written) {
        return written;
    }

    return writer.Finish();
}

bool HasForm(const Text& text, TextPersistentForm form, StringView source, TextId id = {},
             uint64 revision = 0) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.form == form && view.source == source &&
           view.id == id && view.sourceRevision == revision;
}

} // namespace

// 명령행 대입은 Invariant 원문이다(필드·Array 원소·Map 값·struct 멤버). 빈 텍스트는 비어 있음이다.
TEST(TextFieldText_CommandLineAssignsInvariant) {
    TextObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    const TextAssignment inputs[] = {Set("title", "Hello"),        Set("lines", "a,b", 1),
                                     Set("byKey[3]", "three", 2),  Set("caption.label", "cap", 3),
                                     Set("fixed[1]", "second", 4), Set("note", "", 5)};
    REQUIRE(fixture.Apply(object, inputs));
    fixture.With(object, [](TextFieldHolder& value) noexcept {
        CHECK(HasForm(value.title, TextPersistentForm::Invariant, "Hello"));
        REQUIRE(value.lines.Size() == 2);
        CHECK(HasForm(value.lines[1], TextPersistentForm::Invariant, "b"));
        REQUIRE(value.byKey.Find(3u));
        CHECK(HasForm(*value.byKey.Find(3u), TextPersistentForm::Invariant, "three"));
        CHECK(HasForm(value.caption.label, TextPersistentForm::Invariant, "cap"));
        CHECK(HasForm(value.fixed[1], TextPersistentForm::Invariant, "second"));
        CHECK(!value.note.IsValid());
    });
}

// JSON: 비어 있음은 null, Invariant는 문자열, Localized는 {"id","revision","source"}이고 그 JSON을
// 새 객체에 import하면 다시 쓴 텍스트가 같다.
TEST(TextFieldText_JsonRoundTripsForms) {
    TextObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    fixture.With(object, [&](TextFieldHolder& value) noexcept {
        auto localized = Text::Localized(CaptionId, 4, "Caption");
        REQUIRE(localized);
        value.title = Move(localized.Value());
        Text invariant = Text::FromValue("plain");
        value.caption.label = Move(invariant);
    });

    StringBuilder<1024> text(fixture.system);
    REQUIRE(Export(AssignmentTarget::Live(fixture.objects, fixture.access, object), fixture.options,
                   text));
    CHECK(text.View().Contains("\"revision\"", StringComparison::CaseSensitive));
    CHECK(text.View().Contains("\"Caption\"", StringComparison::CaseSensitive));
    CHECK(text.View().Contains("\"plain\"", StringComparison::CaseSensitive));
    CHECK(text.View().Contains("null", StringComparison::CaseSensitive));

    auto copy = fixture.Make();
    JsonDocument document(fixture.system);
    REQUIRE(document.Parse(text.View()).Succeeded());
    fixture.diagnostics.Clear();
    auto imported = ImportJson(
        document.Root(), AssignmentTarget::Live(fixture.objects, fixture.access, copy.Handle()),
        fixture.options, fixture.diagnostics);
    REQUIRE(imported);
    REQUIRE(imported.Value().Publish());
    fixture.With(copy.Handle(), [](TextFieldHolder& value) noexcept {
        CHECK(HasForm(value.title, TextPersistentForm::Localized, "Caption", CaptionId, 4));
        CHECK(HasForm(value.caption.label, TextPersistentForm::Invariant, "plain"));
        CHECK(!value.note.IsValid());
    });
    StringBuilder<1024> again(fixture.system);
    REQUIRE(Export(AssignmentTarget::Live(fixture.objects, fixture.access, copy.Handle()),
                   fixture.options, again));
    CHECK(again.View() == text.View());
}

// JSON 거부: 모르는 키·빠진 키·id 0·revision 0·숫자 값은 InvalidValue 진단이다. 명령행 출력은
// Localized를 쓸 수 없다(Unsupported).
TEST(TextFieldText_RejectionsAndLocalizedCommandLineOutput) {
    TextObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    const char* const inputs[] = {
        "{\"title\":{\"id\":\"00000000-0000-0000-0000-000000000000\",\"revision\":1,\"source\":"
        "\"a\"}}",
        "{\"title\":{\"id\":\"00000000-0000-5446-0000-000000000007\",\"revision\":0,\"source\":"
        "\"a\"}}",
        "{\"title\":{\"id\":\"00000000-0000-5446-0000-000000000007\",\"source\":\"a\"}}",
        "{\"title\":{\"id\":\"00000000-0000-5446-0000-000000000007\",\"revision\":1,\"source\":"
        "\"a\",\"x\":1}}",
        "{\"title\":7}",
        // 코드 문구 객체: 키 문법 위반, 원문 빠짐, 모르는 키(Docs/Design/Localization 4.9절).
        "{\"title\":{\"key\":\"Bad Key\",\"source\":\"a\"}}", "{\"title\":{\"key\":\"Json.Test\"}}",
        "{\"title\":{\"key\":\"Json.Test\",\"source\":\"a\",\"id\":\"x\"}}",
        "{\"title\":{\"key\":5,\"source\":\"a\"}}"};
    for (const char* input : inputs) {
        JsonDocument document(fixture.system);
        REQUIRE(document.Parse(StringView(input)).Succeeded());
        fixture.diagnostics.Clear();
        auto imported = ImportJson(document.Root(),
                                   AssignmentTarget::Live(fixture.objects, fixture.access, object),
                                   fixture.options, fixture.diagnostics);
        CHECK(!imported);
        REQUIRE(fixture.diagnostics.Count() >= 1);
        CHECK(fixture.diagnostics.Get(0).code == TextDiagnosticCode::InvalidValue);
    }

    fixture.With(object, [](TextFieldHolder& value) noexcept { CHECK(!value.title.IsValid()); });

    FieldValue localized(fixture.system);
    localized.kind = ValueKind::Text;
    auto made = Text::Localized(CaptionId, 1, "x");
    REQUIRE(made);
    localized.text = Move(made.Value());
    TextCodecContext context(fixture.types, fixture.options, fixture.diagnostics, fixture.system);
    StringBuilder<64> out(fixture.system);
    auto formatted = FormatTextScalar(
        context, TextScalarType{ValueType{ValueKind::Text, {}}, nullptr}, localized, out);
    CHECK(!formatted && formatted.Error() == ErrorCode::Unsupported);
}

// 코드 문구(Loc)는 JSON에서 {"key", "source"} 객체이고, 읽으면 키로 지금 원문(이 프로세스의 Loc —
// 같은 intern 노드)을 찾는다. 명령행 출력은 쓸 수 없다(Unsupported — JSON 객체로 쓴다).
TEST(TextFieldText_JsonCodeLiteralRoundTripsByKey) {
    TextObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    fixture.With(object, [](TextFieldHolder& value) noexcept {
        value.title = Loc("JsonTest.Title", "Json title");
    });

    StringBuilder<1024> text(fixture.system);
    REQUIRE(Export(AssignmentTarget::Live(fixture.objects, fixture.access, object), fixture.options,
                   text));
    CHECK(text.View().Contains("\"key\"", StringComparison::CaseSensitive));
    CHECK(text.View().Contains("\"JsonTest.Title\"", StringComparison::CaseSensitive));
    CHECK(text.View().Contains("\"Json title\"", StringComparison::CaseSensitive));
    CHECK(!text.View().Contains("\"revision\"", StringComparison::CaseSensitive));

    auto copy = fixture.Make();
    JsonDocument document(fixture.system);
    REQUIRE(document.Parse(text.View()).Succeeded());
    fixture.diagnostics.Clear();
    auto imported = ImportJson(
        document.Root(), AssignmentTarget::Live(fixture.objects, fixture.access, copy.Handle()),
        fixture.options, fixture.diagnostics);
    REQUIRE(imported);
    REQUIRE(imported.Value().Publish());
    fixture.With(copy.Handle(), [](TextFieldHolder& value) noexcept {
        const Text title = Loc("JsonTest.Title", "Json title");
        CHECK(value.title.IsIdentical(title, {.maxDepth = 1, .maxWork = 0}));
    });

    FieldValue code(fixture.system);
    code.kind = ValueKind::Text;
    code.text = Loc("JsonTest.Title", "Json title");
    TextCodecContext context(fixture.types, fixture.options, fixture.diagnostics, fixture.system);
    StringBuilder<64> out(fixture.system);
    auto formatted = FormatTextScalar(
        context, TextScalarType{ValueType{ValueKind::Text, {}}, nullptr}, code, out);
    CHECK(!formatted && formatted.Error() == ErrorCode::Unsupported);

    // 이 프로세스에 없는(등록부에도 없는) 키는 저장된 원문으로 읽힌 코드 문구다.
    JsonDocument stored(fixture.system);
    REQUIRE(stored
                .Parse(StringView(
                    "{\"title\":{\"key\":\"JsonTest.Stored\",\"source\":\"Stored source\"}}"))
                .Succeeded());
    fixture.diagnostics.Clear();
    auto storedImport = ImportJson(
        stored.Root(), AssignmentTarget::Live(fixture.objects, fixture.access, copy.Handle()),
        fixture.options, fixture.diagnostics);
    REQUIRE(storedImport);
    REQUIRE(storedImport.Value().Publish());
    fixture.With(copy.Handle(), [](TextFieldHolder& value) noexcept {
        TextPersistentView view;
        REQUIRE(value.title.TryGetPersistentForm(view));
        CHECK(view.form == TextPersistentForm::CodeLiteral &&
              view.key == StringView("JsonTest.Stored") &&
              view.source == StringView("Stored source"));
    });
}

// 조합 문구(Docs/Design/Localization 4.9절 LZ17)는 필드·Array·Map·struct 멤버에서 이력 객체로
// 왕복한다. 명령행 출력은 쓸 수 없다.
TEST(TextFieldText_JsonRoundTripsComposedTexts) {
    TextObjects fixture;
    auto root = fixture.Make();
    const Text joined = Text::Format(Loc("JsonTest.Joined", "{Player} joined ({Count})"),
                                     {{"Player", Text::FromValue("Mina")}, {"Count", 3}});
    const Text number = Text::Integer(12);
    const Text upper = joined.ToUpper();
    fixture.With(root.Handle(), [&](TextFieldHolder& value) noexcept {
        value.title = joined.Clone();
        REQUIRE(value.lines.TryPushBack(number.Clone()));
        REQUIRE(value.byKey.Insert(uint32{3}, upper.Clone()));
        value.caption.label = joined.Clone();
    });

    StringBuilder<2048> text(fixture.system);
    REQUIRE(Export(AssignmentTarget::Live(fixture.objects, fixture.access, root.Handle()),
                   fixture.options, text));
    CHECK(text.View().Contains("\"format\"", StringComparison::CaseSensitive));

    auto copy = fixture.Make();
    JsonDocument document(fixture.system);
    REQUIRE(document.Parse(text.View()).Succeeded());
    fixture.diagnostics.Clear();
    auto imported = ImportJson(
        document.Root(), AssignmentTarget::Live(fixture.objects, fixture.access, copy.Handle()),
        fixture.options, fixture.diagnostics);
    REQUIRE(imported);
    REQUIRE(imported.Value().Publish());
    fixture.With(copy.Handle(), [&](TextFieldHolder& value) noexcept {
        CHECK(value.title.IsIdentical(joined));
        REQUIRE(value.lines.Size() == 1);
        CHECK(value.lines[0].IsIdentical(number));
        REQUIRE(value.byKey.Find(3u));
        CHECK(value.byKey.Find(3u)->IsIdentical(upper));
        CHECK(value.caption.label.IsIdentical(joined));
    });

    FieldValue composed(fixture.system);
    composed.kind = ValueKind::Text;
    composed.text = joined.Clone();
    TextCodecContext context(fixture.types, fixture.options, fixture.diagnostics, fixture.system);
    StringBuilder<64> out(fixture.system);
    auto formatted = FormatTextScalar(
        context, TextScalarType{ValueType{ValueKind::Text, {}}, nullptr}, composed, out);
    CHECK(!formatted && formatted.Error() == ErrorCode::Unsupported);
}

// 조합 문구 안의 틀린 값은 그 값의 위치를 가리키는 InvalidValue 진단이고 필드는 그대로다. 입력
// byte 한도는 이력 크기로도 센다.
TEST(TextFieldText_ComposedJsonReportsTheWrongValue) {
    TextObjects fixture;
    auto root = fixture.Make();
    const auto import = [&](StringView json) noexcept {
        JsonDocument document(fixture.system);
        if (!document.Parse(json).Succeeded()) {
            platform::Fatal("test JSON is not valid");
        }

        fixture.diagnostics.Clear();
        auto imported = ImportJson(
            document.Root(), AssignmentTarget::Live(fixture.objects, fixture.access, root.Handle()),
            fixture.options, fixture.diagnostics);
        return imported ? ErrorCode::None : imported.Error();
    };
    CHECK(import("{\"title\":{\n\"format\":\"{A}\",\n\"args\":{\"A\":{\"int64\":1.5}}}}") ==
          ErrorCode::InvalidArgument);
    REQUIRE(fixture.diagnostics.Count() == 1);
    CHECK(fixture.diagnostics.Get(0).code == TextDiagnosticCode::InvalidValue);
    CHECK(fixture.diagnostics.Get(0).source.position.line == 3);
    CHECK(import("{\"title\":{\"int64\":1}}") == ErrorCode::InvalidArgument);
    fixture.With(root.Handle(),
                 [](TextFieldHolder& value) noexcept { CHECK(!value.title.IsValid()); });

    // 이력 byte(대문자 표지 1 + 원문 표지 1 + 길이 4 + 글자 8 = 14)까지 센다.
    CHECK(import("{\"title\":{\"upper\":\"abcdefgh\"}}") == ErrorCode::None);
    fixture.options.maxInputBytes = 16;
    CHECK(import("{\"title\":{\"upper\":\"abcdefgh\"}}") == ErrorCode::CapacityExceeded);
}

} // namespace text_field_text_tests_file
