using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 쿠킹 레벨 데이터 hook(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절 — TNR13b1)이다: 생성 CookedLevelDataHook(requires 감지 —
// private hook도 본다, 다른 매개변수의 같은 이름은 hook 아님)이 모든 빌드의 칸 ops.readCookedLevelData를 채우고, 에디터 데이터 켬·끔 두 조합이 컴파일되며,
// 모양이 계약과 다른 hook은 RMC2907 static_assert(메타 단계 검증이 RMC3000으로 낸다)로 거부한다. 기반 hook을 물려받는 파생은 자기 칸이 null이다.
internal static partial class MetaTests
{
    private const string CookedLevelPreamble = "#include <Object/CookedLevelData.h>\n";

    private const string CookedLevelHook =
        "rocks::Result<void> ReadCookedLevelData(rocks::CookedLevelDataReader&) noexcept { return rocks::Result<void>::Success(); }\n";

    private static string CookedLevelValue(string members) =>
        SetterValue("ROCKS_SETTER(SetLabel, label)\n" + members, extra: "}\n" + CookedLevelPreamble + "namespace probe {\n");

    // hook을 가진 기반 CookedBase와 members를 더한 파생 Value다.
    private static string CookedLevelDerived(string members) =>
        SetterPreamble + "}\n" + CookedLevelPreamble + "namespace probe {\n" +
        "ROCKS_CLASS()\nclass CookedBase : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "explicit CookedBase(rocks::Allocator&) noexcept {}\nprivate:\n" + CookedLevelHook + "};\n" +
        "ROCKS_CLASS()\nclass Value : public CookedBase {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "explicit Value(rocks::Allocator& allocator) noexcept : CookedBase(allocator) {}\nROCKS_PROPERTY() rocks::int32 plain = 0;\n" +
        members + "};\n}\n";

    private static void RegisterCookedLevelData(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.CookedLevelDataHook", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(CookedLevelValue(
                "void ReadCookedLevelData(int value) noexcept { (void)value; }\n" +
                "private:\n" + CookedLevelHook));
            string compact = Compact(File.ReadAllText(probe.Output) + File.ReadAllText(probe.Source));
            Verify.That(compact.Contains("ops.readCookedLevelData=GeneratedType<", StringComparison.Ordinal), "the ops table takes the detected hook:\n" + compact);
            Verify.That(compact.Contains("(RMC2907)", StringComparison.Ordinal), "the hook detection carries the RMC2907 contract");
            // 모든 빌드의 칸이다(편집 hook처럼 에디터 데이터 조건 안에 있지 않다).
            int slot = compact.IndexOf("ops.readCookedLevelData=", StringComparison.Ordinal);
            int guard = compact.LastIndexOf("#ifROCKS_WITH_EDITOR_DATA", slot, StringComparison.Ordinal);
            int close = compact.LastIndexOf("#endif", slot, StringComparison.Ordinal);
            Verify.That(guard < 0 || close > guard, "the cooked level data slot is outside the editor data condition");
            ProcessResult editor = await probe.CompileGeneratedAsync();
            Verify.Equal(0, editor.ExitCode, "generated code compiles with editor data: " + editor.StdOut + editor.StdErr);
            ProcessResult game = await probe.CompileGeneratedAsync(editor: false);
            Verify.Equal(0, game.ExitCode, "generated code compiles without editor data: " + game.StdOut + game.StdErr);
        });
        // 기반의 private hook을 그대로 쓰는 파생(자기 hook 없음 — 칸은 등록이 물려준다)과 hook을 다시 선언한 파생은 받는다.
        suite.Add("Meta.CookedLevelDataHookInherited", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(CookedLevelDerived(""));
            ProcessResult inherited = await probe.CompileGeneratedAsync();
            Verify.Equal(0, inherited.ExitCode, "a derived class without its own hook compiles: " + inherited.StdOut + inherited.StdErr);
            await probe.GenerateAsync(CookedLevelDerived(CookedLevelHook));
            ProcessResult redeclared = await probe.CompileGeneratedAsync();
            Verify.Equal(0, redeclared.ExitCode, "a derived class redeclaring the hook compiles: " + redeclared.StdOut + redeclared.StdErr);
        });
        // 계약 형식이 없는 오버로드 묶음(이름만 같다)은 hook이 아니다 — 칸은 비고 컴파일된다.
        suite.Add("Meta.CookedLevelDataHookOverloadsIgnored", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(CookedLevelValue(
                "void ReadCookedLevelData(int value) noexcept { (void)value; }\nvoid ReadCookedLevelData(float value) noexcept { (void)value; }\n"));
            string compact = Compact(File.ReadAllText(probe.Output) + File.ReadAllText(probe.Source));
            Verify.That(compact.Contains("ops.readCookedLevelData=GeneratedType<", StringComparison.Ordinal), "the ops table still asks the detection");
            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "an overload set without the contract shape compiles: " + compiled.StdOut + compiled.StdErr);
        });
        // hook 모양이 계약과 다르면(반환 형식·noexcept 없음·const·const 참조·rvalue 참조·값 매개변수·다른 매개변수 형식 하나·static) 생성 코드 검증이
        // RMC2907 문구의 static_assert로 거부한다(RMC3000 — 조용히 빠지지 않게). 파생이 다른 모양 하나로 기반 hook 이름을 가려도 같다.
        suite.Add("Meta.CookedLevelDataHookShapeRejected", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            const string success = "{ return rocks::Result<void>::Success(); }\n";
            await probe.RejectAsync(CookedLevelValue("rocks::Result<void> ReadCookedLevelData(rocks::CookedLevelDataReader) noexcept " + success), "RMC3000", "RMC2907");
            await probe.RejectAsync(CookedLevelValue("rocks::Result<void> ReadCookedLevelData(int) noexcept " + success), "RMC3000", "RMC2907");
            await probe.RejectAsync(CookedLevelValue("static rocks::Result<void> ReadCookedLevelData(rocks::CookedLevelDataReader&) noexcept " + success),
                "RMC3000", "RMC2907");
            await probe.RejectAsync(CookedLevelDerived("rocks::Result<void> ReadCookedLevelData(int) noexcept " + success), "RMC3000", "RMC2907");
            await probe.RejectAsync(CookedLevelValue("void ReadCookedLevelData(rocks::CookedLevelDataReader&) noexcept {}\n"), "RMC3000", "RMC2907");
            await probe.RejectAsync(CookedLevelValue("rocks::Result<void> ReadCookedLevelData(rocks::CookedLevelDataReader&) " + success), "RMC3000", "RMC2907");
            await probe.RejectAsync(CookedLevelValue("rocks::Result<void> ReadCookedLevelData(rocks::CookedLevelDataReader&) const noexcept " + success),
                "RMC3000", "RMC2907");
            await probe.RejectAsync(CookedLevelValue("rocks::Result<void> ReadCookedLevelData(const rocks::CookedLevelDataReader&) noexcept " + success),
                "RMC3000", "RMC2907");
            await probe.RejectAsync(CookedLevelValue("rocks::Result<void> ReadCookedLevelData(rocks::CookedLevelDataReader&&) noexcept " + success),
                "RMC3000", "RMC2907");
        });
    }
}
