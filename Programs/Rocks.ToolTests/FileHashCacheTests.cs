using System.Text;
using System.Text.Json.Nodes;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

/// <summary>
/// 파일 해시 기억의 저장(Docs/Design/UnityBuildPch.ko.md 4.7·4.8절)과 구간별 시간 요약(13.2절)의 시험이다. 인스턴스 둘이 나란히 도는 두 빌드를 대신한다.
/// </summary>
internal static class FileHashCacheTests
{
    // 도는 중에도 저장할 만큼의 항목 수다.
    private const int Many = 1000;

    public static void Register(TestSuite suite)
    {
        suite.Add("FileHashCache.RunningBuildsShareEntries", () =>
        {
            using TemporaryDirectory temporary = new();
            string store = temporary.FilePath("hashes.json");
            FileHashCache first = Attached(store);
            FileHashCache second = Attached(store);
            Hash(first, "few", "a");
            first.Share();
            Verify.That(!File.Exists(store), "A few entries must not be saved during the build");
            for (int index = 0; index < Many; ++index)
            {
                Hash(first, "file" + index, "a");
            }

            first.Share();
            Verify.Equal("b", Hash(second, "few", "b"), "An entry of the other build before the refresh");
            second.Refresh();
            Verify.Equal("a", Hash(second, "file1", "b"), "An entry of the other build after the refresh");
            Verify.Equal("b", Hash(second, "few", "c"), "The refresh must keep the entry this build added");

            // 둘 다 저장해도 서로의 항목을 잃지 않는다.
            Hash(second, "second", "b");
            second.Save();
            Hash(first, "first", "a");
            first.Save();
            FileHashCache next = Attached(store);
            Verify.Equal("abba", Hash(next, "first", "x") + Hash(next, "second", "x") + Hash(next, "few", "x") + Hash(next, "file2", "x"), "Merged entries");
        });
        // 같은 시계 눈금 안에 같은 크기로 다시 쓴 파일은 정체가 그대로다. 기억했으면 옛 해시가 나온다.
        suite.Add("FileHashCache.FreshFilesAreHashedAgain", () =>
        {
            var cache = new FileHashCache();
            // 시험이 느려도 오래된 파일이 되지 않게 앞날의 시각을 쓴다.
            var fresh = new FileStamp(1, DateTime.UtcNow.AddHours(1).Ticks, "");
            Verify.Equal("a", cache.Get("fresh", fresh, _ => "a", _ => fresh), "The first content");
            Verify.Equal("b", cache.Get("fresh", fresh, _ => "b", _ => fresh), "The content written in the same clock tick");
            Verify.Equal(("a", "a"), cache.GetDigests("pair", fresh, _ => ("a", "a"), _ => fresh), "The first digests");
            Verify.Equal(("b", "b"), cache.GetDigests("pair", fresh, _ => ("b", "b"), _ => fresh), "The digests of the same clock tick");
            var settled = new FileStamp(1, DateTime.UtcNow.AddHours(-1).Ticks, "");
            Verify.Equal("a", cache.Get("settled", settled, _ => "a", _ => settled), "An older file");
            Verify.Equal("a", cache.Get("settled", settled, _ => "b", _ => settled), "The remembered hash of an older file");
        });
        suite.Add("FileHashCache.UnchangedCacheIsNotWritten", () =>
        {
            using TemporaryDirectory temporary = new();
            string store = temporary.FilePath("hashes.json");
            FileHashCache first = Attached(store);
            Hash(first, "file", "a");
            first.Save();
            File.SetLastWriteTimeUtc(store, DateTime.UnixEpoch);
            FileHashCache second = Attached(store);
            Verify.Equal("a", Hash(second, "file", "b"), "The saved entry");
            second.Save();
            first.Save();
            Verify.Equal(DateTime.UnixEpoch, File.GetLastWriteTimeUtc(store), "Saving without a new entry must not touch the file");
        });
        suite.Add("FileHashCache.LockedStoreKeepsEntriesForTheNextSave", () =>
        {
            using TemporaryDirectory temporary = new();
            string store = temporary.FilePath("hashes.json");
            FileHashCache cache = Attached(store);
            for (int index = 0; index < Many; ++index)
            {
                Hash(cache, "file" + index, "a");
            }

            using (new FileStream(store + ".lock", FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None))
            {
                cache.Share();
                Verify.That(!File.Exists(store), "A locked store must not be written");
            }

            cache.Save();
            Verify.Equal("a", Hash(Attached(store), "file7", "b"), "An entry after the lock is gone");
        });
        suite.Add("FileHashCache.DamagedStoresAreDropped", () =>
        {
            using TemporaryDirectory temporary = new();
            string store = temporary.FilePath("hashes.json");
            FileHashCache cache = Attached(store);
            Hash(cache, "file", "aaaa");
            cache.Save();
            byte[] good = File.ReadAllBytes(store);
            // 해시 한 글자만 바뀌면 JSON은 멀쩡하다. 검사 합이 잡아야 한다.
            byte[] changed = Encoding.UTF8.GetBytes(Encoding.UTF8.GetString(good).Replace("aaaa", "aaab", StringComparison.Ordinal));
            foreach (byte[] damaged in new[] { changed, new byte[good.Length], good[..(good.Length / 2)], good[..10], [] })
            {
                File.WriteAllBytes(store, damaged);
                Verify.Equal("b", Hash(Attached(store), "file", "b"), $"An entry of a damaged store ({damaged.Length} bytes)");
            }
        });
        suite.Add("FileHashCache.UnreadableStoreIsNotReplaced", () =>
        {
            using TemporaryDirectory temporary = new();
            string store = temporary.FilePath("hashes.json");
            FileHashCache other = Attached(store);
            Hash(other, "other", "a");
            other.Save();
            FileHashCache cache;
            using (new FileStream(store, FileMode.Open, FileAccess.Read, FileShare.None))
            {
                cache = Attached(store);
                Hash(cache, "own", "b");
                cache.Save();
            }

            // 읽지 못한 파일을 빈 것으로 여기고 덮어쓰면 다른 빌드의 항목이 사라진다.
            cache.Save();
            FileHashCache next = Attached(store);
            Verify.Equal("ab", Hash(next, "other", "x") + Hash(next, "own", "x"), "Entries after the store could not be read for a while");
        });
        suite.Add("FileHashCache.OldFormatLeavesNativeOutputsBehind", () =>
        {
            using TemporaryDirectory temporary = new();
            string store = temporary.FilePath("hashes.json");
            static JsonObject Entry() => new()
            {
                ["Hash"] = "a",
                ["Normalized"] = null,
                ["Stamp"] = new JsonObject { ["Size"] = 1, ["ModifiedTicks"] = 1, ["FileId"] = "" }
            };
            File.WriteAllText(store, new JsonObject
            {
                ["Format"] = 2,
                ["Entries"] = new JsonObject
                {
                    [@"C:\out\obj\a.obj"] = Entry(),
                    ["C:/out/.metadata-stage/1/a.h"] = Entry(),
                    [@"C:\Source\objects\a.h"] = Entry()
                }
            }.ToJsonString());
            FileHashCache cache = Attached(store);
            Verify.Equal("bba", Hash(cache, @"C:\out\obj\a.obj", "b") + Hash(cache, "C:/out/.metadata-stage/1/a.h", "b") +
                Hash(cache, @"C:\Source\objects\a.h", "b"), "Entries taken from the old format");
        });
        suite.Add("FileHashCache.PowerLossDropsOnlyFreshEntries", () =>
        {
            using TemporaryDirectory temporary = new();
            string store = temporary.FilePath("hashes.json");
            // 형식 2는 때가 없어 그대로 믿는다. 형식 2의 자리에 때를 적어, 이 PC를 켜기 전에 저장한 파일을 만든다.
            long saved = DateTime.UtcNow.Ticks - TimeSpan.FromMilliseconds(Environment.TickCount64).Ticks - TimeSpan.FromHours(1).Ticks;
            JsonObject Entry(long recorded) => new()
            {
                ["Hash"] = "a",
                ["Normalized"] = null,
                ["RecordedAt"] = recorded,
                ["Stamp"] = new JsonObject { ["Size"] = 1, ["ModifiedTicks"] = 1, ["FileId"] = "" }
            };
            File.WriteAllText(store, new JsonObject
            {
                ["Format"] = 2,
                ["SavedAt"] = saved,
                ["Entries"] = new JsonObject
                {
                    ["fresh"] = Entry(saved - TimeSpan.FromMinutes(9).Ticks),
                    ["settled"] = Entry(saved - TimeSpan.FromMinutes(11).Ticks),
                    ["untimed"] = Entry(0)
                }
            }.ToJsonString());
            FileHashCache cache = Attached(store);
            Verify.Equal("baa", Hash(cache, "fresh", "b") + Hash(cache, "settled", "b") + Hash(cache, "untimed", "b"), "Entries after a power loss");
        });
        suite.Add("PowerLossCheck.NeedsABootAfterTheSave", () =>
        {
            long saved = DateTime.UtcNow.Ticks;
            long minute = TimeSpan.FromMinutes(1).Ticks;
            long booted = saved - 60 * minute;
            Verify.That(new PowerLossCheck(saved, booted, saved + 1).Doubts(saved), "A boot right after the save");
            Verify.That(new PowerLossCheck(saved, 0, saved + 1).Doubts(saved), "A boot after a save that has no boot time");
            Verify.That(!new PowerLossCheck(saved, 0, booted).Doubts(saved), "No boot after the save");
            Verify.That(!new PowerLossCheck(saved, booted, booted + 4 * minute).Doubts(saved), "The same boot after a small clock correction");
            Verify.That(new PowerLossCheck(saved, booted, saved - minute).Doubts(saved), "Another boot whose clock was set back");
            Verify.That(!new PowerLossCheck(saved, booted, saved + 1).Doubts(saved - 10 * minute), "An entry the disk had time to write");
            Verify.That(!new PowerLossCheck(0, 0, saved).Doubts(saved) && !new PowerLossCheck(saved, booted, saved + 1).Doubts(0), "Records without a time");
            Verify.That(!PowerLossCheck.Since(DateTime.UtcNow.Ticks, PowerLossCheck.BootTime).Doubts(DateTime.UtcNow.Ticks), "This boot is not after now");
        });
        suite.Add("BuildPhases.SummaryListsLongPhasesFirst", () =>
        {
            static EvidenceStep Step(string name, double seconds) => new(name, [name], 0, (long)(seconds * 1e9), "PASS", false);
            Verify.Equal("Build time: 124 s (native.stability-check 45 s, prepare.source-snapshot 12 s)", BuildPhases.Summary(TimeSpan.FromSeconds(124),
                [Step("prepare.source-snapshot", 12), Step("prepare.rules", 0.4), Step("native", 60), Step("native.stability-check", 45)]), "Long phases");
            Verify.Equal("Build time: 60 s (native 59 s)", BuildPhases.Summary(TimeSpan.FromSeconds(60), [Step("native", 59)]), "A native step without its parts");
            Verify.Equal("Build time: 60 s (metadata.modules 8 s, metadata.prepare 2 s)", BuildPhases.Summary(TimeSpan.FromSeconds(60),
                [Step("metadata.prepare", 2), Step("metadata.modules", 8), Step("metadata", 11)]), "A step with its parts");
            Verify.Equal("Build time: 1 s", BuildPhases.Summary(TimeSpan.FromSeconds(1), [Step("metadata", 0.9)]), "No long phase");
        });
    }

    private static FileHashCache Attached(string store)
    {
        var cache = new FileHashCache();
        cache.Attach(store);
        return cache;
    }

    // 정체가 늘 같은 파일이다. 기억한 값이 있으면 그것이, 없으면 computed가 나온다.
    private static string Hash(FileHashCache cache, string path, string computed)
    {
        var stamp = new FileStamp(1, 1, "");
        return cache.Get(path, stamp, _ => computed, _ => stamp);
    }
}
