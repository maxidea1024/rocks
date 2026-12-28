using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// 코드 문구 Loc·Invariant의 컴파일 때 검사를 실제 컴파일러로 확인한다(Docs/Design/Localization 4.5절 — LZ1b, 구문 검사만 한다).
// 원문 UTF-8은 컴파일 시간 때문에 컴파일 때 보지 않는다(첫 변환 때 Fatal — Localization TextFatalTests가 본다).
// 올바른 문구는 컴파일되고, 잘못된 문구는 실패하며 진단에 영어 표지 함수 이름(detail::LocError_*)이나 static_assert 문구가 나와야
// 한다.
internal static class LocCompilerTests
{
    private const string Prelude = """
        #include <Localization/Loc.h>
        namespace probe {
        using rocks::Invariant;
        using rocks::Loc;
        using rocks::TextLiteral;

        """;

    private const string Epilogue = "\n} // namespace probe\n";

    public static void Register(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment)
    {
        if (options.Optional("compiler") is not string compiler)
        {
            Console.WriteLine("[SKIP] Native.LocCompilerContracts: --compiler was not supplied");
            return;
        }

        suite.Add("Native.LocCompilerContracts", async () =>
        {
            using TemporaryDirectory temporary = new();
            bool clangCl = Path.GetFileNameWithoutExtension(compiler).Equals("clang-cl", StringComparison.OrdinalIgnoreCase);
            string[] includeDirectories = Directory.GetDirectories(Path.Combine(options.Root, "Core", "Source", "Runtime"))
                .Select(module => Path.Combine(module, "Public")).Where(Directory.Exists).Order(StringComparer.Ordinal).ToArray();

            async Task<ProcessResult> Compile(string name, string body)
            {
                temporary.Write(name + ".cpp", Prelude + body + Epilogue);
                string source = temporary.FilePath(name + ".cpp");
                List<string> arguments = clangCl
                    ? ["/nologo", "/std:c++latest", "/utf-8", "/W4", "/WX", "/Zs", source]
                    : ["-std=c++23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-fsyntax-only", source];
                foreach (string directory in includeDirectories)
                {
                    arguments.Add((clangCl ? "/I" : "-I") + directory);
                }

                arguments.AddRange(options.ClangArguments);
                return await ProcessRunner.RunAsync(new(compiler, arguments, options.Root, environment,
                    Timeout: TimeSpan.FromSeconds(120)));
            }

            static string Constant(string expression)
            {
                return $"inline constexpr TextLiteral Probe = {expression};";
            }

            // 키 문법·UTF-8 원문·메모·글자 수 한도·최대 길이(키 128, 원문 4096 byte)·constexpr 상수·함수 안 사용·잘못된 UTF-8
            // 원문(첫 변환 때 Fatal — LD28)은 컴파일된다.
            string longestKey = new string('K', 128);
            string longestSource = new string('s', 4096);
            string valid =
                "inline constexpr TextLiteral Save = Loc(\"Shell.Save\", \"Save\");\n" +
                "inline constexpr TextLiteral Note = Loc(\"File.Open\", \"Open\", {.note = \"Verb. Opens a file.\", .maxChars = 4096});\n" +
                "inline constexpr TextLiteral Hangul = Loc(\"A_1.b2.C\", \"\\xED\\x95\\x9C\\xEA\\xB8\\x80\");\n" +
                "inline constexpr TextLiteral Cross = Invariant(\"X\");\n" +
                $"inline constexpr TextLiteral LongestKey = Loc(\"{longestKey}\", \"x\");\n" +
                $"inline constexpr TextLiteral LongestSource = Loc(\"Long.Source\", \"{longestSource}\");\n" +
                "inline constexpr char Key[] = \"Const.Key\";\n" +
                "inline constexpr TextLiteral FromArrays = Loc(Key, \"Value\");\n" +
                "static_assert(Save.Key() == rocks::StringView(\"Shell.Save\") && Cross.IsInvariant());\n" +
                "inline constexpr TextLiteral Broken = Loc(\"A.B\", \"x\\xFF\");\n" +
                "inline rocks::Text Use() noexcept { return Loc(\"Use.Inside\", \"Inside\"); }\n" +
                // 서식 문법(5.2절)·인용·글자 수 한도와 딱 맞는 maxChars(서식 자리를 뺀 가장 긴 case)·Invariant의 중괄호.
                "inline constexpr TextLiteral Plural = Loc(\"Shell.Items\", \"{Count, plural, =0 {none} one {# item} other {# items}}\");\n" +
                "inline constexpr TextLiteral Nested = Loc(\"Shell.Who\", \"{N, plural, other {{G, select, f {her} other {their}}}}\");\n" +
                "inline constexpr TextLiteral Quoted = Loc(\"Shell.Quote\", \"'{'x'}' it''s Don't\");\n" +
                "inline constexpr TextLiteral Fits = Loc(\"Shell.Fits\", \"{N, plural, one {ab} other {abc}}\", {.maxChars = 3});\n" +
                "inline constexpr TextLiteral Brace = Invariant(\"{not a pattern\");\n";

            (string Name, string Source, string Diagnostic)[] rejected =
            [
                ("key_empty", Constant("Loc(\"\", \"x\")"), "LocError_EmptyKey"),
                ("key_leading_dot", Constant("Loc(\".A\", \"x\")"), "LocError_KeyEmptySegment"),
                ("key_double_dot", Constant("Loc(\"A..B\", \"x\")"), "LocError_KeyEmptySegment"),
                ("key_trailing_dot", Constant("Loc(\"A.\", \"x\")"), "LocError_KeyEmptySegment"),
                ("key_character", Constant("Loc(\"A-B\", \"x\")"), "LocError_KeyInvalidCharacter"),
                ("key_space", Constant("Loc(\"A B\", \"x\")"), "LocError_KeyInvalidCharacter"),
                ("key_non_ascii", Constant("Loc(\"A.\\xED\\x95\\x9C\", \"x\")"), "LocError_KeyInvalidCharacter"),
                ("key_length", Constant($"Loc(\"{new string('K', 129)}\", \"x\")"), "Text key exceeds MaxTextKeyBytes"),
                ("source_empty", Constant("Loc(\"A.B\", \"\")"), "LocError_EmptySource"),
                ("source_nul", Constant("Loc(\"A.B\", \"a\\0b\")"), "LocError_SourceContainsNul"),
                ("source_length", Constant($"Loc(\"A.B\", \"{new string('s', 4097)}\")"), "Text source exceeds MaxTextLiteralBytes"),
                ("note_length", Constant($"Loc(\"A.B\", \"x\", {{.note = \"{new string('n', 513)}\"}})"), "LocError_NoteTooLong"),
                ("max_chars", Constant("Loc(\"A.B\", \"x\", {.maxChars = 4097})"), "LocError_MaxCharsTooLarge"),
                ("max_chars_short", Constant("Loc(\"A.B\", \"Hello\", {.maxChars = 4})"), "LocError_SourceLongerThanMaxChars"),
                ("max_chars_case", Constant("Loc(\"A.B\", \"{N, plural, one {ab} other {abcd}}\", {.maxChars = 3})"),
                    "LocError_SourceLongerThanMaxChars"),
                // 서식 문법 오류는 표지 함수 이름으로 드러난다(파서는 TextPattern.h 하나 — 위치는 인자로).
                ("pattern_close", Constant("Loc(\"A.B\", \"a}\")"), "LocError_PatternUnmatchedCloseBrace"),
                ("pattern_unclosed", Constant("Loc(\"A.B\", \"{Name\")"), "LocError_PatternUnclosedArgument"),
                ("pattern_name", Constant("Loc(\"A.B\", \"{name}\")"), "LocError_PatternInvalidArgumentName"),
                ("pattern_escape", Constant("Loc(\"A.B\", \"{{x}}\")"), "LocError_PatternInvalidArgumentName"),
                ("pattern_type", Constant("Loc(\"A.B\", \"{N, spellout}\")"), "LocError_PatternUnknownArgumentType"),
                ("pattern_number", Constant("Loc(\"A.B\", \"{N, number, ::percent}\")"), "LocError_PatternInvalidNumberStyle"),
                ("pattern_date", Constant("Loc(\"A.B\", \"{When, date, tiny}\")"), "LocError_PatternInvalidDateTimeStyle"),
                ("pattern_duration", Constant("Loc(\"A.B\", \"{Took, duration, short}\")"), "LocError_PatternInvalidArgumentSyntax"),
                ("pattern_currency", Constant("Loc(\"A.B\", \"{Price, number, currency USD}\")"), "LocError_PatternInvalidNumberStyle"),
                ("pattern_time", Constant("Loc(\"A.B\", \"{When, time, ::yMd}\")"), "LocError_PatternInvalidDateTimeStyle"),
                ("pattern_selector", Constant("Loc(\"A.B\", \"{N, plural, single {a} other {b}}\")"), "LocError_PatternInvalidSelector"),
                ("pattern_duplicate", Constant("Loc(\"A.B\", \"{N, plural, one {a} one {b} other {c}}\")"), "LocError_PatternDuplicateSelector"),
                ("pattern_other", Constant("Loc(\"A.B\", \"{N, plural, one {a}}\")"), "LocError_PatternMissingOtherCase"),
                ("pattern_case_body", Constant("Loc(\"A.B\", \"{N, plural, one a other {b}}\")"), "LocError_PatternMissingCaseBody"),
                ("pattern_josa", Constant("Loc(\"A.B\", \"{N, josa, x}\")"), "LocError_PatternInvalidJosaParticle"),
                ("pattern_conflict", Constant("Loc(\"A.B\", \"{N, plural, other {a}} {N, select, other {b}}\")"),
                    "LocError_PatternConflictingArgumentKinds"),
                ("pattern_syntax", Constant("Loc(\"A.B\", \"{N;}\")"), "LocError_PatternInvalidArgumentSyntax"),
                ("pattern_unclosed_case", Constant("Loc(\"A.B\", \"{N, plural, other {a\")"), "LocError_PatternUnclosedCase"),
                ("pattern_too_deep",
                    Constant("Loc(\"A.B\", \"" + string.Concat(Enumerable.Repeat("{A, select, other {", 9)) + "x" +
                        string.Concat(Enumerable.Repeat("}}", 9)) + "\")"),
                    "LocError_PatternTooDeep"),
                // 작은 칸(case 6·인자 4)을 넘겨 전체 칸으로 다시 읽는 길로만 닿는 오류다.
                ("pattern_too_many_cases",
                    Constant("Loc(\"A.B\", \"{N, select, " + string.Concat(Enumerable.Range(0, 33).Select(index => $"c{index} {{x}} ")) +
                        "other {y}}\")"),
                    "LocError_PatternTooManyCases"),
                ("pattern_too_many_arguments",
                    Constant("Loc(\"A.B\", \"" + string.Concat(Enumerable.Range(0, 65).Select(index => $"{{A{index}}}")) + "\")"),
                    "LocError_PatternTooManyArguments"),
                ("invariant_empty", Constant("Invariant(\"\")"), "LocError_EmptySource"),
                ("invariant_nul", Constant("Invariant(\"a\\0b\")"), "LocError_SourceContainsNul"),
                ("invariant_length", Constant($"Invariant(\"{new string('s', 4097)}\")"), "Text source exceeds MaxTextLiteralBytes"),
                ("source_not_null_terminated",
                    "inline constexpr char Source[2] = {'a', 'b'};\n" + Constant("Loc(\"A.B\", Source)"),
                    "LocError_NotNullTerminated"),
                ("not_null_terminated",
                    "inline constexpr char Key[3] = {'A', '.', 'B'};\n" + Constant("Loc(Key, \"x\")"),
                    "LocError_NotNullTerminated"),
                // 실행 중 문자열(상수가 아닌 배열)로는 만들 수 없다(consteval).
                ("runtime_array",
                    "void Use() noexcept {\n" +
                    "    char key[] = \"A.B\";\n" +
                    "    TextLiteral literal = Loc(key, \"x\");\n" +
                    "    (void)literal;\n" +
                    "}",
                    "not a constant expression"),
                // Loc·Invariant만 만든다(생성자 private).
                ("private_constructor", "TextLiteral Make() noexcept { return TextLiteral(\"A.B\", 3, \"x\", 1); }", "private"),
            ];

            // 서로 독립인 컴파일이라 함께 돌린다.
            Task<ProcessResult> control = Compile("valid", valid);
            Task<ProcessResult>[] failures = rejected.Select(item => Compile(item.Name, item.Source)).ToArray();
            ProcessResult accepted = await control;
            Verify.Equal(0, accepted.ExitCode, "loc compiler/include control: " + accepted.StdOut + accepted.StdErr);
            for (int index = 0; index < rejected.Length; ++index)
            {
                ProcessResult result = await failures[index];
                string output = result.StdOut + result.StdErr;
                Verify.That(result.ExitCode != 0, rejected[index].Name + " compiled but must be rejected");
                Verify.Contains(rejected[index].Diagnostic, output, rejected[index].Name + " diagnostic");
            }
        });
    }
}
