#include <Base/Compiler.h>
#include <ReflectionTestFixtures/EditorMetaFixture.generated.h>
#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <Core/Math/DisplayUnitNames.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditorDisplayText.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 편집 메타데이터 블록 등록 시험이다(Docs/Design/EditorMetadata 1.1절 CU1a): 등록이 블록을 깊게
// 복사하고 형식·의미(알 수 없는 비트·노출 없는 편집 위치·범주 경로·표시 문자열·숫자 종류와 폭·범위
// 순서·단위 대상·편집 조건 표·DisplayAfter·타입 필터·bundle 대상)를 검사한다. 타입·enum 블록도
// 같다.
using namespace rocks;
namespace editor_meta_registration_tests_file {

namespace {

using reflection_fixture::AbstractBase;
using reflection_fixture::PropertyNode;
using reflection_fixture::TextureGroup;

Span<const char> Text(const char* text) noexcept {
    usize length = 0;
    while (text[length] != '\0') {
        ++length;
    }

    return {text, length};
}

EditNumber Int(int64 value) noexcept {
    EditNumber number;
    number.kind = EditNumber::Kind::Int;
    number.integer = value;
    return number;
}

EditNumber Real(double value) noexcept {
    EditNumber number;
    number.kind = EditNumber::Kind::Float;
    number.real = value;
    return number;
}

// PropertyNode 자기 필드(index 2 — label String, 3 — runtimeCache int32)에 meta를 두고 등록한
// 결과다.
ErrorCode RegisterNodeWith(const FieldEditorMeta& meta, usize fieldIndex) noexcept {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    if (!GeneratedType<AbstractBase>::Register(types)) {
        return ErrorCode::NotReady;
    }

    TypeSchema schema = GeneratedType<PropertyNode>::Schema();
    FieldSchema fields[4];
    for (usize index = 0; index < 4; ++index) {
        fields[index] = schema.fields[index];
    }

    fields[fieldIndex].editor = &meta;
    schema.fields = {fields, 4};
    auto registered = types.Register(schema, GeneratedType<PropertyNode>::Ops());
    return registered ? ErrorCode::None : registered.Error();
}

constexpr usize LabelField = 2;
constexpr usize CountField = 3;

} // namespace

TEST(EditorMeta_FieldBlockRulesAreCheckedAtRegistration) {
    // 기본 블록(노출만)은 받는다.
    FieldEditorMeta plain;
    plain.exposure = EditExposure::Edit;
    CHECK(RegisterNodeWith(plain, LabelField) == ErrorCode::None);

    struct Case {
        const char* name;
        void (*apply)(FieldEditorMeta&) noexcept;
        usize field;
    };
    const Case rejected[] = {
        {"unknown flag", [](FieldEditorMeta& m) noexcept { m.flags = 1u << 30; }, LabelField},
        {"scope without exposure",
         [](FieldEditorMeta& m) noexcept {
             m.exposure = EditExposure::None;
             m.scope = EditScope::Instance;
         },
         LabelField},
        {"empty category segment", [](FieldEditorMeta& m) noexcept { m.category = Text("A||B"); },
         LabelField},
        {"category segment space", [](FieldEditorMeta& m) noexcept { m.category = Text("A| B"); },
         LabelField},
        {"help control", [](FieldEditorMeta& m) noexcept { m.help = Text("a\tb"); }, LabelField},
        {"number on string", [](FieldEditorMeta& m) noexcept { m.min = Int(0); }, LabelField},
        {"float on int", [](FieldEditorMeta& m) noexcept { m.min = Real(0.5); }, CountField},
        {"min above max",
         [](FieldEditorMeta& m) noexcept {
             m.min = Int(5);
             m.max = Int(1);
         },
         CountField},
        {"slider outside clamp",
         [](FieldEditorMeta& m) noexcept {
             m.min = Int(0);
             m.sliderMin = Int(-1);
         },
         CountField},
        {"equal slider ends",
         [](FieldEditorMeta& m) noexcept {
             m.sliderMin = Int(3);
             m.max = Int(3);
         },
         CountField},
        {"zero step", [](FieldEditorMeta& m) noexcept { m.step = Int(0); }, CountField},
        {"units on string", [](FieldEditorMeta& m) noexcept { m.units = DisplayUnit::Centimeters; },
         LabelField},
        {"fixed units without units",
         [](FieldEditorMeta& m) noexcept {
             m.flags = static_cast<uint32>(FieldEditFlags::FixedUnits);
         },
         CountField},
        {"exclusive min without min",
         [](FieldEditorMeta& m) noexcept {
             m.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMin);
         },
         CountField},
        {"display after self",
         [](FieldEditorMeta& m) noexcept {
             m.displayAfter = GeneratedType<PropertyNode>::Schema().fields[LabelField].id;
         },
         LabelField},
        {"bundles on string", [](FieldEditorMeta& m) noexcept { m.assetBundles = Text("Ui"); },
         LabelField},
    };
    for (const Case& test : rejected) {
        FieldEditorMeta meta;
        meta.exposure = EditExposure::Edit;
        test.apply(meta);
        const ErrorCode error = RegisterNodeWith(meta, test.field);
        if (error != ErrorCode::InvalidArgument) {
            printf("  case: %s\n", test.name);
        }

        CHECK(error == ErrorCode::InvalidArgument);
    }

