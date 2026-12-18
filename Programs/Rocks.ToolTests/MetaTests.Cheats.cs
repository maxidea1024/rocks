using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 치트 함수 지정자(ROCKS_FUNCTION(Cheat, Authority, Help) — Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.2절)다: descriptor
// schema 22의 flag·help, 생성 schema의 FunctionFlags::Cheat(2048)·Authority(4096)와 출시 빌드에서 비우는 help, 생성 코드 컴파일, 콘솔 이름 변환
// 테이블, 거부 사례(RMC2707 — CheatSet 파생 아님·static·조합·반환·Help·이름·매개변수 형식, RMC2708 — Cheat 없는 Authority·Help).
internal static partial class MetaTests
{
    // 시험 원본 안에 둔 rocks::CheatSet이다(World 모듈 CheatSet과 같은 정규 이름 — 메타 컴파일러는 기반 사슬의 이름으로 판정한다).
    private const string CheatPreamble = "#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\n" +
        "#include <Object/ClassRef.h>\n#include <Core/Text/String.h>\n#include <Core/Text/StringView.h>\n#include <Core/Containers/Array.h>\n" +
        "#include <Core/Result.h>\n#include <Core/Text/Name.h>\n#include <Localization/Text.h>\n#include <Core/Guid.h>\n#include <Object/AssetId.h>\n" +
        "#include <Object/SoftObjectRef.h>\n#include <Core/Optional.h>\n#include <Core/Containers/OrderedMap.h>\n#include <Core/Containers/OrderedSet.h>\n" +
        "namespace rocks {\nROCKS_CLASS(Abstract)\nclass CheatSet : public Object {\nROCKS_GENERATED_BODY()\n};\n}\nnamespace probe {\n";

    private const string CheatTypes = "ROCKS_ENUM()\nenum class Team : rocks::uint8 { Red, Blue };\nROCKS_STRUCT()\nstruct Spot {\n" +
        "ROCKS_PROPERTY() float x = 0;\nROCKS_PROPERTY() float y = 0;\n};\n";

    // 강한 참조를 담은 struct다(치트 매개변수로 거부 — RMC2707).
    private const string CheatBag = "ROCKS_STRUCT()\nstruct Bag {\nROCKS_PROPERTY() rocks::ObjectRef<rocks::CheatSet> target;\n};\n";

    // 치트 members를 둔 클래스의 원본이다(기반은 rocks::CheatSet, notCheatSet이면 rocks::Object). types는 기본 형식 뒤에 더하는 선언이다.
    private static string CheatSource(string types, string members, bool notCheatSet) =>
        CheatPreamble + CheatTypes + types + $"ROCKS_CLASS()\nclass Cheats : public {(notCheatSet ? "rocks::Object" : "rocks::CheatSet")} {{\nROCKS_GENERATED_BODY()\npublic:\n" +
        members + "\n};\n}\n";

    private static string CheatValue(string members, bool notCheatSet = false) => CheatSource("", members, notCheatSet);

    // 도움말 한도 끝값(MaxHelpBytes byte)이다.
    private static readonly string LongestHelp = new('h', Rocks.MetaCompiler.CheatRules.MaxHelpBytes);

    private static void RegisterCheats(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.CheatConsoleNames", () =>
        {
            // World CheatSystem의 CheatConsoleName과 같은 테이블이다(Engine/Source/Runtime/World/Tests — 24.2절).
            foreach ((string tool, string console) in new[]
            {
                ("God", "cheat.god"), ("GiveItem", "cheat.give_item"), ("SpawnAI", "cheat.spawn_ai"), ("AIDebug", "cheat.ai_debug"),
                ("Teleport2D", "cheat.teleport2_d"), ("ABC", "cheat.abc"), ("give_item", "cheat.give_item"), ("X", "cheat.x"), ("HTTPServer2", "cheat.http_server2")
            })
            {
                Verify.Equal(console, Rocks.MetaCompiler.CheatRules.ConsoleName(tool), "console name of " + tool);
                Verify.That(Rocks.MetaCompiler.CheatRules.IsConsoleName(console), "valid console name " + console);
            }

            Verify.That(!Rocks.MetaCompiler.CheatRules.IsConsoleName(Rocks.MetaCompiler.CheatRules.ConsoleName("_Hidden")), "leading underscore is invalid");
            int longest = Rocks.MetaCompiler.CheatRules.MaxConsoleNameBytes - "cheat.".Length;
            Verify.That(!Rocks.MetaCompiler.CheatRules.IsConsoleName("cheat." + new string('a', longest + 1)), "console name over the byte limit is invalid");
            Verify.That(Rocks.MetaCompiler.CheatRules.IsConsoleName("cheat." + new string('a', longest)), "console name at the byte limit is valid");
            return Task.CompletedTask;
        });

