using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Rocks.MetaCompiler;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static class IdentityInventoryTests
{
    public static void Register(TestSuite suite, Options options)
    {
        suite.Add("IdentityInventory.RootManifestChangesSourceEvidence", () =>
        {
            using TemporaryDirectory temp = new();
            temp.Write("root.rocksids.json", "before");
            var before = SourceSnapshot.Capture(temp.Root);
            temp.Write("root.rocksids.json", "after");
            Verify.That(before != SourceSnapshot.Capture(temp.Root), "root identity manifest escaped source evidence");
            temp.Write("ProjectData/Schema/nested.rocksids.json", "before");
            var nested = SourceSnapshot.Capture(temp.Root);
            temp.Write("ProjectData/Schema/nested.rocksids.json", "after");
            Verify.That(nested != SourceSnapshot.Capture(temp.Root), "nested identity manifest escaped source evidence");
        });
        // 실행 산출물 폴더(.gitignore와 같은 고정 경로 — Docs/Design/SplashScreen 8.2절)의 파일은 소스 증거에 들지 않는다. 같은 이름의
        // 소스 폴더는 그대로 센다.
        suite.Add("SourceSnapshot.IgnoresRunOutputFoldersOnly", () =>
        {
            using TemporaryDirectory temp = new();
            temp.Write("Engine/Source/A.cpp", "a");
            temp.Write("Engine/Saved/Startup/StartupProfile.json", "1");
            temp.Write("Engine/Intermediate/AssetNuggets/00/x.rnug", "1");
            temp.Write("Saved/Startup/root.rocksids.json", "1");
            temp.Write("Engine/Source/Runtime/Engine/Public/Engine/Saved/SaveGame.h", "1");
            var before = SourceSnapshot.Capture(temp.Root);
            temp.Write("Engine/Saved/Startup/StartupProfile.json", "2");
            temp.Write("Engine/Intermediate/AssetNuggets/01/y.rnug", "2");
            temp.Write("Saved/Startup/root.rocksids.json", "2");
            Verify.That(before == SourceSnapshot.Capture(temp.Root), "run output folders changed source evidence");
            temp.Write("Engine/Source/Runtime/Engine/Public/Engine/Saved/SaveGame.h", "2");
            Verify.That(before != SourceSnapshot.Capture(temp.Root), "a source folder named Saved escaped source evidence");
        });
        // 나란히 읽어도 digest는 정렬한 경로 순서의 sha256(경로 NUL sha256(내용))이다. 기록된 옛 값과 견주므로 바뀌면 안 된다.
        suite.Add("SourceSnapshot.DigestFollowsSortedPaths", () =>
        {
            using TemporaryDirectory temp = new();
            var files = new SortedDictionary<string, string>(StringComparer.Ordinal) { ["global.json"] = "{}", ["Data/Deep/x.rocksids.json"] = "id" };
            for (int index = 0; index < 300; index++)
            {
                files[$"Engine/Source/M{index % 7}/Sub{index % 3}/F{index}.cpp"] = "content " + index;
            }

            using IncrementalHash expected = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            foreach ((string path, string content) in files)
            {
                temp.Write(path, content);
                expected.AppendData(Encoding.UTF8.GetBytes(path + "\0"));
                expected.AppendData(SHA256.HashData(File.ReadAllBytes(temp.FilePath(path))));
            }

            SourceSnapshot snapshot = SourceSnapshot.Capture(temp.Root);
            Verify.Equal(files.Count, snapshot.FileCount, "source file count");
            Verify.Equal(Convert.ToHexStringLower(expected.GetHashAndReset()), snapshot.Digest, "source digest");
        });
        // 메인 작업 사본 아래의 worktree는 다른 작업 사본이다. 거기서 고친 명세를 이 빌드의 소스 변경으로 보면 안 된다.
        suite.Add("SourceSnapshot.IgnoresNestedCheckouts", () =>
        {
            using TemporaryDirectory temp = new();
            temp.Write(".git/HEAD", "ref");
            temp.Write("Data/own.rocksids.json", "1");
            temp.Write(".claude/worktrees/other/.git", "gitdir: elsewhere");
            temp.Write(".claude/worktrees/other/a.rocksids.json", "1");
            temp.Write(".claude/worktrees/other/Engine/Source/b.rocksids.json", "1");
            SourceSnapshot before = SourceSnapshot.Capture(temp.Root);
            Verify.Equal(1, before.FileCount, "a nested checkout was counted");
            temp.Write(".claude/worktrees/other/Engine/Source/b.rocksids.json", "2");
            Verify.Equal(before, SourceSnapshot.Capture(temp.Root), "a nested checkout changed source evidence");
        });
        // 나란히 읽다가 난 오류도 묶음(AggregateException)이 아니라 원래 종류로 나온다. 부르는 쪽은 IOException을 잡아 증거에 적는다.
        suite.Add("SourceSnapshot.KeepsReadErrorType", () =>
        {
            using TemporaryDirectory temp = new();
            temp.Write("Engine/Source/A.cpp", "a");
            temp.Write("Engine/Source/B.cpp", "b");
            using FileStream locked = new(temp.FilePath("Engine/Source/B.cpp"), FileMode.Open, FileAccess.ReadWrite, FileShare.None);
            Exception? error = null;
            try
            {
                SourceSnapshot.Capture(temp.Root);
            }
            catch (Exception caught)
            {
                error = caught;
            }

            Verify.That(error is IOException, "a read error lost its type: " + error?.GetType().Name);
        });
        // 산출물 폴더가 .gitignore에만 있으면, 그 프로젝트를 쿠킹하는 동안 도는 빌드가 소스 변경으로 보고 실패한다.
        suite.Add("SourceSnapshot.RunOutputFoldersMatchGitIgnore", () =>
        {
            string[] ignored = File.ReadAllLines(Path.Combine(options.Root, ".gitignore"))
                .Select(line => line.Trim())
                .Where(line => line.StartsWith('/') && (line.EndsWith("/Saved/", StringComparison.Ordinal) ||
                    line.EndsWith("/Intermediate/", StringComparison.Ordinal)))
                .Select(line => line.Trim('/'))
                .Order(StringComparer.Ordinal)
                .ToArray();
            string[] listed = SourceSnapshot.RunOutputDirectories.Order(StringComparer.Ordinal).ToArray();
            Verify.That(ignored.SequenceEqual(listed),
                "run output folders differ from .gitignore: " + string.Join(", ", ignored.Except(listed).Concat(listed.Except(ignored))));
        });
        // 다른 프로그램이 스캔 중에 지운 폴더만 건너뛴다. 남아 있는 폴더의 오류와 다른 오류는 숨기지 않는다.
        suite.Add("SourceSnapshot.SkipsOnlyVanishedFolders", () =>
        {
            using TemporaryDirectory temp = new();
            string gone = temp.FilePath("gone");
            Verify.That(SourceSnapshot.VanishedDuringScan(new DirectoryNotFoundException(), gone), "a deleted folder stopped the scan");
            Verify.That(SourceSnapshot.VanishedDuringScan(new UnauthorizedAccessException(), gone), "a folder being deleted stopped the scan");
            Verify.That(!SourceSnapshot.VanishedDuringScan(new IOException(), gone), "another I/O error was hidden");
            Verify.That(!SourceSnapshot.VanishedDuringScan(new UnauthorizedAccessException(), temp.Root), "an inaccessible folder was hidden");
        });
        suite.Add("IdentityInventory.DetectsMissingRenamesAndDuplicateDefinitions", () =>
        {
            using TemporaryDirectory temp = new();
            string manifestPath = temp.FilePath("test.rocksids.json");
            StableIdManifest.Update(manifestPath, true, manifest =>
            {
                manifest.Register("type", "demo::Actor");
                manifest.Register("field", "demo::Actor::health");
                return 0;
            });
            var ids = StableIdManifest.Load(manifestPath);
            temp.Write("Actor.h", "// fixture\n");
            temp.Write("Other.h", "// another definition\n");
            string source = temp.FilePath("Actor.h"), other = temp.FilePath("Other.h");
            var type = new { kind = "type", name = "demo::Actor", id = ids.Resolve("type", "demo::Actor"), file = source, line = 1 };
            var field = new { kind = "field", name = "demo::Actor::health", id = ids.Resolve("field", "demo::Actor::health"), file = source, line = 2 };
            string first = temp.FilePath("first.json"), second = temp.FilePath("second.json");
            void Write(string path, params object[] declarations) => File.WriteAllText(path,
                JsonSerializer.Serialize(new { schema = 1, declarations }));
            Write(first, type, field);
            Write(second, type, field);
            Verify.Throws<InvalidDataException>(() => IdentityInventory.Verify(manifestPath, [first, second])); // 동일 선언의 중복 unit도 현재 거부
            Write(first, type);
            Verify.Throws<InvalidDataException>(() => IdentityInventory.Verify(manifestPath, [first]));
            Write(first, type, field);
            Write(second, new { kind = "type", name = "demo::Actor", id = type.id, file = other, line = 1 });
            Verify.Throws<InvalidDataException>(() => IdentityInventory.Verify(manifestPath, [first, second]));
            Write(second, new { kind = "type", name = "demo::Actor", id = field.id, file = source, line = 1 });
            Verify.Throws<InvalidDataException>(() => IdentityInventory.Verify(manifestPath, [first, second]));
            StableIdManifest.Update(manifestPath, false, manifest =>
            {
                manifest.Retire("field", "demo::Actor::health");
                return 0;
            });
            Write(first, type);
            IdentityInventory.Verify(manifestPath, [first]);
        });
    }
}
