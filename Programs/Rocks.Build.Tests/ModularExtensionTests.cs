using System.Runtime.InteropServices;
using System.Text.Json;
using Rocks.Build;

/// <summary>
/// Modular 확장 빌드(Docs/Design/RocksStrata 30.4절 4 — 게임 Editor 빌드의 바탕)를 실제 컴파일·링크로 검사한다. ModularManifestTests의
/// Modular 픽스처 빌드(Core·Lib·Launch·Dyn·App)를 바탕(SDK Editor 변형 자리)으로 삼아, Core·Lib·Launch를 미리 빌드한 공유 라이브러리 모듈
/// (PrebuiltShared)로 선언하고 Ext(Lib에 의존, 동적 모듈 ExtDyn)를 더한다.
/// <list type="bullet">
/// <item>확장 manifest: 경로 <c>&lt;출력&gt;/bin/&lt;TargetName manifest 이름&gt;</c>, 머리는 바탕 값 그대로, 행은 FirstOrder부터, 호스트 행 없음,
/// 의존에 바탕 모듈 이름, targetPlugins는 이름 순서.</item>
/// <item>실행 파일·빌드 정보 TU·모듈 표 TU가 없고, 쓰는 쪽 compile의 바탕 모듈 API 매크로는 import 철자다.</item>
/// <item>바탕 라이브러리를 먼저 적재하면 확장 공유 라이브러리가 그것으로 import를 푼다(로더 순서 — 확장 폴더에 바탕 라이브러리가 없다).</item>
/// <item>프로젝트 플러그인 모듈은 플러그인 binaries 폴더와 그 manifest로 나가고, 확장 manifest plugins가 엔진(root Engine)·프로젝트(root
/// Project) 항목을 이름 순서로 싣는다(ST7a3).</item>
/// <item>같은 입력의 다시 빌드는 아무것도 실행하지 않는다. 입력 검사는 모양이 틀린 바탕·엔진 플러그인 항목·실행 파일·PrebuiltShared 오용을 거부한다.</item>
/// </list>
/// </summary>
internal static class ModularExtensionTests
{
    // 확장 모듈이 export하는 검사 함수다(Lib 값 + 1).
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ExtensionValue();

    // 확장 대상 모듈과 그 동적 모듈 이름이다.
    private const string ExtensionModule = "Ext";
    private const string ExtensionDynamicModule = "ExtDyn";

    public static async Task RunAsync(NativeBuildRequest modular, NativeBuildResult baseBuild, string baseManifest, string fixture,
        Action<string> pass)
    {
        NativePlatform platform = modular.Toolchain.Platform;
        string target = modular.TargetName!;
        string Write(string relative, string content)
        {
            string path = Path.GetFullPath(Path.Combine(fixture, relative));
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content.Replace("\r\n", "\n", StringComparison.Ordinal));
            return path;
        }

        string extensionSource = Write("ext/ext.cpp", """
            #include <Core/Module/ModuleEntry.h>
            #include <lib/lib.h>

            ROCKS_IMPLEMENT_MODULE(Unused, Ext)

            extern "C" FIXTURE_EXPORT int ExtValue() noexcept;
            extern "C" FIXTURE_EXPORT int ExtValue() noexcept {
                return LibValue() + 1;
            }

            """);
        string dynamicSource = Write("ext-dyn/ext-dyn.cpp", "#include <Core/Module/ModuleEntry.h>\nROCKS_IMPLEMENT_MODULE(Unused, ExtDyn)\n");

        // 바탕 모듈: 소스 대신 바탕 빌드 출력(Windows import 라이브러리, 그 밖 공유 라이브러리)을 가진 PrebuiltShared 선언이다.
        NativeModuleInput[] prebuilt = [.. modular.Modules.Where(module => module.Name is "Core" or "Lib" or "Launch").Select(module => module with
        {
            Sources = [],
            PrebuiltLibraries = [baseBuild.ModuleOutputs[module.Name]],
            PrebuiltShared = true
        })];
        NativeModuleInput[] modules =
        [
            .. prebuilt,
            new() { Name = ExtensionModule, Sources = [extensionSource], PublicDependencies = ["Lib"], DynamicModules = [ExtensionDynamicModule] },
            new() { Name = ExtensionDynamicModule, Sources = [dynamicSource], PublicDependencies = ["Core"] }
        ];
        string buildId;
        string engineVersion;
        string fingerprint;
        int maxOrder;
        using (JsonDocument document = JsonDocument.Parse(File.ReadAllBytes(baseManifest)))
        {
            JsonElement root = document.RootElement;
            buildId = root.GetProperty("buildId").GetString()!;
            engineVersion = root.GetProperty("engineVersion").GetString()!;
            fingerprint = root.GetProperty("toolchainFingerprint").GetString()!;
            maxOrder = root.GetProperty("modules").EnumerateArray().Max(row => row.GetProperty("order").GetInt32());
        }

