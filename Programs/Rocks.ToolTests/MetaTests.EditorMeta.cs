using Rocks.MetaCompiler;

namespace Rocks.ToolTests;

// meta 시험 중 편집 메타데이터 지정자(Docs/Design/EditorMetadata 2장·4.1절 — CU1b1) 진단 시험이다. 지정자마다 음성 사례를 진단 코드로
// 본다(양성·생성 블록 값은 FoundationTests EditorMeta_GeneratedBlocksCarrySpecifiers가 실행 중에 본다).
internal static partial class MetaTests
{
    private const string EditorPreamble = "#include <Core/Containers/Array.h>\n" + Preamble;

    // 클래스 Value의 필드 하나(지정자·형식·이름)를 둔 원본이다.
    private static string EditorField(string specifiers, string type = "rocks::int32", string name = "value", string initializer = " = 0") =>
        EditorPreamble + "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nROCKS_PROPERTY(" + specifiers + ") " + type + " " + name + initializer + ";\n};\n}\n";

    private static void RegisterEditorMeta(MetaContext context)
    {
        // 노출 조합과 노출이 필요한 지정자(RMC3401).
        AddRejectGroup(context, "Meta.EditorExposureCombinations", [
            EditorField("Edit, DisplayOnly"),
            EditorField("EditScope = \"Instance\""),
            EditorField("Min = 0"),
            EditorField("Category = \"Tuning\""),
            EditorField("Advanced"),
            EditorField("Units = \"Seconds\"")],
            "RMC3401", "");
        AddRejectGroup(context, "Meta.EditorScopeValueIsChecked", [
            EditorField("Edit, EditScope = \"Template\"")],
            "RMC3401", "EditScope");
        // 편집 위치는 WorldOnly 클래스 필드와 struct 멤버만(RMC3402).
        AddRejectGroup(context, "Meta.EditorScopeNeedsWorldOnlyOrStruct", [
            EditorField("Edit, EditScope = \"Archetype\"")],
            "RMC3402", "EditScope");
        // Atomic struct 멤버의 EditScope, 바깥 필드와 struct 안 멤버의 반대 위치(RMC3402 — UiToolkit 7.3 (a)).
        AddRejectGroup(context, "Meta.EditorScopeAtomicAndContradiction", [
            EditorPreamble + "ROCKS_STRUCT(Atomic)\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(Edit, EditScope = \"Instance\") rocks::int32 rank = 0;\n};\n}\n",
            EditorPreamble + "ROCKS_STRUCT()\nstruct Entry {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(Edit, EditScope = \"Instance\") rocks::int32 rank = 0;\n};\n" +
                "ROCKS_STRUCT()\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(Edit, EditScope = \"Archetype\") Entry inner;\n};\n}\n"],
            "RMC3402", "EditScope");
        // 엔진 모듈의 노출 필드는 범주가 필요하다(RMC3403 — 빌드가 --module-kind engine을 넘긴다). 범주가 있거나 엔진이 아니면 받는다.
        context.Suite.Add("Meta.EditorEngineFieldsNeedCategory", async () =>
        {
            using Probe probe = new(context.Options, context.Environment, context.Generator, context.Compiler, MetaCompilerArguments.Module);
            await probe.RejectAsync(EditorField("Edit"), "RMC3403", "Category", ["--module-kind", "engine"]);
            await probe.RejectAsync(EditorField("DisplayOnly, Min = 0"), "RMC3403", "Category", ["--module-kind", "engine"]);
            await probe.RejectAsync(EditorField("Edit"), "RMC1000", "--module-kind", ["--module-kind", "game"]);
        });
        // 범주가 있으면 엔진 모듈도 받고, 엔진이 아니면 범주 없이도 받는다(생성 코드 대조까지 — 로컬 Clang 환경이 없으면 다른 생성 시험처럼 실패한다).
        context.Suite.Add("Meta.EditorModuleKindAcceptsCategorizedFields", async () =>
        {
            using Probe probe = new(context.Options, context.Environment, context.Generator, context.Compiler, MetaCompilerArguments.Module);
            await probe.GenerateAsync(EditorField("Edit, Category = \"Tuning\""), extra: ["--module-kind", "engine"]);
            await probe.GenerateAsync(EditorField("Edit"), extra: ["--module-kind", "other"]);
        });
        // FlattenStruct는 struct와 InstancedStruct 필드가 받는다(RocksStrata 31장 STD129 — 설정 화면 대리 객체).
        context.Suite.Add("Meta.EditorFlattenStructAcceptsStructs", async () =>
        {
            using Probe probe = new(context.Options, context.Environment, context.Generator, context.Compiler, MetaCompilerArguments.Module);
            await probe.GenerateAsync("#include <Object/InstancedStruct.h>\n" + EditorPreamble +
                "ROCKS_STRUCT()\nstruct Slot {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(Edit) rocks::int32 icon = 0;\n};\n" +
                "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nROCKS_PROPERTY(Edit, FlattenStruct) Slot slot;\n" +
                "ROCKS_PROPERTY(Edit, FlattenStruct) rocks::InstancedStruct<> extra;\n};\n}\n");
        });
        // MultiLine은 문자열과 표시 문구 Text 필드·그 배열이 받는다(EditorMetadata 2.2절, UE FText MultiLine — UiToolkit 46장 WM2).
        context.Suite.Add("Meta.EditorMultiLineAcceptsStringAndText", async () =>
        {
            using Probe probe = new(context.Options, context.Environment, context.Generator, context.Compiler, MetaCompilerArguments.Module);
            await probe.GenerateAsync("#include <Core/Text/String.h>\n#include <Localization/Text.h>\n" + EditorPreamble +
                "ROCKS_CLASS()\nstruct Value : public rocks::Object {\n" +
                "explicit Value(rocks::Allocator& allocator) noexcept : note(allocator), lines(allocator) {}\n" +
                "ROCKS_PROPERTY(Edit, MultiLine) rocks::String note;\n" +
                "ROCKS_PROPERTY(Edit, MultiLine) rocks::Text label;\n" +
                "ROCKS_PROPERTY(Edit, MultiLine) rocks::Array<rocks::Text> lines;\n};\n}\n");
        });
        // 범위·단위는 struct 안 컨테이너의 원소·Map 값까지 숫자 하나의 종류면 받는다(EditorMetadata 2.4절 — PerPlatformFloat 모양).
        string LimitedStruct(string members, string specifiers) =>
            "#include <Core/Containers/OrderedMap.h>\n#include <Core/Text/Name.h>\n" + EditorPreamble +
            "ROCKS_STRUCT()\nstruct Slot {\nROCKS_GENERATED_BODY()\nexplicit Slot(rocks::Allocator& a) noexcept : byKey(a) {}\n" + members + "};\n" +
            "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nexplicit Value(rocks::Allocator& a) noexcept : slot(a) {}\n" +
            "ROCKS_PROPERTY(" + specifiers + ") Slot slot;\n};\n}\n";
        context.Suite.Add("Meta.EditorRangeAcceptsContainersInStructs", async () =>
        {
            using Probe probe = new(context.Options, context.Environment, context.Generator, context.Compiler, MetaCompilerArguments.Module);
            await probe.GenerateAsync(LimitedStruct(
                "ROCKS_PROPERTY(Edit) float codes = 0.0f;\nROCKS_PROPERTY(Edit) rocks::OrderedMap<rocks::Name, float> byKey;\n",
                "Edit, Min = 0, Max = 8, Units = \"Centimeters\""));
            await probe.GenerateAsync(LimitedStruct(
                "ROCKS_PROPERTY(Edit) rocks::int32 codes = 0;\nROCKS_PROPERTY(Edit) rocks::OrderedMap<rocks::Name, rocks::int32> byKey;\n",
                "Edit, Min = 0"));
            // 안팎 범위가 한 값에서 만나도 받는다.
            await probe.GenerateAsync(LimitedStruct(
                "ROCKS_PROPERTY(Edit, Min = 5) float codes = 5.0f;\nROCKS_PROPERTY(Edit) rocks::OrderedMap<rocks::Name, float> byKey;\n",
                "Edit, Max = 5"));
        });
        AddRejectGroup(context, "Meta.EditorRangeStructMembersOverlap", [
            LimitedStruct("ROCKS_PROPERTY(Edit, Min = 6) float codes = 6.0f;\nROCKS_PROPERTY(Edit) rocks::OrderedMap<rocks::Name, float> byKey;\n", "Edit, Max = 5"),
            LimitedStruct("ROCKS_PROPERTY(Edit, Max = -1) rocks::int32 codes = -1;\nROCKS_PROPERTY(Edit) rocks::OrderedMap<rocks::Name, rocks::int32> byKey;\n", "Edit, Min = 0"),
            LimitedStruct("ROCKS_PROPERTY(Edit, Min = 5, ExclusiveMin) float codes = 6.0f;\nROCKS_PROPERTY(Edit) rocks::OrderedMap<rocks::Name, float> byKey;\n", "Edit, Max = 5")],
            "RMC3407", "does not overlap");
        AddRejectGroup(context, "Meta.EditorRangeStructContainerKinds", [
            LimitedStruct("ROCKS_PROPERTY(Edit) bool codes = false;\nROCKS_PROPERTY(Edit) rocks::OrderedMap<rocks::Name, bool> byKey;\n", "Edit, Min = 0"),
            LimitedStruct("ROCKS_PROPERTY(Edit) float codes = 0.0f;\nROCKS_PROPERTY(Edit) rocks::OrderedMap<rocks::Name, rocks::int32> byKey;\n", "Edit, Min = 0"),
            LimitedStruct("ROCKS_PROPERTY(Edit) float codes = 0.0f;\nROCKS_PROPERTY(Edit) rocks::OrderedMap<rocks::Name, rocks::Name> byKey;\n", "Edit, Units = \"Centimeters\"")],
            "RMC3408", "");
        // 표시 문자열 규칙(RMC3404).
        AddRejectGroup(context, "Meta.EditorDisplayTextRules", [
            EditorField("Edit, Help = \"\""),
            EditorField("Edit, Help = \"a\\tb\""),
            EditorField("DisplayName = \"\""),
            EditorField("DisplayName = \"line\\nbreak\""),
            EditorField("DisplayName = \"" + new string('a', 129) + "\""),
            EditorPreamble + "ROCKS_ENUM()\nenum class Mode : rocks::uint8 {\nFirst ROCKS_ENUMERATOR(Help = \"\") = 0,\n};\n}\n",
            EditorPreamble + "ROCKS_ENUM()\nenum class Mode : rocks::uint8 {\nFirst ROCKS_ENUMERATOR(Help = \"a\\tb\") = 0,\n};\n}\n"],
            "RMC3404", "");
        // 범주 경로 문법(RMC3405).
        AddRejectGroup(context, "Meta.EditorCategoryPathRules", [
            EditorField("Edit, Category = \"A||B\""),
            EditorField("Edit, Category = \"A| B\""),
            EditorField("Edit, Category = \"A|\""),
            EditorField("Edit, Category = \"\""),
            EditorField("Edit, Category = \"" + string.Join('|', Enumerable.Range(0, 9).Select(index => "S" + index)) + "\""),
            EditorField("Edit, Category = \"" + new string('a', 65) + "\"")],
            "RMC3405", "Category");
        // 숫자 한정자 값(RMC3406): 정수 필드의 소수, 형식 폭 밖, Step·SliderExponent ≤ 0.
        AddRejectGroup(context, "Meta.EditorNumberValues", [
            EditorField("Edit, Min = 0.5"),
            EditorField("Edit, Max = 300", "rocks::int8"),
            EditorField("Edit, Min = -1", "rocks::uint32"),
            EditorField("Edit, Step = 0"),
            EditorField("Edit, SliderExponent = 0", "float", "value", " = 0.0f"),
            EditorField("Edit, Max = 1e40", "float", "value", " = 0.0f"),
            EditorField("Edit, Min = 01"),
            EditorField("Edit, Max = 1.", "float", "value", " = 0.0f")],
            "RMC3406", "");
        // 범위 순서(RMC3407).
        AddRejectGroup(context, "Meta.EditorRangeOrder", [
            EditorField("Edit, Min = 5, Max = 1"),
            EditorField("Edit, SliderMin = 9, SliderMax = 3"),
            EditorField("Edit, Min = 0, SliderMin = -1"),
            EditorField("Edit, Max = 10, SliderMax = 11"),
            EditorField("Edit, SliderMin = 3, Max = 3"),
            EditorField("Edit, Max = 10, SliderMin = 20"),
            EditorField("Edit, Min = 10, SliderMax = 5"),
            EditorField("Edit, ExclusiveMin")],
            "RMC3407", "");
        // 지정자와 필드 종류(RMC3408).
        AddRejectGroup(context, "Meta.EditorSpecifierFieldKinds", [
            EditorField("Edit, Min = 0", "rocks::String", "value", ""),
            EditorField("Edit, MultiLine"),
            "#include <Core/Text/Name.h>\n" + EditorField("Edit, MultiLine", "rocks::Name", "value", ""),
            EditorField("Edit, FixedOrder"),
            EditorField("Edit, NoAlpha"),
            EditorField("Edit, FlattenStruct")],
            "RMC3408", "");
        // 단위(RMC3409).
        AddRejectGroup(context, "Meta.EditorUnitsAreChecked", [
            EditorField("Edit, Units = \"cm\""),
            EditorField("Edit, Units = \"Farenheit\""),
            EditorField("Edit, FixedUnits")],
            "RMC3409", "Units");
        // 객체·클래스 필터(RMC3415)와 그 플래그의 필드 종류(RMC3408).
        const string target = "ROCKS_CLASS()\nstruct Target : public rocks::Object {};\n";
        string Reference(string specifiers, string type = "rocks::ObjectRef<Target>") =>
            "#include <Object/ClassRef.h>\n#include <Object/AssetId.h>\n" + EditorPreamble + target +
            "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nROCKS_PROPERTY(" + specifiers + ") " + type + " value;\n};\n}\n";
        AddRejectGroup(context, "Meta.EditorTypeFiltersAreChecked", [
            Reference("Edit, AllowedTypes = \"probe::Missing\""),
            Reference("Edit, AllowedTypes = \"probe::Target, probe::Value\""),
            Reference("Edit, AllowedTypes = \"probe::Value\""),
            Reference("Edit, ExcludedTypes = \"probe::Target,probe::Target\""),
            Reference("Edit, MustImplement = \"probe::Target\""),
            EditorField("Edit, AllowedTypes = \"probe::Value\"")],
            "RMC3415", "");
        AddRejectGroup(context, "Meta.EditorReferenceFlagsNeedReferences", [
            EditorField("Edit, NoClear"),
            Reference("Edit, AllowAbstract")],
            "RMC3408", "");
        // 저장되는 객체 참조(rocks::SoftEntityId) 필드도 참조처럼 좁히고 NoClear를 받는다(EditorMetadata 2.6절). 필터 이름은 클래스나
        // interface이고 다른 struct 필드는 받지 않는다.
        string EntityField(string specifiers, string type = "rocks::SoftEntityId") =>
            EditorPreamble + target + "ROCKS_STRUCT()\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY() rocks::int32 rank = 0;\n};\n}\n" +
            "namespace rocks {\nROCKS_STRUCT()\nstruct SoftEntityId {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY() rocks::int32 entity = 0;\n};\n}\n" +
            "namespace probe {\nROCKS_CLASS()\nstruct Value : public rocks::Object {\nexplicit Value(rocks::Allocator& a) noexcept : items(a) {}\n" +
            "ROCKS_PROPERTY(" + specifiers + ") " + type + " value;\nROCKS_PROPERTY(" + specifiers + ") rocks::Array<" + type + "> items;\n};\n}\n";
        context.Suite.Add("Meta.EditorTypeFiltersAcceptEntityReferences", async () =>
        {
            using Probe probe = new(context.Options, context.Environment, context.Generator, context.Compiler, MetaCompilerArguments.Module);
            await probe.GenerateAsync(EntityField("Edit, NoClear, AllowedTypes = \"probe::Target\""));
        });
        AddRejectGroup(context, "Meta.EditorEntityReferenceFiltersAreChecked", [
            EntityField("Edit, AllowedTypes = \"probe::Pack\""),
            EntityField("Edit, AllowedTypes = \"probe::Missing\""),
            EntityField("Edit, AllowedTypes = \"probe::Target\"", "Pack")],
            "RMC3415", "");
        AddRejectGroup(context, "Meta.EditorNoClearRejectsPlainStructs", [
            EntityField("Edit, NoClear", "Pack")],
            "RMC3408", "");
        // 안쪽 객체를 만들어 담는 필드(EditorMetadata 2.6절): 강한 객체 참조와 그 배열만, 에셋 타입과 선언 subobject는 안 된다.
        string InlineField(string type, string specifiers = "Edit, Instanced") =>
            "#include <Object/ObjectRefArray.h>\n#include <Object/ObjectRefs.h>\n#include <Object/SoftObjectRef.h>\n" + EditorPreamble +
            "ROCKS_CLASS(CollapseCategories)\nstruct Part : public rocks::Object {\nROCKS_PROPERTY(Edit) rocks::int32 count = 0;\n};\n}\n" +
            "namespace rocks {\nROCKS_CLASS(Abstract)\nstruct Asset : public rocks::Object {\n};\n}\n" +
            "namespace probe {\nROCKS_CLASS()\nstruct Thing : public rocks::Asset {\n};\n" +
            "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nexplicit Value(rocks::Allocator& a) noexcept : value(a) {}\n" +
            "ROCKS_PROPERTY(" + specifiers + ") " + type + " value;\n};\n}\n";
        context.Suite.Add("Meta.EditorInstancedAcceptsObjectReferences", async () =>
        {
            using Probe probe = new(context.Options, context.Environment, context.Generator, context.Compiler, MetaCompilerArguments.Module);
            await probe.GenerateAsync(InlineField("rocks::ObjectRefArray<Part>"));
        });
        AddRejectGroup(context, "Meta.EditorInstancedIsChecked", [
            EditorField("Edit, Instanced"),
            InlineField("rocks::ObjectRefArray<Thing>"),
            InlineField("rocks::Array<rocks::WeakObjectRef<Part>>"),
            InlineField("rocks::Array<rocks::SoftObjectRef<Part>>"),
            SubobjectOwner("ROCKS_PROPERTY(Subobject, Root) rocks::ObjectRef<ScenePart> body;\nROCKS_PROPERTY(Edit, Subobject, Instanced) rocks::ObjectRef<Part> plain;")],
            "RMC3408", "Instanced");
        // 후보 함수(RMC3414): 없는 함수·Pure 아님·인자·반환 형식·대상 필드 종류·struct 멤버의 멤버 함수 형식.
        string Options(string function, string specifiers = "Edit, Options = \"Choices\"", string type = "rocks::String") =>
            EditorPreamble + "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nexplicit Value(rocks::Allocator& a) noexcept : value(a) {}\n" +
            function + "ROCKS_PROPERTY(" + specifiers + ") " + type + " value;\n};\n}\n";
        AddRejectGroup(context, "Meta.EditorOptionsFunctionIsChecked", [
            Options(""),
            Options("ROCKS_FUNCTION() rocks::int32 Choices() const noexcept { return 0; }\n"),
            Options("ROCKS_FUNCTION(Pure) rocks::int32 Choices() const noexcept { return 0; }\n"),
            Options("ROCKS_FUNCTION(Pure) rocks::int32 Choices(rocks::int32 x) const noexcept { return x; }\n"),
            EditorField("Edit, Options = \"Choices\""),
            Options("ROCKS_FUNCTION(Pure) rocks::Array<rocks::String> Choices() const noexcept;\n",
                "Edit, Options = \"probe::Value::Choices\""),
            Options("#if ROCKS_WITH_EDITOR\nROCKS_FUNCTION(Pure, EditorOnly) rocks::Array<rocks::String> Choices() const noexcept;\n#endif\n"),
            "#include <Core/Text/Name.h>\n" + EditorPreamble + "ROCKS_STRUCT()\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(Edit, Options = \"Choices\") rocks::Name rank;\n};\n}\n"],
            "RMC3414", "Options");
        // 배열 제목(RMC3416): struct 원소가 아님·모르는 멤버·괄호 짝.
        const string entry = "ROCKS_STRUCT()\nstruct Entry {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(Edit) rocks::int32 rank = 0;\n};\n";
        string Entries(string specifiers) =>
            EditorPreamble + entry + "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nexplicit Value(rocks::Allocator& a) noexcept : items(a) {}\n" +
            "ROCKS_PROPERTY(" + specifiers + ") rocks::Array<Entry> items;\n};\n}\n";
        AddRejectGroup(context, "Meta.EditorElementTitleIsChecked", [
            EditorField("Edit, ElementTitle = \"{rank}\""),
            Entries("Edit, ElementTitle = \"{missing}\""),
            Entries("Edit, ElementTitle = \"missing\""),
            Entries("Edit, ElementTitle = \"Rank {rank\"")],
            "RMC3416", "ElementTitle");
        // 표시 순서(RMC3417): 모르는 필드·자기 자신·순환·다른 범주.
        string Pair(string first, string second) =>
            EditorPreamble + "ROCKS_CLASS()\nstruct Value : public rocks::Object {\n" +
            "ROCKS_PROPERTY(" + first + ") rocks::int32 a = 0;\nROCKS_PROPERTY(" + second + ") rocks::int32 b = 0;\n};\n}\n";
        AddRejectGroup(context, "Meta.EditorDisplayAfterIsChecked", [
            Pair("Edit, DisplayAfter = \"missing\"", "Edit"),
            Pair("Edit, DisplayAfter = \"a\"", "Edit"),
            Pair("Edit, DisplayAfter = \"b\"", "Edit, DisplayAfter = \"a\""),
            Pair("Edit, Category = \"One\", DisplayAfter = \"b\"", "Edit, Category = \"Two\"")],
            "RMC3417", "DisplayAfter");
        // 한 클래스 안 대소문자만 다른 범주 경로(상위 마디 포함 — RMC3405, UiToolkit 7.3 (d)).
        AddRejectGroup(context, "Meta.EditorCategoryCaseIsConsistent", [
            Pair("Edit, Category = \"Tuning\"", "Edit, Category = \"tuning\""),
            Pair("Edit, Category = \"Tuning|Limits\"", "Edit, Category = \"TUNING|Other\"")],
            "RMC3405", "case");
        RegisterEditConditions(context);
        RegisterTypeEditors(context);
        RegisterEditorOverrides(context);
    }

