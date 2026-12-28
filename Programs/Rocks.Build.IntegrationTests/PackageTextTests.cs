using System.Text.RegularExpressions;
using System.Xml.Linq;
using Rocks.Build.Cli;
using Rocks.Tooling.Common;
using static Rocks.Build.PackageText;

namespace Rocks.Build.IntegrationTests;

// 묶음 문구(앱 이름·권한 창 이유 — Docs/Design/Localization 6.6절)의 시험이다. 확정했고 지금 원문을 번역한 것만 플랫폼 파일에 들어가고, 번역이
// 하나라도 있으면 원문 언어 판도 들어간다. aapt2가 있으면 만든 자원을 실제로 묶는다.
internal static partial class PackageTextTests
{
    private const string Quoted = "Rock''s \"Best\" \\ <Game> & @Co";
    private const string QuotedValue = "Rock's \"Best\" \\ <Game> & @Co";

    // repository는 저장소 루트다.
    public static async Task RunAsync(string repository)
    {
        RepositoryTexts(repository);
        Require(PackageTextTranslations.AcceptanceHash("abc") == "6437b3ac", "the acceptance hash differs from C++ TextAcceptanceHash");
        string work = Directory.CreateTempSubdirectory("rocks-package-text-").FullName;
        try
        {
            string localization = Path.Combine(work, "Localization");
            PackageText name = Loc("Game.AppName", Quoted, note: "Name.", maxChars: 40);
            PackageText usage = Loc("Game.Microphone", "Voice chat & <loopback>");
            NoTranslations(work, name, usage);
            WriteTranslations(localization);
            Translations(localization, name);
            Android(Path.Combine(work, "res"), localization, name);
            Ios(Path.Combine(work, "Game.app"), localization, name, usage);
            BadFiles(work, name);
            string tools = await CompileAsync(work, localization, name) ? "compiled with aapt2" : "aapt2 skipped (no Android SDK)";
            Console.WriteLine("PASS package texts: translations, Android strings and iOS InfoPlist.strings, " + tools);
        }
        finally
        {
            Directory.Delete(work, recursive: true);
        }
    }

    // 저장소의 빌드 규칙이 선언한 문구를 실제 번역 파일로 읽는다(임시 파일만 읽으면 text-sync가 파일 형식을 넓혔을 때 패키저만 거부하는 것을
    // 놓친다 — LZ19c).
    private static void RepositoryTexts(string repository)
    {
        string localization = Path.Combine(repository, "Engine", "Content", "Localization");
        Require(Directory.Exists(localization), $"{localization} does not exist (run from the repository root)");
        var keys = new List<string>();
        foreach (string rules in Directory.EnumerateFiles(Path.Combine(repository, "Programs"), "*.Build.cs", SearchOption.AllDirectories))
        {
            foreach (Match declared in DeclaredText().Matches(File.ReadAllText(rules)))
            {
                string source = declared.Groups["source"].Value;
                Require(!source.Contains('\\', StringComparison.Ordinal), $"{rules}: this test reads package texts without escapes");
                PackageTextTranslations.Read(localization, new PackageText(declared.Groups["key"].Value, source));
                keys.Add(declared.Groups["key"].Value);
            }
        }

        foreach (string expected in new[] { "Sandbox.AppName", "Sandbox.MicrophoneUsage", "UiDemo.AppName" })
        {
            Require(keys.Contains(expected), $"the build rules no longer declare '{expected}', or this test cannot find it");
        }
    }

    // 빌드 규칙의 Loc("키", "원문") 선언이다.
    [GeneratedRegex("\\bLoc\\(\\s*\"(?<key>[^\"]+)\",\\s*\"(?<source>(?:[^\"\\\\]|\\\\.)*)\"", RegexOptions.CultureInvariant)]
    private static partial Regex DeclaredText();