    // 맞는 숫자 범위·단위·DisplayAfter(다른 필드)는 받는다.
    FieldEditorMeta ranged;
    ranged.exposure = EditExposure::Edit;
    ranged.min = Int(0);
    ranged.max = Int(100);
    ranged.sliderMax = Int(50);
    ranged.step = Int(5);
    ranged.units = DisplayUnit::Seconds;
    ranged.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMin);
    ranged.displayAfter = GeneratedType<PropertyNode>::Schema().fields[LabelField].id;
    CHECK(RegisterNodeWith(ranged, CountField) == ErrorCode::None);

    // int32 폭 밖 값은 거부한다.
    FieldEditorMeta wide;
    wide.exposure = EditExposure::Edit;
    wide.max = Int(int64{1} << 40);
    CHECK(RegisterNodeWith(wide, CountField) == ErrorCode::InvalidArgument);
}

TEST(EditorMeta_ConditionProgramsAreShapeChecked) {
    const Guid label = GeneratedType<PropertyNode>::Schema().fields[LabelField].id;
    const Guid count = GeneratedType<PropertyNode>::Schema().fields[CountField].id;
    // count > 3 && !(label == null) 꼴의 바른 표.
    EditConditionOp good[6];
    good[0].code = EditConditionOpCode::LoadField;
    good[0].field = count;
    good[1].code = EditConditionOpCode::PushInt;
    good[1].number = Int(3);
    good[2].code = EditConditionOpCode::Greater;
    good[3].code = EditConditionOpCode::LoadField;
    good[3].field = label;
    good[4].code = EditConditionOpCode::Not;
    good[5].code = EditConditionOpCode::And;
    FieldEditorMeta meta;
    meta.exposure = EditExposure::Edit;
    meta.enableIf = {Span<const EditConditionOp>(good, 6), Text("count > 3 && !label")};
    CHECK(RegisterNodeWith(meta, LabelField) == ErrorCode::None);

    // 스택이 하나로 끝나지 않음·모르는 필드·원문 없는 표·PushInt 종류 어긋남은 거부한다.
    meta.enableIf = {Span<const EditConditionOp>(good, 5), Text("count > 3")};
    CHECK(RegisterNodeWith(meta, LabelField) == ErrorCode::InvalidArgument);
    EditConditionOp unknown[1];
    unknown[0].code = EditConditionOpCode::LoadField;
    unknown[0].field = Guid{0x1234, 0x5678};
    meta.enableIf = {Span<const EditConditionOp>(unknown, 1), Text("missing")};
    CHECK(RegisterNodeWith(meta, LabelField) == ErrorCode::InvalidArgument);
    meta.enableIf = {Span<const EditConditionOp>(good, 1), {}};
    CHECK(RegisterNodeWith(meta, LabelField) == ErrorCode::InvalidArgument);
    EditConditionOp mistyped[1];
    mistyped[0].code = EditConditionOpCode::PushInt;
    mistyped[0].number = Real(1.0);
    meta.enableIf = {Span<const EditConditionOp>(mistyped, 1), Text("1")};
    CHECK(RegisterNodeWith(meta, LabelField) == ErrorCode::InvalidArgument);

    // CallFunction은 함수 ID와 조회 시작 타입(functionType)이 둘 다 있어야 한다(CU1c2 — static
    // Type::Function()의 타입은 실행 중에 알 수 없다).
    EditConditionOp call[1];
    call[0].code = EditConditionOpCode::CallFunction;
    call[0].function = Guid{0x1111, 0x2222};
    meta.enableIf = {Span<const EditConditionOp>(call, 1), Text("Ready()")};
    CHECK(RegisterNodeWith(meta, LabelField) == ErrorCode::InvalidArgument);
    call[0].functionType = GeneratedType<PropertyNode>::Schema().id;
    CHECK(RegisterNodeWith(meta, LabelField) == ErrorCode::None);
    meta.enableIf = {};

    // Options 함수 ID와 조회 시작 타입(optionsType)은 함께 있거나 함께 없다.
    meta.options = Guid{0x3333, 0x4444};
    CHECK(RegisterNodeWith(meta, LabelField) == ErrorCode::InvalidArgument);
    meta.optionsType = GeneratedType<PropertyNode>::Schema().id;
    CHECK(RegisterNodeWith(meta, LabelField) == ErrorCode::None);
    meta.options = Guid{};
    CHECK(RegisterNodeWith(meta, LabelField) == ErrorCode::InvalidArgument);
}

