using System.Text.Json.Nodes;
using Rocks.Build;
using Rocks.Tooling.Common;

/// <summary>
/// 파일 정체를 읽는 두 길(Docs/Design/UnityBuildPch.ko.md 4.6절)이 같은 값을 주는지와, 전원이 끊긴 뒤 막 쓴 출력을 정체로 믿지 않는지(4.7절)를 확인한다.
/// </summary>
internal static class FileIdentityTests
{
    public static void Run(string root, Action<string> pass)
    {
        string folder = Directory.CreateDirectory(Path.Combine(root, "file-identity")).FullName;
        CheckPaths(folder, pass);
        CheckFreshFile(Path.Combine(folder, "fresh.h"));
        CheckProbe(Directory.CreateDirectory(Path.Combine(folder, "probe")).FullName, pass);
        CheckTrees(Directory.CreateDirectory(Path.Combine(folder, "trees")).FullName, pass);
        CheckNativeRecords(Directory.CreateDirectory(Path.Combine(folder, "native")).FullName);
        CheckStepRecords(Directory.CreateDirectory(Path.Combine(folder, "steps")).FullName);
        pass("file identity: after a power loss, fresh outputs are hashed again and lost contents are found");
    }

    private static void CheckPaths(string folder, Action<string> pass)
    {
        string plain = Path.Combine(folder, "plain 한글.txt");
        File.WriteAllText(plain, "content");
        string empty = Path.Combine(folder, "empty.txt");
        File.WriteAllText(empty, "");
        string deep = Directory.CreateDirectory(Path.Combine(folder, new string('a', 120), new string('b', 120))).FullName;
        string distant = Path.Combine(deep, "long.txt");
        File.WriteAllText(distant, "long path");
        foreach (string file in new[] { plain, empty, distant, folder.Replace('\\', '/') + "/empty.txt" })
        {
            Check(FileIdentity.TryGet(file, out FileIdentity identity) && identity.FileId.Length != 0 && identity.Size == new FileInfo(file).Length, "identity of " + file);
        }

        Check(!FileIdentity.TryGet(folder, out _) && !FileIdentity.TryGet(Path.Combine(folder, "missing.txt"), out _), "a directory and a missing file have no identity");
        Check(FileIdentity.TryGet(plain, out FileIdentity before), "identity before the change");
        File.AppendAllText(plain, " more");
        Check(FileIdentity.TryGet(plain, out FileIdentity after) && after != before && after.FileId == before.FileId, "a changed file keeps its ID and changes its identity");
        CheckKeptTimes(folder);
        if (OperatingSystem.IsWindows())
        {
            CheckWindows(folder, plain, empty, distant, pass);
        }

        pass("file identity: files, long paths, directories and missing files");
    }

    // 빌드 입력의 해시도 방금 쓴 파일이면 기억하지 않는다. 시각을 앞날로 정해 시험의 빠르기와 상관없이 방금 쓴 것으로 만든다.
    private static void CheckFreshFile(string file)
    {
        DateTime written = DateTime.UtcNow.AddMinutes(1);
        File.WriteAllText(file, "first");
        File.SetLastWriteTimeUtc(file, written);
        string first = Fingerprints.FileHash(file);
        File.WriteAllText(file, "other");
        File.SetLastWriteTimeUtc(file, written);
        Check(Fingerprints.FileHash(file) != first, "a file rewritten with the same size and time right after it was hashed has a new hash");
    }

