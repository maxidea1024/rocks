using Rocks.Tooling.Checks;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// self 시험 중 현지화 정책 LP1–LP3 검사다(Docs/Design/Localization 3.5절 "검사 방식"). LP1은 UI 모듈 공개 헤더의 public·protected
// 문자열 인자·반환값·필드를, LP2는 ROCKS_PROPERTY String 필드(경고)를, LP3는 FromValue의 리터럴·같은 파일 상수를 본다. 허용 목록 항목은
// 자리를 덮고, 쓰이지 않거나 잘못된 항목은 실패다.
internal static partial class SelfTests
{
    private const string LocalizationProbeHeader = "Engine/Source/Runtime/UiFramework/Public/UiFramework/Probe.h";

    private static void RegisterLocalizationPolicy(TestSuite suite, Options options)
    {
        RegisterCollationTables(suite, options);
        suite.Add("Policy.RepositoryLocalization", () => NoFailures(PolicyChecks.LocalizationPolicy(options.Root).Failures));

        // 언어 태그 표(LZ3b, Docs/Design/Localization 5.5절): 저장소 파일이 CLDR 원본으로 만든 결과와 같고 생성기가 결정적이다.
        suite.Add("Policy.RepositoryCldrTables", () =>
        {
            NoFailures(CldrTables.Check(options.Root));
            Verify.Equal(CldrTables.Generate(options.Root), CldrTables.Generate(options.Root), "CLDR table generator is not deterministic");
            Verify.Equal(CldrTables.GenerateNames(options.Root), CldrTables.GenerateNames(options.Root),
                "CLDR name table generator is not deterministic");
            Verify.Equal(CldrTables.GenerateDates(options.Root), CldrTables.GenerateDates(options.Root),
                "CLDR date table generator is not deterministic");
            Verify.Equal(CldrTables.GenerateCurrencies(options.Root), CldrTables.GenerateCurrencies(options.Root),
                "CLDR currency table generator is not deterministic");
        });

        suite.Add("Policy.CldrTablesDetectEdits", () =>
        {
            // 없는 생성 파일, 손으로 고친 생성 파일, manifest 해시와 다른 원본을 잡는다. 원본은 저장소의 CLDR 파일을 그대로 복사한다.
            using TemporaryDirectory temporary = new();
            string library = Path.Combine(ThirdPartyManifest.CoreThirdPartyRoot, CldrTables.LibraryName);
            foreach (string file in Directory.EnumerateFiles(Path.Combine(options.Root, library), "*", SearchOption.AllDirectories))
            {
                string relative = Path.GetRelativePath(options.Root, file).Replace('\\', '/');
                Directory.CreateDirectory(Path.GetDirectoryName(temporary.FilePath(relative))!);
                File.Copy(file, temporary.FilePath(relative));
            }

            Verify.That(CldrTables.Check(temporary.Root).Count == 6, "missing generated CLDR tables escaped audit");
            Verify.That(CldrTables.Run(temporary.Root, write: true), "generator must write missing CLDR tables");
            NoFailures(CldrTables.Check(temporary.Root));
            Verify.That(!CldrTables.Run(temporary.Root, write: false), "fresh CLDR tables must not be reported stale");
            File.AppendAllText(temporary.FilePath(CldrTables.OutputPath), "// edited\n");
            Verify.That(CldrTables.Check(temporary.Root).Count == 1, "edited generated CLDR tables escaped audit");
            File.AppendAllText(temporary.FilePath(CldrTables.RulesOutputPath), "// edited\n");
            Verify.That(CldrTables.Check(temporary.Root).Count == 2, "edited generated CLDR rule tables escaped audit");
            File.AppendAllText(temporary.FilePath(CldrTables.NamesOutputPath), "// edited\n");
            Verify.That(CldrTables.Check(temporary.Root).Count == 3, "edited generated CLDR name tables escaped audit");
            File.AppendAllText(temporary.FilePath(CldrTables.DatesOutputPath), "// edited\n");
            Verify.That(CldrTables.Check(temporary.Root).Count == 4, "edited generated CLDR date tables escaped audit");
            File.AppendAllText(temporary.FilePath(CldrTables.CurrenciesOutputPath), "// edited\n");
            Verify.That(CldrTables.Check(temporary.Root).Count == 5, "edited generated CLDR currency tables escaped audit");

            string likely = Path.Combine(library, "cldr-49.0.0", "cldr-core", "supplemental", "likelySubtags.json");
            File.AppendAllText(temporary.FilePath(likely), " ");
            IReadOnlyList<CheckFailure> changed = CldrTables.Check(temporary.Root);
            Verify.That(changed.Count == 1 && changed[0].Message.Contains("differs from the manifest SHA-256", StringComparison.Ordinal),
                "a CLDR source that differs from the manifest escaped audit");
        });

        // 언어 규칙 표(LZ4a, Docs/Design/Localization 5.5절 "LZ4a 구현 규칙"): 규칙 문법·패턴·숫자 열 계약, 그리고 원본을 고친 복사본
        // (manifest 해시도 맞춘다)에서 예시와 맞지 않는 규칙, 비교형이 같은데 내용이 다른 locale, 빠진 numbers.json을 거부한다.
        suite.Add("Policy.CldrRulesRejectContractBreaks", () =>
        {
            CldrTables.CheckPluralCondition("");
            CldrTables.CheckPluralCondition("i = 1 and v = 0 or n % 100 = 3..10,13");
            foreach ((string condition, string message) in new[]
                     {
                         ("n is 1", "unsupported word 'is'"),
                         ("n within 0..2", "unsupported word 'within'"),
                         ("n in 1,2", "unsupported word 'in'"),
                         ("not n = 1", "unsupported word 'not'"),
                         ("x = 1", "unsupported word 'x'"),
                         ("n % 7 = 1", "divisor 7 does not divide"),
                         ("n = 2..1", "empty range"),
                         ("n = 1 and", "unsupported word ''"),
                         ("n = ", "expects a number"),
                         ("n = 1.5", "unexpected character"),
                     })
            {
                ExpectCldrFailure(() => CldrTables.CheckPluralCondition(condition), message, condition);
            }

            Verify.That(CldrTables.ParseDecimalPattern("#,##0.###") == (3, 3), "plain grouping is 3 and 3");
            Verify.That(CldrTables.ParseDecimalPattern("#,##,##0.###") == (3, 2), "Indian grouping is 3 and 2");
            foreach (string pattern in new[] { "#0.###", "#,##0.00", "#,##0.###;-#,##0.###", "¤#,##0.###", "#,##0", "#,#####0.###" })
            {
                ExpectCldrFailure(() => CldrTables.ParseDecimalPattern(pattern), "number pattern", pattern);
            }

            Verify.That(CldrTables.ParsePercentPattern("#,##0%") == ("", "%", 3, 3), "a trailing percent sign is a suffix");
            Verify.That(CldrTables.ParsePercentPattern("%\u00A0#,##,##0") == ("%\u00A0", "", 3, 2), "a leading percent sign is a prefix");
            foreach (string pattern in new[] { "#,##0", "%#,##0%", "#,##0 %", "#,##0pct%", "#0%", "#,##0.0%", "%", "" })
            {
                ExpectCldrFailure(() => CldrTables.ParsePercentPattern(pattern), "pattern", pattern);
            }

            Verify.That(CldrTables.ParseCurrencyPattern("\u00A4#,##0.00") == ("\u00A4", "", "-\u00A4", "", 3, 3), "a negative amount starts with the minus sign");
            Verify.That(CldrTables.ParseCurrencyPattern("#,##,##0.00\u00A0\u00A4") == ("", "\u00A0\u00A4", "-", "\u00A0\u00A4", 3, 2), "a trailing currency sign is a suffix");
            Verify.That(CldrTables.ParseCurrencyPattern("\u00A4\u00A0#,##0.00;\u00A4\u00A0-#,##0.00") == ("\u00A4\u00A0", "", "\u00A4\u00A0-", "", 3, 3),
                "a negative pattern places the minus sign");
            foreach (string pattern in new[]
                     {
                         "#,##0.00", "\u00A4#,##0.00\u00A4", "\u00A4x#,##0.00", "\u00A4#,##0", "\u00A4#,##0.0", "-\u00A4#,##0.00", "\u00A4#0.00",
                         "\u00A4#,##0.00;(\u00A4#,##0.00)", "\u00A4#,##0.00;\u00A4#,##0.00", "\u00A4#,##0.00;-\u00A4#,##,##0.00",
                         "\u00A4#,##0.00;-\u00A4#,##0.00;\u00A4", "",
                     })
            {
                ExpectCldrFailure(() => CldrTables.ParseCurrencyPattern(pattern), "pattern", pattern);
            }

            Verify.That(!CldrTables.CurrencySymbolNeedsSpace("US$", trailing: true) && CldrTables.CurrencySymbolNeedsSpace("US$", trailing: false),
                "only the end next to the number decides the space");
            Verify.That(CldrTables.CurrencySymbolNeedsSpace("kr.", trailing: true) && !CldrTables.CurrencySymbolNeedsSpace("\u20A9", trailing: true),
                "letters and punctuation need a space, currency signs do not");

            Verify.Equal("d|MMMM|y", string.Join('|', CldrTables.DatePatternFields("d 'de' MMMM 'd''y' y")), "quoted letters are not fields");
            CldrTables.CheckDatePattern("EEEE, d MMMM y", CldrTables.DatePatternKind.FullDate);
            CldrTables.CheckDatePattern("h:mm:ss a", CldrTables.DatePatternKind.Time);
            CldrTables.CheckDatePattern("HH:mm:ss (z)", CldrTables.DatePatternKind.ZonedTime);
            foreach ((string pattern, CldrTables.DatePatternKind kind) in new[]
                     {
                         ("EEEE d", CldrTables.DatePatternKind.Date), ("EEEE EEE d", CldrTables.DatePatternKind.FullDate),
                         ("LLLL y", CldrTables.DatePatternKind.Date), ("yyyy", CldrTables.DatePatternKind.Date),
                         ("h:mm", CldrTables.DatePatternKind.Date), ("HH:mm z", CldrTables.DatePatternKind.Time),
                         ("d H", CldrTables.DatePatternKind.Time), ("mmm", CldrTables.DatePatternKind.Time),
                         ("HH:mm z zzzz", CldrTables.DatePatternKind.ZonedTime), ("HH:mm v", CldrTables.DatePatternKind.ZonedTime),
                     })
            {
                ExpectCldrFailure(() => CldrTables.CheckDatePattern(pattern, kind), "not supported there", pattern);
            }

            ExpectCldrFailure(() => CldrTables.CheckDatePattern("HH:mm", CldrTables.DatePatternKind.ZonedTime), "no time zone field", "no zone");
            ExpectCldrFailure(() => CldrTables.CheckDatePattern("d 'de MMMM", CldrTables.DatePatternKind.Date), "open quote", "an open quote");

            CldrTables.CheckSkeletonPattern("yMMMEd", "ccc, d 'de' LLL y");
            CldrTables.CheckSkeletonPattern("hm", "aK:mm");
            CldrTables.CheckSkeletonPattern("Hms", "H:mm:ss");
            foreach ((string skeleton, string pattern) in new[]
                     {
                         ("yMMMd", "d MMM"), ("yMMMd", "d MMM y d"), ("hm", "h:mm"), ("Hm", "HH:mm a"), ("Hm", "h:mm a"), ("E", "d"),
                     })
            {
                ExpectCldrFailure(() => CldrTables.CheckSkeletonPattern(skeleton, pattern), "once each", pattern);
            }

            ExpectCldrFailure(() => CldrTables.CheckSkeletonPattern("yMMM", "LLL Y"), "uses field Y", "a week year");
            Verify.Equal("d. MMMM 'MMM' y, E", CldrTables.WidenPatternNames("d. MMM 'MMM' y, E", 'M'), "only month names widen");
            Verify.Equal("LLLL/M", CldrTables.WidenPatternNames("LLL/M", 'M'), "numeric months stay");
            Verify.Equal("cccc MMM EEEE", CldrTables.WidenPatternNames("cccccc MMM E", 'E'), "only weekday names widen");

            Verify.Equal(new CldrTables.ZoneFormat("GMT ", "", "GMT", "+", " -", ".", "", "\u200E"),
                CldrTables.ParseZoneFormat("GMT {0}", "+H.mm; -HH.mm\u200E"), "a time zone format");
            foreach ((string gmt, string hour) in new[]
                     {
                         ("GMT", "+HH:mm;-HH:mm"), ("{0}{0}", "+HH:mm;-HH:mm"), ("{0}", "+HH:mm;-HH:mm"), ("'GMT'{0}", "+HH:mm;-HH:mm"),
                         ("GMT{0}", "+HH:mm"), ("GMT{0}", "+HH:mm;-HH.mm"), ("GMT{0}", "+HH:mm;+HH:mm"), ("GMT{0}", "HH:mm;-HH:mm"),
                         ("GMT{0}", "+HHH:mm;-HHH:mm"), ("GMT{0}", "+HH:mm:ss;-HH:mm:ss"), ("GMT{0}", "+mm:HH;-mm:HH"),
                     })
            {
                ExpectCldrFailure(() => CldrTables.ParseZoneFormat(gmt, hour), "is not supported", $"{gmt} with {hour}");
            }

            string[] hours = CldrTables.ExpandDayPeriods([("night", "21:00", "06:00"), ("day", "06:00", "21:00")], "test");
            Verify.That(hours[0] == "night" && hours[5] == "night" && hours[6] == "day" && hours[20] == "day" && hours[23] == "night",
                "a period may cross midnight");
            ExpectCldrFailure(() => CldrTables.ExpandDayPeriods([("a", "00:00", "13:00"), ("b", "12:00", "24:00")], "test"), "overlap", "overlap");
            ExpectCldrFailure(() => CldrTables.ExpandDayPeriods([("a", "00:00", "12:00")], "test"), "without a name", "a gap");
            ExpectCldrFailure(() => CldrTables.ExpandDayPeriods([("a", "00:30", "24:00")], "test"), "whole hour", "a half hour");

            Verify.That(CldrTables.CheckDigits("latn", "0123456789") == 1, "latn digits are one byte");
            Verify.That(CldrTables.CheckDigits("arab", "٠١٢٣٤٥٦٧٨٩") == 2, "arab digits are two bytes");
            ExpectCldrFailure(() => CldrTables.CheckDigits("bad", "0123456780"), "consecutive", "non-consecutive digits");
            ExpectCldrFailure(() => CldrTables.CheckDigits("bad", "012345678"), "consecutive", "nine digits");

            string library = Path.Combine(ThirdPartyManifest.CoreThirdPartyRoot, CldrTables.LibraryName);
            string upstream = Path.Combine(library, "cldr-49.0.0");
            void CopyLibrary(TemporaryDirectory temporary)
            {
                foreach (string file in Directory.EnumerateFiles(Path.Combine(options.Root, library), "*", SearchOption.AllDirectories))
                {
                    string copied = Path.GetRelativePath(options.Root, file).Replace('\\', '/');
                    Directory.CreateDirectory(Path.GetDirectoryName(temporary.FilePath(copied))!);
                    File.Copy(file, temporary.FilePath(copied));
                }
            }

            void ExpectSingleFailure(TemporaryDirectory temporary, string expected, string what)
            {
                IReadOnlyList<CheckFailure> failures = CldrTables.Check(temporary.Root);
                Verify.That(failures.Count == 1 && failures[0].Message.Contains(expected, StringComparison.Ordinal),
                    $"{what} must fail with '{expected}' but gave: {string.Join(" | ", failures.Select(failure => failure.Message))}");
            }

            // 라이브러리는 100MB가 넘어 복사본 하나를 함께 쓴다. 고친 두 파일은 확인한 뒤 되돌린다.
            using TemporaryDirectory shared = new();
            CopyLibrary(shared);
            void Mutated(string relative, string from, string to, string expected)
            {
                string manifest = shared.FilePath(Path.Combine(library, "ThirdParty.json"));
                string target = shared.FilePath(Path.Combine(upstream, relative));
                byte[] targetBytes = File.ReadAllBytes(target);
                byte[] manifestBytes = File.ReadAllBytes(manifest);
                string oldHash = Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(targetBytes));
                string content = File.ReadAllText(target);
                Verify.That(content.Contains(from, StringComparison.Ordinal), $"{relative} has no '{from}' to change");
                File.WriteAllText(target, content.Replace(from, to, StringComparison.Ordinal));
                string newHash = Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(target)));
                File.WriteAllText(manifest, File.ReadAllText(manifest).Replace(oldHash, newHash, StringComparison.Ordinal));
                ExpectSingleFailure(shared, expected, $"changed {relative}");
                File.WriteAllBytes(target, targetBytes);
                File.WriteAllBytes(manifest, manifestBytes);
            }

