using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 숫자 struct 배열의 묶음 저장 지정자 Packed 시험이다(Docs/Design/PackedStructArray.ko.md 2.2절).
internal static partial class MetaTests
{
    // Packed로 저장할 수 있는 원소 struct다: 숫자·bool·enum 잎과 중첩 struct 하나.
    private const string PackedStructs = "ROCKS_ENUM()\nenum class Mode : rocks::uint8 { Off = 0, On = 1 };\n" +
        "ROCKS_STRUCT()\nstruct PackedCell {\nROCKS_PROPERTY() double x = 0.0;\nROCKS_PROPERTY() float y = 0.0f;\n};\n" +
        "ROCKS_STRUCT()\nstruct PackedTile {\nROCKS_PROPERTY() PackedCell cell;\nROCKS_PROPERTY() rocks::int8 a = 0;\nROCKS_PROPERTY() rocks::int16 b = 0;\n" +
        "ROCKS_PROPERTY() rocks::int32 c = 0;\nROCKS_PROPERTY() rocks::int64 d = 0;\nROCKS_PROPERTY() rocks::uint8 e = 0;\n" +
        "ROCKS_PROPERTY() rocks::uint16 f = 0;\nROCKS_PROPERTY() rocks::uint32 g = 0;\nROCKS_PROPERTY() rocks::uint64 h = 0;\n" +
        "ROCKS_PROPERTY() bool on = false;\nROCKS_PROPERTY() Mode mode = Mode::Off;\n};\n";

    // Array가 아닌 컨테이너와 원소 단위로 복제하는 컨테이너의 헤더다.
    private const string PackedContainers = "#include <Core/Containers/OrderedMap.h>\n#include <Core/Containers/OrderedSet.h>\n#include <Core/Optional.h>\n" +
        "#include <Object/NetContainers.h>\n";

    // structs를 선언하고 멤버 members를 가진 클래스 Value의 원본이다(컨테이너 멤버 tiles는 생성자가 만든다).
    private static string PackedDeclaration(string structs, string members, string initializer = " : tiles(allocator)") => ArrayPreamble +
        "struct Value;\n" + structs + "ROCKS_CLASS()\nstruct Value : public rocks::Object {\n" +
        "explicit Value(rocks::Allocator& allocator) noexcept" + initializer + " { (void)allocator; }\n" + members + "\n};\n}\n";

    // 원소 struct 본문 body를 가진 PackedTile 배열에 Packed를 단 원본이다(before는 PackedTile 앞의 선언이다).
    private static string PackedTile(string body, string before = "") => PackedDeclaration(before + "ROCKS_STRUCT()\nstruct PackedTile {\n" + body + "\n};\n",
        "ROCKS_PROPERTY(Packed) rocks::Array<PackedTile> tiles;");