TEST(EditorMeta_TypeAndEnumBlocksAreCopiedAndChecked) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(GeneratedType<AbstractBase>::Register(types));
        TypeSchema schema = GeneratedType<PropertyNode>::Schema();
        char name[] = "Property Node";
        TypeEditorMeta meta;
        meta.displayName = {name, 13};
        meta.category = Text("Tests|Reflection");
        meta.hideCategories = Text("Stats;Text|Inner");
        meta.flags = static_cast<uint32>(TypeEditFlags::HiddenInPicker);
        schema.editor = &meta;
        auto registered = types.Register(schema, GeneratedType<PropertyNode>::Ops());
        REQUIRE(registered);
        name[0] = 'X';
        auto lease = types.Acquire(schema.id);
        REQUIRE(lease);
        const TypeEditorMeta* copied = lease.Value().Schema().editor;
        REQUIRE(copied != nullptr);
        CHECK(copied != &meta);
        CHECK(StringView(copied->displayName.Data(), copied->displayName.Size()) ==
              StringView("Property Node"));
        CHECK(HasFlag(copied->flags, TypeEditFlags::HiddenInPicker));
        lease.Value().Reset();
        REQUIRE(types.Unregister(registered.Value()));

        // 빈 범주 목록 항목·모르는 플래그는 거부한다.
        meta.hideCategories = Text("Stats;;Text");
        CHECK(types.Register(schema, GeneratedType<PropertyNode>::Ops()).Error() ==
              ErrorCode::InvalidArgument);
        meta.hideCategories = {};
        meta.flags = 1u << 20;
        CHECK(types.Register(schema, GeneratedType<PropertyNode>::Ops()).Error() ==
              ErrorCode::InvalidArgument);
        // NotPlaceable은 WorldOnly 클래스만이다(EditorMetadata 2.9절 — PropertyNode는 WorldOnly가
        // 아니다).
        meta.flags = static_cast<uint32>(TypeEditFlags::NotPlaceable);
        CHECK(types.Register(schema, GeneratedType<PropertyNode>::Ops()).Error() ==
              ErrorCode::InvalidArgument);

        // struct 블록은 표시 문자열만 받는다(범주 목록·플래그는 클래스만).
        using reflection_fixture::EditorMetaEntry;
        TypeSchema entry = GeneratedType<EditorMetaEntry>::Schema();
        TypeEditorMeta structMeta;
        structMeta.displayName = Text("Entry");
        structMeta.hideCategories = Text("Hidden");
        entry.editor = &structMeta;
        CHECK(types.RegisterStruct(entry, GeneratedType<EditorMetaEntry>::Ops()).Error() ==
              ErrorCode::InvalidArgument);
        structMeta.hideCategories = {};
        structMeta.flags = static_cast<uint32>(TypeEditFlags::HiddenInPicker);
        CHECK(types.RegisterStruct(entry, GeneratedType<EditorMetaEntry>::Ops()).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(types.Shutdown());
    }

    {
        TypeRegistry types(allocator);
        EnumSchema schema = GeneratedType<TextureGroup>::Schema();
        Span<const char> helps[64];
        REQUIRE(schema.values.Size() <= 64);
        char first[] = "World textures";
        for (usize index = 0; index < schema.values.Size(); ++index) {
            helps[index] = index == 0 ? Span<const char>(first, 14) : Span<const char>();
        }

        EnumEditorMeta meta;
        meta.displayName = Text("Texture Group");
        meta.enumeratorHelp = {helps, schema.values.Size()};
        schema.editor = &meta;
        const RuntimeEnumOps ops{NativeTypeKey<TextureGroup>(), {}};
        auto registered = types.RegisterEnum(schema, ops);
        REQUIRE(registered);
        first[0] = 'X';
        auto lease = types.AcquireValueType(schema.id, TypeKind::Enum);
        REQUIRE(lease);
        const EnumEditorMeta* copied = lease.Value().Enum().editor;
        REQUIRE(copied != nullptr);
        REQUIRE(copied->enumeratorHelp.Size() == schema.values.Size());
        CHECK(StringView(copied->enumeratorHelp[0].Data(), copied->enumeratorHelp[0].Size()) ==
              StringView("World textures"));
        lease.Value().Reset();
        REQUIRE(types.Unregister(registered.Value()));

        // 열거자 도움말 수가 열거자 수와 다르면 거부한다.
        meta.enumeratorHelp = {helps, 1};
        CHECK(types.RegisterEnum(schema, ops).Error() == ErrorCode::InvalidArgument);
        CHECK(types.Shutdown());
    }
}

