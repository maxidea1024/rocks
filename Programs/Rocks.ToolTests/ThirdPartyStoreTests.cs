using System.Formats.Tar;
using System.IO.Compression;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

/// <summary>
/// 미리 빌드한 바이너리 bootstrap(사용자 단위 내용 주소 저장소)의 시험이다(Docs/Design/ShaderSystem 8절 2항 저장 위치).
/// 네트워크를 쓰지 않는다: archive는 미러 디렉터리나 주입한 받기 함수로 공급한다. 중단은 받기 함수가 일부만 쓰고 예외를
/// 던지는 것과, 끊긴 이전 실행이 남긴 임시 디렉터리로 재현한다(시간·경쟁에 기대지 않는다).
/// </summary>
internal static class ThirdPartyStoreTests
{
    private const string Host = "windows-x64";

    private const string Library = "Engine/Source/ThirdParty/FakeTool";

    private static readonly (string Path, string Text, string Role)[] ArchiveFiles =
    [
        ("bin/fake.dll", "fake runtime\n", "runtime"),
        ("bin/fake.pdb", "fake symbols\n", "symbols"),
        ("LICENSE", "Fake tool license\n", "notice")
    ];

    public static void Register(TestSuite suite, Options options)
    {
        // 받는 것은 명시적인 bootstrap 명령뿐이다(빌드 action·워커·시험 경로는 받지 않는다).
        suite.Add("Policy.ThirdPartyStoreInstallsOnlyFromBootstrap", () =>
        {
            string[] allowed = ["Programs/Rocks.Build.Cli/ThirdPartyBootstrapCommand.cs", "Programs/Rocks.Tooling.Common/ThirdPartyStore.cs"];
            List<string> callers = [];
            foreach (string directory in new[] { "Programs", "Build", "Core", "Engine" })
            {
                string full = Path.Combine(options.Root, directory);
                if (!Directory.Exists(full))
                {
                    continue;
                }

                foreach (string path in Directory.EnumerateFiles(full, "*.cs", SearchOption.AllDirectories))
                {
                    string relative = Path.GetRelativePath(options.Root, path).Replace('\\', '/');
                    if (relative.StartsWith("Programs/Rocks.ToolTests/", StringComparison.Ordinal) || allowed.Contains(relative, StringComparer.Ordinal) ||
                        relative.Contains("/obj/", StringComparison.Ordinal) || relative.Contains("/bin/", StringComparison.Ordinal))
                    {
                        continue;
                    }

                    string text = File.ReadAllText(path);
                    if (text.Contains("ThirdPartyStore.InstallAsync", StringComparison.Ordinal) ||
                        text.Contains("ThirdPartyStore.BootstrapAsync", StringComparison.Ordinal))
                    {
                        callers.Add(relative);
                    }
                }
            }

            Verify.That(callers.Count == 0, "third-party binaries are downloaded outside the bootstrap command: " + string.Join(", ", callers));
        });
        suite.Add("ThirdPartyStore.InstallVerifyAndOffline", () => InstallVerifyAndOffline());
        suite.Add("ThirdPartyStore.DigestMismatchInstallsNothing", () => DigestMismatch());
        suite.Add("ThirdPartyStore.InterruptedInstallRetries", () => InterruptedInstallRetries());
        suite.Add("ThirdPartyStore.HostLockAndArchiveControls", () => HostLockAndArchiveControls());
        suite.Add("ThirdPartyStore.SdkAndSystemOrigins", () => SdkAndSystemOrigins());
        suite.Add("ThirdPartyStore.BootstrapRepository", () => BootstrapRepository());
        suite.Add("ThirdPartyStore.QuarantineAttribute", QuarantineAttribute);
        suite.Add("ThirdPartyStore.RecordBlake3", () => RecordBlake3());
        suite.Add("ThirdPartyStore.DownloadOrigin", () => DownloadOrigin());
        suite.Add("ThirdPartyStore.DroppedConnection", () => DroppedConnection());
        suite.Add("ThirdPartyStore.PackageOrigin", () => PackageOrigin());
    }