        var modularBase = new ModularBase(buildId, engineVersion, fingerprint, maxOrder + 1, [new("Zeta", false), new("Alpha", true)], []);
        NativeBuildRequest extension = modular with
        {
            OutputDirectory = Path.Combine(fixture, "out-extension"),
            Modules = modules,
            Targets = [ExtensionModule],
            ModularBase = modularBase
        };
        var builder = new NativeBuildEngine();
        NativeBuildResult built = await builder.BuildAsync(extension);
        Check(built.Succeeded, "Modular extension build failed: " + ModularManifestTests.Failure(built));
        string bin = Path.Combine(extension.OutputDirectory, "bin");
        string Shared(string module) => Path.Combine(bin, LinkTypes.SharedLibraryFileName(target, module, platform, NativeConfiguration.Debug));
        string manifestPath = Path.Combine(bin, ModuleManifests.FileName(target, platform, NativeConfiguration.Debug));
        Check(built.ModuleManifestPath == manifestPath && File.Exists(manifestPath), "extension manifest path: " + built.ModuleManifestPath);
        Check(Directory.EnumerateFiles(bin).All(file => !Path.GetFileName(file).StartsWith(target + "-Core", StringComparison.OrdinalIgnoreCase) &&
                !Path.GetFileName(file).StartsWith(target + "-Lib", StringComparison.OrdinalIgnoreCase) && !file.EndsWith(".exe", StringComparison.Ordinal)),
            "an extension build links neither the prebuilt modules nor an executable: " + string.Join(", ", Directory.EnumerateFiles(bin).Select(Path.GetFileName)));
        Check(!Directory.EnumerateFiles(extension.OutputDirectory, "*.BuildInfo.cpp", SearchOption.AllDirectories).Any() &&
            !Directory.EnumerateFiles(extension.OutputDirectory, "*" + ModuleTables.FileSuffix, SearchOption.AllDirectories).Any(),
            "an extension build generates no build information or module table translation unit");

        // 쓰는 쪽 compile: 바탕 모듈 API 매크로는 import, 자기 매크로는 export다.
        string definitions = File.ReadAllText(ModuleDefinitions.PathOf(extension.OutputDirectory, ExtensionModule));
        Check(definitions.Contains("#define " + LinkTypes.ApiMacro("Lib") + " " + LinkTypes.ImportSpelling(platform), StringComparison.Ordinal) &&
            definitions.Contains("#define " + LinkTypes.ApiMacro(ExtensionModule) + " " + LinkTypes.ExportSpelling(platform), StringComparison.Ordinal),
            "the extension module imports the prebuilt shared library API and exports its own:\n" + definitions);
        pass("modular extension: prebuilt shared modules are imported, not linked again, with no executable, build information or module table TU");

        using (JsonDocument manifest = JsonDocument.Parse(File.ReadAllBytes(manifestPath)))
        {
            JsonElement document = manifest.RootElement;
            Check(document.EnumerateObject().Select(property => property.Name)
                    .SequenceEqual(["schema", "buildId", "engineVersion", "toolchainFingerprint", "plugins", "targetPlugins", "modules"]),
                "extension manifest keys");
            Check(document.GetProperty("schema").GetInt32() == ModuleManifests.Schema && document.GetProperty("buildId").GetString() == buildId &&
                document.GetProperty("engineVersion").GetString() == engineVersion &&
                document.GetProperty("toolchainFingerprint").GetString() == fingerprint, "the extension manifest header is the base header");
            Check(document.GetProperty("plugins").GetArrayLength() == 0, "an extension without plugin modules lists no plugin manifests");
            string[] targetPlugins = [.. document.GetProperty("targetPlugins").EnumerateArray()
                .Select(plugin => plugin.GetProperty("name").GetString() + ":" + plugin.GetProperty("enabled").GetBoolean())];
            Check(targetPlugins.SequenceEqual(["Alpha:True", "Zeta:False"]), "targetPlugins in name order: " + string.Join(", ", targetPlugins));
            JsonElement[] rows = [.. document.GetProperty("modules").EnumerateArray()];
            string[] names = [.. rows.Select(row => row.GetProperty("name").GetString()!)];
            Check(names.SequenceEqual([ExtensionDynamicModule, ExtensionModule]), "extension rows (prebuilt modules excluded): " + string.Join(", ", names));
            for (int index = 0; index < rows.Length; ++index)
            {
                JsonElement row = rows[index];
                string name = names[index];
                string file = Path.Combine(bin, row.GetProperty("file").GetString()!);
                Check(row.GetProperty("order").GetInt32() == modularBase.FirstOrder + index, "row order of " + name + " starts at FirstOrder");
                Check(!row.GetProperty("host").GetBoolean(), "an extension row is never a host row: " + name);
                Check(file == Shared(name) && new FileInfo(file).Length == row.GetProperty("size").GetInt64(), "row file and size of " + name);
                Check(row.GetProperty("onRequest").GetBoolean() == (name == ExtensionDynamicModule), "row on-request flag of " + name);
            }

            string[] DependenciesOf(int index) => [.. rows[index].GetProperty("dependencies").EnumerateArray().Select(value => value.GetString()!)];
            Check(DependenciesOf(1).SequenceEqual(["Lib"]) && DependenciesOf(0).SequenceEqual(["Core"]),
                "extension row dependencies name the prebuilt modules");
        }