#if ROCKS_WITH_EDITOR_DATA
// 타입 블록의 필드 선언 순서(fieldOrder)는 생성기가 자기 편집 필드를 선언 순서로 채우고, 등록이
// 깊게 복사하며, 타입에 없는 ID·반복 ID는 거부한다(EditorMetadata 1.1절).
TEST(EditorMeta_FieldOrderIsCopiedAndChecked) {
    using reflection_fixture::EditorMetaEntry;
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    TypeSchema entry = GeneratedType<EditorMetaEntry>::Schema();
    REQUIRE(entry.editor != nullptr);
    REQUIRE(entry.editor->fieldOrder.Size() == 2);
    const auto nameOf = [&](const Guid& id) noexcept {
        for (const FieldSchema& field : entry.fields) {
            if (field.id == id) {
                return StringView(field.name.Data(), field.name.Size());
            }
        }

        return StringView();
    };
    CHECK(nameOf(entry.editor->fieldOrder[0]) == StringView("rank"));
    CHECK(nameOf(entry.editor->fieldOrder[1]) == StringView("weight"));

    // 등록은 순서를 깊게 복사한다.
    TypeEditorMeta meta = *entry.editor;
    Guid order[2] = {entry.editor->fieldOrder[0], entry.editor->fieldOrder[1]};
    meta.fieldOrder = {order, 2};
    entry.editor = &meta;
    auto registered = types.RegisterStruct(entry, GeneratedType<EditorMetaEntry>::Ops());
    REQUIRE(registered);
    order[0] = Guid{};
    {
        auto lease = types.AcquireValueType(entry.id, TypeKind::Struct);
        REQUIRE(lease);
        const TypeEditorMeta* copied = lease.Value().Schema().editor;
        REQUIRE(copied != nullptr);
        CHECK(copied->fieldOrder.Data() != order);
        REQUIRE(copied->fieldOrder.Size() == 2);
        CHECK(nameOf(copied->fieldOrder[0]) == StringView("rank"));
        CHECK(nameOf(copied->fieldOrder[1]) == StringView("weight"));
    }

    REQUIRE(types.Unregister(registered.Value()));

    // 타입에 없는 ID는 거부한다.
    order[0] = Guid{0x1234u, 0x5678u};
    CHECK(types.RegisterStruct(entry, GeneratedType<EditorMetaEntry>::Ops()).Error() ==
          ErrorCode::InvalidArgument);
    // 같은 ID를 두 번 적으면 거부한다.
    order[0] = order[1];
    CHECK(types.RegisterStruct(entry, GeneratedType<EditorMetaEntry>::Ops()).Error() ==
          ErrorCode::InvalidArgument);
    // 비어 있으면 순서 정보가 없다는 뜻이며 받는다.
    meta.fieldOrder = {};
    auto empty = types.RegisterStruct(entry, GeneratedType<EditorMetaEntry>::Ops());
    REQUIRE(empty);
    REQUIRE(types.Unregister(empty.Value()));
    CHECK(types.Shutdown());
}
#endif