    // 필드별 enum 거름(EditorMetadata 2.11절 — CU1g). Filtered(지정자)는 enum Mode(도구 이름 접두 MODE_, 숨긴 열거자 Secret 포함)·
    // Flags enum Bits를 둔 클래스의 필드 value다.
    private static string Filtered(string specifiers, string type = "Mode", string initializer = " = Mode::Off") =>
        EditorPreamble + "ROCKS_ENUM(ToolPrefix = \"MODE_\")\nenum class Mode : rocks::uint8 {\nOff = 0,\nFast = 1,\nSecret ROCKS_ENUMERATOR(Hidden) = 2,\n};\n" +
        "ROCKS_ENUM(Flags)\nenum class Bits : rocks::uint32 {\nNone = 0,\nA = 1,\n};\n" +
        "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nROCKS_PROPERTY(" + specifiers + ") " + type + " value" + initializer + ";\n};\n}\n";

    // 하위 클래스 필드 숨김·여러 줄(2.12절). Overrides(기반 지정자, 파생 지정자)는 Root(노출 int·문자열·여러 줄 문자열, 노출 없는 int,
    // 인라인 토글 bool과 그 짝)와 그 파생 Value(자기 필드 own)다.
    private static string Overrides(string rootSpecifiers, string valueSpecifiers) =>
        "#include <Core/Text/String.h>\n" + EditorPreamble +
        "ROCKS_CLASS(" + rootSpecifiers + ")\nstruct Root : public rocks::Object {\n" +
        "explicit Root(rocks::Allocator& a) noexcept : text(a), note(a) {}\n" +
        "ROCKS_PROPERTY(Edit) rocks::int32 count = 0;\n" +
        "ROCKS_PROPERTY(Edit) rocks::String text;\n" +
        "ROCKS_PROPERTY(Edit, MultiLine) rocks::String note;\n" +
        "ROCKS_PROPERTY() rocks::int32 plain = 0;\n" +
        "ROCKS_PROPERTY(Edit, InlineToggle) bool toggle = false;\n" +
        "ROCKS_PROPERTY(Edit, EnableIf = \"toggle\") rocks::int32 gated = 0;\n};\n" +
        "ROCKS_CLASS(" + valueSpecifiers + ")\nstruct Value : public Root {\n" +
        "explicit Value(rocks::Allocator& a) noexcept : Root(a) {}\n" +
        "ROCKS_PROPERTY(Edit) rocks::int32 own = 0;\n};\n}\n";