    // 크기·수정 시각·파일 ID를 그대로 두고 내용만 바꾼 입력이다. 기억한 해시가 나오면 그 파일을 다시 저장할 때까지 빌드가 낡은 결과를 쓴다. 기다리지 않아도
    // 확실하도록 첫 내용의 바뀐 시각이 지나간 뒤에 기억시키고, 기억한 것을 먼저 확인한다.
    private static void CheckKeptTimes(string folder)
    {
        string file = Path.Combine(folder, "kept.txt");
        string source = Path.Combine(folder, "source.txt");
        DateTime written = DateTime.UtcNow.AddDays(-1);
        foreach ((string change, Action<string> write) in new (string, Action<string>)[]
        {
            ("a copy over the file", content =>
            {
                File.WriteAllText(source, content);
                File.SetLastWriteTimeUtc(source, written);
                File.Copy(source, file, overwrite: true);
            }),
            ("an edit whose time is set back", content =>
            {
                File.WriteAllText(file, content);
                File.SetLastWriteTimeUtc(file, written);
            })
        })
        {
            write("first");
            FileStamp before = Fingerprints.Stamp(file) ?? throw new InvalidOperationException("the file has no stamp");
            // 방금 바뀐 파일은 수정 시각이 오래됐어도 기억하지 않는다.
            var cache = new FileHashCache();
            int computed = 0;
            string Hash(FileStamp stamp) => cache.Get(file, stamp, path =>
            {
                ++computed;
                return File.ReadAllText(path);
            }, _ => stamp);
            long now = OperatingSystem.IsWindows() ? DateTime.UtcNow.ToFileTimeUtc() : DateTime.UtcNow.Ticks;
            FileStamp fresh = before with { ChangedTicks = now + TimeSpan.TicksPerHour };
            Check(Hash(fresh) + Hash(fresh) == "firstfirst" && computed == 2, "a file that has just changed is not remembered although its modified time is old");
            FileStamp settled = before with { ChangedTicks = now - TimeSpan.TicksPerHour };
            Check(Hash(settled) + Hash(settled) == "firstfirst" && computed == 3, "a settled file is remembered");

            // 시각의 눈금이 지나도록 고칠 때까지 다시 쓴다(잠자는 시간에 기대지 않는다).
            FileStamp after;
            do
            {
                write("other");
                after = Fingerprints.Stamp(file)!.Value;
            }
            while (after.ChangedTicks == before.ChangedTicks);
            Check(after.Size == before.Size && after.ModifiedTicks == before.ModifiedTicks && after.FileId == before.FileId, change + " keeps the size, the time and the ID");
            Check(after != before, change + " is seen");
        }
    }

    // 열지 않고 묻는 답은 어떤 철자에서도 .NET의 답과 같아야 한다.
    private static void CheckProbe(string folder, Action<string> pass)
    {
        string file = Path.Combine(folder, "파일.txt");
        File.WriteAllText(file, "content");
        string child = Directory.CreateDirectory(Path.Combine(folder, "child")).FullName;
        string distant = Path.Combine(Directory.CreateDirectory(Path.Combine(folder, new string('a', 120), new string('b', 120))).FullName, "long.txt");
        File.WriteAllText(distant, "long path");
        List<string?> spellings = [null, "", " ", file, child, distant, Path.GetDirectoryName(distant), file.Replace('\\', '/'), file.ToUpperInvariant(), file + " ", file + ".", file + "/", child + "/",
            child + ".", child + "/../파일.txt", child + "/..", Path.Combine(folder, "missing"), Path.Combine(folder, "missing", "file"), Path.Combine(file, "under a file"), Path.GetPathRoot(folder),
            Path.GetRelativePath(Directory.GetCurrentDirectory(), file), ".", "..", "a\0b", "*", "NUL"];
        try
        {
            File.CreateSymbolicLink(Path.Combine(folder, "to file"), file);
            Directory.CreateSymbolicLink(Path.Combine(folder, "to folder"), child);
            File.CreateSymbolicLink(Path.Combine(folder, "to nothing"), Path.Combine(folder, "missing"));
            spellings.AddRange(new[] { "to file", "to folder", "to nothing" }.Select(name => Path.Combine(folder, name)));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Console.WriteLine("  path probe: symbolic links were not checked: " + error.Message);
        }

        foreach (string? path in spellings)
        {
            Check(PathProbe.IsFile(path) == File.Exists(path) && PathProbe.IsDirectory(path) == Directory.Exists(path), $"path probe of '{path}'");
            Check(path is null || !PathProbe.IsPlainEntry(path) || IsPlain(path), $"a plain entry is there and is no link: '{path}'");
        }

        if (OperatingSystem.IsWindows())
        {
            CheckJunctions(folder, child);
        }

        // 지우고 만든 것이 바로 보인다. 다른 프로그램이 연 채로 지운 파일도 .NET과 같은 답이다.
        string held = Path.Combine(folder, "held.txt");
        using (new FileStream(held, FileMode.Create, FileAccess.Write, FileShare.Delete))
        {
            File.Delete(held);
            Check(PathProbe.IsFile(held) == File.Exists(held), "a file deleted while it is open");
        }

        Check(!PathProbe.IsFile(held), "a deleted file that was open is gone");
        File.Delete(file);
        Check(!PathProbe.IsFile(file), "a deleted file is gone");
        Directory.CreateDirectory(file);
        Check(PathProbe.IsDirectory(file) && !PathProbe.IsFile(file), "a folder in the place of the file is seen");
        if (OperatingSystem.IsWindows() && PathProbe.TryStat(child, out _))
        {
            Check(PathProbe.IsPlainEntry(child), "an existing folder is known without opening it");
        }

        string made = Path.Combine(folder, "made", "inner");
        PathProbe.EnsureDirectory(made);
        PathProbe.EnsureDirectory(made);
        Check(Directory.Exists(made), "a missing folder is made with its parents and an existing one is kept");
        pass("path probe: the answers match File.Exists and Directory.Exists for every spelling");
    }

