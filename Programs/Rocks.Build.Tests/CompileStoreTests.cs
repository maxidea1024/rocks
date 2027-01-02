using Rocks.Build;
using Rocks.Tooling.Common;

/// <summary>
/// 공유 컴파일 결과 저장소를 검사한다(Docs/Design/BuildReuse 3장, 5.1절 T3·T4). 저장소는 늘 시험의 임시 폴더다.
/// <list type="bullet">
/// <item>두 작업 사본: 받은 것, 받은 뒤의 지역 기록, 실행 파일과 PDB, 컴파일러의 글.</item>
/// <item>받으면 안 되는 경우: 바뀐 헤더, 먼저 찾아지는 새 헤더, PCH의 <c>__has_include</c> 답, 인자, 도는 중에 바뀐 입력.</item>
/// <item>헤더·생성 헤더·PCH 헤더·컴파일러가 바뀐 새 작업 사본의 object가 저장소 없이 지은 것과 byte까지 같다.</item>
/// <item>깨진 파일, 읽는 중의 삭제, IO 오류, 방식(read·verify)과 설정.</item>
/// <item>정리: 오래된 것, 후보 수, 크기, 다른 프로세스의 잠금.</item>
/// </list>
/// </summary>
internal static class CompileStoreTests
{
    public static async Task RunAsync(NativeBuildRequest request, string root, Action<string> pass)
    {
        string folder = Directory.CreateDirectory(Path.Combine(root, "store 저장소")).FullName;
        Settings(folder);
        pass("compile store settings: modes, limits, invalid values, the main workspace of a worktree");
        EntryFormat();
        pass("compile store entries: round trip, damaged header, body, key and size");
        Collects(Path.Combine(folder, "collect"));
        pass("compile store collection: retention, candidate limit, size limit, one shard at a time, lock held elsewhere");
        MetadataResults(Path.Combine(folder, "metadata"));
        pass("metadata results: moved to another worktree with its own paths, refused when they name the first one, damaged, changed or different");
        if (request.Toolchain.Platform != NativePlatform.Windows)
        {
            pass("compile store builds skipped (Windows clang-cl only)");
            return;
        }

        await SharesAcrossModulesAsync(request, folder);
        pass("compile store: a workspace with one more module restores what does not use it, but only after the module check is turned on");
        var near = new Workspace(request, Path.Combine(folder, "near"), Path.Combine(folder, "shared"));
        var far = new Workspace(request, Path.Combine(folder, "far 작업 사본"), Path.Combine(folder, "shared"));
        await SharesAsync(near, far);
        pass("compile store: a second workspace restores every compile, runs, debugs with its own paths and keeps a normal local record");
        await RefusesAsync(near, far);
        pass("compile store: changed headers, new earlier headers, PCH __has_include answers and arguments are compiled, not restored");
        await MatchesACleanBuildAsync(near, folder);
        pass("compile store: after a header, a generated header, the PCH header or the compiler changed, a new workspace gets the objects of a build without the store");
        await KeepsOwnPathsAsync(near);
        pass("compile store: an object that names its workspace is not shared");
        await SeparatesEnvironmentsAsync(near, folder);
        pass("compile store: another SDK version, include path or SDK header content is compiled, other environment variables do not matter");
        await UnstableAsync(request, folder);
        pass("compile store: a build whose inputs change while it runs publishes nothing");
        await DamageAsync(request, folder);
        pass("compile store: damaged or missing files, deletion while reading and file errors only cost a compile");
        await ModesAsync(request, folder);
        pass("compile store: read publishes nothing, verify reports a stored result that differs");
    }

    private static void Settings(string folder)
    {
        string main = Path.Combine(folder, "main");
        string tree = Path.Combine(main, "trees", "one");
        string own = Path.Combine(main, ".git", "worktrees", "one");
        Directory.CreateDirectory(own);
        Directory.CreateDirectory(tree);
        File.WriteAllText(Path.Combine(tree, ".git"), "gitdir: " + own.Replace('\\', '/') + "\n");
        File.WriteAllText(Path.Combine(own, "commondir"), "../..\n");
        string expected = Path.Combine(main, "out", "CompileStore");
        Check(CompileStoreSettings.DefaultDirectory(tree) == expected && CompileStoreSettings.DefaultDirectory(main) == expected,
            "a worktree must use the store of the main workspace: " + CompileStoreSettings.DefaultDirectory(tree));
        Check(!Fingerprints.IsUnder(CompileStoreSettings.DefaultDirectory(Path.Combine(folder, "plain")), folder), "a folder without git uses the user's data folder");
        Check(CompileStoreSettings.FromEnvironment(main, "off") is null && CompileStoreSettings.FromEnvironment(main, "on")!.Mode == CompileStoreMode.On &&
            CompileStoreSettings.FromEnvironment(main, "read")!.Mode == CompileStoreMode.Read &&
            CompileStoreSettings.FromEnvironment(main, "verify")!.Mode == CompileStoreMode.Verify, "modes");
        const long Gibibyte = 1L << 30;
        StoreSpace space = new(200 * Gibibyte, 2000 * Gibibyte);
        CompileStoreSettings room = new(expected, CompileStoreMode.On) { Space = _ => space };
        Check(room.MaximumBytes == 100 * Gibibyte && room.HasRoom() && !(room with { Space = _ => space with { Free = space.Free - 1 } }).HasRoom(), "a large drive keeps 200 GiB free");
        Check((room with { Space = _ => new(60 * Gibibyte, 300 * Gibibyte) }).HasRoom() && !(room with { Space = _ => new(59 * Gibibyte, 300 * Gibibyte) }).HasRoom(),
            "a small drive keeps a fifth free");
        Check((room with { MinimumFreeBytes = 0, Space = _ => default(StoreSpace) }).HasRoom() && (room with { Space = _ => null }).HasRoom(), "no minimum, and an unknown drive");
        Check(StoreSpace.Of(Path.Combine(folder, "not", "there")) is StoreSpace drive && drive.Free > 0 && drive.Total >= drive.Free, "the drive of a folder that does not exist yet");
        try
        {
            CompileStoreSettings.FromEnvironment(main, "ON");
        }
        catch (ArgumentException error) when (error.Message.Contains("--compile-store must be", StringComparison.Ordinal))
        {
            return;
        }

        throw new InvalidOperationException("an invalid mode must be rejected");
    }