TEST(EditorMeta_DisplayUnitNamesRoundTrip) {
    CHECK(DisplayUnitName(DisplayUnit::None).IsEmpty());
    CHECK(DisplayUnitName(DisplayUnit::Centimeters) == StringView("Centimeters"));
    CHECK(DisplayUnitName(DisplayUnit::Fahrenheit) == StringView("Fahrenheit"));
    CHECK(DisplayUnitName(DisplayUnit::GigaPascals) == StringView("GigaPascals"));
    for (uint32 value = 1; value < DisplayUnitCount; ++value) {
        const auto unit = static_cast<DisplayUnit>(value);
        auto parsed = ParseDisplayUnit(DisplayUnitName(unit));
        REQUIRE(parsed);
        CHECK(parsed.Value() == unit);
    }

    // 정규 이름만 받는다(대소문자·약어·UE 철자 Farenheit·빈 값 거부).
    CHECK(ParseDisplayUnit("centimeters").Error() == ErrorCode::NotFound);
    CHECK(ParseDisplayUnit("cm").Error() == ErrorCode::NotFound);
    CHECK(ParseDisplayUnit("Farenheit").Error() == ErrorCode::NotFound);
    CHECK(ParseDisplayUnit("").Error() == ErrorCode::NotFound);
}

// 기본 표시 이름은 UE FName::NameToDisplayString과 같은 결과다(EditorMetadata 1.4절). 기대값은 UE
// 5.8.4 UnrealNames.cpp:2724-2890을 손으로 따라 만든 것이다(낱말 경계 2799-2808행, 밑줄
// 2816-2820행, 관사 2826-2868행).
TEST(EditorMeta_DefaultDisplayNameFollowsUnreal) {
    SystemAllocator allocator;
    String out(allocator);
    struct Case {
        const char* input;
        const char* expected;
    };
    const Case cases[] = {
        {"relativeTransform", "Relative Transform"},
        {"use3DSound", "Use 3DSound"},   // 숫자·대문자 연속은 한 낱말
        {"maxLODCount", "Max LODCount"}, // 대문자 연속 뒤 대문자+소문자도 나누지 않는다
        {"HTTPServer", "HTTPServer"},
        {"uv2Channel", "Uv 2Channel"},
        {"useInWorld", "Use in World"},  // 관사·전치사는 소문자
        {"forInstance", "For Instance"}, // 뒤 글자가 소문자면 관사가 아니다
        {"aToB", "A to B"},
        {"theCount", "The Count"}, // 첫 글자는 늘 대문자
        {"enable_shadow", "Enable Shadow"},
        {"value_2", "Value 2"},
        {"id_", "Id"}, // 끝 밑줄(private 멤버 접미)은 뗀다(1.4절 개정 23)
        {"assetId_", "Asset Id"},
        {"_", ""},
        {"x", "X"},
        // ASCII 밖의 글자는 대소문자가 없는 글자로 그대로 둔다.
        {"\uBC18\uC9C0\uB984Max", "\uBC18\uC9C0\uB984 Max"},
        {"max\uAC12", "Max\uAC12"},
        {"value_\uAC12", "Value \uAC12"},
        {"", ""},
    };
    for (const Case& test : cases) {
        REQUIRE(DefaultDisplayName(StringView(test.input), out));
        if (out.View() != StringView(test.expected)) {
            printf("  input '%s' -> '%.*s'\n", test.input, static_cast<int>(out.View().ByteCount()),
                   out.View().Data());
        }

        CHECK(out.View() == StringView(test.expected));
    }

    // 필드 표시 이름은 displayName이 먼저다.
    const FieldSchema& label = GeneratedType<PropertyNode>::Schema().fields[LabelField];
    REQUIRE(FieldDisplayNameSource(label, out));
    CHECK(out.View() == StringView("\xED\x91\x9C\xEC\x8B\x9C \xEC\x9D\xB4\xEB\xA6\x84"));
    const FieldSchema& child = GeneratedType<PropertyNode>::Schema().fields[1];
    REQUIRE(FieldDisplayNameSource(child, out));
    CHECK(out.View() == StringView("Transient Child"));

    // 타입 표시 이름은 DisplayName → 도구 이름 → 이름 순이다. 도움말은 편집 블록 Help다.
    static constexpr char TypeName[] = "probeSettings";
    static constexpr char TypeToolName[] = "editorProbe";
    static constexpr char TypeLabel[] = "Probe";
    static constexpr char TypeHelp[] = "Probe help";
    TypeSchema type{};
    type.name = {TypeName, sizeof(TypeName) - 1};
    REQUIRE(TypeDisplayNameSource(type, out));
    CHECK(out.View() == StringView("Probe Settings"));
    CHECK(TypeHelpSource(type).IsEmpty());
    type.toolName = {TypeToolName, sizeof(TypeToolName) - 1};
    REQUIRE(TypeDisplayNameSource(type, out));
    CHECK(out.View() == StringView("Editor Probe"));
    TypeEditorMeta typeMeta{};
    typeMeta.displayName = {TypeLabel, sizeof(TypeLabel) - 1};
    typeMeta.help = {TypeHelp, sizeof(TypeHelp) - 1};
    type.editor = &typeMeta;
    REQUIRE(TypeDisplayNameSource(type, out));
    CHECK(out.View() == StringView("Probe"));
    CHECK(TypeHelpSource(type) == StringView("Probe help"));
}

