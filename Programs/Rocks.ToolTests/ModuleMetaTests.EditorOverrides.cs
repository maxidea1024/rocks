using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// 모듈 모드 시험 중 필드별 enum 거름과 하위 클래스 필드 숨김·여러 줄(Docs/Design/EditorMetadata 2.11·2.12절 — CU1g, descriptor 20)이다.
// 기반 모듈 descriptor가 거름 이름·병합한 필드 ID를 싣고, 파생 모듈이 상속 필드 블록과 부모 목록을 그 값으로 잇는다.
internal static partial class ModuleMetaTests
{
    // Lower: enum Mode와 Parent(자기 필드 value를 숨긴다 — note의 여러 줄은 Upper가 MultiLineFields로 준다).
    private const string OverrideParent = "#pragma once\n#include <Core/Text/String.h>\n#include <Meta/Annotations.h>\n#include <Object/Object.h>\nnamespace probe {\n" +
        "ROCKS_ENUM()\nenum class Mode : rocks::uint8 { Off = 0, Fast = 1, Slow = 2 };\n" +
        "ROCKS_CLASS(HideFields = \"value\")\nstruct ROCKS_LOWER_API Parent : public rocks::Object {\n" +
        "explicit Parent(rocks::Allocator& allocator) noexcept : note(allocator) {}\n" +
        "ROCKS_PROPERTY(Edit) rocks::int32 value = 0;\n" +
        "ROCKS_PROPERTY(Edit, AllowedValues = \"Fast,Slow\") Mode pace = Mode::Fast;\n" +
        "ROCKS_PROPERTY(Edit) rocks::String note;\n};\n}\n";

    private static string OverrideValue(string specifiers) => "#pragma once\n#include <Lower/Parent.h>\nnamespace probe {\n" +
        "ROCKS_CLASS(" + specifiers + ")\nstruct Value : public Parent {\nexplicit Value(rocks::Allocator& allocator) noexcept : Parent(allocator) {}\n" +
        "ROCKS_PROPERTY(Edit) rocks::int32 extra = 0;\n};\n}\n";

    private static void RegisterEditorOverrides(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment)
    {
        suite.Add("Meta.EditorOverridesAcrossModules", async () =>
        {
            using Layout layout = new(options, environment);
            layout.Write("Lower/Public/Lower/Parent.h", OverrideParent);
            layout.Manifest("Lower", ["probe::Mode"], ["probe::Parent::pace", "probe::Parent::note"]);
            ProcessResult lower = await layout.RunLowerAsync();
            Verify.Equal(0, lower.ExitCode, "lower module: " + lower.StdErr);
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(layout.Descriptor("Lower"))))
            {
                JsonElement editor = Type(descriptor, "probe::Parent").GetProperty("editor");
                string valueId = FieldNodeOf(descriptor, "probe::Parent", "value").GetProperty("id").GetString()!;
                Verify.Equal(valueId, editor.GetProperty("hiddenFields")[0].GetString(), "merged hidden field id");
                Verify.Equal(0, editor.GetProperty("multiLineFields").GetArrayLength(), "no multi-line field");
                JsonElement pace = FieldNodeOf(descriptor, "probe::Parent", "pace").GetProperty("editor");
                Verify.Equal("Fast,Slow", string.Join(',', pace.GetProperty("allowedValues").EnumerateArray().Select(item => item.GetString())),
                    "enum filter names");
                Verify.Equal(0, pace.GetProperty("excludedValues").GetArrayLength(), "no excluded values");
            }

            string lowerGenerated = Compact(layout.GeneratedText("Lower", "Public/Lower/Parent.generated.h"));
            Verify.Contains("staticconstint64rocksFieldAllowedValues", lowerGenerated, "enum filter array");
            Verify.Contains("{1ll,2ll}", lowerGenerated, "enum filter values in declaration order");
            Verify.Contains("staticconstGuidrocksTypeHiddenFields", lowerGenerated, "hidden field array");

            // Upper: 부모가 숨긴 value를 다시 보이고 부모 note를 여러 줄로 편집한다. 상속 필드 pace의 블록은 descriptor 이름으로 다시 푼다.
            layout.Write("Upper/Public/Upper/Value.h", OverrideValue("ShowFields = \"value\", MultiLineFields = \"note\""));
            layout.Manifest("Upper", [], ["probe::Value::extra"]);
            ProcessResult upper = await layout.RunUpperInputsAsync([(layout.Source("Upper/Public/Upper/Value.h"), "Upper/Value.h", false)]);
            Verify.Equal(0, upper.ExitCode, "upper module: " + upper.StdErr);
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(layout.Descriptor("Upper"))))
            {
                JsonElement editor = Type(descriptor, "probe::Value").GetProperty("editor");
                Verify.Equal(0, editor.GetProperty("hiddenFields").GetArrayLength(), "ShowFields removes the parent entry");
                Verify.Equal(1, editor.GetProperty("multiLineFields").GetArrayLength(), "multi-line field id");
            }

            string upperGenerated = Compact(layout.GeneratedText("Upper", "Public/Upper/Value.generated.h"));
            Verify.Contains("{1ll,2ll}", upperGenerated, "inherited enum filter values");
            Verify.Contains("staticconstGuidrocksTypeMultiLineFields", upperGenerated, "multi-line field array");
            Verify.That(!upperGenerated.Contains("rocksTypeHiddenFields", StringComparison.Ordinal), "no hidden fields after ShowFields");

            // 아무 일도 하지 않는 항목은 모듈 경계 너머에서도 거부한다(2.12절 6): 숨기지 않은 필드의 ShowFields, 이미 숨긴 필드의 HideFields.
            layout.Write("Upper/Public/Upper/Value.h", OverrideValue("ShowFields = \"pace\""));
            await Reject(layout.RunUpperInputsAsync([(layout.Source("Upper/Public/Upper/Value.h"), "Upper/Value.h", false)]), "RMC3420", "shows nothing");
            layout.Write("Upper/Public/Upper/Value.h", OverrideValue("HideFields = \"value\""));
            await Reject(layout.RunUpperInputsAsync([(layout.Source("Upper/Public/Upper/Value.h"), "Upper/Value.h", false)]), "RMC3420", "hides nothing");
        });
    }
}
