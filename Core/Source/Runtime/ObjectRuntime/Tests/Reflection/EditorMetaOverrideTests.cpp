#include <Base/Compiler.h>
#include <ReflectionTestFixtures/EditorMetaFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 필드별 enum 거름(Docs/Design/EditorMetadata 2.11절)과 하위 클래스 필드 숨김·여러 줄(2.12절 —
// CU1g) 시험이다: 생성 블록 값, 소비 함수(IsEnumValueOffered·IsFieldHiddenByType·
// FieldEditFlagsFor), 등록의 의미 검사(Validate·ResolveValueTypes)와 깊은 복사.
using namespace rocks;
namespace editor_meta_override_tests_file {

#if ROCKS_WITH_EDITOR_DATA
namespace {

using reflection_fixture::EditorMetaEntry;
using reflection_fixture::EditorMetaFeatures;
using reflection_fixture::EditorMetaHiding;
using reflection_fixture::EditorMetaHolder;
using reflection_fixture::EditorMetaMode;
using reflection_fixture::EditorMetaShowing;

// 시험이 복사하는 필드 표의 최대 길이다(EditorMetaHolder 필드 수보다 크다).
constexpr usize MaxFixtureFields = 64;

// 시험이 복사하는 열거자 표의 최대 길이다(EditorMetaMode 열거자 수보다 크다).
constexpr usize MaxFixtureEnumerators = 16;

StringView NameOf(const FieldSchema& field) noexcept {
    return StringView(field.name.Data(), field.name.Size());
}

// schema의 이름이 name인 필드다(없으면 null).
const FieldSchema* FindField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (NameOf(field) == name) {
            return &field;
        }
    }

    return nullptr;
}

// 대상 enum·struct를 등록한 registry에 EditorMetaHolder를 바꾼 블록으로 등록한 결과다. field가
// 있으면 그 필드 블록을 fieldMeta로 바꾸고, typeMeta가 있으면 타입 블록을 바꾼다. mode가 있으면
// EditorMetaMode 대신 그 스키마를 등록한다(열거자 flag를 바꾼 사본).
ErrorCode RegisterHolderWith(StringView field, const FieldEditorMeta* fieldMeta,
                             const TypeEditorMeta* typeMeta,
                             const EnumSchema* mode = nullptr) noexcept {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    const bool modeRegistered =
        mode != nullptr ? static_cast<bool>(types.RegisterEnum(
                              *mode, RuntimeEnumOps{NativeTypeKey<EditorMetaMode>(), {}}))
                        : static_cast<bool>(GeneratedType<EditorMetaMode>::Register(types));
    if (!modeRegistered || !GeneratedType<EditorMetaFeatures>::Register(types) ||
        !GeneratedType<EditorMetaEntry>::Register(types)) {
        return ErrorCode::NotReady;
    }

    TypeSchema schema = GeneratedType<EditorMetaHolder>::Schema();
    if (schema.fields.Size() > MaxFixtureFields) {
        return ErrorCode::CapacityExceeded;
    }

    FieldSchema fields[MaxFixtureFields];
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        fields[index] = schema.fields[index];
        if (fieldMeta != nullptr && NameOf(fields[index]) == field) {
            fields[index].editor = fieldMeta;
        }
    }

    schema.fields = {fields, schema.fields.Size()};
    if (typeMeta != nullptr) {
        schema.editor = typeMeta;
    }

    auto registered = types.Register(schema, GeneratedType<EditorMetaHolder>::Ops());
    const ErrorCode error = registered ? ErrorCode::None : registered.Error();
    if (registered) {
        (void)types.Unregister(registered.Value());
    }

    (void)types.Shutdown();
    return error;
}

// 이름 있는 거부 사례 하나를 보고 실패하면 이름을 찍는다.
void CheckRejected(const char* name, ErrorCode error) noexcept {
    if (error != ErrorCode::InvalidArgument) {
        printf("  case: %s\n", name);
    }

    CHECK(error == ErrorCode::InvalidArgument);
}

} // namespace