            Mutated("cldr-core/supplemental/plurals.json", "\"i = 1 and v = 0 @integer 1\"", "\"i = 2 and v = 0 @integer 1\"",
                "evaluates to");
            Mutated("cldr-numbers-full/main/sr-Cyrl/numbers.json", "\"minimumGroupingDigits\": \"1\"", "\"minimumGroupingDigits\": \"2\"",
                "share the key sr-Cyrl");
            Mutated("cldr-numbers-full/main/de/numbers.json", "\"standard\": \"#,##0.###\"", "\"standard\": \"#,##0.##\"",
                "number pattern");
            Mutated("cldr-numbers-full/main/de/numbers.json", "\"standard\": \"#,##0\u00A0%\"", "\"standard\": \"#,##0\"", "percent pattern");
            Mutated("cldr-dates-full/main/de/ca-gregorian.json", "\"dd.MM.yy\"", "\"dd.LL.yy\"", "uses field LL");
            Mutated("cldr-dates-full/main/de/ca-gregorian.json", "\"yMMMd\": \"d. MMM y\"", "\"yMMMd\": \"d. MMM\"",
                "does not show the fields of yMMMd once each");
            Mutated("cldr-dates-full/main/gd/ca-gregorian.json", "\"yMMM\": \"LLL Y\"", "\"yMMM\": \"LLL y\"", "review its entry in SkeletonFixes");
            Mutated("cldr-dates-full/main/de/timeZoneNames.json", "\"hourFormat\": \"+HH:mm;-HH:mm\"", "\"hourFormat\": \"+HH:mm\"",
                "is not supported");