    // 있고 링크가 아닌가를 .NET에 묻는다.
    private static bool IsPlain(string path)
    {
        FileSystemInfo entry = Directory.Exists(path) ? new DirectoryInfo(path) : new FileInfo(path);
        return entry.Exists && entry.ResolveLinkTarget(returnFinalTarget: false) is null;
    }

    // 폴더 연결은 권한 없이 만들 수 있다. 가리키는 폴더가 없어져도 .NET과 같은 답이어야 한다.
    private static void CheckJunctions(string folder, string child)
    {
        string gone = Directory.CreateDirectory(Path.Combine(folder, "gone")).FullName;
        foreach ((string name, string target) in new[] { ("to child", child), ("to gone", gone) })
        {
            using var made = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe", ["/d", "/c", "mklink", "/J", Path.Combine(folder, name), target])
            { RedirectStandardOutput = true, UseShellExecute = false })!;
            made.StandardOutput.ReadToEnd();
            made.WaitForExit();
            Check(made.ExitCode == 0, "mklink /J " + name);
        }

        File.WriteAllText(Path.Combine(child, "inside.txt"), "inside");
        Directory.Delete(gone);
        foreach (string path in new[] { "to child", "to child/inside.txt", "to child/missing.txt", "to gone", "to gone/inside.txt" }.Select(name => Path.Combine(folder, name.Replace('/', '\\'))))
        {
            Check(PathProbe.IsFile(path) == File.Exists(path) && PathProbe.IsDirectory(path) == Directory.Exists(path), $"path probe through a junction: '{path}'");
            Check(!PathProbe.IsPlainEntry(path) || IsPlain(path), $"a plain entry through a junction: '{path}'");
        }