    private static void EntryFormat()
    {
        string key = new('a', 64);
        var entry = new StoreEntry(key, true, [new("<R>/a.h", new('b', 64))], new(1, ["<R>/r.h"], new Dictionary<string, IReadOnlyList<string>> { ["x.h"] = ["<O>/x.h"] }),
            [new(0, new('c', 64), 5)], "out <R>\\a.cpp", "err");
        byte[] bytes = entry.Encode();
        StoreEntry read = StoreEntry.Decode(bytes, key) ?? throw new InvalidOperationException("an entry must read back");
        Check(read.Candidate == entry.Candidate && read.Outputs.SequenceEqual(entry.Outputs) && read.StdOut == entry.StdOut && read.WithPch, "entry round trip");
        Check((entry with { WithPch = false }).Candidate != entry.Candidate && (entry with { StdErr = "other" }).Candidate == entry.Candidate, "candidate names follow the inputs only");
        Check(StoreEntry.Decode(bytes, new('d', 64)) is null && StoreEntry.Decode(bytes.AsSpan(0, bytes.Length - 1), key) is null &&
            StoreEntry.Decode([], key) is null && StoreEntry.Decode(new byte[StoreEntry.MaximumBytes + 1], key) is null, "another key, a cut body, an empty and a huge file");
        for (int index = 0; index < bytes.Length; index += 7)
        {
            byte[] broken = [.. bytes];
            broken[index] ^= 1;
            Check(StoreEntry.Decode(broken, key) is null, "a changed byte must be noticed: " + index);
        }
    }

    private static void Collects(string folder)
    {
        var clock = new Clock { Now = new DateTimeOffset(2026, 6, 1, 0, 0, 0, TimeSpan.Zero) };
        var settings = new CompileStoreSettings(folder, CompileStoreMode.On) { Clock = clock, MaximumBytes = 256 * 1000 };
        var layout = new StoreLayout(folder);
        string Put(string path, int bytes, double ageHours)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllBytes(path, new byte[bytes]);
            File.SetLastWriteTimeUtc(path, clock.Now.UtcDateTime - TimeSpan.FromHours(ageHours));
            return path;
        }

        static string Hash(string shard, int number) => shard + number.ToString("x62", System.Globalization.CultureInfo.InvariantCulture);
        string key = Hash("00", 1);
        string[] candidates = [.. Enumerable.Range(0, 10).Select(index => Put(layout.Entry(key, Hash("00", index)), 1, index + 1))];
        string expired = Put(layout.Blob(Hash("00", 1)), 10, (24 * 14) + 1);
        string recent = Put(layout.Blob(Hash("00", 2)), 10, (24 * 14) - 1);
        string elsewhere = Put(layout.Blob(Hash("01", 1)), 10, 24 * 30);
        string leftover = Put(Path.Combine(layout.Temporary, "dead.tmp"), 10, 24 * 2);
        string writing = Put(Path.Combine(layout.Temporary, "busy.tmp"), 10, 1);
        // 처음에는 크기를 모르므로 모든 shard를 센다. 그 뒤로는 한 번에 하나다.
        var collector = new StoreCollector(layout, settings) { Budget = TimeSpan.Zero };
        Directory.CreateDirectory(layout.Root);
        using (new FileStream(layout.CollectLock, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None))
        {
            Check(collector.Run() is null && File.Exists(expired), "a store that another process collects is left alone");
        }

        Check(collector.Run() is > 0 && !File.Exists(expired) && File.Exists(recent) && File.Exists(elsewhere), "one shard at a time, old blobs only");
        Check(candidates.Count(File.Exists) == StoreCollector.MaximumCandidates && !File.Exists(candidates[9]) && !File.Exists(candidates[8]), "the newest candidates stay");
        Check(!File.Exists(leftover) && File.Exists(writing), "files of dead processes go after a day");
        Check(collector.Run() is not null && !File.Exists(elsewhere), "the next run takes the next shard");

        // 다시 재지 않은 shard는 넣은 양만큼 커진 것으로 본다. 그 합이 한도를 넘으면 시간 한도 안에서 모두 다시 잰다.
        new StoreCollector(layout, settings) { Budget = TimeSpan.FromMinutes(5) }.Run();
        string late = Put(layout.Blob(Hash("80", 1)), 10, 24 * 30);
        Check(new StoreCollector(layout, settings) { Budget = TimeSpan.FromMinutes(5) }.Run() is not null && File.Exists(late), "under the limit only one shard is read");
        long[] added = new long[StoreLayout.Shards];
        added[0x90] = settings.MaximumBytes + 1;
        new StoreCollector(layout, settings) { Budget = TimeSpan.FromMinutes(5) }.Run(added);
        Check(!File.Exists(late), "what a build added counts at once");

        // 쓰지 않은 지 오래된 옛 형식 판만 지운다.
        string old = Put(Path.Combine(folder, "v0", "collect.stamp"), 1, 24 * 30);
        string used = Put(Path.Combine(folder, "v2", "collect.stamp"), 1, 24);
        string other = Put(Path.Combine(folder, "vault", "collect.stamp"), 1, 24 * 30);
        collector.Run();
        Check(!Directory.Exists(Path.GetDirectoryName(old)) && File.Exists(used) && File.Exists(other), "unused old versions are removed");

        // 한도를 넘으면 시간 한도 안에서 모든 shard를 줄인다. 오래 쓰지 않은 것부터 지운다.
        string[] large = [.. Enumerable.Range(0, 200).SelectMany(shard => Enumerable.Range(1, 4).Select(number =>
            Put(layout.Blob(Hash(shard.ToString("x2", System.Globalization.CultureInfo.InvariantCulture), number)), 400, number)))];
        File.Delete(layout.CollectStamp);
        new StoreCollector(layout, settings) { Budget = TimeSpan.FromMinutes(5) }.Run();
        Check(large.Where(File.Exists).All(path => !path.EndsWith("4.blob", StringComparison.Ordinal)) && large.Count(File.Exists) == 400,
            "a shard over its share keeps its most recently used files: " + large.Count(File.Exists));