        suite.Add("Meta.CheatSpecifiers", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(CheatValue(
                "ROCKS_FUNCTION(Cheat, Help = \"Toggle invulnerability\") void God(bool enable) noexcept;\n" +
                "ROCKS_FUNCTION(Cheat, Authority, Help = \"Give an item\") rocks::Result<void> GiveItem(rocks::StringView item, rocks::int32 count) noexcept;\n" +
                "ROCKS_FUNCTION(Cheat, Name = \"Warp\", Help = \"Move to a spot\") void Teleport(const Spot& spot, Team team, rocks::ClassRef<rocks::CheatSet> type, " +
                "double scale, const rocks::String& note) noexcept;\n" +
                "ROCKS_FUNCTION(Cheat, Help = \"Tune values\") void Tune(rocks::int8 a, rocks::int16 b, rocks::int64 c, rocks::uint8 d, rocks::uint16 e, " +
                "rocks::uint32 f, rocks::uint64 g, float h, rocks::Name name, const rocks::Text& text, rocks::Guid guid, rocks::AssetId asset) noexcept;\n" +
                $"ROCKS_FUNCTION(Cheat, Help = \"{LongestHelp}\") void Long() noexcept;\n" +
                "ROCKS_FUNCTION(Cheat, Help = \"First line\\nsecond line\") void Place(Spot spot) noexcept;\n" +
                "ROCKS_FUNCTION() void Plain() noexcept;"));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                Verify.Equal(Rocks.MetaCompiler.ModuleDescriptor.DescriptorSchema, descriptor.RootElement.GetProperty("schema").GetInt32(), "descriptor schema");
                JsonElement cheats = DescriptorType(descriptor, "probe::Cheats");
                JsonElement Function(string name) =>
                    cheats.GetProperty("functions").EnumerateArray().Single(function => function.GetProperty("name").GetString() == name);
                Verify.That(Strings(Function("God").GetProperty("flags")).SequenceEqual(["Cheat"]), "God flags");
                Verify.That(Strings(Function("GiveItem").GetProperty("flags")).SequenceEqual(["ReturnsResult", "Cheat", "Authority"]), "GiveItem flags");
                Verify.That(Strings(Function("Teleport").GetProperty("flags")).SequenceEqual(["Cheat"]), "Teleport flags");
                Verify.That(Strings(Function("Plain").GetProperty("flags")).Length == 0, "Plain flags");
                Verify.Equal("Toggle invulnerability", Function("God").GetProperty("help").GetString(), "God help");
                Verify.Equal("Move to a spot", Function("Teleport").GetProperty("help").GetString(), "Teleport help");
                Verify.Equal("", Function("Plain").GetProperty("help").GetString(), "Plain help");
                Verify.That(Strings(Function("Tune").GetProperty("flags")).SequenceEqual(["Cheat"]), "Tune flags");
                Verify.Equal(12, Function("Tune").GetProperty("parameters").GetArrayLength(), "Tune parameters");
                Verify.Equal(LongestHelp, Function("Long").GetProperty("help").GetString(), "help at the byte limit");
                Verify.Equal("First line\nsecond line", Function("Place").GetProperty("help").GetString(), "help keeps new lines");
            }

