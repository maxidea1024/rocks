using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// 모듈 모드 시험 중 상속 subobject 형 교체의 모듈 사이 판정이다(Docs/Design/Prefab 16.40절 PF1f1): Lower가 소유 클래스와 부품 형을, Middle이
// 다른 모듈 base의 항목을 Lower 형으로 바꾸고, Upper가 Middle 교체 항목을 descriptor 경유로 다시 바꾸며 자기 항목을 그 항목에 붙인다.
// 재교체가 단조가 아니면 RMC3002다.
internal static partial class ModuleMetaTests
{
    private const string SubobjectClassLower =
        "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\n#include <Object/ObjectRefArray.h>\n" +
        "namespace probe {\n" +
        "ROCKS_CLASS()\nclass ROCKS_LOWER_API Part : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_PROPERTY() rocks::int32 count = 0;\n};\n" +
        "ROCKS_CLASS(SubobjectAttach = \"parent\")\nclass ROCKS_LOWER_API ScenePart : public Part {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "ROCKS_PROPERTY() rocks::WeakObjectRef<ScenePart> parent;\n};\n" +
        "ROCKS_CLASS()\nclass ROCKS_LOWER_API FancyPart : public ScenePart {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_PROPERTY() rocks::int32 shine = 0;\n};\n" +
        "ROCKS_CLASS()\nclass ROCKS_LOWER_API OtherScene : public ScenePart {\nROCKS_GENERATED_BODY()\n};\n" +
        "ROCKS_CLASS(SubobjectList = \"parts\", SubobjectRoot = \"root\")\nclass ROCKS_LOWER_API Owner : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "explicit Owner(rocks::Allocator& allocator) noexcept : parts(allocator) {}\nROCKS_PROPERTY() rocks::ObjectRefArray<Part> parts;\n" +
        "ROCKS_PROPERTY() rocks::ObjectRef<ScenePart> root;\nprotected:\nROCKS_PROPERTY(Subobject, Root) rocks::ObjectRef<ScenePart> body;\n" +
        "ROCKS_PROPERTY(Subobject) rocks::ObjectRef<Part> plain;\n};\n}\n";

    private const string SubobjectClassMiddle =
        "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/Object.h>\n#include <Lower/Parent.h>\nnamespace probe {\n" +
        "ROCKS_CLASS(SubobjectClass(body = \"::probe::FancyPart\"))\nclass ROCKS_MIDDLE_API Swap : public Owner {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "using Owner::Owner;\n};\n" +
        "ROCKS_CLASS()\nclass ROCKS_MIDDLE_API FancierPart : public FancyPart {\nROCKS_GENERATED_BODY()\n};\n}\n";

    private static string SubobjectClassUpper(string replacement) =>
        "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/Object.h>\n#include <Middle/Swap.h>\nnamespace probe {\n" +
        $"ROCKS_CLASS(SubobjectClass(body = \"{replacement}\"))\nclass Swap2 : public Swap {{\nROCKS_GENERATED_BODY()\npublic:\nusing Swap::Swap;\nprotected:\n" +
        "ROCKS_PROPERTY(Subobject, AttachParent = \"body\") rocks::ObjectRef<ScenePart> hand;\n};\n}\n";

    private static void RegisterSubobjects(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment)
    {
        suite.Add("Meta.SubobjectClassAcrossModules", async () =>
        {
            using Layout layout = new(options, environment);
            layout.Write("Lower/Public/Lower/Parent.h", SubobjectClassLower);
            layout.Manifest("Lower", ["probe::Part", "probe::ScenePart", "probe::FancyPart", "probe::OtherScene", "probe::Owner"],
                ["probe::Part::count", "probe::ScenePart::parent", "probe::FancyPart::shine", "probe::Owner::parts", "probe::Owner::root"],
                subobjects: ["probe::Owner::body", "probe::Owner::plain"]);
            ProcessResult lower = await layout.RunModuleAsync("Lower", "Lower/Parent.h", []);
            Verify.Equal(0, lower.ExitCode, "lower module: " + lower.StdErr);

            layout.Write("Middle/Public/Middle/Swap.h", SubobjectClassMiddle);
            layout.Manifest("Middle", ["probe::Swap", "probe::FancierPart"], []);
            ProcessResult middle = await layout.RunModuleAsync("Middle", "Middle/Swap.h", ["Lower"]);
            Verify.Equal(0, middle.ExitCode, "middle module: " + middle.StdErr);

            layout.Write("Upper/Public/Upper/Value.h", SubobjectClassUpper("::probe::FancierPart"));
            layout.Manifest("Upper", ["probe::Swap2"], [], subobjects: ["probe::Swap2::hand"]);
            ProcessResult upper = await layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower", "Middle"]);
            Verify.Equal(0, upper.ExitCode, "upper module: " + upper.StdErr);

            string Entries(string module, string type)
            {
                using JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(layout.Descriptor(module)));
                return string.Join(";", Type(descriptor, type).GetProperty("subobjects").GetProperty("entries").EnumerateArray().Select(entry =>
                    $"{entry.GetProperty("toolName").GetString()}:{entry.GetProperty("type").GetString()}:{entry.GetProperty("attachParent").GetInt32()}:" +
                    $"{entry.GetProperty("owner").GetString()}"));
            }

            Verify.Equal("body:probe::ScenePart:-1:probe::Owner;plain:probe::Part:-1:probe::Owner", Entries("Lower", "probe::Owner"), "lower table");
            Verify.Equal("body:probe::FancyPart:-1:probe::Owner;plain:probe::Part:-1:probe::Owner", Entries("Middle", "probe::Swap"),
                "middle replaces an entry of a base in another module");
            // Upper는 Middle descriptor의 교체 항목(FancyPart)에서 다시 바꾸고, 자기 항목 hand를 교체된 body에 붙인다.
            Verify.Equal("body:probe::FancierPart:-1:probe::Owner;plain:probe::Part:-1:probe::Owner;hand:probe::ScenePart:0:probe::Swap2",
                Entries("Upper", "probe::Swap2"), "upper re-replaces through the imported descriptor");
            string generated = Compact(File.ReadAllText(layout.Generated("Upper", "Public/Upper/Value.generated.h")) +
                File.ReadAllText(layout.Generated("Upper", "Source/Public/Upper/Value.generated.cpp")));
            Verify.That(generated.Contains(Compact("static_assert(IsBaseOfV<::probe::ScenePart, ::probe::FancierPart> && !IsSameV<::probe::ScenePart, ::probe::FancierPart>"),
                StringComparison.Ordinal), "replacement check against the declared field type:\n" + generated);

            // 재교체는 import 항목의 실효 형(FancyPart)의 파생이어야 한다 — OtherScene은 ScenePart 파생이지만 FancyPart 파생이 아니다.
            layout.Write("Upper/Public/Upper/Value.h", SubobjectClassUpper("::probe::OtherScene"));
            await Reject(layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower", "Middle"]), "RMC3002", "FancyPart");
            // Middle이 이미 바꾼 형으로 다시 바꾸는 것도 엄격한 파생이 아니다.
            layout.Write("Upper/Public/Upper/Value.h", SubobjectClassUpper("::probe::FancyPart"));
            await Reject(layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower", "Middle"]), "RMC3002", "strictly derive");
        });
    }
}