        string entry = Put(layout.Entry(key, Hash("00", 99)), 1, 1);
        using (new FileStream(layout.CollectLock, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None))
        {
            Check(settings.Clear() is null && File.Exists(entry), "a store that another process collects is not cleared");
        }

        Check(settings.Clear() is { Freed: > 400 * 400, Left: 0 } && !File.Exists(entry) && !large.Any(File.Exists), "clearing removes every result");
        Check(File.Exists(used) && File.Exists(other) && !File.Exists(layout.CollectStamp), "clearing leaves other versions and files alone");
    }

    private static void MetadataResults(string folder)
    {
        var settings = new CompileStoreSettings(Path.Combine(folder, "store"), CompileStoreMode.On) { MinimumFreeBytes = 0 };
        string near = Path.Combine(folder, "near");
        string far = Path.Combine(folder, "far 사본");
        string nearOut = Path.Combine(near, "out", "one-debug");
        string farOut = Path.Combine(far, "out", "other-debug");
        string temporary = Path.Combine(folder, "pack.tmp");
        static string Inventory(string root) => "{\n  \"file\": \"" + System.Text.Json.JsonEncodedText.Encode(Path.Combine(root, "a", "A.h")) + "\"\n}\n";
        static string Write(string path, string text)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, text);
            return path;
        }

        string header = Write(Path.Combine(nearOut, "Generated", "M", "A.generated.h"), "#pragma once\n// <R>\n");
        string inventory = Write(Path.Combine(nearOut, "Metadata", "M.inventory.json"), Inventory(near));
        string probe = Write(Path.Combine(near, "a", "A.h"), "");
        Write(Path.Combine(far, "a", "A.h"), "");
        MetadataResultStore first = MetadataResultStore.Open(settings, near, nearOut)!;
        MetadataResultStore second = MetadataResultStore.Open(settings, far, farOut)!;
        Check(MetadataResultStore.Open(null, near, nearOut) is null && MetadataResultStore.Open(settings with { Mode = CompileStoreMode.Off }, near, nearOut) is null, "no store");
        string key = MetadataResultStore.KeyOf(new[] { "--input", probe }.Select(first.Normalize));
        Check(key == MetadataResultStore.KeyOf(new[] { "--input", Path.Combine(far, "a", "A.h") }.Select(second.Normalize)), "the same input has the same key in both worktrees");

        string? Add(MetadataResultStore store, string name, string stdout = "")
        {
            string[] files = [header, inventory];
            return store.Add(name, key, [.. files.Select(path => new MetadataResultFile(path, path))], files.ToDictionary(path => path, Hashing.Sha256File),
                new(stdout, "", [probe]), temporary);
        }

        string staged = Path.Combine(folder, "staged");
        MetadataResult? Restore() => second.Restore(key, temporary, path => Path.Combine(staged, Path.GetRelativePath(farOut, path)));
        Check(Restore() is null && Add(first, "M", "note " + probe + "\n") is null && first.Published == 1, "publish");
        MetadataResult result = Restore() ?? throw new InvalidOperationException("the second worktree must find the result");
        Check(result.StdOut == "note " + Path.Combine(far, "a", "A.h") + "\n" && result.Probes.Single() == Path.Combine(far, "a", "A.h"), "messages and probes name the second worktree");
        Check(File.ReadAllText(Path.Combine(staged, "Metadata", "M.inventory.json")) == Inventory(far) &&
            File.ReadAllText(Path.Combine(staged, "Generated", "M", "A.generated.h")) == File.ReadAllText(header), "the inventory is rewritten, other files are not");
        Check(second.Restore(key, temporary, _ => null) is null && !File.Exists(temporary), "an unknown place refuses the result");
        Check(Restore() is null, "a refused result is removed");

        // 확인했던 헤더가 여기 없으면 받지 않는다.
        Add(first, "M");
        File.Delete(Path.Combine(far, "a", "A.h"));
        Check(Restore() is null, "a missing probed header");
        Write(Path.Combine(far, "a", "A.h"), "");
        Check(Restore() is not null, "the entry was kept");
        string blob = Directory.GetFiles(settings.Directory, "*.blob", SearchOption.AllDirectories).Single();
        File.WriteAllBytes(blob, File.ReadAllBytes(blob)[..^1]);
        Check(Restore() is null && second.Errors == 0, "a damaged result");

        // 작업 사본의 자리를 담은 생성물은 넣지 않는다. 역슬래시는 Windows에서만 구분자라 그 플랫폼의 구분자를 쓴다.
        int before = first.Published;
        foreach (string text in new[] { near + Path.DirectorySeparatorChar + "x.h", near.Replace('\\', '/') + "/x.h", "out/one-debug/x.h" })
        {
            string original = File.ReadAllText(header);
            File.WriteAllText(header, "// " + text);
            Check(Add(first, "M")?.Contains("A.generated.h names this worktree", StringComparison.Ordinal) == true, "a result that names its worktree: " + text);
            File.WriteAllText(header, original);
        }

        // 잰 뒤에 바뀐 파일이다.
        Dictionary<string, string> hashes = new() { [header] = Hashing.Sha256File(header) };
        string kept = File.ReadAllText(header);
        File.AppendAllText(header, "x");
        Check(first.Add("M", key, [new(header, header)], hashes, new("", "", []), temporary) is null && first.Published == before, "a file that changed after it was measured");

        // 같은 key인데 내용이 다르다.
        File.WriteAllText(header, kept);
        Add(first, "M");
        MetadataResultStore verifier = MetadataResultStore.Open(settings with { Mode = CompileStoreMode.Verify }, near, nearOut)!;
        Add(verifier, "M");
        Check(!verifier.Restores && verifier.Compared == 1 && verifier.Differences.Count == 0, "verify agrees");
        File.WriteAllText(header, kept + "y");
        Add(verifier, "M");
        Check(verifier.Compared == 2 && verifier.Differences.ContainsKey("M"), "verify notices a different result");
    }

    private static async Task SharesAsync(Workspace near, Workspace far)
    {
        NativeBuildResult first = await near.BuildAsync();
        int compiles = first.Actions.Count(action => action.Kind == "Compile");
        Check(first.RestoredActions == 0 && first.CompileStore!.Published == compiles, "the first build publishes its compiles: " + first.CompileStore!.Summary(CompileStoreMode.On));

        NativeBuildResult second = await far.BuildAsync();
        Check(second.RestoredActions == compiles && !second.Actions.Any(action => action.Kind == "Compile" && action.Executed) && second.CompileStore!.Published == 0,
            "the second workspace restores every compile: " + second.CompileStore!.Summary(CompileStoreMode.On));
        foreach (NativeActionResult action in first.Actions.Where(action => action.Kind == "Compile"))
        {
            NativeActionResult other = second.Actions.Single(candidate => candidate.Id == action.Id);
            Check(File.ReadAllBytes(action.OutputPath).AsSpan().SequenceEqual(File.ReadAllBytes(other.OutputPath)), "restored bytes of " + action.Id);
            // 의존 기록은 이 작업 사본의 경로다.
            IReadOnlyList<DependencyEntry> record = DependencyRecord.Read(other.OutputPath + DependencyRecord.Extension)!;
            IReadOnlyList<DependencyEntry> original = DependencyRecord.Read(action.OutputPath + DependencyRecord.Extension)!;
            Check(record.Count == original.Count && record.All(entry => File.Exists(entry.Path) && !Fingerprints.IsUnder(entry.Path, near.Root)),
                "the dependency record of " + action.Id + " names this workspace's files");
        }

        string executable = second.ModuleOutputs["WorkspaceApp"];
        ProcessResult run = await ProcessRunner.RunAsync(new(executable, [], far.Root, far.Request.Toolchain.Environment));
        Check(run.ExitCode == 0, "the linked program runs: " + run.ExitCode);
        string message = second.Actions.Where(action => action.Restored).Select(action => action.StdOut + action.StdErr).Single(text => text.Contains("store fixture", StringComparison.Ordinal));
        Check(message.Contains(Path.Combine(far.Root, "lib", "defined.cpp"), StringComparison.OrdinalIgnoreCase) && !message.Contains(near.Root, StringComparison.OrdinalIgnoreCase),
            "compiler messages are repeated with this workspace's paths: " + message);

        NativeBuildResult third = await far.BuildAsync();
        Check(third.ExecutedActions == 0 && third.RestoredActions == 0, "a restored result is current in the next build");
    }

    private static async Task RefusesAsync(Workspace near, Workspace far)
    {
        // 공유한 헤더를 바꾸면 그것을 연 단위만 컴파일하고, 되돌리면 전의 결과를 다시 받는다.
        string inline = Path.Combine(far.Root, "lib", "Inline.h");
        string original = File.ReadAllText(inline);
        File.WriteAllText(inline, original + "inline int Changed() noexcept { return 1; }\n");
        NativeBuildResult changed = await far.BuildAsync();
        Check(Compiled(changed).Length == 3 && changed.RestoredActions == 0 && changed.CompileStore!.Published == 3, "only the units that open the header are compiled: " + changed.CompileStore!.Summary(CompileStoreMode.On));
        File.WriteAllText(inline, original);
        NativeBuildResult back = await far.BuildAsync();
        Check(Compiled(back).Length == 0 && back.RestoredActions == 3, "the earlier result is found again: " + back.CompileStore!.Summary(CompileStoreMode.On));

        // 새 작업 사본에 먼저 찾아지는 헤더가 있으면 연 파일이 모두 같아도 받지 않는다.
        Workspace shadowed = far.Another("shadowed");
        File.Copy(Path.Combine(shadowed.Root, "out", "preset", "Generated", "Made.h"), Path.Combine(shadowed.Root, "lib", "Made.h"));
        NativeBuildResult hidden = await shadowed.BuildAsync();
        Check(Compiled(hidden).Length == 3 && hidden.CompileStore!.IncludeMisses == 3, "an earlier header of the same name is noticed: " + hidden.CompileStore!.Summary(CompileStoreMode.On));

        // PCH 헤더가 __has_include로 묻는 파일이 생기면 PCH의 뜻이 달라진다. 소비 단위가 연 파일은 그대로다.
        Workspace optional = far.Another("optional");
        File.WriteAllText(Path.Combine(optional.Root, "lib", "Optional.h"), "");
        NativeBuildResult asked = await optional.BuildAsync();
        string[] plain = [.. Compiled(asked).Select(action => action.Module)];
        Check(plain.Length == 2 && asked.CompileStore!.Absent == 2, "consumers of a different PCH are compiled: " + asked.CompileStore!.Summary(CompileStoreMode.On));

        Workspace defined = far.Another("defined");
        defined.Change(module => module.Name == "WorkspaceLib" ? module with { PrivateDefines = ["STORE_FIXTURE=1"] } : module);
        NativeBuildResult other = await defined.BuildAsync();
        Check(Compiled(other).All(action => action.Module == "WorkspaceLib") && Compiled(other).Length == other.Actions.Count(action => action.Kind == "Compile" && action.Module == "WorkspaceLib"),
            "a changed definition is another key: " + other.CompileStore!.Summary(CompileStoreMode.On));
        Check((await near.BuildAsync()).ExecutedActions == 0, "other workspaces do not disturb the first one");
    }

    // 저장소에 다른 입력의 결과가 가득할 때 새 작업 사본을 짓는다. 몇 개를 받았는지만 보지 않고, 저장소 없이 지은 같은 작업 사본과 object의 byte를 견준다.
    private static async Task MatchesACleanBuildAsync(Workspace near, string folder)
    {
        NativeBuildResult published = await near.BuildAsync();
        int compiles = published.Actions.Count(action => action.Kind == "Compile");

        async Task Expect(string name, Action<Workspace> change, int compiled, bool different, string what)
        {
            Workspace shared = near.Another(name);
            change(shared);
            NativeBuildResult result = await shared.BuildAsync();
            Workspace clean = near.Another(name + " clean");
            change(clean);
            clean.Mode = CompileStoreMode.Off;
            NativeBuildResult expected = await clean.BuildAsync();
            Check(expected.CompileStore is null, "the comparison build must not use the store");
            Check(Compiled(result).Length == compiled && result.RestoredActions == compiles - compiled, $"{what}: {result.CompileStore!.Summary(CompileStoreMode.On)}");
            int changed = 0;
            foreach (NativeActionResult action in expected.Actions.Where(action => action.Kind == "Compile"))
            {
                byte[] wanted = File.ReadAllBytes(action.OutputPath);
                Check(File.ReadAllBytes(result.Actions.Single(other => other.Id == action.Id).OutputPath).AsSpan().SequenceEqual(wanted), $"{what}: {action.Id} differs from a build without the store");
                changed += File.ReadAllBytes(published.Actions.Single(other => other.Id == action.Id).OutputPath).AsSpan().SequenceEqual(wanted) ? 0 : 1;
            }

            // 입력을 바꾼 것이 object를 실제로 바꿨어야 옛 결과를 받은 것을 알아볼 수 있다.
            Check(changed != 0 == different, $"{what}: {changed} objects differ from the published ones");
        }

        static void Edit(Workspace workspace, string relative, string from, string to)
        {
            string path = Path.Combine(workspace.Root, relative);
            string text = File.ReadAllText(path);
            Check(text.Contains(from, StringComparison.Ordinal), "fixture text: " + relative);
            File.WriteAllText(path, text.Replace(from, to, StringComparison.Ordinal));
        }

        await Expect("same", _ => { }, 0, false, "nothing changed");
        await Expect("header", workspace => Edit(workspace, Path.Combine("lib", "Inline.h"), "return __FILE__;", "return \"header\";"), 3, true, "a header changed");
        await Expect("generated", workspace => Edit(workspace, Path.Combine("out", "preset", "Generated", "Made.h"), "return __FILE__;", "return \"generated\";"), 3, true,
            "a generated header changed");
        await Expect("pch header", workspace => Edit(workspace, Path.Combine("lib", "Lib.h"), "double weight;", "double weight; double height = 0;"), 2, true, "the PCH header changed");

        // 컴파일러의 판이 다르면 모두 컴파일한다. 같은 컴파일러를 이름만 바꿔 쓰므로 object는 같다.
        NativeToolchain toolchain = near.Request.Toolchain;
        await Expect("version", workspace => workspace.Use(toolchain with { Identity = toolchain.Identity + " other version" }), compiles, false, "the compiler has another version");
        // 판의 이름과 자리는 같은데 툴체인 파일의 내용만 바뀐 경우다.
        string part = Path.Combine(folder, "toolchain part.bin");
        File.WriteAllText(part, "first");
        NativeToolchain extended = toolchain with { FingerprintPaths = [.. toolchain.FingerprintPaths, part] };
        Workspace before = near.Another("toolchain before");
        before.Use(extended);
        Check(Compiled(await before.BuildAsync()).Length == compiles, "an unknown toolchain file is another toolchain");
        await Expect("toolchain same", workspace => workspace.Use(extended), 0, false, "the same toolchain files");
        File.WriteAllText(part, "other!");
        await Expect("toolchain after", workspace => workspace.Use(extended), compiles, false, "a toolchain file changed in place");
    }

    // 작업 사본의 경로가 글자로 든 object는 넣지 않는다. 정의와 인자에 든 절대 경로는 빌드가 처음에 거부하므로(BuildInfoTests) 소스에 적어 만든다.
    private static async Task KeepsOwnPathsAsync(Workspace near)
    {
        foreach ((string name, string prefix, string separator) in new[] { ("slashes", "", "/"), ("escaped", "", @"\\"), ("wide", "u", @"\\") })
        {
            Workspace workspace = near.Another("names itself " + name);
            string text = workspace.Root.Replace(@"\", separator, StringComparison.Ordinal);
            File.AppendAllText(Path.Combine(workspace.Root, "lib", "defined.cpp"), $"extern const void* const StoreRoot;\nconst void* const StoreRoot = {prefix}\"{text}\";\n");
            NativeBuildResult first = await workspace.BuildAsync();
            Check(first.CompileStore!.Refused == 1 && first.CompileStore.Published == 0, name + ": an object that names its workspace is not published: " +
                first.CompileStore.Summary(CompileStoreMode.On));
            Directory.Delete(workspace.Request.OutputDirectory + Path.DirectorySeparatorChar + "obj", true);
            Check(Compiled(await workspace.BuildAsync()).Length == 1, name + ": it is compiled again");
        }
    }

    private static async Task SeparatesEnvironmentsAsync(Workspace near, string folder)
    {
        NativeToolchain toolchain = near.Request.Toolchain;
        NativeToolchain With(string name, string value) => toolchain with
        {
            Environment = new Dictionary<string, string?>(toolchain.Environment.Where(pair => !string.Equals(pair.Key, name, StringComparison.OrdinalIgnoreCase)), StringComparer.OrdinalIgnoreCase)
            {
                [name] = value
            }
        };
        string include = toolchain.Environment.First(pair => string.Equals(pair.Key, "INCLUDE", StringComparison.OrdinalIgnoreCase)).Value!;
        string sdk = Directory.CreateDirectory(Path.Combine(folder, "extra sdk")).FullName;
        File.WriteAllText(Path.Combine(sdk, "StoreSdk.h"), "#pragma once\n#define STORE_SDK 1\n");

        async Task<NativeBuildResult> Build(string name, NativeToolchain used, string text = "")
        {
            Workspace workspace = near.Another(name);
            File.AppendAllText(Path.Combine(workspace.Root, "lib", "defined.cpp"), text);
            workspace.Use(used);
            return await workspace.BuildAsync();
        }

        NativeBuildResult same = await Build("environment same", toolchain);
        int compiles = same.Actions.Count(action => action.Kind == "Compile");
        Check(Compiled(same).Length == 0, "the same environment: " + same.CompileStore!.Summary(CompileStoreMode.On));
        Check(Compiled(await Build("environment free", With("ROCKS_STORE_FIXTURE", "other"))).Length == 0, "a variable that compilers do not read");
        Check(Compiled(await Build("environment sdk", With("WindowsSDKVersion", @"10.0.1.0\"))).Length == compiles, "another SDK version");
        // 툴체인 탐지처럼 INCLUDE의 폴더를 지문에도 넣는다.
        NativeToolchain extended = With("INCLUDE", include.TrimEnd(';') + ";" + sdk) with { FingerprintPaths = [.. toolchain.FingerprintPaths, sdk] };
        Check(Compiled(await Build("environment include", extended)).Length == compiles, "another include path");

        // SDK의 판과 자리는 같은데 헤더의 내용만 바뀐 경우다.
        const string Uses = "#include <StoreSdk.h>\nextern const int StoreSdk;\nconst int StoreSdk = STORE_SDK;\n";
        Check(Compiled(await Build("sdk header one", extended, Uses)).Length == 1, "a new source");
        Check(Compiled(await Build("sdk header two", extended, Uses)).Length == 0, "the same SDK header");
        File.WriteAllText(Path.Combine(sdk, "StoreSdk.h"), "#pragma once\n#define STORE_SDK 2\n");
        NativeBuildResult changed = await Build("sdk header three", extended, Uses);
        Check(Compiled(changed).Length == compiles, "a changed SDK header: " + changed.CompileStore!.Summary(CompileStoreMode.On));
    }

    private static async Task UnstableAsync(NativeBuildRequest request, string folder)
    {
        string store = Path.Combine(folder, "unstable store");
        var project = new Workspace(request, Path.Combine(folder, "unstable"), store);
        string header = Path.Combine(project.Root, "lib", "Inline.h");
        string original = File.ReadAllText(header);
        int compiled = 0;
        NativeBuildResult result = await new NativeBuildEngine().BuildAsync(project.Request with
        {
            RunProcess = async (spec, stop) =>
            {
                ProcessResult made = await ProcessRunner.RunAsync(spec, stop);
                if (Interlocked.Increment(ref compiled) == 2)
                {
                    File.WriteAllText(header, original + "// changed\n");
                }

                return made;
            }
        });
        Check(!result.Succeeded && result.CompileStore!.Published == 0 && !Directory.Exists(Path.Combine(store, StoreLayout.Version, "entries")), "nothing may be published: " + result.Failure);
        File.WriteAllText(header, original);
        Check((await project.BuildAsync()).CompileStore!.Published > 0, "the next stable build publishes");
    }

    private static async Task DamageAsync(NativeBuildRequest request, string folder)
    {
        string store = Path.Combine(folder, "damaged store");
        var first = new Workspace(request, Path.Combine(folder, "damaged"), store);
        int compiles = (await first.BuildAsync()).Actions.Count(action => action.Kind == "Compile");
        string[] Blobs() => Directory.GetFiles(Path.Combine(store, StoreLayout.Version, "blobs"), "*", SearchOption.AllDirectories);
        string[] Entries() => Directory.GetFiles(Path.Combine(store, StoreLayout.Version, "entries"), "*", SearchOption.AllDirectories);
        int number = 0;
        async Task Expect(Action damage, int restored, string what)
        {
            damage();
            Workspace next = first.Another("damaged " + number++);
            NativeBuildResult result = await next.BuildAsync();
            Check(result.RestoredActions == restored && Compiled(result).Length == compiles - restored, what + ": " + result.CompileStore!.Summary(CompileStoreMode.On));
            // 깨진 것을 지우고 새 결과를 넣었으므로 다음에는 모두 받는다.
            NativeBuildResult after = await first.Another("repaired " + number++).BuildAsync();
            Check(after.RestoredActions == compiles, what + ", then repaired: " + after.CompileStore!.Summary(CompileStoreMode.On));
        }

        void Flip(string path)
        {
            byte[] bytes = File.ReadAllBytes(path);
            bytes[bytes.Length / 2] ^= 1;
            File.WriteAllBytes(path, bytes);
        }

        await Expect(() => Flip(Blobs()[0]), compiles - 1, "a changed byte in an output");
        await Expect(() => File.WriteAllBytes(Blobs()[0], File.ReadAllBytes(Blobs()[0])[..^1]), compiles - 1, "a cut output");
        await Expect(() => File.Delete(Blobs()[0]), compiles - 1, "a missing output");
        await Expect(() => Flip(Entries()[0]), compiles - 1, "a damaged entry");
        await Expect(() => File.WriteAllText(Entries()[0], ""), compiles - 1, "an empty entry");
        // 읽는 중에 정리가 지워도 그 읽기는 끝까지 간다.
        NativeBuildResult reading = await first.Another("deleted").BuildAsync(new() { BlobOpened = File.Delete });
        Check(reading.RestoredActions == compiles && Blobs().Length == 0, "deletion while reading: " + reading.CompileStore!.Summary(CompileStoreMode.On));
        await Expect(() => { }, 0, "every output was deleted");

        NativeBuildResult failing = await first.Another("failing").BuildAsync(new() { Access = path => throw new IOException("fixture: " + path) });
        Check(failing.RestoredActions == 0 && failing.CompileStore!.Errors >= compiles && failing.CompileStore.Published == 0, "file errors must not fail the build");
        NativeBuildResult denied = await first.Another("denied").BuildAsync(new() { EntryReady = _ => throw new UnauthorizedAccessException("fixture") });
        Check(denied.RestoredActions == compiles && denied.CompileStore!.Errors == 0, "a build that restores everything writes nothing");
        // 드라이브가 차 가면 새 것은 넣지 않고, 이미 있는 것은 계속 받는다.
        Workspace full = first.Another("low space");
        full.Limit(_ => new(1, 1000));
        File.AppendAllText(Path.Combine(full.Root, "lib", "single.cpp"), "int LowSpace() noexcept { return 7; }\n");
        NativeBuildResult low = await full.BuildAsync();
        Check(low.RestoredActions == compiles - 1 && low.CompileStore!.Published == 0 && low.CompileStore.Errors == 0, "a drive with little space: " + low.CompileStore!.Summary(CompileStoreMode.On));
        // 저장소 자리에 파일이 있어도 빌드는 된다.
        string blocked = Path.Combine(folder, "blocked store");
        File.WriteAllText(blocked, "");
        NativeBuildResult without = await new Workspace(request, Path.Combine(folder, "blocked"), blocked).BuildAsync();
        Check(without.CompileStore!.Errors > 0 && without.CompileStore.Published == 0, "a store that cannot be created");
    }

    private static async Task SharesAcrossModulesAsync(NativeBuildRequest request, string folder)
    {
        var first = new Workspace(request, Path.Combine(folder, "modules"), Path.Combine(folder, "module store"));

        // PCH를 쓰지 않는 모듈이다. grown이면 새 모듈 Extra에 의존한다. asks.cpp만 그 매크로를 묻는다.
        Workspace Make(string name, bool grown, NativeModuleReuse reuse, CompileStoreMode mode)
        {
            Workspace workspace = first.Another(name);
            string At(string relative, string text)
            {
                string path = Path.Combine(workspace.Root, relative);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                File.WriteAllText(path, text);
                return path;
            }

            string single = Path.Combine(workspace.Root, "lib", "single.cpp");
            File.WriteAllText(single, "#include <Lib.h>\n" + File.ReadAllText(single));
            string asks = At("lib/asks.cpp", "#ifdef ROCKS_EXTRA_API\nint Asks() noexcept { return 1; }\n#else\nint Asks() noexcept { return 2; }\n#endif\n");
            string extra = At("extra/extra.cpp", "#include <extra.h>\nint Extra() noexcept { return 3; }\n");
            string header = At("extra/pub/extra.h", "#pragma once\nROCKS_EXTRA_API int Extra() noexcept;\n");
            workspace.Add(new NativeModuleInput { Name = "Extra", Sources = [extra], PublicIncludeDirectories = [Path.GetDirectoryName(header)!] });
            workspace.Change(module => module.Name != "WorkspaceLib" ? module : module with
            {
                Sources = [.. module.Sources, asks],
                Unity = UnityMode.Off,
                PrivatePchHeader = null,
                PrivateDependencies = grown ? [.. module.PrivateDependencies, "Extra"] : module.PrivateDependencies
            });
            workspace.Reuse = reuse;
            workspace.Mode = mode;
            return workspace;
        }

        int Library(NativeBuildResult result) => Compiled(result).Count(action => action.Module == "WorkspaceLib");
        NativeBuildResult made = await Make("modules one", false, NativeModuleReuse.Shadow, CompileStoreMode.On).BuildAsync();
        int compiles = Library(made);

        // 견주기만 하는 기본에서는 새 key로 받지 않는다.
        NativeBuildResult unproven = await Make("modules two", true, NativeModuleReuse.Shadow, CompileStoreMode.Read).BuildAsync();
        Check(Library(unproven) == compiles, "an unproven check must not give objects: " + unproven.CompileStore!.Summary(CompileStoreMode.Read));
        NativeBuildResult verified = await Make("modules three", true, NativeModuleReuse.Shadow, CompileStoreMode.Verify).BuildAsync();
        Check(verified.CompileStore!.VerifiedByModules == compiles - 1 && verified.CompileStore.Differences.Count == 0 && Library(verified) == compiles,
            "verify compares what only the module check finds: " + verified.CompileStore.Summary(CompileStoreMode.Verify));

        // 켜면 받는다. 받은 object는 저장소 없이 지은 것과 같다.
        Workspace last = Make("modules four", true, NativeModuleReuse.On, CompileStoreMode.Read);
        // verify가 넣은 것은 모듈이 같아 모두 맞는다. 모듈이 늘기 전의 항목만으로 보려면 저장소를 새로 채운다.
        last.Request.CompileStore!.Clear();
        await Make("modules five", false, NativeModuleReuse.Shadow, CompileStoreMode.On).BuildAsync();
        NativeBuildResult restored = await last.BuildAsync();
        Check(Library(restored) == 1, "only the unit that asks for the macro is compiled: " + restored.CompileStore!.Summary(CompileStoreMode.Read));
        string[] Objects() => [.. Directory.GetFiles(last.Request.OutputDirectory, "*.obj", SearchOption.AllDirectories).Order(StringComparer.Ordinal).Select(Fingerprints.ComputeFileHash)];
        string[] received = Objects();
        Check(Compiled(await last.BuildAsync()).Length == 0, "restored results stay current");
        NativeBuildResult again = await new NativeBuildEngine().BuildAsync(last.Request with { CompileStore = null, IncludeCheck = NativeIncludeCheck.Off });
        Check(again.Succeeded && Library(again) >= compiles - 1 && Objects().SequenceEqual(received), "restored objects are the ones that compiling gives: " + Library(again));
    }

    private static async Task ModesAsync(NativeBuildRequest request, string folder)
    {
        string store = Path.Combine(folder, "mode store");
        var first = new Workspace(request, Path.Combine(folder, "modes"), store) { Mode = CompileStoreMode.Read };
        NativeBuildResult read = await first.BuildAsync();
        Check(read.CompileStore!.Published == 0 && !Directory.Exists(store), "read mode must not create the store");
        Workspace writer = first.Another("modes writer");
        writer.Mode = CompileStoreMode.On;
        int compiles = (await writer.BuildAsync()).CompileStore!.Published;
        Workspace verifier = first.Another("modes verifier");
        verifier.Mode = CompileStoreMode.Verify;
        NativeBuildResult verified = await verifier.BuildAsync();
        Check(verified.RestoredActions == 0 && verified.CompileStore!.Verified == compiles && verified.CompileStore.Differences.Count == 0,
            "verify compiles and agrees: " + verified.CompileStore!.Summary(CompileStoreMode.Verify));

        // 도는 중의 비교는 기록을 저장할 때마다, 그리고 멈췄을 때 그때까지의 수를 남긴다. 컴파일은 멈출 때까지 붙잡아 둔다.
        using (var stop = new CancellationTokenSource())
        {
            int turns = 0;
            TextWriter console = Console.Out;
            var written = new StringWriter();
            Console.SetOut(TextWriter.Synchronized(written));
            try
            {
                await new NativeBuildEngine().BuildAsync(first.Another("modes stopped").Request with
                {
                    CompileStore = new(store, CompileStoreMode.Verify),
                    RunProcess = async (_, token) =>
                    {
                        await Task.Delay(Timeout.Infinite, token);
                        throw new InvalidOperationException("a held compile must be cancelled");
                    },
                    Checkpoints = new CheckpointSchedule(token =>
                    {
                        if (turns++ == 0)
                        {
                            return Task.CompletedTask;
                        }

                        stop.Cancel();
                        return Task.Delay(Timeout.Infinite, token);
                    })
                }, stop.Token);
                Check(false, "the build must stop");
            }
            catch (OperationCanceledException)
            {
            }
            finally
            {
                Console.SetOut(console);
            }

            string[] lines = written.ToString().Split('\n');
            Check(lines.Count(line => line.StartsWith("So far: Compile store (verify): ", StringComparison.Ordinal)) == 1, "a running verify build reports its counts: " + written);
            Check(lines.Count(line => line.StartsWith("Compile store (verify): ", StringComparison.Ordinal)) == 1, "a stopped verify build reports its counts: " + written);
        }

        // 저장소에 결과가 있는데 컴파일이 실패하면 켠 빌드는 낡은 출력을 받았을 것이다.
        NativeBuildResult broken = await new NativeBuildEngine().BuildAsync(first.Another("modes broken").Request with
        {
            CompileStore = new(store, CompileStoreMode.Verify),
            RunProcess = (_, _) => Task.FromResult(new ProcessResult(1, "", "broken on purpose"))
        });
        Check(!broken.Succeeded && broken.CompileStore!.Differences.Values.Any(reason => reason.Contains("exit code 1, but the store has a result", StringComparison.Ordinal)),
            "verify counts a failed compile as different: " + broken.CompileStore!.Summary(CompileStoreMode.Verify));

        // 받은 출력은 켠 빌드에서만 그대로 쓴다. include 검증을 견주기로 되돌리면 모두 다시 컴파일한다.
        Workspace taken = first.Another("modes taken");
        taken.Mode = CompileStoreMode.On;
        int restored = (await taken.BuildAsync()).RestoredActions;
        string log = File.ReadAllText(Path.Combine(taken.Request.OutputDirectory, CompileStoreSession.LogFileName));
        Check(log.Split("  restored: ").Length - 1 == restored && log.Contains("restored=" + restored, StringComparison.Ordinal), "the log names every restored action: " + log);
        NativeBuildResult again = await taken.BuildAsync();
        Check(restored > 0 && again.RestoredActions == 0 && Compiled(again).Length == 0, "restored results stay current");
        NativeBuildResult reverted = await new NativeBuildEngine().BuildAsync(taken.Request with { IncludeCheck = NativeIncludeCheck.Shadow });
        Check(reverted.Succeeded && Compiled(reverted).Length >= restored, $"a shadow build compiles the {restored} restored results again: {Compiled(reverted).Length}");

        // 항목 하나가 다른 출력을 가리키게 한다. 해시는 모두 맞으므로 견주어 봐야만 안다.
        var layout = new StoreLayout(store);
        string[] paths = Directory.GetFiles(Path.Combine(layout.Root, "entries"), "*", SearchOption.AllDirectories);
        StoreEntry[] entries = [.. paths.Select(path => StoreEntry.Decode(File.ReadAllBytes(path), Path.GetFileName(Path.GetDirectoryName(path)!))!)];
        File.WriteAllBytes(paths[0], (entries[0] with { Outputs = entries[1].Outputs }).Encode());
        Workspace suspicious = first.Another("modes suspicious");
        suspicious.Mode = CompileStoreMode.Verify;
        NativeBuildResult different = await suspicious.BuildAsync();
        Check(different.CompileStore!.Differences.Count == 1 && different.CompileStore.Verified == compiles - 1, "verify names the different result");

        NativeBuildResult timing = await new NativeBuildEngine().BuildAsync(first.Request with { Timing = true, CompileStore = new(store, CompileStoreMode.On) });
        Check(timing.CompileStore is null, "a timing build does not use the store");
        NativeBuildResult measured = await new NativeBuildEngine().BuildAsync(first.Request with { MeasureProcesses = true, CompileStore = new(store, CompileStoreMode.On) });
        Check(measured.CompileStore is null, "a build that measures its compilers does not use the store");
    }

    private static NativeActionResult[] Compiled(NativeBuildResult result) => [.. result.Actions.Where(action => action.Kind == "Compile" && action.Executed)];

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    // 작업 사본 하나다. 내용은 늘 같고 자리만 다르다.
    private sealed class Workspace
    {
        private readonly NativeBuildRequest source;

        private readonly string store;

        public Workspace(NativeBuildRequest request, string root, string store)
        {
            source = request;
            this.store = store;
            Root = Directory.CreateDirectory(root).FullName;
            Request = WorkspaceIndependenceTests.Fixture(request with { Configuration = NativeConfiguration.Debug }, Root);
            string header = Path.Combine(Root, "lib", "Lib.h");
            File.AppendAllText(header, "#if __has_include(<Optional.h>)\nstruct OnlyWithOptional { int value; };\n#endif\n");
            File.AppendAllText(Path.Combine(Root, "lib", "defined.cpp"), "#pragma message(\"store fixture\")\n");
            // 항목의 수를 세는 시험이 많다. 모듈이 늘 때의 key는 그 시험에서만 쓴다.
            Request = Request with { CompileStore = new(store, CompileStoreMode.On) { MinimumFreeBytes = 0 }, ModuleReuse = NativeModuleReuse.Off };
        }

        public string Root { get; }

        public NativeBuildRequest Request { get; private set; }

        public CompileStoreMode Mode
        {
            get => Request.CompileStore!.Mode;
            set => Request = Request with { CompileStore = Request.CompileStore! with { Mode = value } };
        }

        public NativeModuleReuse Reuse
        {
            set => Request = Request with { ModuleReuse = value };
        }

        public Workspace Another(string name) => new(source, Path.Combine(Path.GetDirectoryName(Root)!, name), store);

        public void Change(Func<NativeModuleInput, NativeModuleInput> change) => Request = Request with { Modules = [.. Request.Modules.Select(change)] };

        public void Add(NativeModuleInput module) => Request = Request with { Modules = [.. Request.Modules, module] };

        public void Limit(Func<string, StoreSpace?> space) => Request = Request with { CompileStore = Request.CompileStore! with { MinimumFreeBytes = null, Space = space } };

        public void Use(NativeToolchain toolchain) => Request = Request with { Toolchain = toolchain };

        public async Task<NativeBuildResult> BuildAsync(CompileStoreHooks? hooks = null)
        {
            NativeBuildResult result = await new NativeBuildEngine().BuildAsync(Request with { CompileStoreHooks = hooks });
            Check(result.Succeeded, "fixture build failed: " + result.Failure + "\n" +
                string.Join("\n", result.Actions.Where(action => !action.Succeeded).Select(action => action.StdOut + action.StdErr)));
            return result;
        }
    }

    private sealed class Clock : TimeProvider
    {
        public DateTimeOffset Now { get; set; }

        public override DateTimeOffset GetUtcNow() => Now;
    }
}
