using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

/// <summary>직접 만드는 Windows 빌드 환경의 시험이다(Docs/Design/WindowsBuildEnvironment.ko.md 6절). 실제 설치와 견주는 시험은
/// Rocks.Build.Tests의 <c>windows-environment</c> 묶음에 있다.</summary>
internal static class WindowsBuildEnvironmentTests
{
    public static void Register(TestSuite suite, Options options)
    {
        suite.Add("WindowsEnvironment.MissingCompilerTellsWhatToInstallAndWhereItLooked", () =>
        {
            string folder = Path.Combine(options.Root, "no-such-folder");
            var environment = new Dictionary<string, string?> { ["PATH"] = folder };
            string message = Failure<FileNotFoundException>(() => NativeEnvironment.FindCompiler("no-such-clang", environment));
            Verify.Contains("no-such-clang", message, "the compiler that was not found");
            Verify.Contains(folder, message, "the folders that were searched");
            Verify.Contains(OperatingSystem.IsWindows() ? "Setup.bat" : "Xcode", message, "what to install");
        });
        if (!OperatingSystem.IsWindows())
        {
            return;
        }

        suite.Add("WindowsEnvironment.MissingChosenCompilerIsReportedBeforeItRuns", async () =>
        {
            string missing = Path.Combine(options.Root, "no-such-folder", "clang-cl.exe");
            try
            {
                await NativeEnvironment.CreateAsync(missing);
            }
            catch (FileNotFoundException error)
            {
                Verify.Contains(missing, error.Message, "the compiler that was not found");
                Verify.Contains("Setup.bat", error.Message, "what to install");
                return;
            }

            throw new InvalidOperationException("A missing compiler was accepted");
        });

        suite.Add("WindowsEnvironment.KeepsTheOrderAndSpellingOfVsDevCmd", KeepsOrderAndSpelling);
        suite.Add("WindowsEnvironment.OptionalFoldersAreLeftOut", LeavesOutOptionalFolders);
        suite.Add("WindowsEnvironment.PicksToolsetByNumber", PicksToolset);
        suite.Add("WindowsEnvironment.PicksCompleteSdk", PicksSdk);
        suite.Add("WindowsEnvironment.FollowsRegistryOrder", FollowsRegistryOrder);
        suite.Add("WindowsEnvironment.MissingPartsNameTheSearchedPlace", ReportsMissingParts);
    }