            // 태그 별칭(LZ15): C++는 한 번씩만 바꾸므로 대체가 다시 별칭이면 안 된다.
            const string aliasFile = "cldr-core/supplemental/aliases.json";
            Mutated(aliasFile, "\"_replacement\": \"hak\"", "\"_replacement\": \"iw\"", "the alias result iw is an alias itself");
            Mutated(aliasFile, "\"_replacement\": \"hak\"", "\"_replacement\": \"und\"", "mixes und and a language");
            Mutated(aliasFile, "\"_replacement\": \"und-alalc97\"", "\"_replacement\": \"und-heploc\"", "can trigger a rule again");
            Mutated(aliasFile, "\"_replacement\": \"und-AX\"", "\"_replacement\": \"und-US\"", "can trigger a rule again");
            Mutated(aliasFile, "\"_replacement\": \"RS ME\"", "\"_replacement\": \"RS YU\"", "the alias result YU is an alias itself");
            Mutated(aliasFile, "\"_replacement\": \"Zinh\"", "\"_replacement\": \"Qaai\"", "the alias result qaai is an alias itself");
            Mutated(aliasFile, "\"_replacement\": \"Zinh\"", "\"_replacement\": \"Zin\"", "is not a pair of scripts");
            Mutated(aliasFile, "\"_replacement\": \"alalc97\"", "\"_replacement\": \"hakka\"", "the alias result hakka is an alias itself");
            Mutated(aliasFile, "\"_replacement\": \"alalc97\"", "\"_replacement\": \"abc\"", "is not a pair of variants");