    // Packed가 descriptor flags와 생성 스키마(비트 524288)에 닿고, 조건에 맞지 않는 필드는 RMC2215로 거부된다.
    private static void RegisterPacked(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.PackedReachesDescriptorAndSchema", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(PackedContainers + PackedDeclaration(PackedStructs + "ROCKS_STRUCT()\nstruct PackedLayer {\n" +
                    "explicit PackedLayer(rocks::Allocator& allocator) noexcept : inner(allocator) {}\nROCKS_PROPERTY(Packed) rocks::Array<PackedCell> inner;\n};\n",
                "ROCKS_PROPERTY(Packed, MaxElements = 16) rocks::Array<PackedTile> tiles;\nROCKS_PROPERTY() rocks::Array<PackedTile> plain;\nROCKS_PROPERTY() PackedLayer layer;\n" +
                "ROCKS_PROPERTY(Packed, Replicated) rocks::NetArray<PackedTile> shared;\n" +
                "ROCKS_PROPERTY(Packed, Replicated) rocks::NetList<PackedTile> listed;",
                " : tiles(allocator), plain(allocator), layer(allocator), shared(allocator), listed(allocator)"));
            using JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor));
            string[] Flags(string type, string name) => descriptor.RootElement.GetProperty("types").EnumerateArray()
                .Single(item => item.GetProperty("name").GetString() == type).GetProperty("fields").EnumerateArray()
                .Single(field => field.GetProperty("name").GetString() == name).GetProperty("flags").EnumerateArray()
                .Select(flag => flag.GetString() ?? "").ToArray();
            Verify.That(Flags("probe::Value", "tiles").SequenceEqual(["Packed"]), "packed class field flag");
            Verify.That(Flags("probe::Value", "plain").Length == 0, "an unmarked array of the same struct stays tagged");
            Verify.That(Flags("probe::Value", "shared").SequenceEqual(["Packed"]) && Flags("probe::Value", "listed").SequenceEqual(["Packed"]),
                "containers that replicate per element store like an Array");
            Verify.That(Flags("probe::PackedLayer", "inner").SequenceEqual(["Packed"]), "packed struct member flag");
            Verify.Contains("FieldKind::Value,524288u,", Compact(probe.GeneratedText()), "Packed bit");
            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated packed header compiles: " + compiled.StdOut + compiled.StdErr);
        });

        const string NotArray = "Packed applies only to an Array of reflected structs";
        AddRejectGroup(context, "Meta.PackedNeedsStructArray", [
            PackedDeclaration(PackedStructs, "ROCKS_PROPERTY(Packed) rocks::int32 tiles = 0;", ""),
            PackedDeclaration(PackedStructs, "ROCKS_PROPERTY(Packed) PackedTile tiles;", ""),
            PackedDeclaration(PackedStructs, "ROCKS_PROPERTY(Packed) rocks::Array<double> tiles;"),
            PackedDeclaration(PackedStructs, "ROCKS_PROPERTY(Packed) rocks::ObjectRefArray<Value> tiles;"),
            PackedDeclaration(PackedStructs, "ROCKS_PROPERTY(Packed) PackedTile tiles[2];", ""),
            PackedContainers + PackedDeclaration(PackedStructs, "ROCKS_PROPERTY(Packed) rocks::Optional<PackedTile> tiles;", ""),
            PackedContainers + PackedDeclaration(PackedStructs, "ROCKS_PROPERTY(Packed) rocks::OrderedMap<rocks::int32, PackedTile> tiles;"),
            PackedContainers + PackedDeclaration(PackedStructs, "ROCKS_PROPERTY(Packed) rocks::OrderedSet<rocks::int32> tiles;")],
            "RMC2215", NotArray);
        const string NotNumber = "is not a number, bool, enum or struct of them";
        AddRejectGroup(context, "Meta.PackedElementsHoldNumbers", [
            PackedTile("ROCKS_PROPERTY() rocks::Guid id{};"),
            PackedTile("explicit PackedTile(rocks::Allocator& allocator) noexcept : name(allocator) {}\nROCKS_PROPERTY() rocks::String name;"),
            PackedTile("explicit PackedTile(rocks::Allocator& allocator) noexcept : codes(allocator) {}\nROCKS_PROPERTY() rocks::Array<rocks::uint16> codes;"),
            PackedTile("ROCKS_PROPERTY() rocks::int32 good = 0;\nROCKS_PROPERTY() PackedInner inner;",
                "ROCKS_STRUCT()\nstruct PackedInner {\nROCKS_PROPERTY() rocks::int32 good = 0;\nROCKS_PROPERTY() rocks::Guid id{};\n};\n")],
            "RMC2215", NotNumber);
        foreach (string flag in new[] { "Transient", "DuplicateTransient", "NonTryoutDuplicateTransient" })
        {
            AddRejectGroup(context, "Meta.PackedElementsAlwaysSave." + flag, [
                PackedTile($"ROCKS_PROPERTY() rocks::int32 good = 0;\nROCKS_PROPERTY({flag}) rocks::int32 rest = 0;")],
                "RMC2215", "Tile::rest is " + flag);
        }

        AddRejectGroup(context, "Meta.PackedElementsAlwaysSave.EditorOnly", [
            PackedTile("ROCKS_PROPERTY() rocks::int32 good = 0;\n" + EditorDataOpen + "ROCKS_PROPERTY(EditorOnly) rocks::int32 rest = 0;\n" +
                EditorDataClose)],
            "RMC2215", "Tile::rest is EditorOnly");
        AddRejectGroup(context, "Meta.PackedElementsNeedMembers", [PackedTile("")],
            "RMC2215", "has no reflected members");

        // 노드 수 한도(4096)다: 8갈래 struct를 네 번 겹치면 8 + 64 + 512 + 4096 = 4680개다.
        const int Branches = 8;
        string levels = "ROCKS_STRUCT()\nstruct PackedLevel0 {\n" + Members("rocks::int32") + "};\n" + string.Concat(Enumerable.Range(1, 2)
            .Select(level => $"ROCKS_STRUCT()\nstruct PackedLevel{level} {{\n" + Members($"PackedLevel{level - 1}") + "};\n"));
        AddRejectGroup(context, "Meta.PackedElementsAreBounded", [PackedTile(Members("PackedLevel2"), levels)],
            "RMC2215", "the element has more than 4096 members");

        static string Members(string type) => string.Concat(Enumerable.Range(0, Branches)
            .Select(index => $"ROCKS_PROPERTY() {type} member{index}{{}};\n"));
    }
}
