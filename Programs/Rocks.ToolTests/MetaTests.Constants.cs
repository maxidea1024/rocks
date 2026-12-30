using System.Text.Json;

namespace Rocks.ToolTests;

// meta 시험 중 리플렉션 상수(ROCKS_CONSTANT)와 추상 지정 시험이다(Docs/Design/ReflectionHeaderParser.ko.md 4절·6.2절 — HP3).
internal static partial class MetaTests
{
    private static void RegisterReflectedConstants(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        // 새 앞단만 내는 진단(상수 평가 — clang 앞단은 크기를 clang에서 받는다)은 앞단을 header로 고정해 본다.
        var headerEnvironment = new Dictionary<string, string?>(actualEnvironment) { [FrontEndVariable] = "header" };

        // 상수 식(앞 상수 참조·곱셈), namespace 한정 이름, 상수만 둔 namespace가 PROPERTY 크기로 descriptor(maxElements)와 생성 크기 검사에 닿고
        // 생성 코드가 컴파일된다. 두 앞단이 같은 값을 낸다(clang은 clang 크기, header는 평가기).
        suite.Add("Meta.ReflectedConstantExtents", async () =>
        {
            foreach (IReadOnlyDictionary<string, string?> environment in new IReadOnlyDictionary<string, string?>[] { actualEnvironment, headerEnvironment })
            {
                using Probe probe = new(options, environment, generator, compiler);
                await probe.GenerateAsync(Preamble +
                    "ROCKS_CONSTANT inline constexpr rocks::uint32 Cells = 2 * 3;\n" +
                    "namespace inner {\nROCKS_CONSTANT inline constexpr rocks::usize Pair = Cells - 4;\n}\n" +
                    "ROCKS_CLASS()\nstruct Value : public rocks::Object {\n" +
                    "ROCKS_PROPERTY() rocks::int32 grid[Cells] = {};\n" +
                    "ROCKS_PROPERTY() rocks::int32 pair[inner::Pair] = {};\n};\n}\n");
                using JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor));
                JsonElement fields = DescriptorType(descriptor, "probe::Value").GetProperty("fields");
                int Max(string name) => fields.EnumerateArray().Single(field => field.GetProperty("name").GetString() == name).GetProperty("maxElements").GetInt32();
                Verify.Equal(6, Max("grid"), "constant expression extent");
                Verify.Equal(2, Max("pair"), "namespace-qualified constant extent");
                string generated = probe.GeneratedText();
                Verify.That(generated.Contains("sizeof(::probe::Value::grid) / sizeof(::probe::Value::grid[0]) == 6u", StringComparison.Ordinal),
                    "generated extent check");
                Verify.Equal(0, (await probe.CompileGeneratedAsync()).ExitCode, "generated code compiles");
            }
        });

        // 상수 진단(RMC2307): 정수가 아닌 형식, 형식 범위 밖 값, 모르는 이름, 표지 없는 상수를 크기로 씀. 클래스 범위 표지는 파서 오류(RMC2000)다.
        suite.Add("Meta.ReflectedConstantRejects", async () =>
        {
            using Probe probe = new(options, headerEnvironment, generator, compiler);
            string Source(string constant, string extent = "Cells") => Preamble + constant + "\n" +
                "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nROCKS_PROPERTY() rocks::int32 grid[" + extent + "] = {};\n};\n}\n";
            await probe.RejectAsync(Source("ROCKS_CONSTANT inline constexpr float Cells = 2;"), "RMC2307", "must have an integer type");
            await probe.RejectAsync(Source("ROCKS_CONSTANT inline constexpr rocks::uint8 Cells = 300;"), "RMC2307", "outside its type");
            await probe.RejectAsync(Source("ROCKS_CONSTANT inline constexpr rocks::uint32 Cells = Missing + 1;"), "RMC2307", "unknown name 'Missing'");
            await probe.RejectAsync(Source("inline constexpr rocks::uint32 Cells = 2;"), "RMC2307", "array extent 'Cells'");
            await probe.RejectAsync(Preamble + "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nROCKS_CONSTANT inline constexpr rocks::uint32 Cells = 2;\n};\n}\n",
                "RMC2000", "must be at namespace scope");
        });

        // 추상성은 지정자로만 정한다(4절): 순수 가상이 남은 클래스에 Abstract가 없으면 생성 검사가 RMC3313 문구로 거부한다(생성 코드 검증 컴파일 —
        // RMC3000 진단 안). Abstract를 지정하면 통과한다.
        AddRejectGroup(context, "Meta.AbstractRequiresSpecifier", [
            Preamble + "ROCKS_CLASS()\nclass Value : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\nvirtual rocks::int32 Sides() const noexcept = 0;\n};\n}\n"],
            "RMC3000", "RMC3313");
        suite.Add("Meta.AbstractSpecifierAccepted", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(Preamble +
                "ROCKS_CLASS(Abstract)\nclass Value : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\nvirtual rocks::int32 Sides() const noexcept = 0;\n};\n}\n");
            using JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor));
            Verify.That(DescriptorType(descriptor, "probe::Value").GetProperty("flags").EnumerateArray().Any(flag => flag.GetString() == "Abstract"),
                "declared abstract");
        });
    }
}