            Mutated("cldr-core/availableLocales.json", "\"pt-PT\",", "\"pt-PT\", \"pt-XX\",", "missing: cldr-numbers-full/main/pt-XX/currencies.json, cldr-numbers-full/main/pt-XX/numbers.json");
            // 언어 이름 테이블(LZ5e5b1, Docs/Design/Localization 8.4절): 패턴·구분자 자리표시 계약, 빈 이름.
            Mutated("cldr-localenames-full/main/en/localeDisplayNames.json", "\"localePattern\": \"{0} ({1})\"",
                "\"localePattern\": \"{0}\"", "locale pattern that is not one {0} before one {1}");
            Mutated("cldr-localenames-full/main/en/localeDisplayNames.json", "\"localePattern\": \"{0} ({1})\"",
                "\"localePattern\": \"{1} ({0})\"", "locale pattern that is not one {0} before one {1}");
            Mutated("cldr-localenames-full/main/en/localeDisplayNames.json", "\"localeSeparator\": \"{0}, {1}\"",
                "\"localeSeparator\": \"[{0}, {1}]\"", "locale separator that is not {0}…{1}");
            Mutated("cldr-localenames-full/main/en/languages.json", "\"ko\": \"Korean\"", "\"ko\": \"\"", "empty languages name for ko");

            // 이름 로캘의 파일이 manifest에서 빠지면(af 폴더와 그 줄을 지운 복사본) 빠진 로캘을 적는다.
            const string afPrefix = "cldr-localenames-full/main/af/";
            using (TemporaryDirectory temporary = new())
            {
                CopyLibrary(temporary);
                string manifest = temporary.FilePath(Path.Combine(library, "ThirdParty.json"));
                string[] kept = File.ReadAllLines(manifest).Where(line => !line.Contains(afPrefix, StringComparison.Ordinal)).ToArray();
                File.WriteAllLines(manifest, kept);
                Directory.Delete(temporary.FilePath(Path.Combine(upstream, afPrefix)), recursive: true);
                ExpectSingleFailure(temporary, "missing: af;", "a name locale missing from the manifest");
            }