        Check(PathProbe.IsFile(Path.Combine(folder, "to child", "inside.txt")) && !PathProbe.IsFile(Path.Combine(folder, "to gone", "inside.txt")), "files through junctions");
        Directory.Delete(Path.Combine(folder, "to child"));
        Directory.Delete(Path.Combine(folder, "to gone"));
    }

    // 함께 읽어 둔 목록으로 연 파일은 폴더마다 읽은 것과 순서까지 같아야 한다.
    private static void CheckTrees(string folder, Action<string> pass)
    {
        foreach (string file in new[] { "b.h", "a.h", "B/b.h", "b-1/c.h", "b/d.hpp", "b/skip.txt", ".hidden/h.h", "copy/.git/x", "copy/c.h", "output/.native-build.lock", "output/o.h",
                     "cli/.rocks-invocation.lock", "cli/i.h", "out/target/g.h", "deep/1/2/3/4.h" })
        {
            string path = Path.Combine(folder, "root", file);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, file);
        }

        string root = Path.Combine(folder, "root");
        string exclude = Path.Combine(root, "out", "target");
        foreach (bool headersOnly in new[] { true, false })
        {
            foreach (string start in new[] { root, Path.Combine(root, "output"), exclude, Path.Combine(root, "copy") })
            {
                SourceTreeSnapshot ahead = Fingerprints.ReadAhead([start], headersOnly, exclude, root);
                string[] together = [.. Fingerprints.TreeFiles(start, headersOnly, exclude, root, ahead)];
                Check(together.Length != 0 && together.SequenceEqual(Fingerprints.TreeFiles(start, headersOnly, exclude, root)), $"listing {start} (headers only: {headersOnly})");
            }
        }

        string[] headers = [.. Fingerprints.TreeFiles(root, true, exclude, root).Select(path => Path.GetRelativePath(root, path).Replace('\\', '/'))];
        string[] expected = OperatingSystem.IsWindows() || OperatingSystem.IsMacOS() ? ["a.h", "b.h", "B/b.h", "B/d.hpp", "b-1/c.h", "deep/1/2/3/4.h"]
            : ["a.h", "b.h", "B/b.h", "b/d.hpp", "b-1/c.h", "deep/1/2/3/4.h"];
        Check(headers.Order(StringComparer.Ordinal).SequenceEqual(expected.Order(StringComparer.Ordinal)), "listed headers: " + string.Join(", ", headers));
        string digest = Fingerprints.Paths([root], true, exclude, root);
        Check(digest == Fingerprints.Paths([root], true, exclude, root, new FileDigests()), "the digest is the same with and without a memo");
        File.AppendAllText(Path.Combine(root, "deep", "1", "2", "3", "4.h"), " changed");
        Check(digest != Fingerprints.Paths([root], true, exclude, root), "a changed header changes the digest");
        try
        {
            Fingerprints.Paths([root, Path.Combine(root, "missing")], true, exclude, root);
            Check(false, "a missing input must be an error");
        }
        catch (FileNotFoundException)
        {
        }

        pass("input listing: folders read ahead give the same files in the same order");
    }

    private static void CheckWindows(string folder, string plain, string empty, string distant, Action<string> pass)
    {
        bool byName = FileIdentity.TryGetByName(plain, out _, out _);
        foreach (string file in new[] { plain, empty, WindowsPath.Extended(distant) })
        {
            Check(FileIdentity.TryGetByHandle(file, out FileIdentity handle, out long handleChanged) && handleChanged != 0, "identity by handle of " + file);
            Check(!byName || (FileIdentity.TryGetByName(file, out FileIdentity name, out long nameChanged) && name == handle && nameChanged == handleChanged), "both ways must agree on " + file);
        }

        // 쓰는 중이고 아직 닫지 않은 파일도 지금 크기를 준다. 디렉터리 열거는 옛 크기를 줄 수 있어 쓰지 않는다.
        string growing = Path.Combine(folder, "growing.txt");
        using (var stream = new FileStream(growing, FileMode.Create, FileAccess.Write, FileShare.None))
        {
            stream.Write(new byte[1000]);
            stream.Flush();
            Check(FileIdentity.TryGet(growing, out FileIdentity open) && open.Size == 1000, "a file open for writing gives its current size");
        }

        CheckLateDirectoryEntries(folder);

        string link = Path.Combine(folder, "link.txt");
        try
        {
            File.CreateSymbolicLink(link, plain);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // 링크를 만들 권한이 없는 계정이다(개발자 모드가 꺼진 PC).
            Console.WriteLine("  file identity: symbolic links were not checked: " + error.Message);
            return;
        }

        Check(!FileIdentity.TryGetByName(link, out _, out _) && FileIdentity.TryGet(link, out FileIdentity linked) && FileIdentity.TryGet(plain, out FileIdentity target) && linked == target,
            "a link has the identity of its target");
        pass("file identity: both Windows queries agree, open files and links " + (byName ? "included" : "included (query by name is missing on this Windows)"));
    }

    // 폴더 항목에 저장된 값은 늦게 바뀐다. 묻는 두 길이 파일 자체의 값을 주는지 본다: 하드 링크의 다른 이름으로 고친 파일, 크기가 같은 덮어쓰기, 닫은 직후.
    private static void CheckLateDirectoryEntries(string folder)
    {
        string name = Path.Combine(folder, "hard.txt");
        string other = Path.Combine(Directory.CreateDirectory(Path.Combine(folder, "other")).FullName, "hard.txt");
        File.WriteAllText(name, "first");
        Check(CreateHardLinkW(other, name, IntPtr.Zero), "a hard link can be created");
        foreach ((string content, string change) in new[] { ("other", "an overwrite of the same size"), ("a longer content", "an overwrite of another size") })
        {
            // 시계 한 눈금 안에 다시 쓰면 시각이 같을 수 있으므로 먼저 시각을 과거로 옮긴다.
            File.SetLastWriteTimeUtc(name, DateTime.UtcNow.AddDays(-1));
            Check(FileIdentity.TryGet(name, out FileIdentity before), "identity before " + change);
            File.WriteAllText(other, content);
            bool named = FileIdentity.TryGetByName(name, out FileIdentity byName, out _);
            Check(FileIdentity.TryGetByHandle(name, out FileIdentity byHandle, out _) && byHandle != before && byHandle.Size == content.Length, change + " through another hard link is seen by handle");
            Check(!named || byName == byHandle, change + " through another hard link is seen by name right after the close");
        }
    }

    [System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true, CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    [return: System.Runtime.InteropServices.MarshalAs(System.Runtime.InteropServices.UnmanagedType.Bool)]
    private static extern bool CreateHardLinkW(string link, string existing, IntPtr security);

    private static void CheckNativeRecords(string folder)
    {
        string output = Path.Combine(folder, "a.obj");
        var action = new NativeAction("a", "Fixture", "Archive", "tool", [], [output], [], [], [], [], []);
        CheckRecovery(output, Path.Combine(folder, "native-cache.json"), () =>
        {
            var store = new IncrementalStore(folder);
            store.Publish(action, "key");
            store.Save();
        }, () => new IncrementalStore(folder).IsCurrent(action, "key"));

        string records = Path.Combine(folder, "native-cache.json");
        File.SetLastWriteTimeUtc(records, DateTime.UnixEpoch);
        var unchanged = new IncrementalStore(folder);
        unchanged.Save();
        Check(File.GetLastWriteTimeUtc(records) == DateTime.UnixEpoch, "unchanged native records are not written again");
        unchanged.Forget("a");
        unchanged.Save();
        Check(new IncrementalStore(folder).Snapshot().Count == 0, "a dropped record is written");
    }

    private static void CheckStepRecords(string folder)
    {
        string output = Path.Combine(folder, "a.gen.h");
        string records = Path.Combine(folder, "meta-cache.json");
        StepKeyPart[] parts = [new("part", "1")];
        CheckRecovery(output, records, () =>
        {
            var store = new StepRecordStore(records);
            store.Put("a", new StepRecord(StepRecordStore.KeyOf(parts), parts, new Dictionary<string, StepOutput> { [output] = StepOutput.Measure(output) }, [], [], [], []));
            store.Save();
        }, () => new StepRecordStore(records).Judge("a", parts, new InputMemo()).Hit);

        // 의심한 출력을 다시 해시해 맞으면 기록을 고쳐 저장한다. 고치지 않으면 빌드마다 다시 해시한다.
        MoveBeforeBoot(records);
        var doubted = new StepRecordStore(records);
        Check(doubted.Get("a")!.Outputs[output].FileId.Length == 0, "an output of a doubted record has no identity");
        Check(doubted.Judge("a", parts, new InputMemo()).Hit, "a doubted output with the same contents is current");
        Check(doubted.Get("a")!.Outputs[output].FileId.Length != 0, "the judgement fills the identity again");
        doubted.Save();
        Check(new StepRecordStore(records).Get("a")!.Outputs[output].FileId.Length != 0, "the refreshed record is written");

        // 메타 stage의 파일은 실행마다 경로가 새로워 저장되는 해시 기억에 넣지 않는다.
        string staged = Path.Combine(Directory.CreateDirectory(Path.Combine(folder, FileHashCache.MetadataStage, "1")).FullName, "a.gen.h");
        File.WriteAllText(staged, "staged");
        Check(Fingerprints.FileHash(staged) == Fingerprints.ComputeFileHash(staged), "a staged file has its own hash");
        string remembered = FileHashCache.BuildInputs.Get(staged, Fingerprints.Stamp(staged)!.Value, _ => "computed", _ => null);
        Check(remembered == "computed", "a staged file is not remembered between builds");
    }

    // 출력을 기록한 뒤 크기·시각·파일 ID는 그대로 두고 내용만 0으로 바꾼다(전원이 끊겨 내용이 내려가지 않은 파일). 저장한 때를 이 PC를 켜기 전으로 옮긴
    // 기록만 그것을 찾아야 한다.
    private static void CheckRecovery(string output, string records, Action record, Func<bool> current)
    {
        File.WriteAllText(output, "object");
        record();
        Check(current(), "a fresh record is current: " + records);
        MoveBeforeBoot(records);
        Check(current(), "an output that was written completely stays current after a power loss: " + records);

        DateTime modified = File.GetLastWriteTimeUtc(output);
        using (var stream = new FileStream(output, FileMode.Open, FileAccess.Write))
        {
            stream.Write(new byte[stream.Length]);
        }

        File.SetLastWriteTimeUtc(output, modified);
        Check(!current(), "an output that lost its contents is not current: " + records);
        File.WriteAllText(output, "object");
    }

    private static void MoveBeforeBoot(string records)
    {
        long saved = DateTime.UtcNow.Ticks - TimeSpan.FromMilliseconds(Environment.TickCount64).Ticks - TimeSpan.FromHours(1).Ticks;
        JsonObject file = JsonNode.Parse(File.ReadAllText(records))!.AsObject();
        Check(file["SavedAt"]!.GetValue<long>() != 0, "records carry their time");
        Check(file["BootedAt"]!.GetValue<long>() != 0, "records carry the boot time");
        file["SavedAt"] = saved;
        foreach ((string _, JsonNode? action) in file[file.ContainsKey("Actions") ? "Actions" : "Records"]!.AsObject())
        {
            foreach ((string _, JsonNode? output) in action!["Outputs"]!.AsObject())
            {
                Check(output!["RecordedAt"]!.GetValue<long>() != 0, "outputs carry their time");
                output["RecordedAt"] = saved;
            }
        }

        File.WriteAllText(records, file.ToJsonString());
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException("File identity: " + message);
        }
    }
}
