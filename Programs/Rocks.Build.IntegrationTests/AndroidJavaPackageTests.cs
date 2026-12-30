using System.IO.Compression;
using Rocks.Build.Cli;
using Rocks.Tooling.Common;

namespace Rocks.Build.IntegrationTests;

// 모듈 Java 소스(NativeModuleInput.AndroidJavaDirectory)를 dex로 묶는 단계의 시험이다(Docs/Design/AndroidPlatform.ko.md 7절). Java가 없으면
// 도구를 부르지 않고 manifest의 hasCode가 false다. 있으면 여러 폴더의 소스를 classes.dex 하나로 묶고 앞 실행의 산출물을 지운다. 엔진 모듈의
// 실제 소스도 경고 없이 컴파일되는지 본다. 컴파일은 Android SDK와 JDK가 있을 때만 본다.
internal static class AndroidJavaPackageTests
{
    private const int MinimumApi = 26;

    public static async Task RunAsync(string root)
    {
        string plain = AndroidPackager.Manifest(new AndroidPackage("com.rocks.fixture"), "Game", MinimumApi, 34);
        Require(plain.Contains("android:hasCode=\"false\"", StringComparison.Ordinal), "manifest without Java must set hasCode=\"false\"");
        string withCode = AndroidPackager.Manifest(new AndroidPackage("com.rocks.fixture"), "Game", MinimumApi, 34, hasCode: true);
        Require(withCode.Contains("android:hasCode=\"true\"", StringComparison.Ordinal), "manifest with Java must set hasCode=\"true\"");

        string work = Directory.CreateTempSubdirectory("rocks-android-java-").FullName;
        try
        {
            PackagesNotices(work);
            // 도구가 없어도 된다: Java가 없으면 찾지도 부르지도 않는다.
            var missing = new AndroidPackager.AndroidTools("missing", "missing", MinimumApi, "missing");
            string empty = Directory.CreateDirectory(Path.Combine(work, "empty")).FullName;
            Require((await AndroidPackager.CompileJavaAsync(missing, [empty], work, MinimumApi, true, CancellationToken.None)).Count == 0,
                "a directory without Java sources produced dex files");

            AndroidPackager.AndroidTools tools;
            try
            {
                tools = AndroidPackager.FindTools();
            }
            catch (FileNotFoundException error)
            {
                Console.WriteLine("PASS Android Java packaging: manifest only (" + error.Message + ")");
                return;
            }

            string first = WriteClass(work, "first", "First");
            string second = WriteClass(work, "second", "Second");
            IReadOnlyList<string> both = await AndroidPackager.CompileJavaAsync(tools, [first, second], work, MinimumApi, true, CancellationToken.None);
            Require(both.Count == 1 && Path.GetFileName(both[0]) == "classes.dex", "expected one classes.dex: " + string.Join(' ', both));
            Require(HasClass(both[0], "First") && HasClass(both[0], "Second"), "classes.dex lacks a class of one of the directories");

            // 폴더 하나가 빠지면 그 class도 빠진다.
            IReadOnlyList<string> one = await AndroidPackager.CompileJavaAsync(tools, [second], work, MinimumApi, false, CancellationToken.None);
            Require(one.Count == 1 && !HasClass(one[0], "First") && HasClass(one[0], "Second"), "classes.dex kept a removed class");

            string engine = Path.Combine(root, "Engine", "Source", "Runtime", "AudioMiniaudio", "Private", "Android", "Java");
            IReadOnlyList<string> real = await AndroidPackager.CompileJavaAsync(tools, [engine], work, MinimumApi, true, CancellationToken.None);
            Require(real.Count == 1 && HasDescriptor(real[0], "Lcom/rocks/audio/AudioFocus;"), "classes.dex lacks the engine AudioFocus class");
            Console.WriteLine("PASS Android Java packaging: manifest, dex, stale classes and engine sources");
        }
        finally
        {
            Directory.Delete(work, recursive: true);
        }
    }

    // 서드파티 고지 파일은 앱의 자료와 함께 assets/에 들어간다(Docs/Design/Font/15-Ft7Design.ko.md 15.8절).
    private static void PackagesNotices(string work)
    {
        string assets = Directory.CreateDirectory(Path.Combine(work, "assets", "sub")).Parent!.FullName;
        File.WriteAllText(Path.Combine(assets, "sub", "data.txt"), "data");
        string notices = Path.Combine(work, "notices.txt");
        File.WriteAllText(notices, "notice");
        Require(Entries(assets, notices).SequenceEqual(["assets/sub/data.txt", "assets/ThirdPartyNotices.txt"]), "the APK lacks the notices");
        Require(Entries(null, notices).SequenceEqual(["assets/ThirdPartyNotices.txt"]), "the APK without assets lacks the notices");
        Require(Entries(assets, null).SequenceEqual(["assets/sub/data.txt"]), "the APK has notices that were not given");

        string conflicting = Directory.CreateDirectory(Path.Combine(work, "conflicting")).FullName;
        File.WriteAllText(Path.Combine(conflicting, ThirdPartyNotices.FileName), "own");
        bool rejected = false;
        try
        {
            Entries(conflicting, notices);
        }
        catch (IOException)
        {
            rejected = true;
        }

        Require(rejected, "assets that replace the notices were accepted");

        string[] Entries(string? directory, string? file)
        {
            using var archive = new ZipArchive(new MemoryStream(), ZipArchiveMode.Update);
            AndroidPackager.AddAssets(archive, directory, file);
            return [.. archive.Entries.Select(entry => entry.FullName)];
        }
    }

    private static string WriteClass(string work, string directory, string name)
    {
        string package = Directory.CreateDirectory(Path.Combine(work, directory, "com", "rocks", "fixture")).FullName;
        File.WriteAllText(Path.Combine(package, name + ".java"),
            $"package com.rocks.fixture;\n\npublic final class {name} implements android.view.View.OnClickListener {{\n" +
            "    @Override\n    public void onClick(android.view.View view) {\n    }\n}\n");
        return Path.Combine(work, directory);
    }

    // dex의 문자열 표에 클래스 기술자(L패키지/이름;)가 UTF-8 그대로 들어간다.
    private static bool HasDescriptor(string dex, string descriptor) =>
        File.ReadAllBytes(dex).AsSpan().IndexOf(System.Text.Encoding.UTF8.GetBytes(descriptor)) >= 0;

    private static bool HasClass(string dex, string name) => HasDescriptor(dex, $"Lcom/rocks/fixture/{name};");

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
