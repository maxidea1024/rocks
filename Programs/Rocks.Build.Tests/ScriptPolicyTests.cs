using Rocks.Build;
using Rocks.Build.Rules;

/// <summary>
/// 타깃의 Sparks 정책(Docs/Design/SparksRelease.ko.md 6절)이다: 구성 × 값 표, 정책이 뺀 모듈의 도달 거부(종류 × 구성), 출시 알림, 생성 TU와 도구 빌드
/// ID에 실리는 값.
/// </summary>
internal static class ScriptPolicyTests
{
    public static void Run(NativeBuildRequest request, Action<string> pass)
    {
        // 구성 × 값 표. 열은 Debug, Development, Release, Asan, Coverage가 아니라 "Release인가"만 다르다: 구성을 모두 돌며 확인한다.
        foreach (NativeConfiguration configuration in Enum.GetValues<NativeConfiguration>())
        {
            bool release = configuration == NativeConfiguration.Release;
            bool Eval(ScriptEvalPolicy policy) => new ScriptPolicies(Eval: policy).AllowsEval(configuration);
            Check(!Eval(ScriptEvalPolicy.Off) && Eval(ScriptEvalPolicy.DevOnly) == !release && Eval(ScriptEvalPolicy.On), "ScriptEval in " + configuration);
            ExternalScriptAccess Access(ExternalModulesPolicy policy) => new ScriptPolicies(ExternalModules: policy).Access(configuration);
            Check(Access(ExternalModulesPolicy.Off) == ExternalScriptAccess.None &&
                Access(ExternalModulesPolicy.DevOnly) == (release ? ExternalScriptAccess.None : ExternalScriptAccess.Unsigned) &&
                Access(ExternalModulesPolicy.Signed) == ExternalScriptAccess.Signed &&
                Access(ExternalModulesPolicy.On) == ExternalScriptAccess.Unsigned, "ExternalModules in " + configuration);
        }

        Check(ScriptPolicies.Default == new ScriptPolicies(ScriptEvalPolicy.DevOnly, ExternalModulesPolicy.DevOnly), "the default policies");
        Rejects(() => new ScriptPolicies((ScriptEvalPolicy)3).AllowsEval(NativeConfiguration.Debug), "ScriptEval: unsupported value 3");
        Rejects(() => new ScriptPolicies(ExternalModules: (ExternalModulesPolicy)4).Access(NativeConfiguration.Debug), "ExternalModules: unsupported value 4");
        pass("script policies: configuration table");

        // 도달 검사: 정책이 뺀 모듈에 닿으면 출시 종류만 거부한다. 링크 의존·플러그인·동적 모듈 관계를 모두 따라간다.
        NativeModuleInput Module(string name, params string[] dependencies) => new() { Name = name, Sources = [], PrivateDependencies = dependencies };
        NativeModuleInput[] modules =
        [
            Module("Core"), Module("SparksCompiler", "Core"), Module("ScriptEval", "SparksCompiler"), Module("ScriptModules", "Core"),
            Module("Tools", "SparksCompiler"), Module("Clean", "Core") with { Kind = NativeModuleKind.Executable },
            Module("Direct", "Core", "Tools") with { Kind = NativeModuleKind.Executable },
            Module("Plugged", "Core") with { Kind = NativeModuleKind.Executable, PluginModules = ["Tools"] },
            Module("Loaded", "Core") with { DynamicModules = ["ScriptModules"] }
        ];
        foreach (TargetType type in Enum.GetValues<TargetType>())
        {
            bool shipped = type is TargetType.Game or TargetType.Client or TargetType.Server;
            foreach (NativeConfiguration configuration in Enum.GetValues<NativeConfiguration>())
            {
                bool release = configuration == NativeConfiguration.Release;
                void Reach(ScriptPolicies policies, string root, string? expected)
                {
                    void Validate() => policies.ValidateReach(new TargetKind(type), configuration, modules, [root]);
                    if (expected is null || !shipped)
                    {
                        Validate();
                        return;
                    }

                    Rejects(Validate, expected);
                }

                const string DirectChain = "Direct -> Tools -> SparksCompiler";
                Reach(new(ScriptEvalPolicy.Off, ExternalModulesPolicy.Off), "Clean", null);
                Reach(new(ScriptEvalPolicy.Off), "Direct", DirectChain);
                Reach(new(ScriptEvalPolicy.Off), "Plugged", "Plugged -> Tools -> SparksCompiler");
                Reach(ScriptPolicies.Default, "Direct", release ? DirectChain : null);
                Reach(new(ScriptEvalPolicy.On), "Direct", null);
                Reach(new(ScriptEvalPolicy.Off), "ScriptEval", "SparksCompiler is excluded by ScriptEval = Off");
                Reach(new(ExternalModules: ExternalModulesPolicy.Off), "Loaded", "ScriptModules is excluded by ExternalModules = Off");
                Reach(ScriptPolicies.Default, "Loaded", release ? "Loaded -> ScriptModules" : null);
                Reach(new(ExternalModules: ExternalModulesPolicy.Signed), "Loaded", null);

                // 출시 알림은 Release의 출시 종류가 매니페스트 밖 코드를 받을 때만 나온다.
                string? Notice(ScriptPolicies policies) => policies.ReleaseNotice("Probe", new TargetKind(type), configuration);
                Check(Notice(ScriptPolicies.Default) is null, "the default policies need no notice");
                bool noticed = shipped && release;
                Check((Notice(new(ScriptEvalPolicy.On)) is { } eval && eval.Contains("script source at run time", StringComparison.Ordinal)) == noticed,
                    "eval notice");
                Check((Notice(new(ScriptEvalPolicy.On, ExternalModulesPolicy.Signed)) is { } both &&
                    both.Contains("(ScriptEval = On) and signed script modules", StringComparison.Ordinal)) == noticed, "combined notice");
                Check((Notice(new(ExternalModules: ExternalModulesPolicy.On)) is { } modulesOnly &&
                    modulesOnly.Contains(": unsigned script modules (ExternalModules = On)", StringComparison.Ordinal)) == noticed, "module notice");
            }
        }

        // 빌드 요청 검사도 같은 규칙을 쓴다.
        Rejects(() => InputValidation.Validate(request with
        {
            Target = new(TargetType.Game),
            Configuration = NativeConfiguration.Release,
            Modules = [Module("Core"), Module("SparksCompiler", "Core")],
            Targets = []
        }), "SparksCompiler is excluded by ScriptEval = DevOnly in Release Game targets");
        pass("script policies: excluded modules and release notice");

        // 정책이 넣은 모듈은 Sparks 프로그램을 돌리는 출시 종류의 주 실행 파일에만 링크한다.
        NativeModuleInput[] games =
        [
            Module("Core"), Module("ScriptGame", "Core"), Module("ScriptModules", "ScriptGame"), Module("Extra", "Core"),
            Module("SparksCompiler", "Core"), Module("ScriptEval", "ScriptGame", "SparksCompiler"),
            Module("Game", "ScriptGame") with { Kind = NativeModuleKind.Executable, PluginModules = ["Extra"] },
            Module("Plain", "Core") with { Kind = NativeModuleKind.Executable },
            Module("Linked", "ScriptModules") with { Kind = NativeModuleKind.Executable }, Module("Library", "ScriptGame")
        ];
        foreach (TargetType type in Enum.GetValues<TargetType>())
        {
            bool shipped = type is TargetType.Game or TargetType.Client or TargetType.Server;
            foreach (NativeConfiguration configuration in Enum.GetValues<NativeConfiguration>())
            {
                void Link(ExternalModulesPolicy policy, string primary, bool expected, ScriptEvalPolicy eval = ScriptEvalPolicy.Off, bool expectedEval = false)
                {
                    var policies = new ScriptPolicies(eval, policy);
                    (IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<string> linked) =
                        policies.LinkFeatures(new TargetKind(type), configuration, games, [primary, "Library"]);
                    string[] plugins = [.. modules.Single(module => module.Name == primary).PluginModules];
                    string[] before = [.. games.Single(module => module.Name == primary).PluginModules];
                    string[] added = [.. expected ? new[] { "ScriptModules" } : [], .. expectedEval ? new[] { "ScriptEval" } : []];
                    Check(linked.SequenceEqual(added) && plugins.SequenceEqual([.. before, .. added]) && modules.Count == games.Length,
                        $"{policy}, eval {eval} links into {primary} of {configuration} {type}");
                    policies.ValidateReach(new TargetKind(type), configuration, modules, [primary]);
                }

                bool release = configuration == NativeConfiguration.Release;
                Link(ExternalModulesPolicy.Off, "Game", false);
                Link(ExternalModulesPolicy.DevOnly, "Game", shipped && !release);
                Link(ExternalModulesPolicy.Signed, "Game", shipped);
                Link(ExternalModulesPolicy.Signed, "Plain", false);
                Link(ExternalModulesPolicy.Signed, "Linked", false);
                Link(ExternalModulesPolicy.Signed, "Library", false);
                Link(ExternalModulesPolicy.Off, "Game", false, ScriptEvalPolicy.DevOnly, shipped && !release);
                Link(ExternalModulesPolicy.Off, "Game", false, ScriptEvalPolicy.On, shipped);
                Link(ExternalModulesPolicy.Signed, "Game", shipped, ScriptEvalPolicy.On, shipped);
                Link(ExternalModulesPolicy.Off, "Plain", false, ScriptEvalPolicy.On);
            }
        }

        Rejects(() => ScriptPolicies.Default.LinkFeatures(new TargetKind(TargetType.Game), NativeConfiguration.Debug,
            [.. games.Where(module => module.Name is not ("ScriptModules" or "Linked"))], ["Game"]), "ExternalModules = DevOnly links module ScriptModules");
        Rejects(() => ScriptPolicies.Default.LinkFeatures(new TargetKind(TargetType.Game), NativeConfiguration.Debug,
            [.. games.Where(module => module.Name != "ScriptEval")], ["Game"]), "ScriptEval = DevOnly links module ScriptEval");
        pass("script policies: linked modules");

        // 생성 TU: 정책과 구성으로 정한 값이 그대로 실린다.
        string Source(ScriptPolicies policies, NativeConfiguration configuration) =>
            BuildInfoGenerator.Source("Game", new byte[32], new byte[32], new EngineVersion(1, 2, 3), new TargetKind(TargetType.Game), policies, configuration);
        foreach ((ScriptPolicies policies, NativeConfiguration configuration, string expected) in new[]
                 {
                     (ScriptPolicies.Default, NativeConfiguration.Debug, "{true, ExternalScriptAccess::Unsigned}"),
                     (ScriptPolicies.Default, NativeConfiguration.Release, "{false, ExternalScriptAccess::None}"),
                     (new ScriptPolicies(ScriptEvalPolicy.On, ExternalModulesPolicy.Signed), NativeConfiguration.Release,
                         "{true, ExternalScriptAccess::Signed}")
                 })
        {
            Check(Source(policies, configuration).Contains("ScriptPolicy CurrentScriptPolicy() noexcept {\n    return " + expected + ";\n}\n",
                StringComparison.Ordinal), "generated policy " + expected);
        }

        pass("script policies: generated build information");
    }

    private static void Rejects(Action action, string expected)
    {
        try
        {
            action();
        }
        catch (ArgumentException error)
        {
            Check(error.Message.Contains(expected, StringComparison.Ordinal), $"expected '{expected}', got: {error.Message}");
            return;
        }

        Check(false, $"was not rejected: {expected}");
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