        pass("modular extension: manifest with the base header, rows from FirstOrder without a host row, and targetPlugins");

        // 적재: 확장 공유 라이브러리는 바탕 Lib만 import하고(동적 모듈은 아니다), 바탕 라이브러리를 먼저 적재하면 그것으로 import를 푼다.
        // 도구 출력 머리의 자기 파일 이름은 뺀다.
        string[] imports = [.. (await ModularManifestTests.FixtureImports(extension, Shared(ExtensionModule)))
            .Where(name => !name.Equals(Path.GetFileName(Shared(ExtensionModule)), StringComparison.OrdinalIgnoreCase))];
        string baseLib = Path.Combine(Path.GetDirectoryName(baseManifest)!, LinkTypes.SharedLibraryFileName(target, "Lib", platform, NativeConfiguration.Debug));
        string baseCore = Path.Combine(Path.GetDirectoryName(baseManifest)!, LinkTypes.SharedLibraryFileName(target, "Core", platform, NativeConfiguration.Debug));
        Check(imports.SequenceEqual([Path.GetFileName(baseLib)], StringComparer.OrdinalIgnoreCase),
            "the extension shared library imports only the prebuilt Lib: " + string.Join(", ", imports));
        IntPtr core = NativeLibrary.Load(baseCore);
        IntPtr lib = NativeLibrary.Load(baseLib);
        try
        {
            IntPtr loaded = NativeLibrary.Load(Shared(ExtensionModule));
            try
            {
                Check(NativeLibrary.TryGetExport(loaded, "ExtValue", out IntPtr value) && value != IntPtr.Zero, "the extension exports ExtValue");
                Check(Marshal.GetDelegateForFunctionPointer<ExtensionValue>(value)() == 8, "the extension calls the prebuilt Lib");
                Check(NativeLibrary.TryGetExport(loaded, ModuleTables.ExportedEntrySymbol, out IntPtr entry) && entry != IntPtr.Zero,
                    "the extension shared library exports its module entry point");
            }
            finally
            {
                NativeLibrary.Free(loaded);
            }
        }
        finally
        {
            NativeLibrary.Free(lib);
            NativeLibrary.Free(core);
        }

        NativeBuildResult again = await builder.BuildAsync(extension);
        Check(again.Succeeded && again.ExecutedActions == 0, "an unchanged extension rebuild must execute nothing");
        pass("modular extension: the extension library resolves its imports against the loaded base libraries; an unchanged rebuild is a no-op");

