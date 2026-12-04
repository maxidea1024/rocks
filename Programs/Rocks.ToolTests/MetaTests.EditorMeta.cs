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
            EditorField("Edit, Max = 1e40", "float", "value", " = 0.0f")],
            "RMC3406", "");
        // 범위 순서(RMC3407).
        AddRejectGroup(context, "Meta.EditorRangeOrder", [
            EditorField("Edit, Min = 5, Max = 1"),
            EditorField("Edit, SliderMin = 9, SliderMax = 3"),
            EditorField("Edit, Min = 0, SliderMin = -1"),
            EditorField("Edit, Max = 10, SliderMax = 11"),
            EditorField("Edit, SliderMin = 3, Max = 3"),
            EditorField("Edit, ExclusiveMin")],
            "RMC3407", "");
        // 지정자와 필드 종류(RMC3408).
        AddRejectGroup(context, "Meta.EditorSpecifierFieldKinds", [
            EditorField("Edit, Min = 0", "rocks::String", "value", ""),
            EditorField("Edit, MultiLine"),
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
        // 후보 함수(RMC3414): 없는 함수·Pure 아님·인자·반환 형식·대상 필드 종류·struct 멤버의 멤버 함수 형식.
        string Options(string function, string specifiers = "Edit, Options = \"Choices\"", string type = "rocks::String") =>
            EditorPreamble + "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nexplicit Value(rocks::Allocator& a) noexcept : value(a) {}\n" +
            function + "ROCKS_PROPERTY(" + specifiers + ") " + type + " value;\n};\n}\n";
        AddRejectGroup(context, "Meta.EditorOptionsFunctionIsChecked", [
            Options(""),
            Options("ROCKS_FUNCTION() rocks::int32 Choices() const noexcept { return 0; }\n"),
            Options("ROCKS_FUNCTION(Pure) rocks::int32 Choices() const noexcept { return 0; }\n"),
            Options("ROCKS_FUNCTION(Pure) rocks::int32 Choices(rocks::int32 x) const noexcept { return x; }\n"),
            EditorField("Edit, Options = \"Choices\"")],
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
    }
}
