using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// <c>record-blake3</c> 명령이다. bootstrap한 저장소 파일의 BLAKE3-256을 binary manifest의 현재 호스트 파일 항목에 <c>blake3</c>로
/// 기록한다(Docs/Design/ContentHash.ko.md 4.1.3절 — 엔진 도구 적재 검사의 신뢰 기준, 커밋한다).
/// <list type="bullet">
/// <item>먼저 저장소 디렉터리가 manifest의 파일 집합·크기·SHA-256과 맞는지 확인한다(<see cref="ThirdPartyStore.Verify"/>). 하나라도 맞지
/// 않으면 manifest를 건드리지 않고 실패한다(bootstrap을 안내).</item>
/// <item>system 출처와 현재 호스트 항목이 없는 라이브러리는 건너뛴다.</item>
/// <item><c>--root</c>: 저장소 루트(기본 현재 디렉터리). <c>--library</c>: 한 라이브러리(폴더 이름). <c>--store</c>: 저장소 루트
/// (기본 <see cref="ThirdPartyStore.DefaultRoot"/>).</item>
/// </list>
/// 사용 예: <c>dotnet out/dotnet/bin/Rocks.Build.Cli/Debug/net10.0/Rocks.Build.Cli.dll record-blake3 --root .</c>
/// </summary>
internal static class ThirdPartyRecordBlake3Command
{
    /// <summary>명령 이름이다.</summary>
    public const string Name = "record-blake3";

    private const int ReadBufferBytes = 1 << 20;

    public static int Run(IReadOnlyDictionary<string, string> options)
    {
        string root = Path.GetFullPath(options.GetValueOrDefault("root", Directory.GetCurrentDirectory()));
        string storeRoot = options.TryGetValue("store", out string? store) ? Path.GetFullPath(store) : ThirdPartyStore.DefaultRoot();
        string? only = options.GetValueOrDefault("library");
        string host = ThirdPartyManifest.CurrentHostKey();
        string engineRoot = Path.Combine(root, ThirdPartyManifest.EngineThirdPartyRoot);
        int recorded = 0;
        foreach (string library in Directory.EnumerateDirectories(engineRoot).Order(StringComparer.Ordinal))
        {
            string manifestPath = Path.Combine(library, ThirdPartyManifest.FileName);
            if ((only is not null && !string.Equals(Path.GetFileName(library), only, StringComparison.Ordinal)) || !File.Exists(manifestPath))
            {
                continue;
            }

            ThirdPartyManifest manifest = ThirdPartyManifest.Read(library);
            if (manifest.Kind != ThirdPartyKind.Binary || !manifest.Binary!.Hosts.TryGetValue(host, out ThirdPartyHost? entry) ||
                entry.StoreKey is null)
            {
                continue;
            }

            IReadOnlyList<string> problems = ThirdPartyStore.Verify(storeRoot, manifest, entry);
            if (problems.Count != 0)
            {
                foreach (string problem in problems)
                {
                    Console.Error.WriteLine($"record-blake3: {problem}");
                }

                Console.Error.WriteLine($"record-blake3: {manifest.Name}: the store does not match the manifest; run bootstrap first (manifest not changed)");
                return 1;
            }

            string directory = ThirdPartyStore.DirectoryOf(storeRoot, entry);
            var hashes = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (ThirdPartyHostFile file in entry.Files)
            {
                if (file.Sha256 is not null)
                {
                    hashes[file.Sha256] = Blake3Of(Path.Combine(directory, file.Path));
                }
            }

            string text = File.ReadAllText(manifestPath);
            string updated = ThirdPartyBlake3Record.Apply(text, hashes);
            if (!string.Equals(text, updated, StringComparison.Ordinal))
            {
                File.WriteAllText(manifestPath, updated);
            }

            ++recorded;
            Console.WriteLine($"record-blake3: {manifest.Name} ({host}): {hashes.Count} files{(text == updated ? " (unchanged)" : "")}");
        }

        Console.WriteLine($"record-blake3 ({host}): {recorded} libraries");
        return 0;
    }

    // 파일 byte의 BLAKE3-256(64자 소문자 hex)이다.
    private static string Blake3Of(string path)
    {
        using var hasher = Blake3.Hasher.New();
        using FileStream stream = File.OpenRead(path);
        byte[] buffer = new byte[ReadBufferBytes];
        int read;
        while ((read = stream.Read(buffer, 0, buffer.Length)) > 0)
        {
            hasher.Update(buffer.AsSpan(0, read));
        }

        return hasher.Finalize().ToString();
    }
}