    private static void RegisterEditorOverrides(MetaContext context)
    {
        // 값 모양(RMC3419): 빈 항목·공백·중복·상한, 둘을 함께 씀.
        AddRejectGroup(context, "Meta.EditorEnumFilterSyntax", [
            Filtered("Edit, AllowedValues = \"\""),
            Filtered("Edit, AllowedValues = \"Off, Fast\""),
            Filtered("Edit, ExcludedValues = \"Off,Off\""),
            Filtered("Edit, AllowedValues = \"" + string.Join(',', Enumerable.Range(0, 65).Select(index => "V" + index)) + "\""),
            Filtered("Edit, AllowedValues = \"Off\", ExcludedValues = \"Fast\"")],
            "RMC3419", "");
        // 의미(RMC3419): 모르는·숨긴 열거자, 실효 후보 없음, Flags enum, enum이 아닌 필드(Map 키 포함).
        AddRejectGroup(context, "Meta.EditorEnumFilterTargets", [
            Filtered("Edit, AllowedValues = \"Slow\""),
            Filtered("Edit, AllowedValues = \"MODE_Off\""),
            Filtered("Edit, AllowedValues = \"Secret\""),
            Filtered("Edit, ExcludedValues = \"Off,Fast\""),
            Filtered("Edit, AllowedValues = \"A\"", "Bits", " = Bits::None"),
            Filtered("Edit, AllowedValues = \"Off\"", "rocks::int32", " = 0"),
            "#include <Core/Containers/OrderedMap.h>\n" + Filtered("Edit, AllowedValues = \"Off\"", "rocks::OrderedMap<Mode, rocks::int32>", "")
                .Replace("struct Value : public rocks::Object {\n", "struct Value : public rocks::Object {\nexplicit Value(rocks::Allocator& a) noexcept : value(a) {}\n",
                    StringComparison.Ordinal)],
            "RMC3419", "");
        AddRejectGroup(context, "Meta.EditorEnumFilterNeedsExposure", [
            Filtered("AllowedValues = \"Off\"")],
            "RMC3401", "AllowedValues");

        // 값 모양(RMC3420): 빈 항목·공백·중복·상한, 한 선언의 HideFields·ShowFields에 같은 필드.
        AddRejectGroup(context, "Meta.TypeFieldOverrideSyntax", [
            Overrides("", "HideFields = \"count;;text\""),
            Overrides("", "HideFields = \"count; text\""),
            Overrides("", "MultiLineFields = \"text;text\""),
            Overrides("", "HideFields = \"" + string.Join(';', Enumerable.Range(0, 65).Select(index => "f" + index)) + "\""),
            Overrides("", "HideFields = \"count\", ShowFields = \"count\"")],
            "RMC3420", "");
        // 의미(RMC3420): 모르는 필드, 노출 없는·자기 행 없는 필드, 자기 필드의 Show·MultiLine, 아무 일도 하지 않는 항목, 여러 줄 대상·중복.
        AddRejectGroup(context, "Meta.TypeFieldOverrideTargets", [
            Overrides("", "HideFields = \"missing\""),
            Overrides("", "HideFields = \"plain\""),
            Overrides("", "HideFields = \"toggle\""),
            Overrides("", "ShowFields = \"own\""),
            Overrides("", "MultiLineFields = \"own\""),
            Overrides("MultiLineFields = \"text\"", ""),
            Overrides("", "ShowFields = \"count\""),
            Overrides("HideFields = \"count\"", "HideFields = \"count\""),
            Overrides("", "MultiLineFields = \"count\""),
            Overrides("", "MultiLineFields = \"note\""),
            // 조상의 MultiLineFields가 이미 여러 줄로 만든 필드.
            Overrides("", "MultiLineFields = \"text\"").Replace("ROCKS_PROPERTY(Edit) rocks::int32 own = 0;\n};\n}\n",
                "ROCKS_PROPERTY(Edit) rocks::int32 own = 0;\n};\nROCKS_CLASS(MultiLineFields = \"text\")\nstruct Leaf : public Value {\n" +
                "explicit Leaf(rocks::Allocator& a) noexcept : Value(a) {}\n};\n}\n", StringComparison.Ordinal)],
            "RMC3420", "");
        // 필드 숨김·여러 줄은 CLASS만이다(STRUCT·ENUM 지정자 표에 없다 — RMC2000).
        AddRejectGroup(context, "Meta.TypeFieldOverridesAreClassOnly", [
            EditorPreamble + "ROCKS_STRUCT(HideFields = \"rank\")\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(Edit) rocks::int32 rank = 0;\n};\n}\n",
            EditorPreamble + "ROCKS_ENUM(MultiLineFields = \"Off\")\nenum class Mode : rocks::uint8 {\nOff = 0,\n};\n}\n"],
            "RMC2000", "");
    }

