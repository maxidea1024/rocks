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