// 생성 코드가 지정자마다 편집 블록을 맞게 낸다(EditorMetadata 2장 CU1b — EditorMetaFixture.h). 편집
// 데이터가 꺼진 빌드는 블록이 없다.
#if ROCKS_WITH_EDITOR_DATA
// schema에서 이름이 name인 함수의 ID다(없으면 Guid{}).
Guid FunctionIdNamed(const TypeSchema& schema, StringView name) noexcept {
    for (const FunctionSchema& function : schema.functions) {
        if (StringView(function.name.Data(), function.name.Size()) == name) {
            return function.id;
        }
    }

    return Guid{};
}

bool OpIs(const EditConditionOp& op, EditConditionOpCode code) noexcept {
    return op.code == code;
}

// 생성 편집 조건 표(EditorMetadata 3.3·3.6절 — CU1c1): 연산 순서, 필드·함수 ID, static 표지, enum
// 값, 정수 부호, Float32 리터럴 반올림, 인라인 토글·NoInlineToggle 플래그, 원문.
template <class FieldOf>
void CheckGeneratedConditions(const TypeSchema& schema, const FieldOf& field) noexcept {
    using Op = EditConditionOpCode;
    const FieldEditorMeta* useLimit = field("useLimit").editor;
    REQUIRE(useLimit != nullptr);
    CHECK(HasFlag(useLimit->flags, FieldEditFlags::InlineToggle));
    CHECK(useLimit->enableIf.ops.Size() == 0 && useLimit->showIf.ops.Size() == 0);

    const FieldEditorMeta* limit = field("limit").editor;
    REQUIRE(limit != nullptr);
    REQUIRE(limit->enableIf.ops.Size() == 1);
    CHECK(OpIs(limit->enableIf.ops[0], Op::LoadField) &&
          limit->enableIf.ops[0].field == field("useLimit").id);
    CHECK(StringView(limit->enableIf.text.Data(), limit->enableIf.text.Size()) ==
          StringView("useLimit"));

    // mode == EditorMetaMode::Fast && features & ...::Fog
    const FieldEditorMeta* strength = field("strength").editor;
    REQUIRE(strength != nullptr);
    const Span<const EditConditionOp> enable = strength->enableIf.ops;
    REQUIRE(enable.Size() == 7);
    CHECK(OpIs(enable[0], Op::LoadField) && enable[0].field == field("mode").id);
    CHECK(OpIs(enable[1], Op::PushEnum) && enable[1].number.kind == EditNumber::Kind::Int &&
          enable[1].number.integer == 1);
    CHECK(OpIs(enable[2], Op::Equal));
    CHECK(OpIs(enable[3], Op::LoadField) && enable[3].field == field("features").id);
    CHECK(OpIs(enable[4], Op::PushEnum) && enable[4].number.integer == 2);
    CHECK(OpIs(enable[5], Op::BitTest));
    CHECK(OpIs(enable[6], Op::And));

    // ratio > 0.1 || limit >= -2 || bytes != 7 || link == null || IsTunable() || ...AlwaysShown()
    const Span<const EditConditionOp> show = strength->showIf.ops;
    REQUIRE(show.Size() == 19);
    CHECK(OpIs(show[0], Op::LoadField) && show[0].field == field("ratio").id);
    CHECK(OpIs(show[1], Op::PushFloat) && show[1].number.kind == EditNumber::Kind::Float &&
          show[1].number.real == static_cast<double>(0.1f));
    CHECK(OpIs(show[2], Op::Greater));
    CHECK(OpIs(show[3], Op::LoadField) && show[3].field == field("limit").id);
    CHECK(OpIs(show[4], Op::PushInt) && show[4].number.integer == -2);
    CHECK(OpIs(show[5], Op::GreaterEqual) && OpIs(show[6], Op::Or));
    CHECK(OpIs(show[7], Op::LoadField) && show[7].field == field("bytes").id);
    CHECK(OpIs(show[8], Op::PushUInt) && show[8].number.kind == EditNumber::Kind::UInt &&
          show[8].number.unsignedValue == 7);
    CHECK(OpIs(show[9], Op::NotEqual) && OpIs(show[10], Op::Or));
    CHECK(OpIs(show[11], Op::LoadField) && show[11].field == field("link").id);
    CHECK(OpIs(show[12], Op::PushNull) && OpIs(show[13], Op::Equal) && OpIs(show[14], Op::Or));
    CHECK(OpIs(show[15], Op::CallFunction) && !show[15].staticCall &&
          show[15].function == FunctionIdNamed(schema, "IsTunable") &&
          show[15].functionType == schema.id);
    CHECK(OpIs(show[16], Op::Or));
    CHECK(OpIs(show[17], Op::CallFunction) && show[17].staticCall &&
          show[17].function == FunctionIdNamed(schema, "AlwaysShown") &&
          show[17].functionType == schema.id);
    CHECK(OpIs(show[18], Op::Or));
    CHECK(show[15].function != Guid{} && show[17].function != Guid{});

    // advancedMode == false, NoInlineToggle
    const FieldEditorMeta* fallback = field("fallback").editor;
    REQUIRE(fallback != nullptr);
    CHECK(HasFlag(fallback->flags, FieldEditFlags::NoInlineToggle));
    REQUIRE(fallback->enableIf.ops.Size() == 3);
    CHECK(OpIs(fallback->enableIf.ops[1], Op::PushBool) && !fallback->enableIf.ops[1].boolean);
    CHECK(OpIs(fallback->enableIf.ops[2], Op::Equal));
}
#endif