    private static void KeepsOrderAndSpelling()
    {
        using var machine = new FakeMachine();
        machine.AddOptionalParts();
        WindowsBuildEnvironment built = machine.Create();
        string tools = machine.Studio + @"\VC\Tools\MSVC\14.52.37025";
        string kit = machine.Kit;
        string include = $@"{tools}\include;{tools}\ATLMFC\include;{machine.Studio}\VC\Auxiliary\VS\include;{kit}\include\10.0.26100.0\ucrt;" +
            $@"{kit}\\include\10.0.26100.0\\um;{kit}\\include\10.0.26100.0\\shared;{kit}\\include\10.0.26100.0\\winrt;{kit}\\include\10.0.26100.0\\cppwinrt;" +
            $@"{machine.FrameworkSdk}\include\um";
        Verify.Equal(include, built.Variables["INCLUDE"], "INCLUDE");
        Verify.Equal(include, built.Variables["EXTERNAL_INCLUDE"], "EXTERNAL_INCLUDE");
        Verify.Equal($@"{tools}\ATLMFC\lib\x64;{tools}\lib\x64;{machine.FrameworkSdk}\lib\um\x64;{kit}\lib\10.0.26100.0\ucrt\x64;{kit}\\lib\10.0.26100.0\\um\x64",
            built.Variables["LIB"], "LIB");
        Verify.Equal($@"{tools}\ATLMFC\lib\x64;{tools}\lib\x64;{tools}\lib\x86\store\references;{kit}\UnionMetadata\10.0.26100.0;{kit}\References\10.0.26100.0;" +
            $@"{machine.Framework}\v4.0.30319", built.Variables["LIBPATH"], "LIBPATH");
        Verify.Equal(tools + @"\", built.Variables["VCToolsInstallDir"], "VCToolsInstallDir");
        Verify.Equal(@"10.0.26100.0\", built.Variables["WindowsSDKVersion"], "WindowsSDKVersion");
        Verify.Equal("10.0.26100.0", built.Variables["UCRTVersion"], "UCRTVersion");
        Verify.Equal($@"{tools}\bin\HostX64\x64|{kit}\bin\10.0.26100.0\x64", string.Join('|', built.ExecutableDirectories), "PATH folders");
        string[] keyed = NativeEnvironment.WindowsKeyedVariables.Where(name => name != "SOURCE_DATE_EPOCH").Order(StringComparer.Ordinal).ToArray();
        Verify.Equal(string.Join(' ', keyed), string.Join(' ', built.Variables.Keys.Order(StringComparer.Ordinal)), "every keyed variable is built");
    }

    private static void LeavesOutOptionalFolders()
    {
        using var machine = new FakeMachine();
        IReadOnlyDictionary<string, string> built = machine.Create().Variables;
        foreach (string name in new[] { "INCLUDE", "LIB", "LIBPATH" })
        {
            Verify.That(!built[name].Contains("ATLMFC", StringComparison.Ordinal) && !built[name].Contains("NETFXSDK", StringComparison.Ordinal) &&
                !built[name].Contains(";;", StringComparison.Ordinal) && !built[name].EndsWith(';'), $"{name} names an absent folder: {built[name]}");
        }

        // 버전 폴더가 없는 옛 SDK는 UnionMetadata와 References를 그대로 쓴다.
        Directory.Delete(machine.Kit + @"\UnionMetadata\10.0.26100.0");
        Verify.Contains($@"{machine.Kit}\UnionMetadata;{machine.Kit}\References;", machine.Create().Variables["LIBPATH"], "metadata without a version folder");
    }

    private static void PicksToolset()
    {
        using var machine = new FakeMachine();
        machine.AddToolset("14.9.1");
        machine.AddToolset("14.44.9000");
        machine.AddToolset("14.44.35207");
        Verify.Equal("14.52.37025", machine.Create().Variables["VCToolsVersion"], "the default file picks the toolset");
        Verify.Equal("14.44.35207", machine.Create("14.44").Variables["VCToolsVersion"], "the highest 14.44 by number");
        Verify.Equal("14.44.9000", machine.Create("14.44.9000").Variables["VCToolsVersion"], "an exact version");
        string missing = Failure<InvalidOperationException>(() => machine.Create("14.4"));
        Verify.Contains("installed: 14.52.37025, 14.44.35207, 14.44.9000, 14.9.1", missing, "the installed toolsets, highest first");
        Verify.Contains(NativeEnvironment.MsvcToolsetVariable + "=14.4 ", missing, "the setting that asked for it");

        string directory = machine.Studio + @"\VC\Auxiliary\Build\";
        File.WriteAllText(directory + "Microsoft.VCToolsVersion.v143.default.txt", "14.44.9000\r\n");
        Verify.Equal("14.44.9000", machine.Create().Variables["VCToolsVersion"], "a numbered file comes before the plain one");
        File.WriteAllText(directory + "Microsoft.VCToolsVersion.v145.default.txt", "14.44.35207\r\n");
        Verify.Equal("14.44.35207", machine.Create().Variables["VCToolsVersion"], "the highest numbered file comes first");
        File.WriteAllText(directory + "Microsoft.VCToolsVersion.v145.default.txt", "broken");
        Verify.Contains("does not hold an MSVC toolset version: 'broken'", Failure<InvalidOperationException>(() => machine.Create()), "a broken version file");
    }

    private static void PicksSdk()
    {
        using var machine = new FakeMachine();
        // 데스크톱 부분이 없는 더 높은 SDK는 건너뛴다. UCRT는 따로 고르므로 버전이 다를 수 있다.
        machine.AddFolder(machine.Kit + @"\include\10.0.30000.0\um");
        machine.AddFolder(machine.Kit + @"\include\10.0.30000.0\ucrt");
        machine.AddFile(machine.Kit + @"\Lib\10.0.30000.0\ucrt\x64\ucrt.lib");
        IReadOnlyDictionary<string, string> built = machine.Create().Variables;
        Verify.Equal(@"10.0.26100.0\", built["WindowsSDKVersion"], "an SDK without winsdkver.h is skipped");
        Verify.Equal("10.0.30000.0", built["UCRTVersion"], "the runtime version is picked on its own");
        Verify.Contains($@"{machine.Kit}\include\10.0.30000.0\ucrt;", built["INCLUDE"], "the runtime headers");

        // 앞 순서의 등록이 가리키는 폴더에 SDK가 없으면 다음 등록을 본다.
        machine.Registry[FakeMachine.SdkKey] = machine.Studio;
        machine.Registry[FakeMachine.SdkKey.Replace(@"Wow6432Node\", "", StringComparison.Ordinal)] = machine.Kit;
        Verify.Equal(machine.Kit + @"\", machine.Create().Variables["WindowsSdkDir"], "the next registration with an SDK");
    }

    // 네 등록이 저마다 다른 온전한 폴더를 가리킬 때 앞의 것부터 하나씩 지우며 고른 것을 본다(그 문서 4.1절의 순서 가와 나).
    private static void FollowsRegistryOrder()
    {
        const string Wide = @"SOFTWARE\";
        const string Narrow = @"SOFTWARE\Wow6432Node\";
        string[] sdkOrder = [@"HKLM\" + Narrow, @"HKCU\" + Narrow, @"HKLM\" + Wide, @"HKCU\" + Wide];
        string[] frameworkOrder = [@"HKLM\" + Wide, @"HKCU\" + Wide, @"HKLM\" + Narrow, @"HKCU\" + Narrow];
        using var machine = new FakeMachine();
        Check(sdkOrder, @"Microsoft\Microsoft SDKs\Windows\v10.0|InstallationFolder", machine.AddKit, built => built["WindowsSdkDir"]);
        Check(sdkOrder, @"Microsoft\Windows Kits\Installed Roots|KitsRoot10", machine.AddKit, built => built["UniversalCRTSdkDir"]);
        Check(sdkOrder, @"Microsoft\Microsoft SDKs\NETFXSDK\4.8|KitsInstallationFolder", path => machine.AddFolder(path + @"\include\um"), built => built["INCLUDE"]);
        Check(frameworkOrder, @"Microsoft\VisualStudio\SxS\VC7|FrameworkDir64", path => machine.AddFolder(path + @"\v4.0.30319"), built => built["LIBPATH"]);

        // .NET Framework SDK는 같은 등록 안에서 높은 버전이 먼저다.
        string newer = machine.Path("Newer");
        machine.AddFolder(newer + @"\include\um");
        machine.Registry[sdkOrder[0] + @"Microsoft\Microsoft SDKs\NETFXSDK\4.8|KitsInstallationFolder"] = machine.Path("Older");
        machine.Registry[sdkOrder[0] + @"Microsoft\Microsoft SDKs\NETFXSDK\4.8.1|KitsInstallationFolder"] = newer;
        Verify.Contains(newer, machine.Create().Variables["INCLUDE"], "the newest .NET Framework SDK");

        void Check(string[] order, string value, Action<string> fill, Func<IReadOnlyDictionary<string, string>, string> read)
        {
            string saved = machine.Registry.GetValueOrDefault(order[0] + value) ?? "";
            string[] folders = Enumerable.Range(0, order.Length).Select(index => machine.Path($"Registered{index}")).ToArray();
            for (int index = 0; index < order.Length; ++index)
            {
                fill(folders[index]);
                machine.Registry[order[index] + value] = folders[index];
            }

            for (int index = 0; index < order.Length; ++index)
            {
                Verify.Contains(folders[index] + @"\", read(machine.Create().Variables), $"{order[index]}{value} comes next");
                machine.Registry.Remove(order[index] + value);
            }

            if (saved.Length != 0)
            {
                machine.Registry[order[0] + value] = saved;
            }
        }
    }

    private static void ReportsMissingParts()
    {
        using (var machine = new FakeMachine())
        {
            string library = machine.Studio + @"\VC\Tools\MSVC\14.52.37025\lib\x64";
            Directory.Delete(library);
            Verify.Contains(library, Failure<InvalidOperationException>(() => machine.Create()), "the missing toolset folder");
        }

        using (var machine = new FakeMachine())
        {
            File.Delete(machine.Kit + @"\include\10.0.26100.0\um\winsdkver.h");
            Verify.Contains(machine.Kit + @"\include\10.*\um\winsdkver.h", Failure<InvalidOperationException>(() => machine.Create()), "where the SDK was searched");
        }

        using (var machine = new FakeMachine())
        {
            machine.Registry.Remove(FakeMachine.SdkKey);
            Verify.Contains("InstallationFolder is not set", Failure<InvalidOperationException>(() => machine.Create()), "the registry value that is not set");
        }

        using (var machine = new FakeMachine())
        {
            File.Delete(machine.Studio + @"\VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt");
            Verify.Contains("Microsoft.VCToolsVersion.default.txt", Failure<InvalidOperationException>(() => machine.Create()), "the version file");
        }
    }

    private static string Failure<T>(Action action) where T : Exception
    {
        try
        {
            action();
        }
        catch (T error)
        {
            return error.Message;
        }

        throw new InvalidOperationException("Expected " + typeof(T).Name);
    }

    // 꼭 있어야 하는 폴더만 갖춘 가짜 Visual Studio와 Windows SDK다. 레지스트리는 "키|값 이름"으로 찾는 표다.
    private sealed class FakeMachine : IDisposable
    {
        public const string SdkKey = @"HKLM\SOFTWARE\Wow6432Node\Microsoft\Microsoft SDKs\Windows\v10.0|InstallationFolder";

        private readonly TemporaryDirectory temporary = new();

        public FakeMachine()
        {
            Studio = temporary.FilePath("Studio");
            Kit = temporary.FilePath("Kit");
            FrameworkSdk = temporary.FilePath("NETFXSDK");
            Framework = temporary.FilePath("Framework64");
            AddToolset("14.52.37025");
            AddFile(Studio + @"\VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt", "14.52.37025\r\n");
            AddKit(Kit);
            Registry = new(StringComparer.Ordinal)
            {
                [SdkKey] = Kit + @"\",
                [@"HKLM\SOFTWARE\Wow6432Node\Microsoft\Windows Kits\Installed Roots|KitsRoot10"] = Kit + @"\"
            };
        }

        public string Studio { get; }

        public string Kit { get; }

        public string FrameworkSdk { get; }

        public string Framework { get; }

        public Dictionary<string, string> Registry { get; }

        public WindowsBuildEnvironment Create(string? toolset = null) =>
            WindowsBuildEnvironment.Create(Studio, toolset, (key, name) => Registry.GetValueOrDefault(key + "|" + name));

        public string Path(string name) => temporary.FilePath(name);

        // 온전한 Windows SDK 폴더다.
        public void AddKit(string kit)
        {
            AddFile(kit + @"\include\10.0.26100.0\um\winsdkver.h");
            AddFile(kit + @"\Lib\10.0.26100.0\ucrt\x64\ucrt.lib");
            foreach (string folder in new[] { @"include\10.0.26100.0\ucrt", @"include\10.0.26100.0\shared", @"Lib\10.0.26100.0\um\x64", @"UnionMetadata\10.0.26100.0" })
            {
                AddFolder(kit + @"\" + folder);
            }
        }

        public void AddFolder(string path) => Directory.CreateDirectory(path);

        public void AddFile(string path, string content = "")
        {
            Directory.CreateDirectory(System.IO.Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content);
        }

        public void AddToolset(string version)
        {
            AddFolder($@"{Studio}\VC\Tools\MSVC\{version}\include");
            AddFolder($@"{Studio}\VC\Tools\MSVC\{version}\lib\x64");
        }

        public void AddOptionalParts()
        {
            string tools = Studio + @"\VC\Tools\MSVC\14.52.37025\";
            foreach (string folder in new[]
                     {
                         tools + @"ATLMFC\include", tools + @"ATLMFC\lib\x64", tools + @"lib\x86\store\references", tools + @"bin\HostX64\x64",
                         Studio + @"\VC\Auxiliary\VS\include", Kit + @"\bin\10.0.26100.0\x64", FrameworkSdk + @"\include\um", FrameworkSdk + @"\lib\um\x64",
                         Framework + @"\v4.0.30319"
                     })
            {
                AddFolder(folder);
            }

            Registry[@"HKLM\SOFTWARE\Wow6432Node\Microsoft\Microsoft SDKs\NETFXSDK\4.8|KitsInstallationFolder"] = FrameworkSdk + @"\";
            Registry[@"HKLM\SOFTWARE\Microsoft\VisualStudio\SxS\VC7|FrameworkDir64"] = Framework;
            Registry[@"HKLM\SOFTWARE\Microsoft\VisualStudio\SxS\VC7|FrameworkVer64"] = "v4.0.30319";
        }

        public void Dispose() => temporary.Dispose();
    }
}