        // 프로젝트 플러그인 모듈(Docs/Design/RocksStrata 30.4절 4 — ST7a3): 플러그인 binaries 폴더에 링크하고 그 폴더의 같은 이름 manifest에
        // 이어지는 order로 싣는다. 확장 manifest plugins는 바탕의 엔진 플러그인(root Engine)과 프로젝트 플러그인(root Project)을 이름 순서로
        // 가리킨다.
        string pluginSource = Write("water/water.cpp", """
            #include <Core/Module/ModuleEntry.h>

            ROCKS_IMPLEMENT_MODULE(Unused, WaterRuntime)

            """);
        string manifestName = ModuleManifests.FileName(target, platform, NativeConfiguration.Debug);
        string platformDirectory = LinkTypes.PlatformDirectory(platform);
        string engineManifest = $"../Plugins/Importers/Gltf/Binaries/{platformDirectory}/{manifestName}";
        NativeModuleInput pluginModule = new()
        {
            Name = "WaterRuntime",
            Sources = [pluginSource],
            PublicDependencies = [ExtensionModule],
            Plugin = new("Water", "Water")
        };
        NativeBuildRequest pluginExtension = extension with
        {
            OutputDirectory = Path.Combine(fixture, "out-extension-plugin"),
            Modules = [.. modules, pluginModule],
            Targets = [ExtensionModule, pluginModule.Name],
            ModularBase = modularBase with { EnginePlugins = [new("Gltf", engineManifest)] }
        };
        NativeBuildResult pluginBuilt = await builder.BuildAsync(pluginExtension);
        Check(pluginBuilt.Succeeded, "Modular extension build with a plugin module failed: " + ModularManifestTests.Failure(pluginBuilt));
        string pluginFolder = LinkTypes.SharedLibraryDirectory(pluginExtension.OutputDirectory, pluginModule, platform);
        string pluginLibrary = Path.Combine(pluginFolder, LinkTypes.SharedLibraryFileName(target, pluginModule.Name, platform, NativeConfiguration.Debug));
        Check(pluginFolder == Path.Combine(pluginExtension.OutputDirectory, "Plugins", "Water", "Binaries", platformDirectory) &&
            File.Exists(pluginLibrary), "the plugin module links into the plugin binaries folder: " + pluginLibrary);
        using (JsonDocument manifest = JsonDocument.Parse(File.ReadAllBytes(pluginBuilt.ModuleManifestPath!)))
        {
            JsonElement document = manifest.RootElement;
            string[] entries = [.. document.GetProperty("plugins").EnumerateArray().Select(entry => string.Join("|",
                entry.EnumerateObject().Select(property => property.Name + "=" + property.Value.GetString())))];
            string[] expected =
            [
                $"name=Gltf|manifest={engineManifest}|root=Engine",
                $"name=Water|manifest=../Plugins/Water/Binaries/{platformDirectory}/{manifestName}|root=Project"
            ];
            Check(entries.SequenceEqual(expected), "project manifest plugins (Engine and Project entries in name order): " + string.Join(", ", entries));
            string[] names = [.. document.GetProperty("modules").EnumerateArray().Select(row => row.GetProperty("name").GetString()!)];
            Check(names.SequenceEqual([ExtensionDynamicModule, ExtensionModule]), "plugin rows stay out of the project manifest: " +
                string.Join(", ", names));
        }

