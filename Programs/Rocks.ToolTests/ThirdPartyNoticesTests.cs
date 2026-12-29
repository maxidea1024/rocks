using System.Text;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

/// <summary>
/// 제품의 서드파티 고지 파일 시험이다(Docs/Design/Font/15-Ft7Design.ko.md 15.8절): 들어간 라이브러리만 담음, 원문이 byte 그대로임, 감사 문구와
/// 표시 이름, 같은 원문은 한 번, 다시 만들어도 같음, 고지할 것이 없으면 옛 파일을 지움, SDK에 실은 자료로 만든 것이 저장소에서 만든 것과 같음.
/// </summary>
internal static class ThirdPartyNoticesTests
{
    private const string Rule = "================================================================================\n";

    public static void Register(TestSuite suite)
    {
        suite.Add("ThirdPartyNotices.CollectsShippedLibraries", CollectsShippedLibraries);
        suite.Add("ThirdPartyNotices.CollectsHeaderLibraries", CollectsHeaderLibraries);
        suite.Add("ThirdPartyNotices.OrdersByDisplayName", OrdersByDisplayName);
        suite.Add("ThirdPartyNotices.WritesCreditsAndExactTexts", WritesCreditsAndExactTexts);
        suite.Add("ThirdPartyNotices.SdkMatchesRepository", SdkMatchesRepository);
        suite.Add("ThirdPartyNotices.PublishRemovesAStaleFile", PublishRemovesAStaleFile);
    }

    // 들어간 code·data 라이브러리의 고지 의무가 있는 원문만 이름 순서로 담는다.
    private static void CollectsShippedLibraries()
    {
        using TemporaryDirectory fixture = new();
        ThirdPartyPolicyTests.WriteMultiLicenseFixture(fixture);
        ThirdPartyPolicyTests.WriteDataFixture(fixture, manifest => manifest);
        Verify.Equal("This product includes the following third-party software.\n\n" +
                     Rule + "Fake 1.0\n" + Rule + "\nLicense: BSD-2-Clause\n\nFake license\n\n" +
                     Rule + "FakeData 1.0\n" + Rule + "\nLicense: Unicode-3.0\n\nFake data license\n",
            Compose(fixture, "Core", "Fake"), "code and embedded data notices");
        Verify.That(!Compose(fixture, "Fake").Contains("FakeData", StringComparison.Ordinal), "data notice without its embedding module");
        Verify.That(ThirdPartyNotices.FromRepository(fixture.Root, ["fake", "Other"]) is null, "notice for a module that is not linked");
    }

    // headers 라이브러리도 모듈이므로(VulkanHeaders) 의존하는 제품과 SDK에 고지가 들어간다.
    private static void CollectsHeaderLibraries()
    {
        using TemporaryDirectory fixture = new();
        ThirdPartyKindTests.WriteHeadersFixture(fixture,
            manifest => manifest.Replace("\"binaryNoticeRequired\": false", "\"binaryNoticeRequired\": true", StringComparison.Ordinal));
        Verify.Contains(Rule + "FakeHeaders 1.0\n" + Rule + "\nLicense: Apache-2.0\n\nFake headers license\n", Compose(fixture, "FakeHeaders"),
            "header library notice");
        Verify.That(ThirdPartyNotices.FromRepository(fixture.Root, ["Other"]) is null, "notice for a header library that is not used");

        string sdk = fixture.FilePath("sdk");
        ThirdPartyManifest.CopySdkLicenses(fixture.Root, sdk, ["FakeHeaders"]);
        Verify.That(ThirdPartyNotices.FromSdk(sdk, ["FakeHeaders"])!.AsSpan().SequenceEqual(ThirdPartyNotices.FromRepository(fixture.Root, ["FakeHeaders"])),
            "SDK notices differ for a header library");
    }

    // 순서는 폴더 이름이 아니라 적는 이름을 따른다(대소문자 무시).
    private static void OrdersByDisplayName()
    {
        using TemporaryDirectory fixture = new();
        ThirdPartyPolicyTests.WriteMultiLicenseFixture(fixture);
        ThirdPartyPolicyTests.WriteDataFixture(fixture,
            manifest => manifest.Replace("\"schema\": 1,", "\"schema\": 1, \"displayName\": \"a data library\",", StringComparison.Ordinal));
        string notices = Compose(fixture, "Core", "Fake");
        int data = notices.IndexOf(Rule + "a data library 1.0\n", StringComparison.Ordinal);
        Verify.That(data >= 0 && data < notices.IndexOf(Rule + "Fake 1.0\n", StringComparison.Ordinal), "display name order:\n" + notices);
    }