    // package 출처(Docs/Design/PinnedWarp.ko.md 2절): 패키지 하나를 받아 manifest가 적은 파일만 꺼낸다. 하나라도 틀리면 아무것도 설치하지 않는다.
    private static async Task PackageOrigin()
    {
        using TemporaryDirectory fixture = new();
        string mirror = fixture.FilePath("packages");
        Directory.CreateDirectory(mirror);
        byte[] library = "fake test library\n"u8.ToArray();
        byte[] license = "fake license\n"u8.ToArray();

        // name의 패키지를 entries로 만들고, 그 패키지에서 library와 license를 꺼내는 manifest를 읽는다.
        ThirdPartyManifest WithPackage(string name, params (string Entry, byte[] Content)[] entries)
        {
            string path = Path.Combine(mirror, name + ".nupkg");
            using (ZipArchive zip = ZipFile.Open(path, ZipArchiveMode.Create))
            {
                foreach ((string entry, byte[] content) in entries)
                {
                    using Stream stream = zip.CreateEntry(entry).Open();
                    stream.Write(content);
                }
            }

            return Parse(fixture, "Fake" + name, $$"""
                { "schema": 1, "kind": "binary", "name": "Fake{{name}}", "version": "1.0",
                  "package": { "url": "https://127.0.0.1:1/{{name}}.nupkg", "sha256": "{{Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(path)))}}", "size": {{new FileInfo(path).Length}} },
                  "hosts": { "windows-x64": { "files": [
                    { "path": "fake.dll", "packagePath": "build/x64/fake.dll", "sha256": "{{Convert.ToHexStringLower(SHA256.HashData(library))}}", "size": {{library.Length}}, "role": "test" },
                    { "path": "LICENSE.TXT", "packagePath": "LICENSE.TXT", "sha256": "{{Convert.ToHexStringLower(SHA256.HashData(license))}}", "size": {{license.Length}}, "role": "notice" } ] } },
                  "notes": [ "fixture" ] }
                """);
        }

        const string entry = "build/x64/fake.dll";
        ThirdPartyManifest good = WithPackage("Good", (entry, library), ("LICENSE.TXT", license), ("build/arm64/fake.dll", license));
        string store = fixture.FilePath("store");
        ThirdPartyStoreEntry? installed = await ThirdPartyStore.InstallAsync(good, Host, new() { StoreRoot = store, Mirror = mirror });
        string directory = Path.Combine(store, good.Binary!.Host(Host).StoreKey!);
        Verify.That(installed is { Status: ThirdPartyStoreStatus.Installed } && File.ReadAllBytes(Path.Combine(directory, "fake.dll")).SequenceEqual(library) &&
                    File.ReadAllBytes(Path.Combine(directory, "LICENSE.TXT")).SequenceEqual(license) && !Directory.Exists(Path.Combine(directory, "build")),
            "only the listed package files are installed");
        Verify.That(await ThirdPartyStore.InstallAsync(good, Host, new() { StoreRoot = store, Offline = true }) is { Status: ThirdPartyStoreStatus.Present },
            "an installed package needs no download");
        Verify.That(await ThirdPartyStore.InstallAsync(good, "macos-arm64", new() { StoreRoot = store }) is null, "package binary on another host");

        // 저장소의 파일이 바뀌었으면 있다고 하지 않는다.
        File.AppendAllText(Path.Combine(directory, "fake.dll"), "x");
        await Verify.ThrowsAsync<InvalidOperationException>(() => ThirdPartyStore.InstallAsync(good, Host, new() { StoreRoot = store, Offline = true }));

        ThirdPartyManifest noEntry = WithPackage("NoEntry", ("LICENSE.TXT", license));
        ThirdPartyManifest changed = WithPackage("Changed", (entry, license), ("LICENSE.TXT", license));
        ThirdPartyManifest damaged = WithPackage("Damaged", (entry, library), ("LICENSE.TXT", license));
        File.AppendAllText(Path.Combine(mirror, "Damaged.nupkg"), "x");
        foreach ((string label, ThirdPartyManifest manifest, string packages) in new[] { ("missing", good, fixture.FilePath("empty")),
            ("no-entry", noEntry, mirror), ("changed", changed, mirror), ("damaged", damaged, mirror) })
        {
            string target = fixture.FilePath("store-" + label);
            await ExpectNothingInstalled(manifest, target, new() { StoreRoot = target, Mirror = packages });
        }
    }

