using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 편집 hook과 필드 Apply thunk(Docs/Design/ChangeNotification.ko.md CN-D17·CN-D19·CN-D27 — CN3a, native 편집 데이터 짝 CN-D30, 동반 필드 CN-D31)다: 생성 EditHooks(requires 감지 —
// private hook·다른 매개변수의 같은 이름은 hook 아님)와 ApplyOf 칸, 에디터 데이터 켬·끔 두 조합 컴파일, 모양이 계약과 다른 hook의 RMC2906
// static_assert(반환 형식·noexcept·const — 메타 단계 검증이 RMC3000으로 낸다).
internal static partial class MetaTests
{
    private const string EditHookPreamble = "#include <Object/EditChange.h>\n#include <Object/NativeEditData.h>\n";

    private static string EditHookValue(string members) =>
        SetterValue("ROCKS_SETTER(SetLabel, label)\n" + members, extra: "}\n" + EditHookPreamble + "namespace probe {\n");

    private const string NativeWriteHook =
        "rocks::Result<void> WriteNativeEditData(rocks::NativeEditDataWriter&) const noexcept { return rocks::Result<void>::Success(); }\n";
    private const string NativeReadHook =
        "rocks::Result<void> ReadNativeEditData(rocks::NativeEditDataReader&) noexcept { return rocks::Result<void>::Success(); }\n";

    // native 편집 데이터 짝을 가진 기반 NativeBase와 members를 더한 파생 Value다(CN-D30 — 짝을 선언한 클래스 검사).
    private static string NativeEditDerived(string members) =>
        SetterPreamble + "}\n" + EditHookPreamble + "namespace probe {\n" +
        "ROCKS_CLASS()\nclass NativeBase : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "explicit NativeBase(rocks::Allocator&) noexcept {}\n" + NativeWriteHook + NativeReadHook + "};\n" +
        "ROCKS_CLASS()\nclass Value : public NativeBase {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "explicit Value(rocks::Allocator& allocator) noexcept : NativeBase(allocator) {}\nROCKS_PROPERTY() rocks::int32 plain = 0;\n" +
        members + "};\n}\n";

    private static void RegisterEditHooks(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.EditHooks", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(EditHookValue(
                "rocks::Result<void> BeforeEdit(int value) noexcept { (void)value; return rocks::Result<void>::Success(); }\n" +
                "bool CanEdit(int value) const noexcept { return value != 0; }\n" +
                "private:\n" +
                EditorDataOpen +
                "rocks::Result<void> BeforeEdit(const rocks::EditChange&) noexcept { return rocks::Result<void>::Success(); }\n" +
                "void AfterEdit(const rocks::EditChange&) noexcept {}\n" +
                "void AfterUndo(const rocks::UndoEvent&) noexcept {}\n" +
                "bool CanEdit(const rocks::EditQuery&) const noexcept { return true; }\n" +
                "rocks::Result<void> CollectEditCompanions(rocks::EditCompanions&) const noexcept { return rocks::Result<void>::Success(); }\n" +
                "rocks::Result<void> WriteNativeEditData(rocks::NativeEditDataWriter&) const noexcept { return rocks::Result<void>::Success(); }\n" +
                "rocks::Result<void> ReadNativeEditData(rocks::NativeEditDataReader&) noexcept { return rocks::Result<void>::Success(); }\n" +
                "#endif\n"));
            string compact = Compact(File.ReadAllText(probe.Output) + File.ReadAllText(probe.Source));
            Verify.That(compact.Contains("ApplyOf<&::probe::Value::label>()", StringComparison.Ordinal), "an Apply field fills the apply slot:\n" + compact);
            Verify.That(compact.Contains("ops.editHooks=GeneratedType<", StringComparison.Ordinal), "the ops table takes the detected edit hooks");
            Verify.That(compact.Contains("hooks.writeNativeEditData=", StringComparison.Ordinal) && compact.Contains("hooks.readNativeEditData=", StringComparison.Ordinal),
                "the native edit data hook pair fills both slots");
            Verify.That(compact.Contains("hooks.collectEditCompanions=", StringComparison.Ordinal), "the edit companion hook fills its slot (CN-D31)");
            Verify.That(compact.Contains("declaredtogether(RMC2906)", StringComparison.Ordinal), "the native edit data pair check carries the RMC2906 contract");
            Verify.That(compact.Contains("(RMC2906)", StringComparison.Ordinal), "the hook detection carries the RMC2906 contract");
            ProcessResult editor = await probe.CompileGeneratedAsync();
            Verify.Equal(0, editor.ExitCode, "generated code compiles with editor data: " + editor.StdOut + editor.StdErr);
            ProcessResult game = await probe.CompileGeneratedAsync(editor: false);
            Verify.Equal(0, game.ExitCode, "generated code compiles without editor data: " + game.StdOut + game.StdErr);
        });
        // 기반 짝을 그대로 쓰는 파생(자기 hook 없음)과 짝을 둘 다 다시 선언한 파생은 받는다(CN-D30 — 40장 개정 7).
        suite.Add("Meta.EditHookNativePairInherited", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(NativeEditDerived(""));
            ProcessResult inherited = await probe.CompileGeneratedAsync();
            Verify.Equal(0, inherited.ExitCode, "a derived class without hooks compiles: " + inherited.StdOut + inherited.StdErr);
            await probe.GenerateAsync(NativeEditDerived(NativeWriteHook + NativeReadHook));
            ProcessResult redeclared = await probe.CompileGeneratedAsync();
            Verify.Equal(0, redeclared.ExitCode, "a derived class redeclaring both hooks compiles: " + redeclared.StdOut + redeclared.StdErr);
        });
        // hook 모양이 계약과 다르면(반환 형식·noexcept 없음·CanEdit의 const 없음) 생성 코드 검증이 RMC2906 문구의 static_assert로 거부한다(RMC3000).
        suite.Add("Meta.EditHookShapeRejected", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.RejectAsync(EditHookValue("void BeforeEdit(const rocks::EditChange&) noexcept {}"), "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue("void AfterEdit(const rocks::EditChange&) {}"), "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue("int AfterUndo(const rocks::UndoEvent&) noexcept { return 0; }"), "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue("bool CanEdit(const rocks::EditQuery&) noexcept { return true; }"), "RMC3000", "RMC2906");
            // 매개변수 모양(개정 12): const 없는 참조·rvalue 참조·값 매개변수도 hook으로 보고 거부한다(조용히 빠지지 않게).
            await probe.RejectAsync(EditHookValue("rocks::Result<void> BeforeEdit(rocks::EditChange&) noexcept { return rocks::Result<void>::Success(); }"), "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue("void AfterEdit(rocks::EditChange&&) noexcept {}"), "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue("void AfterUndo(rocks::UndoEvent) noexcept {}"), "RMC3000", "RMC2906");
            // 동반 필드 hook(CN-D31): 반환 형식·const 없음·const 참조 매개변수도 거부한다.
            await probe.RejectAsync(EditHookValue("void CollectEditCompanions(rocks::EditCompanions&) const noexcept {}"), "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue("rocks::Result<void> CollectEditCompanions(rocks::EditCompanions&) noexcept { return rocks::Result<void>::Success(); }"),
                "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue("rocks::Result<void> CollectEditCompanions(const rocks::EditCompanions&) const noexcept { return rocks::Result<void>::Success(); }"),
                "RMC3000", "RMC2906");
            // native 편집 데이터 짝(CN-D30): 모양(반환 형식·const 없는 Write·const 참조 Reader)과 짝 하나만 선언도 거부한다.
            const string nativeWrite = NativeWriteHook;
            const string nativeRead = NativeReadHook;
            await probe.RejectAsync(EditHookValue("void WriteNativeEditData(rocks::NativeEditDataWriter&) const noexcept {}\n" + nativeRead), "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue("rocks::Result<void> WriteNativeEditData(rocks::NativeEditDataWriter&) noexcept { return rocks::Result<void>::Success(); }\n" + nativeRead),
                "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue(nativeWrite + "rocks::Result<void> ReadNativeEditData(const rocks::NativeEditDataReader&) noexcept { return rocks::Result<void>::Success(); }\n"),
                "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue(nativeWrite), "RMC3000", "RMC2906");
            await probe.RejectAsync(EditHookValue(nativeRead), "RMC3000", "RMC2906");
            // 파생이 짝의 한쪽만 다시 선언하면 선언한 클래스가 달라 거부한다(기반 형식과 파생 형식이 섞이지 않게 — 40장 개정 7).
            await probe.RejectAsync(NativeEditDerived(nativeWrite), "RMC3000", "RMC2906");
            await probe.RejectAsync(NativeEditDerived(nativeRead), "RMC3000", "RMC2906");
            // 다른 매개변수의 같은 이름으로 한쪽을 가려 짝이 깨져도 거부한다.
            await probe.RejectAsync(NativeEditDerived("void WriteNativeEditData() noexcept {}\n"), "RMC3000", "RMC2906");
        });
    }
}