    // 번역이 없으면 Android는 기본 자원만, iOS는 아무 파일도 쓰지 않는다. 앱 이름이 없는 묶음은 전처럼 모듈 이름이다.
    private static void NoTranslations(string work, PackageText name, PackageText usage)
    {
        string missing = Path.Combine(work, "missing");
        string resources = Path.Combine(work, "plain-res");
        PackageTextFiles.WriteAndroid(resources, missing, name);
        Require(Directory.GetDirectories(resources).Select(Path.GetFileName).SequenceEqual(["values"]), "an untranslated name wrote language resources");
        string bundle = Directory.CreateDirectory(Path.Combine(work, "Plain.app")).FullName;
        PackageTextFiles.WriteIos(bundle, missing, [("CFBundleDisplayName", name)]);
        Require(Directory.GetFileSystemEntries(bundle).Length == 0, "an untranslated bundle has language folders");

        Require(AndroidPackager.Manifest(new AndroidPackage("com.rocks.fixture"), "Game", 26, 34).Contains("android:label=\"Game\"", StringComparison.Ordinal),
            "a package without a display name must show the module name");
        Require(AndroidPackager.Manifest(new AndroidPackage("com.rocks.fixture", DisplayName: name), "Game", 26, 34)
            .Contains("android:label=\"@string/app_name\"", StringComparison.Ordinal), "a display name must be a string resource");
        XDocument plist = XDocument.Parse(IosPackager.InfoPlist(new IosPackage("com.rocks.fixture", MicrophoneUsageDescription: usage, DisplayName: name),
            "Game", simulator: true, new EngineVersion(1, 2, 3)));
        Require(PlistValue(plist, "CFBundleDisplayName") == QuotedValue && PlistValue(plist, "CFBundleName") == "Game" &&
            PlistValue(plist, "NSMicrophoneUsageDescription") == usage.Source, "Info.plist lacks the source texts");
    }

    private static string PlistValue(XDocument plist, string key) =>
        plist.Descendants("key").Single(element => element.Value == key).ElementsAfterSelf().First().Value;

    private static void WriteTranslations(string localization)
    {
        Write(localization, "en", "Game", Source("Game.AppName", Quoted), Source("Game.Microphone", "Voice chat & <loopback>"));
        Write(localization, "ko", "Game", Entry("Game.AppName", "락스''s \"최고\"", Quoted), Entry("Game.Microphone", "음성 채팅\\n둘째 줄", "Voice chat & <loopback>"));
        Write(localization, "zh-Hant", "Other", Entry("Game.AppName", "岩石", Quoted));
        Write(localization, "he", "Game", Entry("Game.AppName", "סלע", Quoted));
        Write(localization, "no", "Game", Entry("Game.AppName", "100 % Stein 50 % rabatt", Quoted));
        Write(localization, "nn", "Game", Entry("Game.AppName", "Steinen", Quoted));
        // 쓰지 않는 것: 낡은 번역, 확정 전 번역, 새 문구, 도구 파일.
        Write(localization, "fr", "Game", Entry("Game.AppName", "Vieux", "Old name"));
        Write(localization, "de", "Game", Entry("Game.AppName", "Unbestätigt", Quoted, accepted: false));
        Write(localization, "ja", "Game", "\"Game.AppName\": { state: \"new\" }");
        Write(localization, "es", "Retired", Entry("Game.AppName", "Retirado", Quoted));
    }

    private static void Translations(string localization, PackageText name)
    {
        SortedDictionary<string, string> read = PackageTextTranslations.Read(localization, name);
        Require(read.Keys.SequenceEqual(["he", "ko", "nn", "no", "zh-Hant"]) && read["ko"] == "락스's \"최고\"" && read["zh-Hant"] == "岩石",
            "unexpected translations: " + string.Join(", ", read.Select(pair => pair.Key + "=" + pair.Value)));
    }

    private static void Android(string resources, string localization, PackageText name)
    {
        PackageTextFiles.WriteAndroid(resources, localization, name);
        string?[] folders = [.. Directory.GetDirectories(resources).Select(Path.GetFileName).Order(StringComparer.Ordinal)];
        Require(folders.SequenceEqual(["values", "values-b+en", "values-b+he", "values-b+iw", "values-b+ko", "values-b+nb", "values-b+nn",
            "values-b+no", "values-b+zh+Hant"]),
            "unexpected resource folders: " + string.Join(' ', folders));
        string source = XDocument.Load(Path.Combine(resources, "values", "strings.xml")).Root!.Element("string")!.Value;
        Require(source == "\"Rock\\'s \\\"Best\\\" \\\\ <Game> & @Co\"", "unexpected Android string: " + source);
        Require(File.ReadAllText(Path.Combine(resources, "values-b+iw", "strings.xml")) == File.ReadAllText(Path.Combine(resources, "values-b+he", "strings.xml")),
            "the legacy language code has another text");
        Require(File.ReadAllText(Path.Combine(resources, "values-b+nb", "strings.xml")) == File.ReadAllText(Path.Combine(resources, "values-b+no", "strings.xml")) &&
            File.ReadAllText(Path.Combine(resources, "values-b+nn", "strings.xml")).Contains("Steinen", StringComparison.Ordinal),
            "Norwegian devices must see the 'no' translation unless they have their own");
    }