        using (JsonDocument manifest = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(pluginFolder, manifestName))))
        {
            JsonElement document = manifest.RootElement;
            Check(document.EnumerateObject().Select(property => property.Name)
                    .SequenceEqual(["schema", "buildId", "engineVersion", "toolchainFingerprint", "plugins", "modules"]) &&
                document.GetProperty("buildId").GetString() == buildId && document.GetProperty("plugins").GetArrayLength() == 0,
                "the plugin manifest has the base header, no plugins and no targetPlugins");
            JsonElement[] rows = [.. document.GetProperty("modules").EnumerateArray()];
            Check(rows.Length == 1 && rows[0].GetProperty("name").GetString() == pluginModule.Name &&
                rows[0].GetProperty("order").GetInt32() == modularBase.FirstOrder + 2 && !rows[0].GetProperty("host").GetBoolean() &&
                rows[0].GetProperty("size").GetInt64() == new FileInfo(pluginLibrary).Length,
                "the plugin manifest row continues the extension order");
        }

        pass("modular extension: a project plugin module links into its plugin binaries folder with its own manifest; the project manifest " +
            "lists Engine and Project plugin entries");

        // 입력 검사다.
        Rejects(extension with { LinkType = NativeLinkType.Monolithic }, "needs LinkType Modular", "a Monolithic extension build");
        Rejects(extension with { ModularBase = null }, "accepted only in a Modular extension build", "PrebuiltShared without ModularBase");
        Rejects(extension with { ModularBase = modularBase with { BuildId = buildId.ToUpperInvariant() } }, "ModularBase.BuildId", "an uppercase build id");
        Rejects(extension with { ModularBase = modularBase with { ToolchainFingerprint = "abc" } }, "ModularBase.ToolchainFingerprint", "a short fingerprint");
        Rejects(extension with { ModularBase = modularBase with { EngineVersion = "1.2" } }, "ModularBase.EngineVersion", "a two-part engine version");
        Rejects(extension with { ModularBase = modularBase with { FirstOrder = 0 } }, "ModularBase.FirstOrder", "a zero first order");
        Rejects(extension with { ModularBase = modularBase with { TargetPlugins = [new("Alpha", true), new("alpha", false)] } }, "duplicate plugin name",
            "duplicate target plugins");
        Rejects(extension with { TargetName = null }, "needs NativeBuildRequest.TargetName", "an extension without a host target name");
        Rejects(extension with { Targets = [] }, "needs NativeBuildRequest.Targets", "an extension without targets");
        // 대상에서 닿지 않는 실행 모듈(게임 Editor 타깃 요청 안의 Game 타깃 실행 모듈)은 받고, 대상에서 닿는 실행 모듈은 거부한다.
        NativeModuleInput tool = new()
        {
            Name = "Tool",
            Kind = NativeModuleKind.Executable,
            ExecutableName = "ToolHost",
            Sources = [extensionSource],
            PublicDependencies = [ExtensionModule, "Launch"]
        };
        InputValidation.Validate(extension with { Modules = [.. modules, tool] });
        Rejects(extension with { Modules = [.. modules, tool], Targets = [.. extension.Targets, tool.Name] }, "has no executable",
            "an executable in an extension build");
        Rejects(extension with { Modules = [.. modules, tool with { ExecutableName = "bin/ToolHost" }] }, "must be a plain file name",
            "an executable name with a directory");
        Rejects(extension with { Modules = [.. modules, tool with { ExecutableName = ".." }] }, "must be a plain file name",
            "a dot-dot executable name");
        Rejects(extension with
        {
            Modules = [.. modules.Select(module => module.Name == ExtensionModule ? module with { ExecutableName = "Ext" } : module)]
        }, "must be a plain file name", "an executable name on a library module");
        Rejects(pluginExtension with { ModularBase = pluginExtension.ModularBase! with { EnginePlugins = [new("Gltf", engineManifest), new("gltf", engineManifest)] } },
            "invalid or duplicate plugin name", "duplicate engine plugins");
        Rejects(pluginExtension with { ModularBase = pluginExtension.ModularBase! with { EnginePlugins = [new("Water", engineManifest)] } },
            "same name as a plugin this build links", "an engine plugin named like a built plugin");
        Rejects(pluginExtension with { ModularBase = pluginExtension.ModularBase! with { EnginePlugins = [new("Gltf", "../Plugins/Gltf/" + manifestName)] } },
            "must be ../Plugins/<folder>/Binaries/<platform>/", "an engine plugin manifest path without Binaries");
        Rejects(pluginExtension with { ModularBase = pluginExtension.ModularBase! with { EnginePlugins = [new("Gltf", engineManifest.Replace("Gltf", "..", StringComparison.Ordinal))] } },
            "must be ../Plugins/<folder>/Binaries/<platform>/", "an engine plugin manifest path that leaves the plugins folder");
        Rejects(extension with
        {
            Modules = [.. modules.Select(module => module.Name == "Lib" ? module with { Plugin = new("Plug", "Plug") } : module)]
        }, "carries no plugin identity", "a PrebuiltShared module with a plugin identity");
        Rejects(extension with
        {
            Modules = [.. modules.Select(module => module.Name == "Lib" ? module with { Sources = [extensionSource] } : module)]
        }, "no sources", "a PrebuiltShared module with sources");
        Rejects(extension with
        {
            Modules = [.. modules.Select(module => module.Name == "Lib" ? module with { PrebuiltLibraries = [] } : module)]
        }, "no sources", "a PrebuiltShared module without libraries");
        Rejects(extension with
        {
            Modules = [.. modules.Select(module => module.Name == "Lib" ? module with { PrebuiltShared = false } : module)]
        }, "prebuilt static", "a prebuilt static module in a Modular build");
        pass("modular extension: a malformed base or engine plugin list, a missing host name or targets, reached executables, misused PrebuiltShared " +
            "and malformed executable names are rejected; an executable the targets do not reach is accepted");
    }

    private static void Rejects(NativeBuildRequest request, string expected, string name)
    {
        try
        {
            InputValidation.Validate(request);
        }
        catch (ArgumentException error)
        {
            Check(error.Message.Contains(expected, StringComparison.Ordinal), $"{name}: unexpected message: {error.Message}");
            return;
        }

        Check(false, name + " was not rejected");
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
