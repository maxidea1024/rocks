using System.Text;

namespace Rocks.Tooling.Common;

/// <summary>
/// 제품과 함께 배포하는 서드파티 고지 파일이다(Docs/Design/Font/15-Ft7Design.ko.md 15.8절). 링크한 라이브러리와 배포하는 데이터 가운데
/// <see cref="ThirdPartyLicense.BinaryNoticeRequired"/>인 라이선스의 원문을 적는 이름의 순서로 모은다. 원문은 byte 그대로 담는다.
/// <code>
/// ThirdPartyNotices.Publish(binaries, ThirdPartyNotices.FromRepository(root, linkedModules));
/// </code>
/// </summary>
public static class ThirdPartyNotices
{
    /// <summary>실행 파일 옆과 앱 패키지 안에 두는 파일 이름이다.</summary>
    public const string FileName = "ThirdPartyNotices.txt";

    private const string Heading = "This product includes the following third-party software.\n";
    private static readonly string Rule = new string('=', 80) + "\n";

    /// <summary>저장소 빌드의 고지 파일 내용이다.</summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="modules">제품에 들어가는 모듈 이름(대소문자 구분).</param>
    /// <returns>파일 내용. 고지할 라이브러리가 없으면 null이다.</returns>
    /// <exception cref="FormatException">manifest가 계약과 다르다.</exception>
    public static byte[]? FromRepository(string root, IReadOnlyCollection<string> modules) =>
        Compose(ThirdPartyManifest.LibraryDirectories(root), modules, (_, license) => license.File);

    /// <summary>
    /// 설치 SDK로 만든 게임의 고지 파일 내용이다. SDK의 <c>Licenses/</c>에 실린 manifest와 원문을 읽는다
    /// (<see cref="ThirdPartyManifest.CopySdkLicenses"/>). 나머지는 <see cref="FromRepository"/>와 같다.
    /// </summary>
    public static byte[]? FromSdk(string sdk, IReadOnlyCollection<string> modules)
    {
        string licenses = Path.Combine(sdk, ThirdPartyManifest.SdkLicenseDirectory);
        return Directory.Exists(licenses)
            ? Compose(Directory.EnumerateDirectories(licenses), modules, (manifest, license) => manifest.SdkLicensePath(license))
            : null;
    }

    /// <summary><paramref name="content"/>를 <paramref name="directory"/>에 쓴다. null이면 앞 빌드가 남긴 파일을 지운다.</summary>
    /// <returns>쓴 파일의 경로. 고지할 것이 없으면 null이다.</returns>
    public static string? Publish(string directory, byte[]? content)
    {
        string path = Path.Combine(directory, FileName);
        if (content is null)
        {
            File.Delete(path);
            return null;
        }

        AtomicFile.WriteIfChanged(path, content);
        return path;
    }

    private static byte[]? Compose(IEnumerable<string> libraries, IReadOnlyCollection<string> modules,
        Func<ThirdPartyManifest, ThirdPartyLicense, string> licensePath)
    {
        using var output = new MemoryStream();
        var shipped = libraries.Select(library => (Library: library, Manifest: ThirdPartyManifest.Read(library)))
            .Where(entry => entry.Manifest.ShipsWith(Path.GetFileName(entry.Library), modules))
            .OrderBy(entry => NameOf(entry.Manifest), StringComparer.OrdinalIgnoreCase)
            .ThenBy(entry => Path.GetFileName(entry.Library), StringComparer.Ordinal);
        foreach ((string library, ThirdPartyManifest manifest) in shipped)
        {
            // 구성요소마다 같은 원문을 따로 둔 라이브러리(CldrData)는 한 번만 적는다.
            var texts = new HashSet<string>(StringComparer.Ordinal);
            foreach (ThirdPartyLicense license in manifest.Licenses.Where(license => license.BinaryNoticeRequired))
            {
                byte[] text = File.ReadAllBytes(Path.Combine(library, licensePath(manifest, license)));
                if (!texts.Add($"{license.Spdx}\n{license.Credit}\n{Convert.ToBase64String(text)}"))
                {
                    continue;
                }

                if (output.Length == 0)
                {
                    Append(output, Heading);
                }

                if (texts.Count == 1)
                {
                    Append(output, $"\n{Rule}{NameOf(manifest)} {manifest.Version}\n{Rule}");
                }

                Append(output, $"\nLicense: {license.Spdx}\n");
                if (license.Credit is { } credit)
                {
                    Append(output, credit + "\n");
                }

                Append(output, "\n");
                output.Write(text);
                if (text.Length != 0 && text[^1] != (byte)'\n')
                {
                    Append(output, "\n");
                }
            }
        }

        return output.Length == 0 ? null : output.ToArray();
    }

    private static string NameOf(ThirdPartyManifest manifest) => manifest.DisplayName ?? manifest.Name;

    private static void Append(MemoryStream output, string text) => output.Write(Encoding.UTF8.GetBytes(text));
}