    // 타입 편집 메타(Docs/Design/EditorMetadata 2.9절 — CU1d). TypeClass(지정자)는 지정자를 단 클래스 Value 하나다.
    private static string TypeClass(string specifiers) =>
        EditorPreamble + "ROCKS_CLASS(" + specifiers + ")\nstruct Value : public rocks::Object {\nROCKS_PROPERTY() rocks::int32 value = 0;\n};\n}\n";

    private static void RegisterTypeEditors(MetaContext context)
    {
        // 범주 목록 문법(RMC3418): 빈 항목·범주 경로 위반·중복, 같은 선언의 반대 목록, WorldOnly가 아닌 NotPlaceable.
        AddRejectGroup(context, "Meta.TypeEditorListsAreChecked", [
            TypeClass("HideCategories = \"A;;B\""),
            TypeClass("ShowCategories = \"A| B\""),
            TypeClass("AutoExpandCategories = \"A;A\""),
            TypeClass("PrioritizeCategories = \"\""),
            TypeClass("HideCategories = \"A\", ShowCategories = \"A\""),
            TypeClass("AutoExpandCategories = \"A\", AutoCollapseCategories = \"A\""),
            TypeClass("NotPlaceable"),
            TypeClass("ShowCategories = \"A|B\""),
            EditorPreamble + "ROCKS_CLASS(HideCategories = \"" + string.Join(';', Enumerable.Range(0, 45).Select(index => "BaseCategory" + index)) + "\")\n" +
                "struct Root : public rocks::Object {\nROCKS_PROPERTY() rocks::int32 value = 0;\n};\n" +
                "ROCKS_CLASS(HideCategories = \"" + string.Join(';', Enumerable.Range(0, 45).Select(index => "LeafCategory" + index)) + "\")\n" +
                "struct Value : public Root {\nROCKS_PROPERTY() rocks::int32 extra = 0;\n};\n}\n",
            TypeClass("HideCategories = \"" + string.Join(';', Enumerable.Range(0, 120).Select(index => "Category" + index)) + "\"")],
            "RMC3418", "");
        // 타입 표시 문자열(RMC3404)과 범주 경로(RMC3405).
        AddRejectGroup(context, "Meta.TypeEditorDisplayText", [
            TypeClass("DisplayName = \"\""),
            TypeClass("Help = \"a\\tb\""),
            EditorPreamble + "ROCKS_STRUCT(DisplayName = \"line\\nbreak\")\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY() rocks::int32 rank = 0;\n};\n}\n",
            EditorPreamble + "ROCKS_ENUM(Help = \"\")\nenum class Mode : rocks::uint8 {\nOff = 0,\n};\n}\n"],
            "RMC3404", "");
        AddRejectGroup(context, "Meta.TypeEditorCategoryPath", [
            TypeClass("Category = \"A||B\""),
            TypeClass("Category = \"A;B\""),
            EditorField("Edit, Category = \"A;B\""),
            // 범주 목록과 필드 범주의 철자가 대소문자만 다르면 숨김이 듣지 않는다.
            EditorPreamble + "ROCKS_CLASS(HideCategories = \"rendering\")\nstruct Value : public rocks::Object {\n" +
                "ROCKS_PROPERTY(Edit, Category = \"Rendering\") rocks::int32 value = 0;\n};\n}\n",
            // 한 모듈 안 타입 Category의 대소문자 차이.
            EditorPreamble + "ROCKS_CLASS(Category = \"Fixtures\")\nstruct Value : public rocks::Object {\nROCKS_PROPERTY() rocks::int32 value = 0;\n};\n" +
                "ROCKS_STRUCT(Category = \"fixtures|Inner\")\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY() rocks::int32 rank = 0;\n};\n}\n",
            EditorPreamble + "ROCKS_ENUM(Category = \"A|\")\nenum class Mode : rocks::uint8 {\nOff = 0,\n};\n}\n"],
            "RMC3405", "Category");
        // MetaCompiler 병합(TypeEditorSpec.MergeWith)은 실행 병합(FoundationTests EditorCategories_MergeFollowsUhtRules)과 같은 사례 표를 쓴다.
        context.Suite.Add("Meta.TypeEditorMergeTable", () =>
        {
            TypeEditorSpec parent = new()
            {
                HideCategories = ["A", "B|C"],
                ShowCategories = ["X|Y"],
                AutoExpandCategories = ["E1", "E2"],
                AutoCollapseCategories = ["C1", "C2"],
                PrioritizeCategories = ["P1", "P2"],
                NotPlaceable = true,
                CollapseCategories = true,
                HiddenInPicker = true,
                DisplayName = "Parent",
            };
            TypeEditorSpec merged = new TypeEditorSpec
            {
                HideCategories = ["D"],
                ShowCategories = ["A", "B|C|D"],
                AutoExpandCategories = ["C1"],
                AutoCollapseCategories = ["E2"],
            }.MergeWith(parent, out IReadOnlyList<string> dropped);
            Verify.Equal(0, dropped.Count, "nothing dropped");
            Verify.Equal("D;B|C", string.Join(';', merged.HideCategories), "hide");
            Verify.Equal("X|Y;B|C|D", string.Join(';', merged.ShowCategories), "show");
            Verify.Equal("C1;E1", string.Join(';', merged.AutoExpandCategories), "expand");
            Verify.Equal("E2;C2", string.Join(';', merged.AutoCollapseCategories), "collapse");
            Verify.Equal("P1;P2", string.Join(';', merged.PrioritizeCategories), "prioritize inherited");
            Verify.That(merged.NotPlaceable && !merged.HiddenInPicker && !merged.CollapseCategories && merged.DisplayName.Length == 0, "flags and display text");
            new TypeEditorSpec { ShowCategories = ["Q|R"] }.MergeWith(parent, out dropped);
            Verify.Equal("Q|R", string.Join(';', dropped), "shows nothing");
            new TypeEditorSpec { ShowCategories = ["A", "A|Z"] }.MergeWith(parent, out dropped);
            Verify.Equal("A|Z", string.Join(';', dropped), "parent path already shown");
            new TypeEditorSpec { ShowCategories = ["X"] }.MergeWith(TypeEditorSpec.None, out dropped);
            Verify.Equal("X", string.Join(';', dropped), "root show");
            Verify.Equal("P3", string.Join(';', new TypeEditorSpec { PrioritizeCategories = ["P3"] }.MergeWith(parent).PrioritizeCategories), "own prioritize");
            Verify.Equal("A;B|C", string.Join(';', new TypeEditorSpec { HideCategories = ["A"] }.MergeWith(parent).HideCategories), "unique hide");
            return Task.CompletedTask;
        });
        // 범주 목록·선택 목록 플래그는 CLASS만이다(STRUCT·ENUM 지정자 표에 없다 — RMC2000).
        AddRejectGroup(context, "Meta.TypeEditorListsAreClassOnly", [
            EditorPreamble + "ROCKS_STRUCT(HideCategories = \"A\")\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY() rocks::int32 rank = 0;\n};\n}\n",
            EditorPreamble + "ROCKS_STRUCT(HiddenInPicker)\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY() rocks::int32 rank = 0;\n};\n}\n",
            EditorPreamble + "ROCKS_ENUM(NotPlaceable)\nenum class Mode : rocks::uint8 {\nOff = 0,\n};\n}\n"],
            "RMC2000", "");
    }