TEST(EditorMeta_GeneratedBlocksCarrySpecifiers) {
    using reflection_fixture::EditorMetaEntry;
    using reflection_fixture::EditorMetaHolder;
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(GeneratedType<reflection_fixture::EditorMetaMode>::Register(types));
        REQUIRE(GeneratedType<reflection_fixture::EditorMetaFeatures>::Register(types));
        REQUIRE(GeneratedType<EditorMetaEntry>::Register(types));
        REQUIRE(GeneratedType<EditorMetaHolder>::Register(types));
        auto holder = types.Acquire(GeneratedType<EditorMetaHolder>::Id());
        REQUIRE(holder);
        const TypeSchema& schema = holder.Value().Schema();
#if ROCKS_WITH_EDITOR_DATA
        const auto field = [&](StringView name) noexcept -> const FieldSchema& {
            for (const FieldSchema& candidate : schema.fields) {
                if (StringView(candidate.name.Data(), candidate.name.Size()) == name) {
                    return candidate;
                }
            }

            return schema.fields[0];
        };
        const auto text = [](Span<const char> value) noexcept {
            return StringView(value.Data(), value.Size());
        };
        const FieldEditorMeta* delay = field("delay").editor;
        REQUIRE(delay != nullptr);
        CHECK(delay->exposure == EditExposure::Edit);
        CHECK(text(delay->category) == StringView("Tuning|Limits"));
        CHECK(text(delay->help) == StringView("Seconds before respawn.\nZero disables."));
        CHECK(delay->min.kind == EditNumber::Kind::Int && delay->min.integer == 0);
        CHECK(delay->max.kind == EditNumber::Kind::Int && delay->max.integer == 600);
        CHECK(delay->sliderMax.integer == 120 && delay->step.integer == 5);
        CHECK(delay->sliderMin.kind == EditNumber::Kind::None);
        CHECK(delay->units == DisplayUnit::Seconds);

        const FieldEditorMeta* ratio = field("ratio").editor;
        REQUIRE(ratio != nullptr);
        CHECK(HasFlag(ratio->flags, FieldEditFlags::Advanced));
        CHECK(HasFlag(ratio->flags, FieldEditFlags::ExclusiveMin));
        CHECK(ratio->min.kind == EditNumber::Kind::Float && ratio->min.real == 0.0);
        // Float32 필드의 한정자는 float로 반올림한 값이다(EditorMetadata 2.3절).
        CHECK(ratio->max.real == static_cast<double>(0.1f));

        const FieldEditorMeta* offset = field("offset").editor;
        REQUIRE(offset != nullptr);
        CHECK(offset->min.kind == EditNumber::Kind::Float && offset->min.real == -1.5);
        CHECK(offset->sliderExponent == 2.0);
        CHECK(offset->displayAfter == field("delay").id);

        REQUIRE(field("note").editor != nullptr);
        CHECK(HasFlag(field("note").editor->flags, FieldEditFlags::MultiLine));
        const FieldEditorMeta* entries = field("entries").editor;
        REQUIRE(entries != nullptr);
        CHECK(text(entries->elementTitle) == StringView("Rank {rank}"));
        CHECK(HasFlag(entries->flags, FieldEditFlags::FixedOrder));
        CHECK(HasFlag(entries->flags, FieldEditFlags::NoDuplicate));
        const FieldEditorMeta* bytes = field("bytes").editor;
        REQUIRE(bytes != nullptr);
        CHECK(bytes->exposure == EditExposure::DisplayOnly);
        CHECK(bytes->units == DisplayUnit::Bytes &&
              HasFlag(bytes->flags, FieldEditFlags::FixedUnits));
        CHECK(field("hidden").editor == nullptr);

        // 객체·클래스 필터와 후보 함수(EditorMetadata 2.5·2.6절).
        const FieldEditorMeta* link = field("link").editor;
        REQUIRE(link != nullptr);
        REQUIRE(link->allowedTypes.Size() == 1);
        CHECK(link->allowedTypes[0] == GeneratedType<EditorMetaHolder>::Id());
        CHECK(HasFlag(link->flags, FieldEditFlags::NoClear));
        CHECK(HasFlag(link->flags, FieldEditFlags::Instanced));
        const FieldEditorMeta* kind = field("kind").editor;
        REQUIRE(kind != nullptr);
        CHECK(HasFlag(kind->flags, FieldEditFlags::AllowAbstract));
        CHECK(kind->mustImplement == TypeIdOf<reflection_fixture::IFixtureMarked>());
        const FieldEditorMeta* preset = field("preset").editor;
        REQUIRE(preset != nullptr);
        CHECK(!preset->optionsStatic);
        CHECK(preset->optionsType == schema.id);
        bool optionsFound = false;
        for (const FunctionSchema& function : schema.functions) {
            optionsFound =
                optionsFound || (function.id == preset->options &&
                                 StringView(function.name.Data(), function.name.Size()) ==
                                     StringView("PresetOptions"));
        }

        CHECK(optionsFound);
        CheckGeneratedConditions(schema, field);

        auto entry = types.AcquireValueType(GeneratedType<EditorMetaEntry>::Id(), TypeKind::Struct);
        REQUIRE(entry);
        const FieldEditorMeta* rank = nullptr;
        for (const FieldSchema& member : entry.Value().Schema().fields) {
            if (StringView(member.name.Data(), member.name.Size()) == StringView("rank")) {
                rank = member.editor;
            }
        }

        REQUIRE(rank != nullptr);
        CHECK(rank->scope == EditScope::Instance);
        CHECK(rank->min.kind == EditNumber::Kind::Int);
        entry.Value().Reset();
#else
        for (const FieldSchema& candidate : schema.fields) {
            CHECK(candidate.editor == nullptr);
        }
#endif
        holder.Value().Reset();
        CHECK(types.Shutdown());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 열거자 Help는 enum 편집 블록의 열거자 도움말로 간다(EditorMetadata 2.8절 — 편집 데이터가 꺼진
// 빌드는 블록이 없다).
TEST(EditorMeta_EnumeratorHelpReachesTheEnumBlock) {
    const EnumSchema& schema = GeneratedType<TextureGroup>::Schema();
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(schema.editor != nullptr);
    REQUIRE(schema.editor->enumeratorHelp.Size() == schema.values.Size());
    for (usize index = 0; index < schema.values.Size(); ++index) {
        const Span<const char> help = schema.editor->enumeratorHelp[index];
        const bool eightBit = schema.values[index].value == 7;
        CHECK(StringView(help.Data(), help.Size()) ==
              (eightBit ? StringView("Eight-bit data textures") : StringView()));
    }
#else
    CHECK(schema.editor == nullptr);
#endif
}

} // namespace editor_meta_registration_tests_file