            // 로캘 폴더에 이름 파일이 아닌 파일이 있으면 거부한다(manifest 해시는 맞춘다).
            using (TemporaryDirectory temporary = new())
            {
                CopyLibrary(temporary);
                string manifest = temporary.FilePath(Path.Combine(library, "ThirdParty.json"));
                string extra = afPrefix + "extra.json";
                File.WriteAllText(temporary.FilePath(Path.Combine(upstream, extra)), "{}");
                string hash = Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(
                    temporary.FilePath(Path.Combine(upstream, extra)))));
                string languages = $"\"{afPrefix}languages.json\":";
                File.WriteAllText(manifest, File.ReadAllText(manifest).Replace(languages, $"\"{extra}\": \"{hash}\",\n    {languages}",
                    StringComparison.Ordinal));
                ExpectSingleFailure(temporary, "unexpected locale name file " + extra, "an unexpected locale name file");
            }
        });

        suite.Add("Policy.LocalizationUiStringSites", () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write(LocalizationProbeHeader, string.Join('\n',
                "#pragma once",
                "#include <Core/String.h>",
                "namespace rocks::ui {",
                "void SetTitle(StringView title) noexcept;",
                "[[nodiscard]] ROCKS_UIFRAMEWORK_API const String& Caption();",
                "void Unnamed(int count, StringView);",
                "struct Args {",
                "    const char* heading = nullptr;",
                "    String label;",
                "    StringView first, second;",
                "    static constexpr StringView StyleName = {};",
                "    Span<const StringView> options;",
                "    Delegate<void(StringView)> onPicked;",
                "};",
                "class ROCKS_UIFRAMEWORK_API Panel final : public Element {",
                "    ROCKS_UI_ELEMENT(Panel, Element)",
                "public:",
                "    explicit Panel(Allocator& allocator) noexcept : label_{allocator}, count_(0) {",
                "        StringView local = Make();",
                "    }",
                "    StringView Name() const noexcept { return label_; }",
                "    template <typename T>",
                "    void Templated(const T& value, String& out) const;",
                "protected:",
                "    virtual void OnText(StringView text) noexcept;",
                "private:",
                "    void Hidden(StringView secret);",
                "    String label_;",
                "    struct Row {",
                "        String rowName;",
                "    };",
                "    int count_;",
                "};",
                "inline void Panel::Templated2(StringView outside) {",
                "}",
                "} // namespace rocks::ui",
                "// void Commented(StringView text);",
                ""));
            // 공개 헤더가 아닌 곳·UI 밖 모듈·generated 헤더는 보지 않는다.
            temporary.Write("Engine/Source/Runtime/UiFramework/Private/Hidden.h", "void Private(StringView text);\n");
            temporary.Write("Engine/Source/Runtime/World/Public/World/Other.h", "void Other(StringView text);\n");
            temporary.Write("Engine/Source/Runtime/UiFramework/Public/UiFramework/Probe.generated.h", "void Gen(StringView text);\n");

            var failures = PolicyChecks.LocalizationPolicy(temporary.Root).Failures;
            string[] expected =
            [
                "SetTitle 'title'@4", "Caption 'return'@5", "Unnamed '#2'@6", "Args 'heading'@8", "Args 'label'@9",
                "Args 'first'@10", "Args 'second'@10", "Panel::Name 'return'@21", "Panel::Templated 'out'@23",
                "Panel::OnText 'text'@25",
            ];
            string[] actual = [.. failures.Select(failure =>
            {
                // 메시지는 "<규칙 문장>; use Loc...; <심볼> '<이름>' is <형식>. ..."이다.
                string symbol = failure.Message.Split("; ")[2];
                string site = symbol[..symbol.IndexOf(" is ", StringComparison.Ordinal)];
                return $"{site}@{failure.Line}";
            })];
            Verify.That(failures.All(failure => failure.Rule == PolicyChecks.LocalizationUiStringRule && failure.Path == LocalizationProbeHeader) &&
                actual.SequenceEqual(expected),
                $"LP1 sites differ\nexpected: {string.Join(", ", expected)}\nactual: {string.Join(", ", actual)}\n{string.Join('\n', failures)}");
        });

        suite.Add("Policy.LocalizationUiStringEdgeCases", () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write(LocalizationProbeHeader, string.Join('\n',
                "#pragma once",
                "template <typename T>",
                "    requires(!IsFunctionV<T>) && Concept<T>",
                "Delegate<T()> Bind(const T& owner) noexcept {",
                "    return {};",
                "}",
                "void AfterRequires(StringView a);",
                "struct Probe : Element {",
                "    ROCKS_UI_ELEMENT(Probe, Element)",
                "    StringView privateAfterMacro;",
                "public:",
                "    void Swap(Probe& other) noexcept(noexcept(Fn(other))) {",
                "    }",
                "    void AfterNoexcept(StringView b);",
                "    LinearColor values_[static_cast<usize>(Slot::Count)]{};",
                "    alignas(16) uint8 bytes_[16] = {};",
                "    constexpr float (&operator[](usize row) noexcept)[4] {",
                "        return m[row];",
                "    }",
                "    void AfterArrays(StringView c);",
                "};",
                "class ROCKS_DEPRECATED(\"old\") Old {",
                "public:",
                "    void InOld(StringView d);",
                "};",
                "template <>",
                "struct Keys<float> {",
                "    void InSpecialization(StringView e);",
                "};",
                "struct Outer::Inner {",
                "    void InQualified(StringView f);",
                "};",
                "class __declspec(uuid(\"6f0a3a52-5b0e-4c1e-9d0b-6a7d1c4a9e35\")) ComRange final : public IRange {",
                "public:",
                "    void InDeclspec(StringView g);",
                "};",
                ""));
            var failures = PolicyChecks.LocalizationPolicy(temporary.Root).Failures;
            string actual = string.Join(", ", failures.Select(failure => $"{failure.Line}:{failure.Message.Split("; ")[2].Split(" is ")[0]}"));
            const string expected = "7:AfterRequires 'a', 14:Probe::AfterNoexcept 'b', 20:Probe::AfterArrays 'c', 24:Old::InOld 'd', " +
                                    "28:Keys::InSpecialization 'e', 31:Outer::Inner::InQualified 'f', 35:ComRange::InDeclspec 'g'";
            Verify.That(actual == expected, $"LP1 edge cases differ\nexpected: {expected}\nactual: {actual}");

            // 해석하지 못한 머리는 뒤 선언을 조용히 빼지 않고 실패로 보고한다.
            temporary.Write(LocalizationProbeHeader, "struct A {\n    void F() q1 q2 {\n    }\n    void G(StringView g);\n};\n");
            var unparsed = PolicyChecks.LocalizationPolicy(temporary.Root).Failures;
            Verify.That(unparsed.Count == 2 && unparsed.Any(failure => failure.Line == 2 && failure.Message.Contains("cannot parse", StringComparison.Ordinal)) &&
                unparsed.Any(failure => failure.Line == 4 && failure.Message.Contains("A::G 'g'", StringComparison.Ordinal)),
                $"unparsed declaration was skipped silently\n{string.Join('\n', unparsed)}");
        });

        suite.Add("Policy.LocalizationUiStringEditorModules", () =>
        {
            using TemporaryDirectory temporary = new();
            // UI 모듈에 공개 의존하는 Editor 모듈(그리고 그 모듈에 공개 의존하는 모듈)만 LP1 대상이다.
            temporary.Write("Engine/Source/Editor/Viewer/Viewer.Build.cs",
                "protected override string[] PublicDependencies => [\"Core\", \"UiFramework\"];\n");
            temporary.Write("Engine/Source/Editor/Viewer/Public/Viewer/Viewer.h", "void Show(StringView title);\n");
            temporary.Write("Engine/Source/Editor/Chained/Chained.Build.cs",
                "protected override string[] PublicDependencies => [\"Viewer\"];\n");
            temporary.Write("Engine/Source/Editor/Chained/Public/Chained/Chained.h", "void Chain(StringView title);\n");
            temporary.Write("Engine/Source/Editor/Backend/Backend.Build.cs",
                "protected override string[] PublicDependencies => [\"Core\"];\n" +
                "protected override string[] PrivateDependencies => [\"UiFramework\"];\n");
            temporary.Write("Engine/Source/Editor/Backend/Public/Backend/Backend.h", "void Load(StringView path);\n");
            var failures = PolicyChecks.LocalizationPolicy(temporary.Root).Failures;
            string paths = string.Join(',', failures.Select(failure => failure.Path));
            Verify.That(paths == "Engine/Source/Editor/Chained/Public/Chained/Chained.h,Engine/Source/Editor/Viewer/Public/Viewer/Viewer.h",
                $"LP1 editor module scope differs\n{string.Join('\n', failures)}");
        });

        suite.Add("Policy.LocalizationAllowList", () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write(LocalizationProbeHeader, "struct Style {\n    void Find(StringView name);\n    void Find(StringView name, int index);\n};\n");
            temporary.Write("Engine/Source/Runtime/World/Public/World/Actor.h",
                "struct Actor {\n    ROCKS_PROPERTY()\n    String path;\n};\n");
            // 한 항목이 overload를 함께 덮고, properties 항목은 LP2 경고를 끈다.
            temporary.Write(PolicyChecks.LocalizationAllowListPath, string.Join('\n',
                "{",
                "  ui: [{symbol: \"Style::Find\", name: \"name\", reason: \"style name\"}],",
                "  properties: [{symbol: \"Actor\", name: \"path\", reason: \"asset path\"}],",
                "}",
                ""));
            LocalizationPolicyResult clean = PolicyChecks.LocalizationPolicy(temporary.Root);
            NoFailures(clean.Failures);
            Verify.That(clean.Warnings.Count == 0, $"allow-listed property still warns\n{string.Join('\n', clean.Warnings)}");

            void ExpectAllowListFailure(string label, string content, int line)
            {
                temporary.Write(PolicyChecks.LocalizationAllowListPath, content);
                var failures = PolicyChecks.LocalizationPolicy(temporary.Root).Failures
                    .Where(failure => failure.Rule == PolicyChecks.LocalizationAllowListRule).ToList();
                Verify.That(failures.Count == 1 && failures[0].Line == line && failures[0].Path == PolicyChecks.LocalizationAllowListPath,
                    $"allow-list defect escaped audit: {label}\n{string.Join('\n', failures)}");
            }

            ExpectAllowListFailure("stale entry", string.Join('\n',
                "{",
                "  ui: [{symbol: \"Style::Find\", name: \"name\", reason: \"style name\"},",
                "       {symbol: \"Style::Gone\", name: \"name\", reason: \"removed API\"}],",
                "  properties: [{symbol: \"Actor\", name: \"path\", reason: \"asset path\"}],",
                "}",
                ""), 3);
            ExpectAllowListFailure("empty reason", string.Join('\n',
                "{",
                "  ui: [{symbol: \"Style::Find\", name: \"name\", reason: \"\"}],",
                "  properties: [{symbol: \"Actor\", name: \"path\", reason: \"asset path\"}],",
                "}",
                ""), 2);
            ExpectAllowListFailure("duplicate entry", string.Join('\n',
                "{",
                "  ui: [{symbol: \"Style::Find\", name: \"name\", reason: \"style name\"},",
                "       {symbol: \"Style::Find\", name: \"name\", reason: \"again\"}],",
                "  properties: [{symbol: \"Actor\", name: \"path\", reason: \"asset path\"}],",
                "}",
                ""), 3);
            ExpectAllowListFailure("missing array", "{\n  ui: [{symbol: \"Style::Find\", name: \"name\", reason: \"style name\"}],\n}\n", 1);
            ExpectAllowListFailure("placeholder reason", string.Join('\n',
                "{",
                "  ui: [{symbol: \"Style::Find\", name: \"name\", reason: \"<why it is not display text>\"}],",
                "  properties: [{symbol: \"Actor\", name: \"path\", reason: \"asset path\"}],",
                "}",
                ""), 2);
            ExpectAllowListFailure("non-string value", string.Join('\n',
                "{",
                "  ui: [{symbol: \"Style::Find\", name: \"name\", reason: \"style name\"},",
                "       {symbol: 1, name: \"x\", reason: \"y\"}],",
                "  properties: [{symbol: \"Actor\", name: \"path\", reason: \"asset path\"}],",
                "}",
                ""), 3);
            ExpectAllowListFailure("non-object entry", string.Join('\n',
                "{",
                "  ui: [{symbol: \"Style::Find\", name: \"name\", reason: \"style name\"},",
                "       \"Style::Other\"],",
                "  properties: [{symbol: \"Actor\", name: \"path\", reason: \"asset path\"}],",
                "}",
                ""), 3);
            ExpectAllowListFailure("unknown key", string.Join('\n',
                "{",
                "  ui: [{symbol: \"Style::Find\", name: \"name\", reason: \"style name\"}],",
                "  properties: [{symbol: \"Actor\", name: \"path\", reason: \"asset path\"}],",
                "  extra: [],",
                "}",
                ""), 1);
            ExpectAllowListFailure("syntax error", "{\n  ui: [\n    {symbol: \"Style::Find\" name: \"name\"}],\n}\n", 3);
            // 배열 순서가 바뀌고 작은따옴표를 써도 stale 항목의 줄을 찾는다.
            ExpectAllowListFailure("stale entry after reordered arrays", string.Join('\n',
                "{",
                "  properties: [{symbol: 'Actor', name: 'path', reason: 'asset path'}],",
                "  ui: [{symbol: 'Style::Find', name: 'name', reason: 'style name'},",
                "       {symbol: 'Style::Gone', name: 'name', reason: 'removed API'}],",
                "}",
                ""), 4);
        });

        suite.Add("Policy.LocalizationPropertyWarnings", () =>
        {
            using TemporaryDirectory temporary = new();
            string reflected = "struct Item {\n    ROCKS_PROPERTY(Category = \"General\")\n    String displayName;\n" +
                               "    ROCKS_PROPERTY()\n    StringView key;\n    String plain;\n" +
                               "private:\n    ROCKS_PROPERTY()\n    String hidden;\n};\n";
            temporary.Write("Engine/Source/Runtime/World/Public/World/Item.h", reflected);
            temporary.Write("Templates/Game/Source/Game/Public/Game/Item.h", reflected);
            // 시험 소스·시험 전용 모듈·Core 층·Developer는 LP2 대상이 아니다.
            temporary.Write("Engine/Source/Runtime/World/Tests/Item.h", reflected);
            temporary.Write("Engine/Source/Runtime/WorldTestFixtures/Public/Item.h", reflected);
            temporary.Write("Engine/Source/Runtime/WorldTestFixtures/WorldTestFixtures.Build.cs", TestOnlyRules);
            temporary.Write("Core/Source/Runtime/Core/Public/Core/Item.h", reflected);
            temporary.Write("Engine/Source/Developer/Tools/Public/Tools/Item.h", reflected);
            LocalizationPolicyResult result = PolicyChecks.LocalizationPolicy(temporary.Root);
            NoFailures(result.Failures);
            string actual = string.Join(',', result.Warnings.Select(warning => $"{warning.Path}:{warning.Line}:{warning.Rule}"));
            const string expected =
                "Engine/Source/Runtime/World/Public/World/Item.h:3:localization-property-string," +
                "Engine/Source/Runtime/World/Public/World/Item.h:9:localization-property-string," +
                "Templates/Game/Source/Game/Public/Game/Item.h:3:localization-property-string," +
                "Templates/Game/Source/Game/Public/Game/Item.h:9:localization-property-string";
            Verify.That(actual == expected, $"LP2 warnings differ\nexpected: {expected}\nactual: {actual}");
        });

        // UI 헤더의 public 필드는 LP1(ui 항목)만 본다. LP1과 LP2는 같은 헤더를 다른 폴더에서 찾으므로 경로 구분자가 섞이는
        // Windows에서도 같은 파일로 알아야 한다.
        suite.Add("Policy.LocalizationPropertyInUiHeader", () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write(LocalizationProbeHeader,
                "struct Item {\n    ROCKS_PROPERTY()\n    String name;\n\nprivate:\n    ROCKS_PROPERTY()\n    String hidden;\n};\n");
            string Allow(string publicProperty) => string.Join('\n',
                "{",
                "  ui: [{symbol: \"Item\", name: \"name\", reason: \"identifier\"}],",
                "  properties: [",
                "    {symbol: \"Item\", name: \"hidden\", reason: \"identifier\"},",
                publicProperty,
                "  ],",
                "}",
                "");
            temporary.Write(PolicyChecks.LocalizationAllowListPath, Allow(""));
            LocalizationPolicyResult clean = PolicyChecks.LocalizationPolicy(temporary.Root);
            NoFailures(clean.Failures);
            Verify.That(clean.Warnings.Count == 0, $"a public field of a UI header is checked twice\n{string.Join('\n', clean.Warnings)}");

            temporary.Write(PolicyChecks.LocalizationAllowListPath,
                Allow("    {symbol: \"Item\", name: \"name\", reason: \"identifier\"},"));
            IReadOnlyList<CheckFailure> failures = PolicyChecks.LocalizationPolicy(temporary.Root).Failures;
            Verify.That(failures.Count == 1 && failures[0].Rule == PolicyChecks.LocalizationAllowListRule && failures[0].Line == 5,
                $"a duplicate properties entry of a UI header field must be reported\n{string.Join('\n', failures)}");
        });

        suite.Add("Policy.LocalizationFixedFromValue", () =>
        {
            using TemporaryDirectory temporary = new();
            const string good = "Text a = Text::FromValue(name);\n" +
                                "Text b = Text::FromValue(StringView());\n" +
                                "const StringView runtime = Make();\nText c = Text::FromValue(runtime);\n" +
                                "Text d = Text::FromValue(builder.View());\n" +
                                "// Text e = Text::FromValue(\"comment\");\n" +
                                "void Show(const char* const label = \"Default\") {\n    Text f = Text::FromValue(label);\n}\n";
            temporary.Write("Engine/Source/Runtime/World/Private/Good.cpp", good);
            // 시험 소스·시험 전용 모듈·벤치 프로그램은 리터럴을 실행 중 값 대역으로 쓸 수 있다.
            const string literal = "Text t = Text::FromValue(\"Player One\");\n";
            temporary.Write("Engine/Source/Runtime/World/Tests/WorldTests.cpp", literal);
            temporary.Write("Engine/Source/Developer/WorldTestFixtures/Private/Fixture.cpp", literal);
            temporary.Write("Engine/Source/Developer/WorldTestFixtures/WorldTestFixtures.Build.cs", TestOnlyRules);
            temporary.Write("Programs/TextBench/Private/Main.cpp", literal);
            temporary.Write("Programs/FoundationTests/Private/Main.cpp", literal);
            temporary.Write("Programs/LaunchTests/Private/Main.cpp", literal);
            temporary.Write("Templates/Game/Source/Game/Tests/GameTests.cpp", literal);
            NoFailures(PolicyChecks.LocalizationPolicy(temporary.Root).Failures);

            void ExpectOne(string label, string content, int line)
            {
                const string file = "Engine/Source/Editor/Shell/Private/Bad.cpp";
                temporary.Write(file, content);
                var failures = PolicyChecks.LocalizationPolicy(temporary.Root).Failures;
                Verify.That(failures.Count == 1 && failures[0].Rule == PolicyChecks.LocalizationFixedFromValueRule &&
                    failures[0].Line == line && failures[0].Path == file,
                    $"fixed FromValue escaped audit: {label}\n{string.Join('\n', failures)}");
                File.Delete(temporary.FilePath(file));
            }

            ExpectOne("literal", "void F() {\n    Show(Text::FromValue(\"Save\"));\n}\n", 2);
            ExpectOne("u8 literal", "Text t = Text::FromValue(u8\"Save\");\n", 1);
            ExpectOne("raw literal", "Text t = Text::FromValue(R\"(Save)\");\n", 1);
            ExpectOne("string view of literal", "Text t = Text::FromValue(StringView(\"Save\"));\n", 1);
            ExpectOne("constexpr constant", "constexpr StringView SaveLabel = \"Save\";\n\nText t = Text::FromValue(SaveLabel);\n", 3);
            ExpectOne("const char pointer constant", "static const char* const Hint = \"Search\";\nText t = Text::FromValue(Hint);\n", 2);
            ExpectOne("char array constant", "constexpr char Hint[] = \"Search\";\nText t = Text::FromValue( Hint );\n", 2);
            ExpectOne("string view braces", "Text t = Text::FromValue(StringView{\"Save\"});\n", 1);
            ExpectOne("brace-initialized constant", "constexpr StringView Hint{\"Search\"};\nText t = Text::FromValue(Hint);\n", 2);
            ExpectOne("spread call", "Text t = Text::FromValue(\n    \"Save\");\n", 1);
        });
    }

    // CLDR 생성기가 FormatException으로 거부하고 메시지에 expected가 드는지 본다.
    private static void ExpectCldrFailure(Action action, string expected, string what)
    {
        try
        {
            action();
        }
        catch (FormatException error)
        {
            Verify.That(error.Message.Contains(expected, StringComparison.Ordinal),
                $"{what} failed with '{error.Message}', expected '{expected}'");
            return;
        }

        throw new InvalidOperationException($"{what} was accepted by the CLDR generator");
    }
}