    private static void Ios(string bundle, string localization, PackageText name, PackageText usage)
    {
        Directory.CreateDirectory(bundle);
        PackageTextFiles.WriteIos(bundle, localization, IosPackager.LocalizedTexts(
            new IosPackage("com.rocks.fixture", MicrophoneUsageDescription: usage, DisplayName: name)));
        string?[] folders = [.. Directory.GetDirectories(bundle).Select(Path.GetFileName).Order(StringComparer.Ordinal)];
        Require(folders.SequenceEqual(["en.lproj", "he.lproj", "ko.lproj", "nb.lproj", "nn.lproj", "no.lproj", "zh-Hant.lproj"]), "unexpected lproj folders: " + string.Join(' ', folders));
        string korean = File.ReadAllText(Path.Combine(bundle, "ko.lproj", "InfoPlist.strings"));
        Require(korean == "CFBundleDisplayName = \"락스's \\\"최고\\\"\";\nNSMicrophoneUsageDescription = \"음성 채팅\\n둘째 줄\";\n",
            "unexpected InfoPlist.strings: " + korean);
        string english = File.ReadAllText(Path.Combine(bundle, "en.lproj", "InfoPlist.strings"));
        Require(english == "CFBundleDisplayName = \"Rock's \\\"Best\\\" \\\\ <Game> & @Co\";\nNSMicrophoneUsageDescription = \"Voice chat & <loopback>\";\n",
            "unexpected source InfoPlist.strings: " + english);
    }

    // 깨진 파일과 catalog가 버리는 항목은 묶기를 멈춘다. 원문 언어 파일에 없는 문구도 멈춘다.
    private static void BadFiles(string work, PackageText name)
    {
        int count = 0;
        string Fresh()
        {
            string localization = Path.Combine(work, $"bad{count++}");
            Write(localization, "en", "Game", Source("Game.AppName", Quoted));
            return localization;
        }

        string broken = Fresh();
        Directory.CreateDirectory(Path.Combine(broken, "ko"));
        foreach (string contents in new[] { "{ texts: ", "{ format: 1 }", "{ format: 2, culture: \"ko\", domain: \"Game\", texts: {} }",
            "{ format: 1, culture: \"ja\", domain: \"Game\", texts: {} }",
            "{ format: 1, culture: \"ko\", domain: \"Game\", texts: {}, txts: {} }", "{ format: 1, culture: \"ko\", domain: \"Other\", texts: {} }" })
        {
            File.WriteAllText(Path.Combine(broken, "ko", "Game.json5"), contents);
            ExpectFailure(broken, name, "Game.json5");
        }

        // 쓰임은 원문 언어 파일만 갖고 값은 하나다. 도구 문구 파일의 문구도 묶음에 쓴다.
        void Use(string culture, string use, string? expected)
        {
            string localization = Fresh();
            string entry = culture == "en" ? Source("Game.AppName", Quoted) : Entry("Game.AppName", "새", Quoted);
            Directory.CreateDirectory(Path.Combine(localization, culture));
            File.WriteAllText(Path.Combine(localization, culture, "Game.json5"),
                $"{{ format: 1, culture: \"{culture}\", domain: \"Game\", use: {use}, texts: {{ {entry} }} }}");
            if (expected is not null)
            {
                ExpectFailure(localization, name, expected);
                return;
            }

            Write(localization, "ko", "Game", Entry("Game.AppName", "새", Quoted));
            Require(PackageTextTranslations.Read(localization, name).GetValueOrDefault("ko") == "새", "a package text of a tool module must keep its translation");
        }

        Use("en", "\"tools\"", null);
        Use("en", "\"game\"", "'use' must be 'tools'");
        Use("en", "1", "Game.json5");
        Use("ko", "\"tools\"", "unknown file field 'use'");

        // 두 파일의 같은 키는 한쪽만 쓸 수 있는 번역이어도 오류다.
        string twice = Fresh();
        Write(twice, "ko", "A", Entry("Game.AppName", "하나", Quoted));
        Write(twice, "ko", "B", "\"Game.AppName\": { state: \"new\" }");
        ExpectFailure(twice, name, "in two files");

        void Bad(string entry, string expected)
        {
            string localization = Fresh();
            Write(localization, "ko", "Game", entry);
            ExpectFailure(localization, name, expected);
        }

        Bad(Entry("Game.AppName", "{Name}", Quoted), "package text");
        Bad(Entry("Game.AppName", new string('가', 41), Quoted), "41 characters, over the limit of 40");
        Bad("\"Game.AppName\": { state: \"new\", text: \"새\" }", "state: new");
        Bad(Entry("Game.AppName", "새", Quoted).Replace("translated\"", "done\"", StringComparison.Ordinal), "unknown state 'done'");
        Bad("\"Game.AppName\": { text: \"새\" }", "without 'translatedFrom'");
        Bad("\"Game.AppName\": { txt: \"새\" }", "unknown field 'txt'");

        foreach (string culture in new[] { "ko_KR", "KO", "ko-kr", "iw", "tl", "sh-Latn", "en-XA", "pseudo" })
        {
            string localization = Fresh();
            Directory.CreateDirectory(Path.Combine(localization, culture));
            ExpectFailure(localization, name, "not a normalized language tag");
        }

        // text-sync가 모으지 않은 문구와 그 뒤에 고친 원문.
        ExpectFailure(Fresh(), new PackageText("Game.Unknown", "My Game"), "text-sync");
        ExpectFailure(Fresh(), name with { Source = "Renamed" }, "text-sync");
    }