    // download 출처(BuildTargets 3.5절 개정 45): 파일마다 받아 SHA-256·크기를 검사하고 manifest 경로에 둔다. 저장소 디렉터리 이름은
    // 파일 목록 지문이다. 하나라도 틀리면 아무것도 설치하지 않는다. 받기 함수가 URL로 내용을 고른다(네트워크 없음).
    private static async Task DownloadOrigin()
    {
        const string commit = "0123456789abcdef0123456789abcdef01234567";
        (string Path, string Text, string Role)[] files =
        [
            ("include/fake_dl.h", "#pragma once\n", "header"),
            ("lib/fake_dl.lib", "fake link library\n", "link"),
            ("bin/fake_dl.dll", "fake redist\n", "redist"),
            ("LICENSE.txt", "Fake SDK license\n", "notice")
        ];
        string Url(string path) => $"https://example.invalid/sdk/{commit}/{path}";
        var contents = files.ToDictionary(file => Url(file.Path), file => Encoding.UTF8.GetBytes(file.Text), StringComparer.Ordinal);
        string json = JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["schema"] = 1,
            ["kind"] = "binary",
            ["name"] = "FakeDownload",
            ["version"] = "1.0",
            ["download"] = new { repository = "https://example.invalid/sdk", commit, includeDirectories = new[] { "include" } },
            ["hosts"] = new Dictionary<string, object>
            {
                [Host] = new
                {
                    files = files.Select(file => new
                    {
                        path = file.Path,
                        url = Url(file.Path),
                        sha256 = Convert.ToHexStringLower(SHA256.HashData(contents[Url(file.Path)])),
                        size = contents[Url(file.Path)].Length,
                        role = file.Role
                    }).ToArray()
                }
            },
            ["notes"] = new[] { "fixture" }
        });

        using (TemporaryDirectory fixture = new())
        {
            ThirdPartyManifest manifest = Parse(fixture, "FakeDownload", json);
            ThirdPartyHost host = manifest.Binary!.Host(Host);
            string store = fixture.FilePath("store");
            var fetched = new List<string>();
            ThirdPartyStoreEntry? installed = await ThirdPartyStore.InstallAsync(manifest, Host, new()
            {
                StoreRoot = store,
                Fetch = (source, destination, _) =>
                {
                    fetched.Add(source.Url);
                    File.WriteAllBytes(destination, contents[source.Url]);
                    return Task.CompletedTask;
                }
            });
            string directory = Path.Combine(store, host.StoreKey!);
            Verify.That(host.StoreKey == ThirdPartyHost.ListDigest(host.Files) && host.Archive is null,
                "a download host is keyed by its file list digest");
            Verify.That(installed == new ThirdPartyStoreEntry("FakeDownload", ThirdPartyStoreStatus.Installed, directory), "download install result");
            Verify.That(fetched.SequenceEqual(files.Select(file => Url(file.Path))), "each file is fetched once by its pinned URL, in manifest order");
            foreach ((string path, string text, _) in files)
            {
                Verify.Equal(text, File.ReadAllText(Path.Combine(directory, path)), "downloaded file " + path);
            }

            Verify.Equal(0, ThirdPartyStore.Verify(store, manifest, host).Count, "downloaded store must verify");
            Verify.That(!Directory.EnumerateDirectories(store, ThirdPartyStore.PartialPrefix + "*").Any(), "temporary directory left behind");

            // 같은 이름의 미러 파일로도 받는다(URL 마지막 조각).
            string mirror = fixture.FilePath("mirror");
            Directory.CreateDirectory(mirror);
            foreach ((string path, string text, _) in files)
            {
                File.WriteAllText(Path.Combine(mirror, Path.GetFileName(path)), text);
            }

            string mirrored = fixture.FilePath("mirrored");
            Verify.Equal(ThirdPartyStoreStatus.Installed,
                (await ThirdPartyStore.InstallAsync(manifest, Host, new() { StoreRoot = mirrored, Mirror = mirror }))!.Status, "mirror install");
        }

        // 파일 하나의 byte가 다르다: 그 파일 검사에서 멈추고 아무것도 남기지 않는다.
        using (TemporaryDirectory fixture = new())
        {
            ThirdPartyManifest manifest = Parse(fixture, "FakeDownload", json);
            string store = fixture.FilePath("store");
            await ExpectNothingInstalled(manifest, store, new()
            {
                StoreRoot = store,
                Fetch = (source, destination, _) =>
                {
                    byte[] bytes = (byte[])contents[source.Url].Clone();
                    if (source.Url.EndsWith(".lib", StringComparison.Ordinal))
                    {
                        bytes[0] ^= 1;
                    }

                    File.WriteAllBytes(destination, bytes);
                    return Task.CompletedTask;
                }
            });
        }
    }

    private static async Task InstallVerifyAndOffline()
    {
        using TemporaryDirectory fixture = new();
        (ThirdPartyManifest manifest, string mirror) = WriteFixture(fixture);
        string store = fixture.FilePath("store");
        ThirdPartyHost host = manifest.Binary!.Host(Host);
        Verify.That(ThirdPartyStore.Verify(store, manifest, host).Single().Contains("bootstrap", StringComparison.Ordinal),
            "missing store directory must point to bootstrap");

        // 저장소가 비었으면 오프라인 실행은 받지 않고 실패한다.
        await Verify.ThrowsAsync<InvalidOperationException>(() =>
            ThirdPartyStore.InstallAsync(manifest, Host, new() { StoreRoot = store, Mirror = mirror, Offline = true }));

        ThirdPartyStoreEntry? installed = await ThirdPartyStore.InstallAsync(manifest, Host, new() { StoreRoot = store, Mirror = mirror });
        string directory = Path.Combine(store, host.StoreKey!);
        Verify.That(installed == new ThirdPartyStoreEntry("FakeTool", ThirdPartyStoreStatus.Installed, directory), "install result");
        foreach ((string path, string text, _) in ArchiveFiles)
        {
            Verify.Equal(text, File.ReadAllText(Path.Combine(directory, path)), "installed file " + path);
        }

        Verify.Equal(0, ThirdPartyStore.Verify(store, manifest, host).Count, "installed store must verify");
        Verify.That(!Directory.EnumerateDirectories(store, ThirdPartyStore.PartialPrefix + "*").Any(), "temporary directory left behind");

        // 저장소만으로 하는 오프라인 동작: 미러도 받기 함수도 쓰지 않는다(쓰면 예외).
        ThirdPartyStoreEntry? offline = await ThirdPartyStore.InstallAsync(manifest, Host, new()
        {
            StoreRoot = store,
            Offline = true,
            Fetch = (_, _, _) => throw new InvalidOperationException("offline bootstrap must not fetch")
        });
        Verify.Equal(ThirdPartyStoreStatus.Present, offline!.Status, "offline status");

        // 저장소 파일이 바뀌면(손상·변조) 고치지 않고 알린다.
        File.AppendAllText(Path.Combine(directory, "bin/fake.dll"), "x");
        Verify.That(ThirdPartyStore.Verify(store, manifest, host).Count == 1, "changed store file escaped verification");
        await Verify.ThrowsAsync<InvalidOperationException>(() =>
            ThirdPartyStore.InstallAsync(manifest, Host, new() { StoreRoot = store, Mirror = mirror }));
        File.WriteAllText(Path.Combine(directory, "extra.txt"), "x");
        Verify.That(ThirdPartyStore.Verify(store, manifest, host).Any(problem => problem.Contains("extra.txt", StringComparison.Ordinal)),
            "unlisted store file escaped verification");
    }

    private static async Task DigestMismatch()
    {
        // archive 1 byte 변경: archive SHA-256 검사에서 멈추고 아무것도 남기지 않는다.
        using (TemporaryDirectory fixture = new())
        {
            (ThirdPartyManifest manifest, string mirror) = WriteFixture(fixture);
            string asset = Path.Combine(mirror, manifest.Binary!.Host(Host).Archive!.FileName);
            byte[] bytes = File.ReadAllBytes(asset);
            bytes[^1] ^= 1;
            File.WriteAllBytes(asset, bytes);
            await ExpectNothingInstalled(manifest, fixture.FilePath("store"), new() { StoreRoot = fixture.FilePath("store"), Mirror = mirror });
        }

        // archive는 맞지만 안의 파일 SHA-256이 manifest와 다르다.
        using (TemporaryDirectory fixture = new())
        {
            (ThirdPartyManifest manifest, string mirror) = WriteFixture(fixture, manifest => HostFile(manifest, 0)["sha256"] = new string('d', 64));
            await ExpectNothingInstalled(manifest, fixture.FilePath("store"), new() { StoreRoot = fixture.FilePath("store"), Mirror = mirror });
        }

        // archive에 manifest가 적지 않은 파일이 있다(목록에서 하나를 뺀다).
        using (TemporaryDirectory fixture = new())
        {
            (ThirdPartyManifest manifest, string mirror) = WriteFixture(fixture, manifest => Files(manifest).RemoveAt(2));
            await ExpectNothingInstalled(manifest, fixture.FilePath("store"), new() { StoreRoot = fixture.FilePath("store"), Mirror = mirror });
        }

        // 미러에 asset이 없다.
        using (TemporaryDirectory fixture = new())
        {
            (ThirdPartyManifest manifest, _) = WriteFixture(fixture);
            Directory.CreateDirectory(fixture.FilePath("empty"));
            await ExpectNothingInstalled(manifest, fixture.FilePath("store"), new() { StoreRoot = fixture.FilePath("store"), Mirror = fixture.FilePath("empty") });
        }
    }

    private static async Task InterruptedInstallRetries()
    {
        using TemporaryDirectory fixture = new();
        (ThirdPartyManifest manifest, string mirror) = WriteFixture(fixture);
        string store = fixture.FilePath("store");
        ThirdPartyArchive archive = manifest.Binary!.Host(Host).Archive!;
        byte[] bytes = File.ReadAllBytes(Path.Combine(mirror, archive.FileName));

        // 받는 도중 끊김: 일부만 쓰고 예외. 최종 디렉터리와 임시 디렉터리가 남지 않는다.
        await Verify.ThrowsAsync<IOException>(() => ThirdPartyStore.InstallAsync(manifest, Host, new()
        {
            StoreRoot = store,
            Fetch = (_, destination, _) =>
            {
                File.WriteAllBytes(destination, bytes[..(bytes.Length / 2)]);
                throw new IOException("connection reset");
            }
        }));
        Verify.That(!Directory.Exists(Path.Combine(store, archive.Sha256)), "interrupted install published a store directory");
        Verify.That(!Directory.EnumerateDirectories(store, ThirdPartyStore.PartialPrefix + "*").Any(), "interrupted install left a temporary directory");

        // 강제 종료된 이전 실행이 남긴 임시 디렉터리: 다음 실행이 지우고 처음부터 받는다.
        string stale = Path.Combine(store, ThirdPartyStore.PartialPrefix + "killed");
        Directory.CreateDirectory(Path.Combine(stale, "content", "bin"));
        File.WriteAllBytes(Path.Combine(stale, archive.FileName), bytes[..10]);
        File.WriteAllText(Path.Combine(stale, "content", "bin", "fake.dll"), "partial");
        ThirdPartyStoreEntry? retried = await ThirdPartyStore.InstallAsync(manifest, Host, new()
        {
            StoreRoot = store,
            Fetch = (_, destination, _) =>
            {
                File.WriteAllBytes(destination, bytes);
                return Task.CompletedTask;
            }
        });
        Verify.Equal(ThirdPartyStoreStatus.Installed, retried!.Status, "retry status");
        Verify.That(!Directory.Exists(stale), "stale temporary directory was not removed");
        Verify.Equal(0, ThirdPartyStore.Verify(store, manifest, manifest.Binary.Host(Host)).Count, "retried store must verify");

        // 취소: 받은 뒤 취소되면 최종 디렉터리를 만들지 않는다.
        string cancelledStore = fixture.FilePath("cancelled");
        using var cancellation = new CancellationTokenSource();
        await Verify.ThrowsAsync<OperationCanceledException>(() => ThirdPartyStore.InstallAsync(manifest, Host, new()
        {
            StoreRoot = cancelledStore,
            Fetch = (_, destination, _) =>
            {
                File.WriteAllBytes(destination, bytes);
                cancellation.Cancel();
                return Task.CompletedTask;
            }
        }, cancellation.Token));
        Verify.Equal(0, Directory.GetDirectories(cancelledStore).Length, "cancelled install left directories");
    }

    private static async Task HostLockAndArchiveControls()
    {
        // build 출처 manifest의 호스트 누락은 오류다(다른 호스트 산출물로 대신하지 않는다).
        using (TemporaryDirectory fixture = new())
        {
            (ThirdPartyManifest manifest, string mirror) = WriteFixture(fixture);
            await Verify.ThrowsAsync<FormatException>(() =>
                ThirdPartyStore.InstallAsync(manifest, "macos-arm64", new() { StoreRoot = fixture.FilePath("store"), Mirror = mirror }));
        }

        // 다른 bootstrap이 저장소 잠금을 잡고 있으면 기다리지 않고 실패한다.
        using (TemporaryDirectory fixture = new())
        {
            (ThirdPartyManifest manifest, string mirror) = WriteFixture(fixture);
            string store = fixture.FilePath("store");
            Directory.CreateDirectory(store);
            using (new FileStream(Path.Combine(store, ThirdPartyStore.LockFileName), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None))
            {
                await Verify.ThrowsAsync<InvalidOperationException>(() =>
                    ThirdPartyStore.InstallAsync(manifest, Host, new() { StoreRoot = store, Mirror = mirror }));
            }

            Verify.Equal(ThirdPartyStoreStatus.Installed,
                (await ThirdPartyStore.InstallAsync(manifest, Host, new() { StoreRoot = store, Mirror = mirror }))!.Status, "install after lock release");
        }

        // archive 항목이 저장소 디렉터리 밖을 가리키거나 링크이면 거부한다.
        foreach ((string label, TarEntry entry) in new (string, TarEntry)[]
                 {
                     ("parent path", new PaxTarEntry(TarEntryType.RegularFile, "../escape.txt") { DataStream = new MemoryStream("x"u8.ToArray()) }),
                     ("symbolic link", new PaxTarEntry(TarEntryType.SymbolicLink, "bin/link.dll") { LinkName = "fake.dll" })
                 })
        {
            using TemporaryDirectory fixture = new();
            (ThirdPartyManifest manifest, string mirror) = WriteFixture(fixture, extraEntry: entry);
            try
            {
                await ExpectNothingInstalled(manifest, fixture.FilePath("store"), new() { StoreRoot = fixture.FilePath("store"), Mirror = mirror });
            }
            catch (InvalidOperationException error)
            {
                throw new InvalidOperationException($"archive control '{label}': {error.Message}", error);
            }

            Verify.That(!File.Exists(fixture.FilePath("escape.txt")) && !File.Exists(fixture.FilePath("store/escape.txt")), "archive entry escaped: " + label);
        }

        // 비공개 저장소 대비: GitHub Release asset URL은 gh로 받을 저장소·태그·asset으로 나뉜다.
        Verify.That(ThirdPartyStore.GitHubReleaseAsset("https://github.com/owner/repo/releases/download/third-party-X-1.0-r1/X-1.0-r1-windows-x64.tar.gz") ==
                    ("owner/repo", "third-party-X-1.0-r1", "X-1.0-r1-windows-x64.tar.gz"), "release asset URL parse");
        Verify.That(ThirdPartyStore.GitHubReleaseAsset("https://example.invalid/X.tar.gz") is null &&
                    ThirdPartyStore.GitHubReleaseAsset("https://github.com/owner/repo/archive/abc.tar.gz") is null, "non-release URL parsed as asset");
    }

    private static async Task SdkAndSystemOrigins()
    {
        using TemporaryDirectory fixture = new();
        string sdk = fixture.FilePath("WindowsKits");
        byte[] dll = "fake d3dcompiler\n"u8.ToArray();
        Directory.CreateDirectory(Path.Combine(sdk, "Include", "10.0.26100.0"));
        Directory.CreateDirectory(Path.Combine(sdk, "Redist", "D3D", "x64"));
        File.WriteAllBytes(Path.Combine(sdk, "Redist", "D3D", "x64", "fake_47.dll"), dll);
        string sha = Convert.ToHexStringLower(SHA256.HashData(dll));
        ThirdPartyManifest manifest = Parse(fixture, "FakeSdk", $$"""
            { "schema": 1, "kind": "binary", "name": "FakeSdk", "version": "10.0.26100.1", "sdk": { "name": "Windows SDK", "version": "10.0.26100.0" },
              "hosts": { "windows-x64": { "files": [ { "path": "fake_47.dll", "sdkPath": "Redist/D3D/x64/fake_47.dll", "sha256": "{{sha}}", "size": {{dll.Length}}, "role": "runtime" } ] } },
              "notes": [ "fixture" ] }
            """);
        string store = fixture.FilePath("store");
        ThirdPartyStoreEntry? entry = await ThirdPartyStore.InstallAsync(manifest, Host, new() { StoreRoot = store, WindowsSdkRoot = sdk });
        Verify.That(entry is { Status: ThirdPartyStoreStatus.Installed } && File.ReadAllBytes(Path.Combine(store, sha, "fake_47.dll")).SequenceEqual(dll),
            "SDK file copied into the store");
        // sdk·system 출처는 호스트 전용일 수 있으므로 다른 호스트에서는 건너뛴다(null).
        Verify.That(await ThirdPartyStore.InstallAsync(manifest, "macos-arm64", new() { StoreRoot = store }) is null, "SDK binary on another host");

        // 설치된 SDK 파일이 고정 SHA와 다르거나 고정 버전이 없다.
        File.AppendAllText(Path.Combine(sdk, "Redist", "D3D", "x64", "fake_47.dll"), "x");
        await ExpectNothingInstalled(manifest, fixture.FilePath("store2"), new() { StoreRoot = fixture.FilePath("store2"), WindowsSdkRoot = sdk });
        File.WriteAllBytes(Path.Combine(sdk, "Redist", "D3D", "x64", "fake_47.dll"), dll);
        Directory.Delete(Path.Combine(sdk, "Include", "10.0.26100.0"));
        await ExpectNothingInstalled(manifest, fixture.FilePath("store3"), new() { StoreRoot = fixture.FilePath("store3"), WindowsSdkRoot = sdk });
        await SdkPackage(fixture, sdk, dll);

        ThirdPartyManifest system = Parse(fixture, "FakeSystem", """
            { "schema": 1, "kind": "binary", "status": "system", "name": "FakeSystem", "minimumVersion": "32023",
              "hosts": { "macos-arm64": { "files": [ { "path": "metal", "role": "tool" } ] } }, "notes": [ "fixture" ] }
            """);
        Verify.That(await ThirdPartyStore.InstallAsync(system, "macos-arm64", new() { StoreRoot = store }) ==
                    new ThirdPartyStoreEntry("FakeSystem", ThirdPartyStoreStatus.System, null), "system tool is not stored");
    }

    // 설치한 SDK의 파일이 없거나 고정한 것과 다르면 공식 패키지에서 받는다. sdk는 고정 버전의 Include가 없는 SDK 루트, dll은 고정한 파일의 내용이다.
    private static async Task SdkPackage(TemporaryDirectory fixture, string sdk, byte[] dll)
    {
        string mirror = fixture.FilePath("packages");
        string sha = Convert.ToHexStringLower(SHA256.HashData(dll));

        // name의 패키지를 만들고, 그 패키지를 적은 manifest를 읽는다.
        ThirdPartyManifest WithPackage(string name, string entry, byte[] content)
        {
            Directory.CreateDirectory(mirror);
            string path = Path.Combine(mirror, name + ".nupkg");
            using (ZipArchive zip = ZipFile.Open(path, ZipArchiveMode.Create))
            {
                using Stream stream = zip.CreateEntry(entry).Open();
                stream.Write(content);
            }

            return Parse(fixture, "FakePackage" + name, $$"""
                { "schema": 1, "kind": "binary", "name": "FakePackage{{name}}", "version": "10.0.26100.1", "sdk": { "name": "Windows SDK", "version": "10.0.26100.0",
                    "package": { "url": "https://127.0.0.1:1/{{name}}.nupkg", "sha256": "{{Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(path)))}}", "size": {{new FileInfo(path).Length}}, "root": "c" } },
                  "hosts": { "windows-x64": { "files": [ { "path": "fake_47.dll", "sdkPath": "Redist/D3D/x64/fake_47.dll", "sha256": "{{sha}}", "size": {{dll.Length}}, "role": "runtime" } ] } },
                  "notes": [ "fixture" ] }
                """);
        }

        const string entry = "c/Redist/D3D/x64/fake_47.dll";
        ThirdPartyManifest package = WithPackage("Good", entry, dll);
        string store = fixture.FilePath("package-store");

        async Task Installs(string label, string root)
        {
            ThirdPartyStoreEntry? installed = await ThirdPartyStore.InstallAsync(package, Host, new() { StoreRoot = store, WindowsSdkRoot = root, Mirror = mirror });
            Verify.That(installed is { Status: ThirdPartyStoreStatus.Installed } && File.ReadAllBytes(Path.Combine(store, sha, "fake_47.dll")).SequenceEqual(dll) &&
                        Directory.GetDirectories(store).Length == 1, "SDK package: " + label);
            Directory.Delete(store, recursive: true);
        }

        await Installs("the SDK is not installed", fixture.FilePath("NoKits"));
        await Installs("the pinned SDK version is not installed", sdk);
        Directory.CreateDirectory(Path.Combine(sdk, "Include", "10.0.26100.0"));
        string file = Path.Combine(sdk, "Redist", "D3D", "x64", "fake_47.dll");
        File.WriteAllText(file, "a serviced copy\n");
        await Installs("the installed file is another build", sdk);
        File.Delete(file);
        await Installs("the installed file is missing", sdk);

        // 맞는 사본이 있으면 패키지를 받지 않는다(미러가 비어 있어도 된다).
        File.WriteAllBytes(file, dll);
        ThirdPartyPending Pending(string root) =>
            ThirdPartyStore.Pending(fixture.Root, Host, new() { StoreRoot = store, WindowsSdkRoot = root }, "FakePackageGood").Single();
        Verify.That(Pending(sdk).DownloadBytes == 0 && Pending(fixture.FilePath("NoKits")).DownloadBytes == package.Binary!.Sdk!.Package!.Archive.Size,
            "a matching SDK copy downloads nothing, and the package counts otherwise");
        Verify.That(await ThirdPartyStore.InstallAsync(package, Host, new() { StoreRoot = store, WindowsSdkRoot = sdk, Mirror = fixture.FilePath("empty") }) is
        { Status: ThirdPartyStoreStatus.Installed }, "a matching SDK copy needs no package");

        // 패키지가 없거나, 고정한 파일이 없거나 다르면 아무것도 설치하지 않는다.
        string kits = fixture.FilePath("NoKits");
        ThirdPartyManifest noEntry = WithPackage("NoEntry", "c/other.dll", dll);
        ThirdPartyManifest changed = WithPackage("Changed", entry, "another build\n"u8.ToArray());
        ThirdPartyManifest damaged = WithPackage("Damaged", entry, dll);
        File.AppendAllText(Path.Combine(mirror, "Damaged.nupkg"), "x");
        foreach ((string label, ThirdPartyManifest manifest, string packages) in new[] { ("missing", package, fixture.FilePath("empty")),
            ("no-entry", noEntry, mirror), ("changed", changed, mirror), ("damaged", damaged, mirror) })
        {
            string target = fixture.FilePath("package-" + label);
            await ExpectNothingInstalled(manifest, target, new() { StoreRoot = target, WindowsSdkRoot = kits, Mirror = packages });
        }

        // 네트워크가 없으면 다음에 할 일을 알려 준다(이 컴퓨터의 1번 포트는 연결을 거부한다).
        string offline = fixture.FilePath("package-offline");
        string message = "";
        try
        {
            await ThirdPartyStore.InstallAsync(package, Host, new() { StoreRoot = offline, WindowsSdkRoot = kits });
        }
        catch (InvalidOperationException error)
        {
            message = error.Message;
        }

        Verify.That(message.Contains("--mirror", StringComparison.Ordinal) && message.Contains("Good.nupkg", StringComparison.Ordinal), "download failure must name the next step: " + message);
    }

    // 받는 도중 연결이 끊기면 아무것도 설치하지 않고 다음에 할 일을 알려 준다. 서버는 알린 길이의 절반만 보내고 닫는다.
    private static async Task DroppedConnection()
    {
        using TemporaryDirectory fixture = new();
        (ThirdPartyManifest manifest, _) = WriteFixture(fixture);
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        ThirdPartyHost host = manifest.Binary!.Host(Host);
        ThirdPartyArchive archive = host.Archive! with { Url = $"http://127.0.0.1:{((IPEndPoint)listener.LocalEndpoint).Port}/half.tar.gz" };
        ThirdPartyManifest local = manifest with
        {
            Binary = manifest.Binary with { Hosts = new Dictionary<string, ThirdPartyHost>(StringComparer.Ordinal) { [Host] = host with { Archive = archive } } }
        };
        Task server = Task.Run(async () =>
        {
            using TcpClient client = await listener.AcceptTcpClientAsync();
            await using NetworkStream stream = client.GetStream();
            byte[] request = new byte[4096];
            Verify.That(await stream.ReadAsync(request) > 0, "the client sends a request");
            await stream.WriteAsync(Encoding.ASCII.GetBytes($"HTTP/1.1 200 OK\r\nContent-Length: {archive.Size}\r\n\r\n"));
            await stream.WriteAsync(new byte[archive.Size / 2]);
        });
        string store = fixture.FilePath("store");
        string message = "";
        try
        {
            await ThirdPartyStore.InstallAsync(local, Host, new() { StoreRoot = store });
        }
        catch (InvalidOperationException error)
        {
            message = error.Message;
        }

        await server;
        Verify.That(message.Contains("Next:", StringComparison.Ordinal) && message.Contains("half.tar.gz", StringComparison.Ordinal), "a dropped download must name the next step: " + message);
        Verify.Equal(0, Directory.GetDirectories(store).Length, "a dropped download leaves nothing");
    }

    private static async Task BootstrapRepository()
    {
        using TemporaryDirectory fixture = new();
        (_, string mirror) = WriteFixture(fixture);
        fixture.Write("Engine/Source/ThirdParty/FakeSystem/ThirdParty.json", """
            { "schema": 1, "kind": "binary", "status": "system", "name": "FakeSystem", "minimumVersion": "32023",
              "hosts": { "macos-arm64": { "files": [ { "path": "metal", "role": "tool" } ] } }, "notes": [ "fixture" ] }
            """);
        string store = fixture.FilePath("store");
        long archive = new FileInfo(Directory.EnumerateFiles(mirror).Single()).Length;
        Verify.That(ThirdPartyStore.Pending(fixture.Root, Host, new() { StoreRoot = store }).SequenceEqual([new ThirdPartyPending("FakeTool", archive)]) &&
            !Directory.Exists(store), "an empty store needs the archive, and asking creates nothing");
        List<string> lines = [];
        IReadOnlyList<ThirdPartyStoreEntry> entries =
            await ThirdPartyStore.BootstrapAsync(fixture.Root, Host, new() { StoreRoot = store, Mirror = mirror, Report = lines.Add });
        Verify.That(lines.SequenceEqual(["FakeTool: downloading 1 MB"]), "bootstrap says what it downloads: " + string.Join("; ", lines));
        Verify.That(entries.Select(entry => (entry.Library, entry.Status)).SequenceEqual([("FakeTool", ThirdPartyStoreStatus.Installed)]),
            "bootstrap entries: " + string.Join(", ", entries));
        entries = await ThirdPartyStore.BootstrapAsync(fixture.Root, Host, new() { StoreRoot = store, Offline = true });
        Verify.That(entries.Single().Status == ThirdPartyStoreStatus.Present, "offline bootstrap from the store");
        Verify.Equal(0, ThirdPartyStore.Pending(fixture.Root, Host, new() { StoreRoot = store }).Count, "nothing is pending after bootstrap");
        await Verify.ThrowsAsync<FormatException>(() => Task.FromResult(ThirdPartyStore.Pending(fixture.Root, Host, new() { StoreRoot = store }, "Missing")));
        File.AppendAllText(Directory.EnumerateFiles(store, "fake.dll", SearchOption.AllDirectories).Single(), "x");
        await Verify.ThrowsAsync<InvalidOperationException>(() => Task.FromResult(ThirdPartyStore.Pending(fixture.Root, Host, new() { StoreRoot = store })));
        await Verify.ThrowsAsync<FormatException>(() => ThirdPartyStore.BootstrapAsync(fixture.Root, Host, new() { StoreRoot = store }, "Missing"));
    }

    // record-blake3(ContentHash 4.1.3절): 모두 맞을 때만 쓴다, 파일마다 다른 값, 다시 읽어 검사, 저장소 검사의 blake3 대조, --library 대상 없음.
    private static async Task RecordBlake3()
    {
        using TemporaryDirectory fixture = new();
        (ThirdPartyManifest manifest, string mirror) = WriteFixture(fixture);
        string store = fixture.FilePath("store");
        await ThirdPartyStore.InstallAsync(manifest, Host, new() { StoreRoot = store, Mirror = mirror });
        string path = fixture.FilePath(Library + "/ThirdParty.json");
        string original = File.ReadAllText(path);

        // 이름 순으로 뒤에 오는 두 번째 라이브러리의 저장소 검사가 실패하면 앞 라이브러리도 쓰지 않는다.
        string second = original.Replace("FakeTool", "FakeToolB", StringComparison.Ordinal)
            .Replace(manifest.Binary!.Host(Host).Files[0].Sha256!, new string('d', 64), StringComparison.Ordinal);
        fixture.Write("Engine/Source/ThirdParty/FakeToolB/ThirdParty.json", second);
        var lines = new List<string>();
        IReadOnlyList<string> problems = ThirdPartyBlake3Record.Record(fixture.Root, store, Host, null, lines.Add);
        Verify.That(problems.Any(problem => problem.Contains("FakeToolB", StringComparison.Ordinal)) && lines.Count == 0,
            "a store mismatch in a later library must fail the run: " + string.Join("; ", problems));
        Verify.Equal(original, File.ReadAllText(path), "an earlier manifest was written although the run failed");
        Directory.Delete(fixture.FilePath("Engine/Source/ThirdParty/FakeToolB"), recursive: true);

        // 모두 맞으면 파일마다 자기 내용의 BLAKE3가 들어간다.
        problems = ThirdPartyBlake3Record.Record(fixture.Root, store, Host, null, lines.Add);
        Verify.That(problems.Count == 0 && lines.SequenceEqual(["FakeTool (windows-x64): 3 files"]), "record: " + string.Join("; ", problems.Concat(lines)));
        ThirdPartyHost recorded = ThirdPartyManifest.Read(fixture.FilePath(Library)).Binary!.Host(Host);
        foreach ((string file, string text, _) in ArchiveFiles)
        {
            using var hasher = Blake3.Hasher.New();
            hasher.Update(Encoding.UTF8.GetBytes(text));
            Verify.Equal(hasher.Finalize().ToString(), recorded.Files.Single(entry => entry.Path == file).Blake3, "recorded blake3 of " + file);
        }

        Verify.That(recorded.Files.Select(entry => entry.Blake3).Distinct().Count() == ArchiveFiles.Length, "files must get their own blake3");
        Verify.Equal(0, ThirdPartyStore.Verify(store, ThirdPartyManifest.Read(fixture.FilePath(Library)), recorded).Count, "recorded store must verify");
        lines.Clear();
        Verify.Equal(0, ThirdPartyBlake3Record.Record(fixture.Root, store, Host, "FakeTool", lines.Add).Count, "second record");
        Verify.That(lines.SequenceEqual(["FakeTool (windows-x64): 3 files (unchanged)"]), "second record must leave the manifest unchanged");

        // sha256은 맞는데 blake3가 다르면 저장소 검사가 record-blake3를 안내한다.
        string recordedText = File.ReadAllText(path);
        File.WriteAllText(path, recordedText.Replace(recorded.Files[0].Blake3!, new string('c', 64), StringComparison.Ordinal));
        ThirdPartyManifest stale = ThirdPartyManifest.Read(fixture.FilePath(Library));
        IReadOnlyList<string> verify = ThirdPartyStore.Verify(store, stale, stale.Binary!.Host(Host));
        Verify.That(verify.Count == 1 && verify[0].Contains("record-blake3", StringComparison.Ordinal), "stale blake3 escaped the store check");

        // 낡은 blake3는 설치를 막지 않는다(저장소 신뢰는 SHA-256 사슬): 새 기기에서 bootstrap → record-blake3로 풀린다.
        Directory.Delete(store, recursive: true);
        ThirdPartyStoreEntry? reinstalled = await ThirdPartyStore.InstallAsync(stale, Host, new() { StoreRoot = store, Mirror = mirror });
        Verify.Equal(ThirdPartyStoreStatus.Installed, reinstalled!.Status, "stale blake3 must not block the install");
        Verify.Equal(ThirdPartyStoreStatus.Present,
            (await ThirdPartyStore.InstallAsync(stale, Host, new() { StoreRoot = store, Offline = true }))!.Status, "stale blake3 must not fail Present");
        Verify.Equal(0, ThirdPartyBlake3Record.Record(fixture.Root, store, Host, "FakeTool", lines.Add).Count, "record-blake3 after a fresh bootstrap");
        Verify.Equal(recordedText, File.ReadAllText(path), "record-blake3 must restore the blake3 values");

        // --library가 대상이 아니면 실패다.
        Verify.That(ThirdPartyBlake3Record.Record(fixture.Root, store, Host, "Missing", lines.Add).Count == 1, "--library without a target must fail");
    }

    private static void QuarantineAttribute()
    {
        // macOS 전용: 미러·브라우저로 받은 파일의 quarantine 속성을 지운다. 다른 OS에서는 속성이 없고 함수는 아무것도 하지 않는다.
        using TemporaryDirectory fixture = new();
        fixture.Write("file.dylib", "x");
        string path = fixture.FilePath("file.dylib");
        ThirdPartyStore.SetQuarantine(path);
        Verify.Equal(OperatingSystem.IsMacOS(), ThirdPartyStore.HasQuarantine(path), "quarantine attribute set");
        ThirdPartyStore.ClearQuarantine(path);
        ThirdPartyStore.ClearQuarantine(path);
        Verify.That(!ThirdPartyStore.HasQuarantine(path), "quarantine attribute was not removed");
    }

    // ---- fixture ----

    private static async Task ExpectNothingInstalled(ThirdPartyManifest manifest, string store, ThirdPartyStoreOptions options)
    {
        await Verify.ThrowsAsync<InvalidOperationException>(() => ThirdPartyStore.InstallAsync(manifest, Host, options));
        string[] left = Directory.Exists(store) ? Directory.GetDirectories(store) : [];
        Verify.That(left.Length == 0, "failed install left directories: " + string.Join(", ", left));
    }

    // archive를 만들어 미러 디렉터리에 두고 그 SHA-256을 적은 binary manifest를 쓴다. change는 manifest JSON을 바꾼다.
    private static (ThirdPartyManifest Manifest, string Mirror) WriteFixture(TemporaryDirectory fixture, Action<JsonObject>? change = null,
        TarEntry? extraEntry = null)
    {
        const string asset = "FakeTool-2.0-r1-windows-x64.tar.gz";
        string mirror = fixture.FilePath("mirror");
        Directory.CreateDirectory(mirror);
        using (FileStream file = File.Create(Path.Combine(mirror, asset)))
        using (var gzip = new GZipStream(file, CompressionLevel.Optimal))
        using (var tar = new TarWriter(gzip, TarEntryFormat.Pax))
        {
            tar.WriteEntry(new PaxTarEntry(TarEntryType.Directory, "bin/"));
            foreach ((string path, string text, _) in ArchiveFiles)
            {
                tar.WriteEntry(new PaxTarEntry(TarEntryType.RegularFile, path) { DataStream = new MemoryStream(Encoding.UTF8.GetBytes(text)) });
            }

            if (extraEntry is not null)
            {
                tar.WriteEntry(extraEntry);
            }
        }

        byte[] archive = File.ReadAllBytes(Path.Combine(mirror, asset));
        JsonObject manifest = JsonNode.Parse($$"""
            {
              "schema": 1, "kind": "binary", "name": "FakeTool", "version": "2.0", "upstreamDirectory": "faketool-2.0",
              "licenses": [ { "spdx": "MIT", "upstreamExpression": "MIT", "file": "faketool-2.0/LICENSE", "binaryNoticeRequired": true } ],
              "includeDirectories": [ "faketool-2.0/include" ], "consumerDefines": [], "adapterHeaders": [ "faketool-2.0/include/fake.h" ],
              "files": { "LICENSE": "{{new string('e', 64)}}" }, "pragmaDirectives": [],
              "build": { "tag": "v2.0", "revision": 1,
                "source": { "repository": "https://example.invalid/faketool", "commit": "{{new string('c', 40)}}", "url": "https://example.invalid/faketool.tar.gz", "sha256": "{{new string('b', 64)}}" },
                "dependencies": [], "scripts": [ "Build/Build.ps1" ], "patches": [] },
              "hosts": { "windows-x64": {
                "archive": { "url": "https://example.invalid/releases/download/third-party-FakeTool-2.0-r1/{{asset}}", "sha256": "{{Convert.ToHexStringLower(SHA256.HashData(archive))}}", "size": {{archive.Length}} },
                "files": [] } },
              "notes": []
            }
            """)!.AsObject();
        foreach ((string path, string text, string role) in ArchiveFiles)
        {
            byte[] bytes = Encoding.UTF8.GetBytes(text);
            Files(manifest).Add(new JsonObject
            {
                ["path"] = path,
                ["sha256"] = Convert.ToHexStringLower(SHA256.HashData(bytes)),
                ["size"] = bytes.Length,
                ["role"] = role
            });
        }

        change?.Invoke(manifest);
        fixture.Write(Library + "/ThirdParty.json", manifest.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        return (ThirdPartyManifest.Read(fixture.FilePath(Library)), mirror);
    }

    private static JsonArray Files(JsonObject manifest) => manifest["hosts"]![Host]!["files"]!.AsArray();

    private static JsonObject HostFile(JsonObject manifest, int index) => Files(manifest)[index]!.AsObject();

    private static ThirdPartyManifest Parse(TemporaryDirectory fixture, string name, string json)
    {
        fixture.Write($"Engine/Source/ThirdParty/{name}/ThirdParty.json", json);
        return ThirdPartyManifest.Read(fixture.FilePath($"Engine/Source/ThirdParty/{name}"));
    }
}
