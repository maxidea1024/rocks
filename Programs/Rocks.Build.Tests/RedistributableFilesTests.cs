using Rocks.Build;

/// <summary>
/// 서드파티 download 출처의 빌드 모델(Docs/Design/BuildTargets 3.5절 개정 45)을 계획(ActionGraph)과 입력 검사로 본다. 컴파일하지 않는다.
/// <list type="bullet">
/// <item>재배포 파일(RedistributableFiles)은 링크가 있는 빌드에서 <c>&lt;out&gt;/bin</c>으로 복사 action 하나가 된다. 링크가 없으면 없다.</item>
/// <item>RedistributableRoot가 있으면 그 폴더 기준 상대 경로로 복사한다. 이름이 같아도 폴더가 다르면 된다. root 밖 파일은 입력 오류다.</item>
/// <item>사용 불가 사유(UnavailableReason)는 빌드 대상에서 닿을 때만 입력 오류다.</item>
/// <item>입력 오류: 서드파티가 아닌 모듈의 재배포 파일, 상대 경로, 같은 이름의 두 재배포 파일(출력 중복), 없는 재배포 파일.</item>
/// </list>
/// </summary>
internal static class RedistributableFilesTests
{
    public static void Run(NativeBuildRequest request, string root, Action<string> pass)
    {
        string fixture = Directory.CreateDirectory(Path.Combine(root, "redistributable-files")).FullName;
        string Write(string relative, string content)
        {
            string path = Path.GetFullPath(Path.Combine(fixture, relative));
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content);
            return path;
        }

        string redist = Write("store/bin/fake_sdk.dll", "redist\n");
        string other = Write("other/fake_sdk.dll", "other\n");
        NativeModuleInput sdk = new() { Name = "FakeSdk", ThirdParty = true, RedistributableFiles = [redist] };
        NativeModuleInput app = new()
        {
            Name = "App",
            Kind = NativeModuleKind.Executable,
            Sources = [Write("app/main.cpp", "int main() { return 0; }\n")],
            PrivateDependencies = ["FakeSdk"]
        };
        NativeModuleInput library = new() { Name = "Lib", Sources = [Write("lib/lib.cpp", "int LibValue() noexcept { return 1; }\n")] };
        NativeBuildRequest build = request with
        {
            RootDirectory = Path.GetFullPath(request.RootDirectory),
            OutputDirectory = Path.Combine(fixture, "out"),
            Modules = [sdk, app, library],
            Targets = ["App"],
            Unity = false,
            Pch = false
        };

        InputValidation.Validate(build);
        NativePlan plan = ActionGraph.Create(build);
        NativeAction[] copies = plan.Actions.Where(action => action.Kind == "Copy").ToArray();
        Check(copies.Length == 1 && copies[0].Inputs.SequenceEqual([redist]) &&
              copies[0].Outputs.SequenceEqual([Path.Combine(fixture, "out", "bin", "fake_sdk.dll")]),
            "a redistributable file must be copied once next to the executables");
        pass("redistributable files: copied to <out>/bin when the build links");

        // 링크가 없는 빌드(라이브러리만)는 복사하지 않는다.
        NativeBuildRequest libraryOnly = build with { Modules = [sdk, library], Targets = ["Lib", "FakeSdk"] };
        Check(!ActionGraph.Create(libraryOnly).Actions.Any(action => action.Kind == "Copy"), "a build without a link copied a redistributable file");

        // 없는 재배포 파일은 계획 오류다(bootstrap 안내).
        ExpectThrows<FileNotFoundException>(() => ActionGraph.Create(build with
        {
            Modules = [sdk with { RedistributableFiles = [Path.Combine(fixture, "store", "missing.dll")] }, app, library]
        }), "missing redistributable file");

        // 같은 이름의 두 원본은 출력이 겹친다.
        NativeModuleInput second = new() { Name = "FakeSdk2", ThirdParty = true, RedistributableFiles = [other] };
        ExpectThrows<ArgumentException>(() => ActionGraph.Create(build with
        {
            Modules = [sdk, second, app with { PrivateDependencies = ["FakeSdk", "FakeSdk2"] }, library]
        }), "two redistributable files with one name");

        // 서드파티가 아닌 모듈, 상대 경로.
        ExpectThrows<ArgumentException>(() => InputValidation.Validate(build with
        {
            Modules = [sdk, app, library with { RedistributableFiles = [redist] }]
        }), "redistributable file on a non third-party module");
        ExpectThrows<ArgumentException>(() => InputValidation.Validate(build with
        {
            Modules = [sdk with { RedistributableFiles = ["store/bin/fake_sdk.dll"] }, app, library]
        }), "relative redistributable file");
        pass("redistributable files: missing, duplicate name, owner and path errors");

        // root 기준 상대 경로를 지킨다(CEF 묶음).
        string nested = Write("bundle/redist/Fake/locales/fake_sdk.dll", "nested\n");
        string nestedOther = Write("bundle/redist/Fake/fake_sdk.dll", "nested other\n");
        NativeModuleInput bundle = new()
        {
            Name = "FakeBundle",
            ThirdParty = true,
            RedistributableFiles = [nested, nestedOther],
            RedistributableRoot = Path.Combine(fixture, "bundle", "redist")
        };
        NativeBuildRequest withBundle = build with
        {
            Modules = [sdk, bundle, app with { PrivateDependencies = ["FakeSdk", "FakeBundle"] }, library]
        };
        InputValidation.Validate(withBundle);
        string bin = Path.Combine(fixture, "out", "bin");
        Check(ActionGraph.Create(withBundle).Actions.Where(action => action.Kind == "Copy").SelectMany(action => action.Outputs)
                .ToHashSet(StringComparer.Ordinal).SetEquals([Path.Combine(bin, "fake_sdk.dll"), Path.Combine(bin, "Fake", "fake_sdk.dll"),
                    Path.Combine(bin, "Fake", "locales", "fake_sdk.dll")]),
            "redistributable files must keep their path relative to the root");
        ExpectThrows<ArgumentException>(() => InputValidation.Validate(withBundle with
        {
            Modules = [sdk, bundle with { RedistributableFiles = [redist] }, app, library]
        }), "redistributable file outside its root");
        ExpectThrows<ArgumentException>(() => InputValidation.Validate(withBundle with
        {
            Modules = [sdk, bundle with { RedistributableRoot = "bundle/redist" }, app, library]
        }), "relative redistributable root");
        pass("redistributable files: a root keeps the folder layout");

        // 사용 불가 모듈: 닿으면 원인과 함께 입력 오류, 닿지 않으면 영향 없음.
        NativeModuleInput unavailable = sdk with { RedistributableFiles = [], UnavailableReason = "FakeSdk: run the bootstrap command" };
        try
        {
            InputValidation.Validate(build with { Modules = [unavailable, app, library] });
            throw new InvalidOperationException("an unavailable module reached by the build was accepted");
        }
        catch (ArgumentException error)
        {
            Check(error.Message.Contains("FakeSdk: run the bootstrap command", StringComparison.Ordinal),
                "the unavailable reason must be reported: " + error.Message);
        }

        InputValidation.Validate(build with { Modules = [unavailable, app with { PrivateDependencies = [] }, library] });
        pass("redistributable files: an unavailable module fails only the builds that reach it");
    }

    private static void ExpectThrows<T>(Action action, string label) where T : Exception
    {
        try
        {
            action();
        }
        catch (T)
        {
            return;
        }

        throw new InvalidOperationException("accepted: " + label);
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