    private static void ExpectFailure(string localization, PackageText text, string expected)
    {
        try
        {
            PackageTextTranslations.Read(localization, text);
        }
        catch (InvalidDataException error) when (error.Message.Contains(expected, StringComparison.Ordinal))
        {
            return;
        }

        throw new InvalidOperationException($"reading {localization} must fail with '{expected}'");
    }

    // 실제 aapt2가 자원을 받고, 묶은 표에 언어마다 값이 있는지 본다.
    private static async Task<bool> CompileAsync(string work, string localization, PackageText name)
    {
        AndroidPackager.AndroidTools tools;
        try
        {
            tools = AndroidPackager.FindTools();
        }
        catch (FileNotFoundException)
        {
            return false;
        }

        string output = Directory.CreateDirectory(Path.Combine(work, "android")).FullName;
        string apk = await AndroidPackager.LinkAsync(tools, new AndroidPackage("com.rocks.fixture", DisplayName: name), "Game", output, localization, 26,
            hasCode: false, debuggable: true, CancellationToken.None);
        ProcessResult dump = await ProcessRunner.RunAsync(new ProcessSpec(Path.Combine(tools.BuildTools, OperatingSystem.IsWindows() ? "aapt2.exe" : "aapt2"),
            ["dump", "resources", apk], output, null, Timeout: TimeSpan.FromMinutes(1)), CancellationToken.None);
        Require(dump.ExitCode == 0, "aapt2 dump failed: " + dump.StdErr);
        foreach (string expected in new[] { "() \"" + QuotedValue + "\"", "(en) ", "(he) ", "(iw) ", "(ko) ", "(nb) ", "(no) ", "(b+zh+Hant) " })
        {
            Require(dump.StdOut.Contains(expected, StringComparison.Ordinal), $"the APK resources lack '{expected}':\n{dump.StdOut}");
        }

        return true;
    }

    private static void Write(string localization, string culture, string domain, params string[] entries)
    {
        string folder = Directory.CreateDirectory(Path.Combine(localization, culture)).FullName;
        File.WriteAllText(Path.Combine(folder, domain + ".json5"),
            $"// fixture\n{{ format: 1, culture: \"{culture}\", domain: \"{domain}\", texts: {{\n{string.Join(",\n", entries)}\n}} }}\n");
    }

    // 원문 언어 파일의 항목이다.
    private static string Source(string key, string source) =>
        $"\"{key}\": {{ source: {System.Text.Json.JsonSerializer.Serialize(source)} }}";

    // text와 source는 JSON5 문자열 안의 글자다(`\n`은 줄바꿈).
    private static string Entry(string key, string text, string source, bool accepted = true)
    {
        string value = text.Replace("\\n", "\n", StringComparison.Ordinal);
        string hash = accepted ? PackageTextTranslations.AcceptanceHash(value) : "00000000";
        static string Json(string letters) => System.Text.Json.JsonSerializer.Serialize(letters);
        return $"{Json(key)}: {{ text: {Json(value)}, translatedFrom: {Json(source)}, state: \"translated\", accepted: \"{hash}\" }}";
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
