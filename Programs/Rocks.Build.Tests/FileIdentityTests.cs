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
        if (OperatingSystem.IsWindows())
        {
            CheckWindows(folder, plain, empty, distant, pass);
        }

        pass("file identity: files, long paths, directories and missing files");
    }

    private static void CheckWindows(string folder, string plain, string empty, string distant, Action<string> pass)
    {
        bool byName = FileIdentity.TryGetByName(plain, out _);
        foreach (string file in new[] { plain, empty, WindowsPath.Extended(distant) })
        {
            Check(FileIdentity.TryGetByHandle(file, out FileIdentity handle), "identity by handle of " + file);
            Check(!byName || (FileIdentity.TryGetByName(file, out FileIdentity name) && name == handle), "both ways must agree on " + file);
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

        Check(!FileIdentity.TryGetByName(link, out _) && FileIdentity.TryGet(link, out FileIdentity linked) && FileIdentity.TryGet(plain, out FileIdentity target) && linked == target,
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
            bool named = FileIdentity.TryGetByName(name, out FileIdentity byName);
            Check(FileIdentity.TryGetByHandle(name, out FileIdentity byHandle) && byHandle != before && byHandle.Size == content.Length, change + " through another hard link is seen by handle");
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
        FileIdentity.TryGet(staged, out FileIdentity stage);
        string remembered = FileHashCache.BuildInputs.Get(staged, new FileStamp(stage.Size, stage.ModifiedTicks, stage.FileId), _ => "computed", _ => null);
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
