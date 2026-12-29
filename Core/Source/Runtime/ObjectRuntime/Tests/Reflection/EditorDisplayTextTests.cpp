#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/CultureTag.h>
#include <Localization/MetadataTextId.h>
#include <Localization/TextContext.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditorDisplayText.h>
#include <TestSupport/Test.h>

// 편집 메타데이터 표시 문구의 Text 조회다(Docs/Design/Localization 6.2절 "LZ5a1 구현 규칙"): id
// 규칙(선언한 타입·항목·종류, 범주 경로), 원문(DisplayName·기본 표시 이름·도움말), 오류. id는
// 그 id·원문 revision을 가진 번역 catalog로 풀어 확인한다(Text는 id를 내보이지 않는다).
using namespace rocks;

namespace editor_display_text_tests_file {

namespace {

constexpr TypeId OwnerId{0x4F574E4552000001ULL, 1};
constexpr TypeId EnumId{0x454E554D00000001ULL, 2};
constexpr Guid HealthId{0x4845414C54480001ULL, 3};
constexpr Guid TransformId{0x5452414E53000001ULL, 4};
constexpr Guid StrangerId{0x5354524E47000001ULL, 5};
constexpr StringView Translated = "translated";

Span<const char> Chars(StringView text) noexcept {
    return {text.Data(), text.ByteCount()};
}

// result가 성공한 Text이고, id·원문 revision이 맞는 번역 catalog로 풀면 번역이, 원문 언어로
// 풀면 source가 보이는지 본다.
void CheckMetadata(const Result<Text>& result, TextId id, StringView source) {
    REQUIRE(result);
    const Text& text = result.Value();
    CHECK(text.SourcePattern() == source);
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    REQUIRE(shown);
    CHECK(shown.Value().value.View() == source);

    const CatalogEntry entries[] = {{id, CodeTextSourceRevision(source), Translated}};
    auto catalog = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    auto context = TextContextSnapshot::Create(CultureTag::Parse("de").Value(),
                                               Span<const CatalogSnapshot>(&catalog.Value(), 1));
    REQUIRE(context);
    auto translated = ResolveText(text, context.Value());
    REQUIRE(translated);
    CHECK(translated.Value().value.View() == Translated);
}

void CheckEmpty(const Result<Text>& result) {
    REQUIRE(result);
    CHECK(!result.Value().IsValid());
}

void CheckInvalid(const Result<Text>& result) {
    CHECK(!result);
    if (!result) {
        CHECK(result.Error() == ErrorCode::InvalidArgument);
    }
}

} // namespace

TEST(EditorDisplayText_FieldTextsUseTheDeclaringType) {
    FieldEditorMeta healthMeta{};
    healthMeta.help = Chars("Health when spawned. Uses {braces}.");
    FieldSchema fields[2] = {};
    fields[0].id = HealthId;
    fields[0].name = Chars("maxHealth");
    fields[0].displayName = Chars("Max Health");
    fields[0].editor = &healthMeta;
    fields[1].id = TransformId;
    fields[1].name = Chars("relativeTransform");
    TypeSchema owner{};
    owner.id = OwnerId;
    owner.name = Chars("rocks::Probe");
    owner.fields = Span<const FieldSchema>(fields, 2);

    CheckMetadata(FieldDisplayName(owner, fields[0]),
                  MetadataTextId(OwnerId, HealthId, MetadataTextKind::FieldDisplayName),
                  "Max Health");
    CheckMetadata(FieldHelp(owner, fields[0]),
                  MetadataTextId(OwnerId, HealthId, MetadataTextKind::FieldHelp),
                  "Health when spawned. Uses {braces}.");
    // DisplayName이 없으면 기본 표시 이름이 원문이다.
    CheckMetadata(FieldDisplayName(owner, fields[1]),
                  MetadataTextId(OwnerId, TransformId, MetadataTextKind::FieldDisplayName),
                  "Relative Transform");
    CheckEmpty(FieldHelp(owner, fields[1]));

    // declaring의 필드 표에 없는 필드만 거부한다.
    FieldSchema stranger = fields[0];
    stranger.id = StrangerId;
    CheckInvalid(FieldDisplayName(owner, stranger));
    CheckInvalid(FieldHelp(owner, stranger));

    // 원문 함수는 그대로다.
    SystemAllocator allocator;
    String source(allocator);
    REQUIRE(FieldDisplayNameSource(fields[1], source));
    CHECK(source.View() == StringView("Relative Transform"));
    CHECK(FieldHelpSource(fields[0]) == StringView("Health when spawned. Uses {braces}."));
    CHECK(FieldHelpSource(fields[1]).IsEmpty());
}

TEST(EditorDisplayText_InheritedFieldsUseTheBaseType) {
    FieldSchema baseFields[1] = {};
    baseFields[0].id = HealthId;
    baseFields[0].name = Chars("maxHealth");
    FieldSchema derivedFields[2] = {};
    derivedFields[0] = baseFields[0];
    derivedFields[1].id = TransformId;
    derivedFields[1].name = Chars("relativeTransform");
    TypeSchema base{};
    base.id = OwnerId;
    base.name = Chars("rocks::ProbeBase");
    base.fields = Span<const FieldSchema>(baseFields, 1);
    TypeSchema derived{};
    derived.id = EnumId;
    derived.name = Chars("rocks::Probe");
    derived.baseType = OwnerId;
    derived.fields = Span<const FieldSchema>(derivedFields, 2);

    // 상속 필드는 그 필드를 가진 가장 먼 조상(base)의 id다 — 파생마다 같은 번역 항목이다.
    CheckMetadata(FieldDisplayName(base, derivedFields[0]),
                  MetadataTextId(OwnerId, HealthId, MetadataTextKind::FieldDisplayName),
                  "Max Health");
    // 파생 타입의 필드 표에도 상속 필드가 있어 함수는 가리지 못한다: 파생을 넘기면 다른 id가
    // 된다(가장 먼 조상을 찾는 일은 호출자 몫 — 6.2절).
    CheckMetadata(FieldDisplayName(derived, derivedFields[0]),
                  MetadataTextId(EnumId, HealthId, MetadataTextKind::FieldDisplayName),
                  "Max Health");
    CHECK(MetadataTextId(OwnerId, HealthId, MetadataTextKind::FieldDisplayName) !=
          MetadataTextId(EnumId, HealthId, MetadataTextKind::FieldDisplayName));
    // 기반 타입에 없는 파생 필드는 기반으로 부를 수 없다.
    CheckInvalid(FieldDisplayName(base, derivedFields[1]));
}

TEST(EditorDisplayText_LongDefaultNamesLeaveTheInlineBuffer) {
    // 인라인 버퍼(256 byte)를 넘는 기본 표시 이름도 짓는다(넘침 allocator).
    char longName[300];
    for (usize index = 0; index < sizeof(longName); ++index) {
        longName[index] = (index % 2) == 0 ? 'a' : 'B';
    }

    FieldSchema fields[1] = {};
    fields[0].id = HealthId;
    fields[0].name = Span<const char>(longName, sizeof(longName));
    TypeSchema owner{};
    owner.id = OwnerId;
    owner.fields = Span<const FieldSchema>(fields, 1);
    SystemAllocator allocator;
    String expected(allocator);
    REQUIRE(FieldDisplayNameSource(fields[0], expected));
    CHECK(expected.ByteCount() > sizeof(longName));
    CheckMetadata(FieldDisplayName(owner, fields[0]),
                  MetadataTextId(OwnerId, HealthId, MetadataTextKind::FieldDisplayName),
                  expected.View());
}

TEST(EditorDisplayText_TypeTexts) {
    TypeSchema type{};
    type.id = OwnerId;
    type.name = Chars("rocks::ProbeSettings");
    type.toolName = Chars("probeSettings");
    CheckMetadata(TypeDisplayName(type),
                  MetadataTextId(OwnerId, Guid{}, MetadataTextKind::TypeDisplayName),
                  "Probe Settings");
    CheckEmpty(TypeHelp(type));

    TypeEditorMeta meta{};
    meta.displayName = Chars("Probe");
    meta.help = Chars("Probe help");
    type.editor = &meta;
    CheckMetadata(TypeDisplayName(type),
                  MetadataTextId(OwnerId, Guid{}, MetadataTextKind::TypeDisplayName), "Probe");
    CheckMetadata(TypeHelp(type), MetadataTextId(OwnerId, Guid{}, MetadataTextKind::TypeHelp),
                  "Probe help");
}

// 세부 패널 버튼: 글이 없으면 함수 이름에서 만들고, 선언하지 않은 타입으로는 찾지 못한다.
TEST(EditorDisplayText_EditorButtonTexts) {
    constexpr Guid Function{0x46554e43, 7};
    EditorButtonMeta button{};
    button.function = Function;
    button.name = Chars("RebuildAll");
    TypeEditorMeta meta{};
    meta.buttons = Span<const EditorButtonMeta>(&button, 1);
    TypeSchema type{};
    type.id = OwnerId;
    CHECK(EditorButtonDisplayName(type, button).Error() == ErrorCode::InvalidArgument);
    CHECK(EditorButtonHelp(type, button).Error() == ErrorCode::InvalidArgument);
    type.editor = &meta;
    const TextId label = MetadataTextId(OwnerId, Function, MetadataTextKind::FunctionDisplayName);
    CheckMetadata(EditorButtonDisplayName(type, button), label, "Rebuild All");
    CheckEmpty(EditorButtonHelp(type, button));
    button.displayName = Chars("Rebuild");
    button.help = Chars("Rebuild help");
    CheckMetadata(EditorButtonDisplayName(type, button), label, "Rebuild");
    CheckMetadata(EditorButtonHelp(type, button),
                  MetadataTextId(OwnerId, Function, MetadataTextKind::FunctionHelp),
                  "Rebuild help");
    EditorButtonMeta other = button;
    other.function = Guid{0x46554e43, 8};
    CHECK(EditorButtonDisplayName(type, other).Error() == ErrorCode::InvalidArgument);
}

TEST(EditorDisplayText_EnumAndEnumeratorTexts) {
    EnumeratorSchema values[3] = {};
    values[0].name = Chars("None");
    values[0].value = 0;
    values[1].name = Chars("LocalSpace");
    values[1].displayName = Chars("Local Space");
    values[1].value = 1;
    values[2].name = Chars("Below");
    values[2].toolName = Chars("below_zero");
    values[2].value = -3;
    EnumSchema schema{};
    schema.id = EnumId;
    schema.name = Chars("rocks::AdditiveType");
    schema.values = Span<const EnumeratorSchema>(values, 3);

    // enum 이름은 한정 이름의 끝 조각에서 기본 표시 이름을 만든다.
    CheckMetadata(EnumDisplayName(schema),
                  MetadataTextId(EnumId, Guid{}, MetadataTextKind::EnumDisplayName),
                  "Additive Type");
    CheckEmpty(EnumHelp(schema));
    CheckMetadata(
        EnumeratorDisplayName(schema, 1),
        MetadataTextId(EnumId, MetadataEnumeratorItem(1), MetadataTextKind::EnumeratorDisplayName),
        "Local Space");
    CheckMetadata(
        EnumeratorDisplayName(schema, 2),
        MetadataTextId(EnumId, MetadataEnumeratorItem(-3), MetadataTextKind::EnumeratorDisplayName),
        "Below Zero");
    CheckEmpty(EnumeratorHelp(schema, 1));
    CheckInvalid(EnumeratorDisplayName(schema, 3));
    CheckInvalid(EnumeratorHelp(schema, 3));

    const Span<const char> help[3] = {Chars(""), Chars("Bone space."), Chars("")};
    EnumEditorMeta meta{};
    meta.displayName = Chars("Additive Mode");
    meta.help = Chars("How the pose is added.");
    meta.enumeratorHelp = Span<const Span<const char>>(help, 3);
    schema.editor = &meta;
    CheckMetadata(EnumDisplayName(schema),
                  MetadataTextId(EnumId, Guid{}, MetadataTextKind::EnumDisplayName),
                  "Additive Mode");
    CheckMetadata(EnumHelp(schema), MetadataTextId(EnumId, Guid{}, MetadataTextKind::EnumHelp),
                  "How the pose is added.");
    CheckMetadata(
        EnumeratorHelp(schema, 1),
        MetadataTextId(EnumId, MetadataEnumeratorItem(1), MetadataTextKind::EnumeratorHelp),
        "Bone space.");
    CheckEmpty(EnumeratorHelp(schema, 0));

    // 이름에 한정이 없어도 된다.
    schema.editor = nullptr;
    schema.name = Chars("BlendMode");
    SystemAllocator allocator;
    String source(allocator);
    REQUIRE(EnumDisplayNameSource(schema, source));
    CHECK(source.View() == StringView("Blend Mode"));
    REQUIRE(EnumeratorDisplayNameSource(schema, 0, source));
    CHECK(source.View() == StringView("None"));
    CHECK(!EnumeratorDisplayNameSource(schema, 3, source));
}

TEST(EditorDisplayText_CategoryTextIsTheLastSegmentOfThePath) {
    CheckMetadata(CategoryText("Rendering|Lighting"), CategoryTextId("Rendering|Lighting"),
                  "Lighting");
    CheckMetadata(CategoryText("Rendering"), CategoryTextId("Rendering"), "Rendering");
    CheckInvalid(CategoryText(""));
    CheckInvalid(CategoryText("A||B"));
    CheckInvalid(CategoryText("|A"));
    CheckInvalid(CategoryText("A|"));
    CheckInvalid(CategoryText("|"));
    // 앞 조각도 id 입력이라 경로 전체의 UTF-8을 본다.
    CheckInvalid(CategoryText(StringView("A\xFF|B", 4)));
}

} // namespace editor_display_text_tests_file