    // 편집 조건(Docs/Design/EditorMetadata 3장 — CU1c1). Conditions(지정자)는 식이 가리킬 필드·함수·enum을 모두 둔 클래스의 필드 value다.
    private static string Conditions(string specifiers, string extra = "") =>
        "#include <Core/Text/String.h>\n#include <Object/ObjectRefs.h>\n" + EditorPreamble +
        "ROCKS_ENUM()\nenum class Mode : rocks::uint8 {\nOff = 0,\nFast = 1,\n};\n" +
        "ROCKS_ENUM(Flags)\nenum class Bits : rocks::uint32 {\nNone = 0,\nA = 1,\n};\n" +
        "ROCKS_CLASS()\nstruct Value : public rocks::Object {\n" +
        "explicit Value(rocks::Allocator& a) noexcept : toggle(a), text(a) {}\n" +
        "ROCKS_FUNCTION(Pure) bool Ready() const noexcept { return true; }\n" +
        "ROCKS_FUNCTION() bool Impure() noexcept { return true; }\n" +
        "ROCKS_FUNCTION(Pure) rocks::int32 Count() const noexcept { return 0; }\n" +
        "ROCKS_FUNCTION(Pure) static bool Global() noexcept { return true; }\n" +
        "ROCKS_PROPERTY(Edit) bool on = false;\n" +
        "ROCKS_PROPERTY(Edit) rocks::int32 count = 0;\n" +
        "ROCKS_PROPERTY(Edit) rocks::uint8 small = 0;\n" +
        "ROCKS_PROPERTY(Edit) float ratio = 0.0f;\n" +
        "ROCKS_PROPERTY(Edit) Mode mode = Mode::Off;\n" +
        "ROCKS_PROPERTY(Edit) Bits bits = Bits::None;\n" +
        "ROCKS_PROPERTY(Edit) rocks::ObjectRef<rocks::Object> link;\n" +
        "ROCKS_PROPERTY(Edit) rocks::Array<rocks::int32> toggle;\n" +
        "ROCKS_PROPERTY(Edit) rocks::String text;\n" +
        extra +
        "ROCKS_PROPERTY(" + specifiers + ") rocks::int32 value = 0;\n};\n}\n";

