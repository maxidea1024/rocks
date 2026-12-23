using System.Text.RegularExpressions;

namespace Rocks.Tooling.Checks;

// 런타임 struct(C++ 형식 없는 struct — Docs/Design/ExternalFieldStorage.ko.md 21절 XF-D22)는 생성에 문맥이 필요해 construct 자리가
// Fatal 함수다. 그래서 struct·값 연산 표(RuntimeStructOps·RuntimeValueOps)의 생성은 detail::ConstructValue로만 한다. 이 검사는
// `.construct(`·`->construct(` 직접 호출을 허용 목록 밖에서 거부한다 — Fatal은 런타임 struct가 그 경로를 지날 때만 잡으므로 새 직접
// 호출을 미리 막는다.
public static partial class PolicyChecks
{
    private const string StructConstructRule = "struct-construct-calls";

    // 직접 construct를 불러도 되는 파일이다(경로 — 표와 이유). 런타임 struct가 오지 않는 표만 둔다.
    private static readonly string[] DirectConstructUsers =
    [
        // ConstructValue 자신과 RuntimeValueOps 사용 예 주석.
        "Core/Source/Runtime/ObjectRuntime/Public/Object/RuntimeTypeOps.h",
        // 클래스 객체 생성(RuntimeTypeOps::construct — 객체, struct 아님).
        "Core/Source/Runtime/ObjectRuntime/Private/ClassDefaultInstance.cpp",
        "Core/Source/Runtime/ObjectRuntime/Private/ObjectRegistryCreate.cpp",
        "Core/Source/Runtime/ObjectSerialization/Private/ClassDefaults.cpp",
        // 함수 호출 frame(FunctionOps::construct).
        "Core/Source/Runtime/ObjectRuntime/Private/FunctionCall.cpp",
        // StructRefArray 원소 표(StructElementOps — C++ 참조 struct만; 런타임 struct는 강한 참조가 없어 오지 않는다).
        "Core/Source/Runtime/ObjectRuntime/Private/ObjectRegistryStructElements.cpp",
        "Core/Source/Runtime/ObjectRuntime/Private/PreparedStructElements.cpp",
        "Core/Source/Runtime/ObjectRuntime/Private/UndoStructElements.cpp",
        // C++ 형식의 정적 값 표(ValueOpsOf<T> — 이벤트·함수 묶기 칸).
        "Core/Source/Runtime/ObjectRuntime/Public/Object/EventOps.h",
        "Core/Source/Runtime/ObjectRuntime/Public/Object/FunctionBinding.h",
        // C++ 형식의 정적 값 표(ValueOpsOf<T> — 묶음 칸의 native 값, ValueSlotAccess::native).
        "Engine/Source/Runtime/PropertyBinding/Private/PropertyCopyValues.cpp"
    ];

    private static readonly Regex DirectConstruct = Pattern("(?:\\.|->)construct\\s*\\(");

    /// <summary>
    /// struct·값 연산 표의 construct 직접 호출을 허용 목록 밖에서 거부한다(주석·문자열 리터럴 안은 보지 않는다). 대상은 Core·Engine·
    /// Programs의 C++ 소스이고 시험 폴더는 뺀다(시험은 C++ 형식 표를 직접 다룬다).
    /// </summary>
    public static IReadOnlyList<CheckFailure> StructConstructCalls(string root)
    {
        List<CheckFailure> failures = [];
        foreach (string path in Files(root, ["Core", "Engine", "Programs"]))
        {
            string relative = Relative(root, path);
            string extension = Path.GetExtension(path).ToLowerInvariant();
            if (extension is not (".h" or ".cpp" or ".inl") || relative.Contains("/ThirdParty/", StringComparison.Ordinal) ||
                relative.Contains("/Tests/", StringComparison.Ordinal) ||
                DirectConstructUsers.Any(prefix => relative.StartsWith(prefix, StringComparison.Ordinal)))
            {
                continue;
            }

            string text = File.ReadAllText(path, StrictUtf8);
            if (!text.Contains("construct(", StringComparison.Ordinal))
            {
                continue;
            }

            var (code, _) = StripCommentsAndLiterals(text);
            for (int index = 0; index < code.Length; ++index)
            {
                if (DirectConstruct.IsMatch(code[index]))
                {
                    failures.Add(new(relative, index + 1, StructConstructRule,
                        "struct and value ops construct through detail::ConstructValue (runtime structs need their construct context - " +
                        "Docs/Design/ExternalFieldStorage.ko.md XF-D22); class objects, function frames, StructElementOps and C++ ValueOpsOf " +
                        "tables are listed in PolicyChecks.DirectConstructUsers with their reason"));
                }
            }
        }

        return failures;
    }
}