TEST(EditorMeta_EnumFiltersAreGeneratedAndOffered) {
    const TypeSchema& holder = GeneratedType<EditorMetaHolder>::Schema();
    const EnumSchema& mode = GeneratedType<EditorMetaMode>::Schema();
    const FieldSchema* pace = FindField(holder, "pace");
    const FieldSchema* fallbackPace = FindField(holder, "fallbackPace");
    REQUIRE(pace != nullptr && pace->editor != nullptr);
    REQUIRE(fallbackPace != nullptr && fallbackPace->editor != nullptr);

    // AllowedValues = "Fast,2x"는 선언 순서의 열거자 값이다(2x는 Double = 3의 도구 이름).
    REQUIRE(pace->editor->allowedValues.Size() == 2);
    CHECK(pace->editor->allowedValues[0] == 1 && pace->editor->allowedValues[1] == 3);
    CHECK(pace->editor->excludedValues.Size() == 0);
    REQUIRE(fallbackPace->editor->excludedValues.Size() == 1);
    CHECK(fallbackPace->editor->excludedValues[0] == 0);

    // 판정: Allowed면 목록 안, Excluded면 목록 밖, schema에 없는 값은 늘 거짓, 블록이 없으면 모든
    // 보이는 열거자.
    CHECK(!IsEnumValueOffered(pace->editor, mode, 0));
    CHECK(IsEnumValueOffered(pace->editor, mode, 1));
    CHECK(!IsEnumValueOffered(pace->editor, mode, 2));
    CHECK(IsEnumValueOffered(pace->editor, mode, 3));
    CHECK(!IsEnumValueOffered(fallbackPace->editor, mode, 0));
    CHECK(IsEnumValueOffered(fallbackPace->editor, mode, 2));
    CHECK(!IsEnumValueOffered(fallbackPace->editor, mode, 9));
    CHECK(IsEnumValueOffered(nullptr, mode, 0));
    CHECK(!IsEnumValueOffered(nullptr, mode, 9));

    // Hidden 열거자는 거름이 없어도 후보가 아니다.
    EnumeratorSchema values[2] = {mode.values[0], mode.values[1]};
    values[1].flags = static_cast<uint32>(EnumeratorFlags::Hidden);
    EnumSchema hiddenOne = mode;
    hiddenOne.values = {values, 2};
    CHECK(IsEnumValueOffered(nullptr, hiddenOne, 0));
    CHECK(!IsEnumValueOffered(nullptr, hiddenOne, 1));

    // 등록은 생성 블록을 받고 값을 깊게 복사한다.
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(GeneratedType<EditorMetaMode>::Register(types));
        REQUIRE(GeneratedType<EditorMetaFeatures>::Register(types));
        REQUIRE(GeneratedType<EditorMetaEntry>::Register(types));
        REQUIRE(GeneratedType<EditorMetaHolder>::Register(types));
        auto lease = types.Acquire(GeneratedType<EditorMetaHolder>::Id());
        REQUIRE(lease);
        const FieldSchema* copied = FindField(lease.Value().Schema(), "pace");
        REQUIRE(copied != nullptr && copied->editor != nullptr);
        CHECK(copied->editor != pace->editor);
        REQUIRE(copied->editor->allowedValues.Size() == 2);
        CHECK(copied->editor->allowedValues.Data() != pace->editor->allowedValues.Data());
        CHECK(copied->editor->allowedValues[1] == 3);
        lease.Value().Reset();
        CHECK(types.Shutdown());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(EditorMeta_EnumFilterRegistrationRules) {
    CHECK(RegisterHolderWith("pace", nullptr, nullptr) == ErrorCode::None);
    const FieldEditorMeta& generated =
        *FindField(GeneratedType<EditorMetaHolder>::Schema(), "pace")->editor;
    const FieldEditorMeta& features =
        *FindField(GeneratedType<EditorMetaHolder>::Schema(), "features")->editor;
    const FieldEditorMeta& delay =
        *FindField(GeneratedType<EditorMetaHolder>::Schema(), "delay")->editor;

    const int64 fast[] = {1};
    const int64 repeated[] = {1, 1};
    const int64 unknown[] = {9};
    const int64 everything[] = {0, 1, 2, 3};

    FieldEditorMeta meta = generated;
    meta.allowedValues = {fast, 1};
    meta.excludedValues = {fast, 1};
    CheckRejected("both lists", RegisterHolderWith("pace", &meta, nullptr));
    meta.excludedValues = {};
    meta.allowedValues = {repeated, 2};
    CheckRejected("repeated value", RegisterHolderWith("pace", &meta, nullptr));
    meta.allowedValues = {unknown, 1};
    CheckRejected("unknown enumerator", RegisterHolderWith("pace", &meta, nullptr));
    meta.allowedValues = {};
    meta.excludedValues = {everything, 4};
    CheckRejected("nothing offered", RegisterHolderWith("pace", &meta, nullptr));

    // Flags enum(체크 목록)과 enum이 아닌 필드는 대상이 아니다.
    FieldEditorMeta flagsMeta = features;
    flagsMeta.allowedValues = {fast, 1};
    CheckRejected("flags enum", RegisterHolderWith("features", &flagsMeta, nullptr));
    FieldEditorMeta numberMeta = delay;
    numberMeta.allowedValues = {fast, 1};
    CheckRejected("integer field", RegisterHolderWith("delay", &numberMeta, nullptr));

    // 맞는 Excluded 목록은 받는다.
    meta.excludedValues = {fast, 1};
    CHECK(RegisterHolderWith("pace", &meta, nullptr) == ErrorCode::None);

    // Hidden 열거자(Sparks·수동 발급 경로)는 Allowed·Excluded 어느 쪽에도 쓸 수 없다. 같은 블록은
    // 숨기지 않은 enum에서는 받는다.
    const EnumSchema& generatedMode = GeneratedType<EditorMetaMode>::Schema();
    REQUIRE(generatedMode.values.Size() <= MaxFixtureEnumerators);
    EnumeratorSchema values[MaxFixtureEnumerators];
    usize count = 0;
    for (const EnumeratorSchema& value : generatedMode.values) {
        values[count] = value;
        if (value.value == 1) {
            values[count].flags |= static_cast<uint32>(EnumeratorFlags::Hidden);
        }

        ++count;
    }

    EnumSchema hiddenFast = generatedMode;
    hiddenFast.values = {values, count};
    hiddenFast.editor = nullptr;
    CHECK(RegisterHolderWith("pace", &meta, nullptr, &generatedMode) == ErrorCode::None);
    CheckRejected("hidden excluded enumerator",
                  RegisterHolderWith("pace", &meta, nullptr, &hiddenFast));
    meta.excludedValues = {};
    meta.allowedValues = {fast, 1};
    CheckRejected("hidden allowed enumerator",
                  RegisterHolderWith("pace", &meta, nullptr, &hiddenFast));
}

TEST(EditorMeta_FieldOverridesAreMergedAndConsumed) {
    const TypeSchema& holder = GeneratedType<EditorMetaHolder>::Schema();
    const TypeSchema& hiding = GeneratedType<EditorMetaHiding>::Schema();
    const TypeSchema& showing = GeneratedType<EditorMetaShowing>::Schema();
    const FieldSchema* offset = FindField(hiding, "offset");
    const FieldSchema* bytes = FindField(hiding, "bytes");
    const FieldSchema* preset = FindField(hiding, "preset");
    const FieldSchema* caption = FindField(showing, "caption");
    REQUIRE(offset != nullptr && bytes != nullptr && preset != nullptr && caption != nullptr);
    REQUIRE(preset->editor != nullptr);
    REQUIRE(hiding.editor != nullptr && showing.editor != nullptr);

    // EditorMetaHiding: HideFields = "offset;bytes", MultiLineFields = "preset".
    REQUIRE(hiding.editor->hiddenFields.Size() == 2);
    CHECK(hiding.editor->hiddenFields[0] == offset->id);
    CHECK(hiding.editor->hiddenFields[1] == bytes->id);
    REQUIRE(hiding.editor->multiLineFields.Size() == 1);
    CHECK(hiding.editor->multiLineFields[0] == preset->id);

    // EditorMetaShowing: 부모 숨김 − offset ∪ caption(부모 순서 뒤 자기 선언 순서), 여러 줄은
    // 물려받는다.
    REQUIRE(showing.editor->hiddenFields.Size() == 2);
    CHECK(showing.editor->hiddenFields[0] == bytes->id);
    CHECK(showing.editor->hiddenFields[1] == caption->id);
    REQUIRE(showing.editor->multiLineFields.Size() == 1);
    CHECK(showing.editor->multiLineFields[0] == preset->id);

    // 소비 함수: 숨김은 구체 타입 블록 기준, 여러 줄은 필드 플래그에 더한다.
    CHECK(holder.editor == nullptr || !IsFieldHiddenByType(holder.editor, offset->id));
    CHECK(IsFieldHiddenByType(hiding.editor, offset->id));
    CHECK(!IsFieldHiddenByType(showing.editor, offset->id));
    CHECK(IsFieldHiddenByType(showing.editor, caption->id));
    CHECK(!IsFieldHiddenByType(nullptr, offset->id));
    CHECK(!HasFlag(FieldEditFlagsFor(*preset->editor, holder.editor, preset->id),
                   FieldEditFlags::MultiLine));
    CHECK(HasFlag(FieldEditFlagsFor(*preset->editor, showing.editor, preset->id),
                  FieldEditFlags::MultiLine));
    CHECK(FieldEditFlagsFor(*preset->editor, nullptr, preset->id) == preset->editor->flags);

    // 등록은 생성 블록을 받고 목록을 깊게 복사한다.
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(GeneratedType<EditorMetaMode>::Register(types));
        REQUIRE(GeneratedType<EditorMetaFeatures>::Register(types));
        REQUIRE(GeneratedType<EditorMetaEntry>::Register(types));
        REQUIRE(GeneratedType<EditorMetaHolder>::Register(types));
        REQUIRE(GeneratedType<EditorMetaHiding>::Register(types));
        REQUIRE(GeneratedType<EditorMetaShowing>::Register(types));
        auto lease = types.Acquire(showing.id);
        REQUIRE(lease);
        const TypeEditorMeta* copied = lease.Value().Schema().editor;
        REQUIRE(copied != nullptr && copied != showing.editor);
        REQUIRE(copied->hiddenFields.Size() == 2);
        CHECK(copied->hiddenFields.Data() != showing.editor->hiddenFields.Data());
        CHECK(copied->hiddenFields[1] == caption->id);
        REQUIRE(copied->multiLineFields.Size() == 1);
        CHECK(copied->multiLineFields[0] == preset->id);
        lease.Value().Reset();
        CHECK(types.Shutdown());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(EditorMeta_FieldOverrideRegistrationRules) {
    const TypeSchema& holder = GeneratedType<EditorMetaHolder>::Schema();
    const Guid delay = FindField(holder, "delay")->id;
    const Guid note = FindField(holder, "note")->id;
    const Guid hidden = FindField(holder, "hidden")->id;
    TypeEditorMeta base = holder.editor != nullptr ? *holder.editor : TypeEditorMeta{};

    TypeEditorMeta meta = base;
    const Guid good[] = {delay, note};
    meta.hiddenFields = {good, 2};
    meta.multiLineFields = {&note, 1};
    CHECK(RegisterHolderWith({}, nullptr, &meta) == ErrorCode::None);

    const Guid unknown[] = {Guid{0x1234u, 0x5678u}};
    const Guid repeated[] = {delay, delay};
    meta.multiLineFields = {};
    meta.hiddenFields = {unknown, 1};
    CheckRejected("unknown field", RegisterHolderWith({}, nullptr, &meta));
    meta.hiddenFields = {repeated, 2};
    CheckRejected("repeated field", RegisterHolderWith({}, nullptr, &meta));
    // 노출 없는 필드(블록 없음)는 행이 없다.
    meta.hiddenFields = {&hidden, 1};
    CheckRejected("unexposed field", RegisterHolderWith({}, nullptr, &meta));
    meta.hiddenFields = {};
    // 여러 줄은 문자열·Text 대상만이다.
    meta.multiLineFields = {&delay, 1};
    CheckRejected("multi-line integer", RegisterHolderWith({}, nullptr, &meta));

    // struct 블록은 두 목록을 갖지 않는다(클래스만 — 2.12절 1).
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    TypeSchema entry = GeneratedType<EditorMetaEntry>::Schema();
    TypeEditorMeta structMeta = entry.editor != nullptr ? *entry.editor : TypeEditorMeta{};
    const Guid rank = entry.fields[0].id;
    structMeta.hiddenFields = {&rank, 1};
    entry.editor = &structMeta;
    CHECK(types.RegisterStruct(entry, GeneratedType<EditorMetaEntry>::Ops()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(types.Shutdown());
}
#endif

} // namespace editor_meta_override_tests_file