    private static void RegisterEditConditions(MetaContext context)
    {
        // 구문(RMC3410): 빈 식·모르는 문자·짝 없는 괄호·사슬 비교·잘린 식·잘못된 숫자·'::' 뒤 이름 없음·원문 한도.
        AddRejectGroup(context, "Meta.EditConditionSyntax", [
            Conditions("Edit, EnableIf = \"\""),
            Conditions("Edit, EnableIf = \"count + 1 > 0\""),
            Conditions("Edit, EnableIf = \"(on\""),
            Conditions("Edit, EnableIf = \"on)\""),
            Conditions("Edit, EnableIf = \"0 < count < 5\""),
            Conditions("Edit, EnableIf = \"on &&\""),
            Conditions("Edit, EnableIf = \"count > 01\""),
            Conditions("Edit, ShowIf = \"mode == Mode::\""),
            Conditions("Edit, EnableIf = \"on\\t\""),
            Conditions("Edit, EnableIf = \"on || " + string.Join(" || ", Enumerable.Repeat("on", 70)) + "\"")],
            "RMC3410", "");
        // 이름(RMC3411): 모르는 필드·함수·열거자, 자기 참조, Pure 아님·bool 아님·static 아님, struct의 멤버 함수.
        AddRejectGroup(context, "Meta.EditConditionNames", [
            Conditions("Edit, EnableIf = \"missing\""),
            Conditions("Edit, EnableIf = \"value > 0\""),
            Conditions("Edit, EnableIf = \"Missing()\""),
            Conditions("Edit, EnableIf = \"Impure()\""),
            Conditions("Edit, EnableIf = \"Count()\""),
            Conditions("Edit, EnableIf = \"probe::Value::Ready()\""),
            Conditions("Edit, EnableIf = \"probe::Missing::Global()\""),
            Conditions("Edit, EnableIf = \"mode == Mode::Slow\""),
            Conditions("Edit, EnableIf = \"Edited()\"", "#if ROCKS_WITH_EDITOR\nROCKS_FUNCTION(Pure, EditorOnly) bool Edited() const noexcept;\n#endif\n"),
            Conditions("Edit, EnableIf = \"Value::Global()\""),
            EditorPreamble + "ROCKS_STRUCT()\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(Edit) bool on = false;\n" +
                "ROCKS_PROPERTY(Edit, EnableIf = \"Ready()\") rocks::int32 rank = 0;\n};\n}\n"],
            "RMC3411", "");
        // 형식(RMC3412): 3.2절 표 밖의 조합, 원자 아닌 비교 피연산자, 비교한 비트 시험, 리터럴만, 범위 밖 리터럴, 컨테이너, 표 길이.
        AddRejectGroup(context, "Meta.EditConditionTypes", [
            Conditions("Edit, EnableIf = \"count\""),
            Conditions("Edit, EnableIf = \"!count\""),
            Conditions("Edit, EnableIf = \"on < true\""),
            Conditions("Edit, EnableIf = \"count == true\""),
            Conditions("Edit, EnableIf = \"count > 1.5\""),
            Conditions("Edit, EnableIf = \"small > 300\""),
            Conditions("Edit, EnableIf = \"small >= -1\""),
            Conditions("Edit, EnableIf = \"count == ratio\""),
            Conditions("Edit, EnableIf = \"mode < Mode::Fast\""),
            Conditions("Edit, EnableIf = \"mode == Bits::A\""),
            Conditions("Edit, EnableIf = \"bits == Bits::A\""),
            Conditions("Edit, EnableIf = \"bits & Bits::None\""),
            Conditions("Edit, EnableIf = \"(bits & Bits::A) == true\""),
            Conditions("Edit, EnableIf = \"bits & Bits::A == true\""),
            Conditions("Edit, EnableIf = \"mode & Mode::Fast\""),
            Conditions("Edit, EnableIf = \"link == 0\""),
            Conditions("Edit, EnableIf = \"link\""),
            Conditions("Edit, EnableIf = \"(on && on) == true\""),
            Conditions("Edit, EnableIf = \"true\""),
            Conditions("Edit, EnableIf = \"1 == 1\""),
            Conditions("Edit, EnableIf = \"toggle == null\""),
            Conditions("Edit, EnableIf = \"text == null\""),
            Conditions("Edit, EnableIf = \"ratio > 1e39\""),
            Conditions("Edit, EnableIf = \"count == small\""),
            Conditions("Edit, EnableIf = \"on && count\""),
            Conditions("Edit, EnableIf = \"!on == on\""),
            Conditions("Edit, EnableIf = \"bits != Bits::A\""),
            Conditions("Edit, EnableIf = \"" + string.Join(" && ", Enumerable.Repeat("count > 0", 17)) + "\"")],
            "RMC3412", "");
        // 인라인 토글(RMC3413): bool 아님·Edit 아님·쓰는 EnableIf 없음·EditScope 불일치·토글 자신의 조건·NoInlineToggle 오용(보이는 필드가 없음 포함).
        AddRejectGroup(context, "Meta.EditConditionInlineToggle", [
            Conditions("Edit, InlineToggle"),
            Conditions("Edit, EnableIf = \"gate\"", "ROCKS_PROPERTY(DisplayOnly, InlineToggle) bool gate = false;\n"),
            Conditions("Edit, EnableIf = \"gate && on\"", "ROCKS_PROPERTY(Edit, InlineToggle) bool gate = false;\n"),
            Conditions("Edit, EnableIf = \"on\"", "ROCKS_PROPERTY(Edit, InlineToggle, EnableIf = \"on\") bool gate = false;\n"),
            Conditions("Edit, NoInlineToggle"),
            Conditions("Edit, EnableIf = \"!gate\", NoInlineToggle", "ROCKS_PROPERTY(Edit, InlineToggle) bool gate = false;\n"),
            EditorPreamble + "ROCKS_STRUCT()\nstruct Pack {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(Edit, EditScope = \"Instance\", InlineToggle) bool gate = false;\n" +
                "ROCKS_PROPERTY(Edit, EnableIf = \"gate\") rocks::int32 rank = 0;\n};\n}\n"],
            "RMC3413", "");
        // 체크 상자를 보이는 필드(probe)가 있으면 같은 bool을 읽는 다른 필드는 NoInlineToggle일 수 있다.
        context.Suite.Add("Meta.EditConditionSharedToggle", async () =>
        {
            using Probe probe = new(context.Options, context.Environment, context.Generator, context.Compiler, MetaCompilerArguments.Module);
            await probe.GenerateAsync(Conditions("Edit, EnableIf = \"gate\"",
                "ROCKS_PROPERTY(Edit, InlineToggle) bool gate = false;\n" +
                "ROCKS_PROPERTY(Edit, EnableIf = \"gate\", NoInlineToggle) bool hint = true;\n"));
        });
        // 조건 지정자는 노출이 필요하다(RMC3401).
        AddRejectGroup(context, "Meta.EditConditionNeedsExposure", [
            Conditions("EnableIf = \"on\""),
            Conditions("ShowIf = \"on\""),
            Conditions("InlineToggle")],
            "RMC3401", "");
    }
}