    // 감사 문구와 표시 이름을 적고, 줄바꿈 없이 끝나는 원문과 UTF-8이 아닌 원문도 그대로 담는다. 내용이 같은 원문은 한 번만 담는다.
    private static void WritesCreditsAndExactTexts()
    {
        using TemporaryDirectory fixture = new();
        ThirdPartyPolicyTests.WriteFixture(fixture);
        byte[] text = [.. "Copyright "u8, 0xA9, .. " Fake\r\nno final newline"u8];
        foreach (string name in new[] { "LICENSE", "sub/LICENSE" })
        {
            string path = fixture.FilePath(ThirdPartyPolicyTests.Upstream + "/" + name);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllBytes(path, text);
        }

        const string Credit = "This software is based in part on Fake.";
        ThirdPartyPolicyTests.WriteManifest(fixture,
            manifest => manifest.Replace("\"schema\": 1,", "\"schema\": 1, \"displayName\": \"Fake Library\",", StringComparison.Ordinal),
            new[] { License("LICENSE"), License("sub/LICENSE") });
        ThirdPartyManifest read = ThirdPartyManifest.Read(fixture.FilePath(ThirdPartyPolicyTests.Library));
        Verify.That(read.DisplayName == "Fake Library" && read.Licenses.All(license => license.Credit == Credit), "displayName or credit was not read");

        byte[] expected =
        [
            .. Encoding.UTF8.GetBytes("This product includes the following third-party software.\n\n" + Rule + "Fake Library 1.0\n" + Rule +
                "\nLicense: MIT\n" + Credit + "\n\n"),
            .. text, (byte)'\n'
        ];
        byte[] first = ThirdPartyNotices.FromRepository(fixture.Root, ["Fake"])!;
        Verify.That(first.AsSpan().SequenceEqual(expected), "notice text: " + Encoding.Latin1.GetString(first));
        Verify.That(ThirdPartyNotices.FromRepository(fixture.Root, ["Fake"])!.AsSpan().SequenceEqual(first), "the notices are not deterministic");

        // 고지 의무가 없는 라이선스의 감사 문구는 어디에도 나오지 않으므로 오류다.
        ThirdPartyPolicyTests.WriteManifest(fixture, manifest => manifest,
            new[] { new { spdx = "MIT", upstreamExpression = "MIT", file = "fake-1.0/LICENSE", binaryNoticeRequired = false, credit = Credit } });
        Verify.Throws<FormatException>(() => ThirdPartyManifest.Read(fixture.FilePath(ThirdPartyPolicyTests.Library)));

        static object License(string name) =>
            new { spdx = "MIT", upstreamExpression = "MIT", file = "fake-1.0/" + name, binaryNoticeRequired = true, credit = Credit };
    }

    // 설치 SDK는 manifest와 원문을 싣는다. 게임이 닿지 않는 라이브러리는 SDK에 있어도 담지 않는다.
    private static void SdkMatchesRepository()
    {
        using TemporaryDirectory fixture = new();
        ThirdPartyPolicyTests.WriteMultiLicenseFixture(fixture);
        ThirdPartyPolicyTests.WriteDataFixture(fixture, manifest => manifest);
        string sdk = fixture.FilePath("sdk");
        ThirdPartyManifest.CopySdkLicenses(fixture.Root, sdk, ["Core", "Fake"]);
        foreach (string[] modules in new string[][] { ["Core", "Fake"], ["Core"], ["Fake"] })
        {
            Verify.That(ThirdPartyNotices.FromSdk(sdk, modules)!.AsSpan().SequenceEqual(ThirdPartyNotices.FromRepository(fixture.Root, modules)),
                "SDK notices differ for " + string.Join(", ", modules));
        }

        Verify.That(ThirdPartyNotices.FromSdk(sdk, ["Other"]) is null, "notice for a library that the game does not link");
        Verify.That(ThirdPartyNotices.FromSdk(fixture.FilePath("empty"), ["Fake"]) is null, "an SDK without licenses has no notices");
    }

    private static void PublishRemovesAStaleFile()
    {
        using TemporaryDirectory fixture = new();
        string path = Path.Combine(fixture.Root, ThirdPartyNotices.FileName);
        Verify.Equal(path, ThirdPartyNotices.Publish(fixture.Root, "notice\n"u8.ToArray()), "published path");
        Verify.Equal("notice\n", File.ReadAllText(path), "published content");
        Verify.That(ThirdPartyNotices.Publish(fixture.Root, null) is null && !File.Exists(path), "the stale notice file stayed");
        Verify.That(ThirdPartyNotices.Publish(fixture.Root, null) is null, "removing a missing file failed");
    }

    private static string Compose(TemporaryDirectory fixture, params string[] modules) =>
        Encoding.UTF8.GetString(ThirdPartyNotices.FromRepository(fixture.Root, modules)!);
}