            // 생성 schema: God 2048, GiveItem ReturnsResult 16 + Cheat 2048 + Authority 4096 = 6160. 치트 help는 출시 빌드에서 빈 값이다.
            string generated = Compact(probe.GeneratedText());
            Verify.That(generated.Contains("Span<constchar>(\"God\",3),{},2048u", StringComparison.Ordinal), "God flags 2048:\n" + generated);
            Verify.That(generated.Contains("Span<constchar>(\"GiveItem\",8),{},6160u", StringComparison.Ordinal), "GiveItem flags 6160");
            Verify.That(generated.Contains("Span<constchar>(\"Teleport\",8),Span<constchar>(\"Warp\",4),2048u", StringComparison.Ordinal), "Teleport tool name");
            Verify.That(generated.Contains("#ifROCKS_BUILD_RELEASE{}},#elseSpan<constchar>(\"Toggleinvulnerability\",22)},#endif", StringComparison.Ordinal),
                "God help is empty in release builds");
            Verify.That(generated.Contains("Span<constchar>(\"Plain\",5),{},0u", StringComparison.Ordinal), "Plain flags 0");
            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
            // 출시 빌드 가지(help가 빈 값)도 컴파일한다. 구성 매크로는 명령줄 값을 원본 앞에서 바꾼다.
            ProcessResult release = await probe.CompileSourceAsync("#undef ROCKS_BUILD_DEBUG\n#define ROCKS_BUILD_DEBUG 0\n#undef ROCKS_BUILD_RELEASE\n" +
                $"#define ROCKS_BUILD_RELEASE 1\n#include <Probe.generated.h>\n#include \"{probe.Source.Replace('\\', '/')}\"\n", editor: false);
            Verify.Equal(0, release.ExitCode, "generated code compiles in release builds: " + release.StdOut + release.StdErr);
        });

        // 지정자 짝(RMC2708): Cheat 없는 Authority·Help.
        AddRejectGroup(context, "Meta.CheatSpecifierPairs", [
            CheatValue("ROCKS_FUNCTION(Authority) void God() noexcept;"),
            CheatValue("ROCKS_FUNCTION(Help = \"Toggle\") void God() noexcept;")],
            "RMC2708", "needs Cheat");
        // 지정자 조합(RMC2707): 치트는 Sparks 노출·재정의·계산 속성·Notify·Pure·EditorOnly와 함께 쓰지 않는다.
        AddRejectGroup(context, "Meta.CheatSpecifierConflicts", [
            CheatValue("ROCKS_FUNCTION(Cheat, Pure, Help = \"Count\") rocks::int32 Count() const noexcept { return 0; }"),
            CheatValue("ROCKS_FUNCTION(Cheat, Notify, Help = \"Count\") rocks::int32 Count() const noexcept { return 0; }"),
            CheatValue("ROCKS_FUNCTION(Cheat, ScriptCallable, Help = \"God\") void God() noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, ScriptOverridable, Help = \"God\") virtual void God() noexcept {}"),
            CheatValue("ROCKS_FUNCTION(Cheat, ScriptGetter = \"Level\", Help = \"Level\") rocks::int32 Level() const noexcept { return 0; }"),
            CheatValue("ROCKS_FUNCTION(Cheat, ScriptSetter = \"Level\", Help = \"Level\") void SetLevel(rocks::int32 level) noexcept;"),
            CheatValue(EditorOpen + "ROCKS_FUNCTION(Cheat, EditorOnly, Help = \"God\") void God() noexcept;\n#endif")],
            "RMC2707", "Cheat cannot be combined");
        // 모양(RMC2707): CheatSet 파생 아님, static, 반환 값, 콘솔 이름, 콘솔에서 읽을 수 없는 매개변수 형식.
        AddRejectGroup(context, "Meta.CheatShape", [
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"God\") void God() noexcept;", notCheatSet: true),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"God\") static void God() noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"Count\") rocks::int32 Count() noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"Count\") rocks::Result<rocks::int32> Count() noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Name = \"_Hidden\", Help = \"God\") void God() noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"Pick\") void Pick(const rocks::Array<rocks::int32>& values) noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"Pick\") void Pick(rocks::ObjectHandle target) noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"Pick\") void Pick(rocks::WeakObjectRef<rocks::Object> target) noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"Pick\") void Pick(const rocks::SoftObjectRef<rocks::CheatSet>& target) noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"Pick\") void Pick(const rocks::Optional<rocks::int32>& value) noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"Pick\") void Pick(const rocks::OrderedMap<rocks::Name, rocks::int32>& values) noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"Pick\") void Pick(const rocks::OrderedSet<rocks::int32>& values) noexcept;")],
            "RMC2707", "Cheat");
        // help 규칙(RMC2707): 없음·빈 값·넘침·제어 문자.
        AddRejectGroup(context, "Meta.CheatHelpText", [
            CheatValue("ROCKS_FUNCTION(Cheat) void God() noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"\") void God() noexcept;"),
            CheatValue($"ROCKS_FUNCTION(Cheat, Help = \"{new string('h', 1025)}\") void God() noexcept;"),
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"a\\tb\") void God() noexcept;")],
            "RMC2707", "without control characters");
        // 객체 참조를 담은 struct 매개변수(RMC2707): struct 형질 계산 뒤에 검사한다.
        AddRejectGroup(context, "Meta.CheatReferenceStruct", [
            CheatSource(CheatBag, "ROCKS_FUNCTION(Cheat, Help = \"Pick\") void Pick(const Bag& bag) noexcept;", false)],
            "RMC2707", "holds object references");
        // 콘솔 이름 겹침(RMC2707): 변환한 이름이 같은 치트 둘.
        AddRejectGroup(context, "Meta.CheatConsoleClash", [
            CheatValue("ROCKS_FUNCTION(Cheat, Help = \"Give\") void GiveItem() noexcept;\nROCKS_FUNCTION(Cheat, Help = \"Give\") void Give_Item() noexcept;")],
            "RMC2707", "is also used by the cheat");
    }
}
