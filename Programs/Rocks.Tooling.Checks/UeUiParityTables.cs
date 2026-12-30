using System.Globalization;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

/// <summary>
/// UI의 UE 실행 기준값(Docs/Design/UiToolkit/47-UeParityDump.ko.md)을 다룬다. 장면 원본
/// <c>Extras/UeUiParityDump/Scenes/*.json5</c>를 검사·정규화해 UE 덤프 입력(<see cref="CanonicalScenes"/>)을 만들고,
/// 덤프 결과 <c>Baselines/*.json</c>을 Rocks 시험 헤더(<see cref="OutputPath"/>)로 바꾼다. 정책 검사
/// <c>ue-ui-parity-tables</c>는 기준값의 장면 해시·덤프 코드 해시가 지금 원본과 같은지, 생성 헤더가 지금 만든 결과와
/// byte 단위로 같은지 본다.
/// </summary>
public static class UeUiParityTables
{
    public const string ToolRoot = "Extras/UeUiParityDump";
    public const string ScenesDirectory = ToolRoot + "/Scenes";
    public const string BaselinesDirectory = ToolRoot + "/Baselines";
    public const string OutputPath = "Engine/Source/Runtime/UiFramework/Tests/UeParity/UeParityBaselines.generated.h";
    public const int GeneratorVersion = 1;

    /// <summary>기준값을 받는 UE 판이다(47.4절).</summary>
    public const string EngineVersion = "5.8.4";

    public const int EngineChangelist = 58902052;

    /// <summary>장면 묶음 이름이다. 파일 이름(<c>Scenes/&lt;묶음&gt;.json5</c>)과 UE 자동화 시험 이름에 쓴다.</summary>
    public static readonly string[] Suites = ["Layout", "Routing", "Focus"];

    /// <summary>덤프 프로젝트의 빌드 대상 이름이다.</summary>
    public const string TargetName = "UeUiParityDumpEditor";

    /// <summary>UE 자동화 시험 이름 앞부분이다(<c>Rocks.Parity.&lt;묶음&gt;</c>).</summary>
    public const string TestPrefix = "Rocks.Parity";

    /// <summary>
    /// <c>Build.bat</c>에 대상·프로젝트 경로 다음으로 넘기는 인자다. 실행 인자와 함께 덤프 코드 해시에 들어간다(47.4절).
    /// </summary>
    public static readonly string[] BuildArguments = ["Win64", "Development", "-WaitMutex", "-NoHotReloadFromIDE"];

    /// <summary><c>UnrealEditor-Cmd.exe</c>에 프로젝트 경로 다음으로 넘기는 인자다.</summary>
    public static readonly string[] RunArguments =
    [
        $"-ExecCmds=Automation RunTests {TestPrefix};Quit", "-unattended", "-nullrhi", "-nosplash", "-nosound", "-stdout",
        "-FullStdOutLogOutput",
    ];

    private const string RuleId = "ue-ui-parity-tables";

    // 기준값의 예약 마디 이름이다(47.6절). none은 없음, window는 UE 창 자체다. UE는 초점 받을 마디가 없으면 SWindow에
    // 초점을 준다. Rocks에는 창 Element가 없어 차이 표로 다룬다(47.3절). preprocessor는 전처리기 단계가 붙인 입력
    // 전처리기의 기록 줄 마디다.
    private const string NoneNode = "none";
    private const string WindowNode = "window";
    private const string PreprocessorNode = "preprocessor";
    private const int NoneIndex = -1;
    private const int WindowIndex = -2;
    private const int PreprocessorIndex = -3;

    private const int MaxUsers = 4;

    // UE가 시작 때 만드는 주 사용자다(SlateAppPrimaryPlatformUser).
    private const int PrimaryUser = 0;

    private static readonly Regex SceneIdPattern = new("^[A-Z][A-Za-z0-9]*$");
    private static readonly Regex NodeIdPattern = new("^[A-Za-z][A-Za-z0-9_]*$");
    private static readonly Regex KeyPattern = new("^[A-Za-z0-9_]+$");
    private static readonly string[] ReservedNodeIds = [NoneNode, WindowNode, PreprocessorNode];

    // 단계 종류마다 쓸 수 있는 키다. 다른 키는 그 종류에서 뜻이 없어 실수로 본다.
    private static readonly Dictionary<string, string[]> StepKeys = new()
    {
        ["move"] = ["id", "kind", "pos", "user"],
        ["down"] = ["id", "kind", "pos", "button", "user"],
        ["up"] = ["id", "kind", "pos", "button", "user"],
        ["keyDown"] = ["id", "kind", "key", "user"],
        ["keyUp"] = ["id", "kind", "key", "user"],
        ["focus"] = ["id", "kind", "node", "user"],
        ["setDpi"] = ["id", "kind", "dpi"],
        ["preprocessor"] = ["id", "kind", "handles"],
        ["setVisibility"] = ["id", "kind", "node", "visibility"],
        ["setEnabled"] = ["id", "kind", "node", "enabled"],
        ["frame"] = ["id", "kind"],
        ["openMenu"] = ["id", "kind", "node", "focus", "user"],
    };

    private static readonly string[] RecordEvents =
    [
        "PointerEnter", "PointerLeave", "PointerMove", "PointerDown", "PointerUp", "KeyDown", "KeyUp", "Navigation", "FocusReceived",
        "FocusLost",
    ];

    private static readonly string[] Phases = ["Preview", "Bubble", "Direct"];
    private static readonly string[] Results = ["Handled", "Unhandled", "None"];

    // UE 보조 키 FKey 이름이다. 덤프는 누른 보조 키로 이후 키 사건의 FModifierKeysState를 만든다(47.3.5절).
    private static readonly string[] ModifierKeys = ["LeftShift", "RightShift", "LeftControl", "RightControl", "LeftAlt", "RightAlt"];
    private static readonly string[] Buttons = ["Left", "Right", "Middle"];

    private static readonly Dictionary<string, string> StepKinds = new()
    {
        ["move"] = "Move",
        ["down"] = "Down",
        ["up"] = "Up",
        ["keyDown"] = "KeyDown",
        ["keyUp"] = "KeyUp",
        ["focus"] = "Focus",
        ["setDpi"] = "SetDpi",
        ["preprocessor"] = "Preprocessor",
        ["setVisibility"] = "SetVisibility",
        ["setEnabled"] = "SetEnabled",
        ["frame"] = "Frame",
        ["openMenu"] = "OpenMenu",
    };

    // UE EFocusCause → Rocks FocusCause(47.3절). 표에 없는 원인은 차이 처리 대상이라 생성이 실패한다.
    private static readonly Dictionary<string, string> FocusCauses = new()
    {
        ["Mouse"] = "Pointer",
        ["Navigation"] = "Navigation",
        ["SetDirectly"] = "Direct",
    };

    private static readonly UeUiParitySchema.Field PreprocessorHandles =
        new("handles", UeUiParitySchema.FieldKind.Events, new List<string>());

    // UE INDEX_NONE이다.
    private const int UeIndexNone = -1;

    // 창 픽셀 정수 확인의 허용값이다(float 곱의 반올림 오차).
    private const float WholePixelTolerance = 0.001f;

    /// <summary>장면·기준값이 규칙을 어겼다. 메시지는 파일과 위치를 담는다.</summary>
    public sealed class ParityDataException(string message) : Exception(message);

    // Props·Slot은 47.3.1절 표(UeUiParitySchema)대로 기본값까지 채운 값이다. Slot은 부모에 slot 표가 있을 때만 있다.
    private sealed record NodeModel(
        string Id,
        string Type,
        int Parent,
        string Visibility,
        bool Enabled,
        SortedDictionary<string, object?> Props,
        SortedDictionary<string, object?>? Slot,
        string? ParentType);

    // Handles는 preprocessor 단계가 처리할 사건 이름이다(다른 단계는 비어 있다). Visibility·Enabled는
    // setVisibility·setEnabled 단계의 값이다(다른 단계는 기본값 Visible·참). Focus는 openMenu 단계가
    // 메뉴에 초점을 넣는지다(기본 참).
    private sealed record StepModel(
        string Id,
        string Kind,
        double X,
        double Y,
        string Button,
        string Key,
        string Node,
        int User,
        double Dpi,
        List<string> Handles,
        string Visibility,
        bool Enabled,
        bool Focus);

    private sealed record SceneModel(
        string Id,
        string Suite,
        double WindowX,
        double WindowY,
        double Dpi,
        double AppScale,
        int Users,
        List<NodeModel> Nodes,
        List<StepModel> Steps);

    /// <summary>장면 폴더가 있는가(없는 가지에서는 검사를 건너뛴다).</summary>
    public static bool Exists(string root) => Directory.Exists(Path.Combine(Path.GetFullPath(root), ScenesDirectory));

    /// <summary>
    /// 장면 원본을 검사해 UE 덤프 입력을 만든다. 키는 정렬하고 기본값을 모두 채운다. 같은 원본은 같은 byte다.
    /// </summary>
    /// <exception cref="ParityDataException">원본이 규칙을 어겼다.</exception>
    public static byte[] CanonicalScenes(string root)
    {
        Dictionary<string, List<SceneModel>> suites = LoadScenes(root);
        using var stream = new MemoryStream();
        using (var writer = new Utf8JsonWriter(stream))
        {
            writer.WriteStartObject();
            foreach (string suite in Suites.Order(StringComparer.Ordinal))
            {
                writer.WriteStartArray(suite);
                foreach (SceneModel scene in suites[suite])
                {
                    WriteScene(writer, scene);
                }

                writer.WriteEndArray();
            }

            writer.WriteEndObject();
        }

        stream.WriteByte((byte)'\n');
        return stream.ToArray();
    }

    /// <summary>정규화한 장면(<see cref="CanonicalScenes"/> 결과)의 BLAKE3(소문자 hex)다.</summary>
    public static string SceneHash(byte[] canonicalScenes) => Blake3.Hasher.Hash(canonicalScenes).ToString();

    /// <summary>
    /// 덤프 코드의 BLAKE3다. <paramref name="projectDirectory"/>는 <c>Source/</c>와 <c>.uproject</c>를 담은 폴더로, 저장소의
    /// <see cref="ToolRoot"/>나 덤프 작업 폴더다. 경로를 정렬하고 줄 끝을 LF로 맞춘 뒤, 파일마다 상대 경로·NUL·내용·NUL을 잇고, 끝에
    /// 빌드·실행 인자(<see cref="BuildArguments"/>, <see cref="RunArguments"/>)를 NUL로 이어 붙인다.
    /// </summary>
    public static string DumpCodeHash(string projectDirectory)
    {
        string directory = Path.GetFullPath(projectDirectory);
        var files = Directory.EnumerateFiles(Path.Combine(directory, "Source"), "*", SearchOption.AllDirectories)
            .Concat(Directory.EnumerateFiles(directory, "*.uproject"))
            .Select(path => Path.GetRelativePath(directory, path).Replace('\\', '/'))
            .Order(StringComparer.Ordinal)
            .ToList();
        using var hasher = Blake3.Hasher.New();
        foreach (string relative in files)
        {
            string text = File.ReadAllText(Path.Combine(directory, relative), new UTF8Encoding(false)).Replace("\r\n", "\n");
            hasher.Update(Encoding.UTF8.GetBytes(relative));
            hasher.Update([0]);
            hasher.Update(Encoding.UTF8.GetBytes(text));
            hasher.Update([0]);
        }

        foreach (string argument in new[] { "<build>", TargetName }.Concat(BuildArguments).Append("<run>").Concat(RunArguments))
        {
            hasher.Update(Encoding.UTF8.GetBytes(argument));
            hasher.Update([0]);
        }

        return hasher.Finalize().ToString();
    }

    /// <summary>
    /// 덤프 결과(UE가 쓴 <c>Dump/&lt;묶음&gt;.json</c>)에 판·해시 머리를 붙여 기준값 파일 내용으로 만든다. 해시는 UE가 실제로 읽은
    /// 작업 폴더 사본에서 잰 값이다(47.4절).
    /// </summary>
    public static string BaselineFile(string suite, string dumpJson, string sceneHash, string dumpHash, DateOnly date)
    {
        using JsonDocument dump = JsonDocument.Parse(dumpJson);
        if (!dump.RootElement.TryGetProperty("scenes", out JsonElement scenes) || scenes.ValueKind != JsonValueKind.Array)
        {
            throw new ParityDataException($"UE dump for {suite} has no scenes array");
        }

        using var stream = new MemoryStream();
        using (var writer = new Utf8JsonWriter(stream, new JsonWriterOptions { Indented = true }))
        {
            writer.WriteStartObject();
            writer.WriteString("engine", EngineVersion);
            writer.WriteNumber("changelist", EngineChangelist);
            writer.WriteString("sceneHash", sceneHash);
            writer.WriteString("dumpHash", dumpHash);
            writer.WriteString("date", date.ToString("yyyy-MM-dd", CultureInfo.InvariantCulture));
            writer.WritePropertyName("scenes");
            scenes.WriteTo(writer);
            writer.WriteEndObject();
        }

        return Encoding.UTF8.GetString(stream.ToArray()).Replace("\r\n", "\n") + "\n";
    }

    /// <summary>생성 헤더 텍스트다.</summary>
    /// <exception cref="ParityDataException">장면·기준값이 규칙을 어겼거나 기준값이 낡았다.</exception>
    public static string Generate(string root)
    {
        Dictionary<string, List<SceneModel>> suites = LoadScenes(root);
        string sceneHash = SceneHash(CanonicalScenes(root));
        string dumpHash = DumpCodeHash(Path.Combine(Path.GetFullPath(root), ToolRoot));
        var text = new StringBuilder();
        text.Append("// Generated file. Do not edit by hand: Rocks.ToolTests ue-ui-parity-tables --root . --write\n");
        text.Append($"// Generator version {GeneratorVersion}. Unreal Engine {EngineVersion} changelist {EngineChangelist}.\n");
        text.Append("// Scenes: Extras/UeUiParityDump/Scenes. Baselines: Extras/UeUiParityDump/Baselines.\n");
        text.Append("#pragma once\n\n#include \"UeParityTypes.h\"\n\nnamespace rocks::ui::ue_parity {\n\n// clang-format off\n");
        var sceneNames = new List<string>();
        foreach (string suite in Suites)
        {
            List<SceneModel> scenes = suites[suite];
            string path = $"{BaselinesDirectory}/{suite}.json";
            Dictionary<string, JsonElement> baselines = LoadBaselines(root, path, sceneHash, dumpHash, out JsonDocument? document);
            using (document)
            {
                foreach (SceneModel scene in scenes)
                {
                    if (!baselines.TryGetValue(scene.Id, out JsonElement baseline))
                    {
                        throw new ParityDataException($"{path}: scene '{scene.Id}' has no baseline (run ue-ui-parity-dump)");
                    }

                    EmitScene(text, path, scene, baseline);
                    sceneNames.Add(scene.Id);
                }

                foreach (string id in baselines.Keys.Where(id => scenes.All(scene => scene.Id != id)))
                {
                    throw new ParityDataException($"{path}: baseline scene '{id}' is not in the scene sources (run ue-ui-parity-dump)");
                }
            }
        }

        text.Append("inline constexpr SceneDesc Scenes[] = {\n");
        foreach (string name in sceneNames)
        {
            text.Append($"    {name}Scene,\n");
        }

        text.Append("};\n// clang-format on\n\n} // namespace rocks::ui::ue_parity\n");
        return text.ToString();
    }

    /// <summary>저장소의 생성 헤더가 지금 만든 결과와 같은지, 기준값이 낡지 않았는지 본다.</summary>
    public static IReadOnlyList<CheckFailure> Check(string root)
    {
        if (!Exists(root))
        {
            return [];
        }

        string expected;
        try
        {
            expected = Generate(root);
        }
        // 기준값 구조가 틀리면 GetProperty·GetInt32 등이 KeyNotFound·InvalidOperation을 던진다. 메모리 부족 말고는 모두 위반으로
        // 보고한다(정책 실행 전체를 멈추지 않는다).
        catch (Exception exception) when (exception is not OutOfMemoryException)
        {
            return [new(ScenesDirectory, 0, RuleId, exception.Message)];
        }

        string path = Path.Combine(Path.GetFullPath(root), OutputPath);
        if (!File.Exists(path))
        {
            return [new(OutputPath, 0, RuleId, "generated UE parity baselines are missing (run ue-ui-parity-tables --write)")];
        }

        if (File.ReadAllText(path, new UTF8Encoding(false)) != expected)
        {
            return [new(OutputPath, 0, RuleId, "generated UE parity baselines are stale or edited (run ue-ui-parity-tables --write)")];
        }

        return [];
    }

    /// <summary>생성 헤더를 쓴다(write가 false면 차이만 본다). 바뀌었으면 true다.</summary>
    /// <exception cref="ParityDataException">장면·기준값이 규칙을 어겼거나 기준값이 낡았다.</exception>
    public static bool Run(string root, bool write)
    {
        string expected = Generate(root);
        string path = Path.Combine(Path.GetFullPath(root), OutputPath);
        if (File.Exists(path) && File.ReadAllText(path, new UTF8Encoding(false)) == expected)
        {
            return false;
        }

        if (write)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            string temporary = path + ".tmp";
            File.WriteAllText(temporary, expected, new UTF8Encoding(false));
            File.Move(temporary, path, overwrite: true);
        }

        return true;
    }

    private static Dictionary<string, List<SceneModel>> LoadScenes(string root)
    {
        var suites = new Dictionary<string, List<SceneModel>>();
        var sceneIds = new HashSet<string>(StringComparer.Ordinal);
        string directory = Path.Combine(Path.GetFullPath(root), ScenesDirectory);
        foreach (string extra in Directory.EnumerateFiles(directory)
                     .Select(path => Path.GetFileName(path))
                     .Where(name => !Suites.Any(suite => name == suite + ".json5")))
        {
            throw new ParityDataException($"{ScenesDirectory}/{extra}: not a scene suite file (expected {string.Join(", ", Suites)}.json5)");
        }

        foreach (string suite in Suites)
        {
            string relative = $"{ScenesDirectory}/{suite}.json5";
            string path = Path.Combine(directory, suite + ".json5");
            if (!File.Exists(path))
            {
                throw new ParityDataException($"{relative}: missing scene suite file");
            }

            using JsonDocument document = Json5Reader.ParseDocument(File.ReadAllBytes(path));
            var reader = new SceneReader(relative);
            JsonElement rootObject = reader.Object(document.RootElement, "document", ["scenes"]);
            var scenes = new List<SceneModel>();
            foreach (JsonElement scene in reader.Array(rootObject, "scenes", required: true))
            {
                SceneModel model = reader.Scene(scene, suite);
                if (!sceneIds.Add(model.Id))
                {
                    throw new ParityDataException($"{relative}: scene id '{model.Id}' is used twice");
                }

                scenes.Add(model);
            }

            suites[suite] = scenes;
        }

        return suites;
    }

    private static void WriteScene(Utf8JsonWriter writer, SceneModel scene)
    {
        writer.WriteStartObject();
        writer.WriteNumber("appScale", scene.AppScale);
        writer.WriteNumber("dpi", scene.Dpi);
        writer.WriteString("id", scene.Id);
        writer.WritePropertyName("root");
        WriteNode(writer, scene, 0);
        writer.WriteStartArray("steps");
        foreach (StepModel step in scene.Steps)
        {
            writer.WriteStartObject();
            writer.WriteString("button", step.Button);
            writer.WriteNumber("dpi", step.Dpi);
            writer.WriteBoolean("enabled", step.Enabled);
            writer.WriteBoolean("focus", step.Focus);
            writer.WriteStartArray("handles");
            foreach (string handle in step.Handles)
            {
                writer.WriteStringValue(handle);
            }

            writer.WriteEndArray();
            writer.WriteString("id", step.Id);
            writer.WriteString("key", step.Key);
            writer.WriteString("kind", step.Kind);
            writer.WriteString("node", step.Node);
            WritePair(writer, "pos", step.X, step.Y);
            writer.WriteNumber("user", step.User);
            writer.WriteString("visibility", step.Visibility);
            writer.WriteEndObject();
        }

        writer.WriteEndArray();
        writer.WriteNumber("users", scene.Users);
        WritePair(writer, "window", scene.WindowX, scene.WindowY);
        writer.WriteEndObject();
    }

    private static void WriteNode(Utf8JsonWriter writer, SceneModel scene, int index)
    {
        NodeModel node = scene.Nodes[index];
        writer.WriteStartObject();
        writer.WriteStartArray("children");
        for (int child = 0; child < scene.Nodes.Count; ++child)
        {
            if (scene.Nodes[child].Parent == index)
            {
                WriteNode(writer, scene, child);
            }
        }

        writer.WriteEndArray();
        writer.WriteBoolean("enabled", node.Enabled);
        writer.WriteString("id", node.Id);
        WriteFields(writer, "props", node.Props);
        if (node.Slot is not null)
        {
            WriteFields(writer, "slot", node.Slot);
        }

        writer.WriteString("type", node.Type);
        writer.WriteString("visibility", node.Visibility);
        writer.WriteEndObject();
    }

    private static void WriteFields(Utf8JsonWriter writer, string name, SortedDictionary<string, object?> values)
    {
        writer.WriteStartObject(name);
        foreach ((string key, object? value) in values)
        {
            UeUiParitySchema.WriteValue(writer, key, value);
        }

        writer.WriteEndObject();
    }

    private static void WritePair(Utf8JsonWriter writer, string name, double x, double y)
    {
        writer.WriteStartArray(name);
        writer.WriteNumberValue(x);
        writer.WriteNumberValue(y);
        writer.WriteEndArray();
    }

    private static Dictionary<string, JsonElement> LoadBaselines(string root, string relative, string sceneHash, string dumpHash,
        out JsonDocument? document)
    {
        string path = Path.Combine(Path.GetFullPath(root), relative);
        if (!File.Exists(path))
        {
            throw new ParityDataException($"{relative}: missing baseline (run ue-ui-parity-dump)");
        }

        document = JsonDocument.Parse(File.ReadAllBytes(path));
        JsonElement top = document.RootElement;
        string engine = top.GetProperty("engine").GetString() ?? "";
        int changelist = top.GetProperty("changelist").GetInt32();
        if (engine != EngineVersion || changelist != EngineChangelist)
        {
            throw new ParityDataException($"{relative}: baseline is from Unreal Engine {engine} changelist {changelist}, expected {EngineVersion} " +
                                          $"changelist {EngineChangelist}");
        }

        if (top.GetProperty("sceneHash").GetString() != sceneHash)
        {
            throw new ParityDataException($"{relative}: scene sources changed after the dump (run ue-ui-parity-dump)");
        }

        if (top.GetProperty("dumpHash").GetString() != dumpHash)
        {
            throw new ParityDataException($"{relative}: dump code changed after the dump (run ue-ui-parity-dump)");
        }

        var scenes = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        foreach (JsonElement scene in top.GetProperty("scenes").EnumerateArray())
        {
            string id = scene.GetProperty("id").GetString() ?? "";
            if (!scenes.TryAdd(id, scene))
            {
                throw new ParityDataException($"{relative}: baseline scene '{id}' appears twice");
            }
        }

        return scenes;
    }

    private static void EmitScene(StringBuilder text, string path, SceneModel scene, JsonElement baseline)
    {
        string name = scene.Id;
        var nodeIndex = scene.Nodes.Select((node, index) => (node.Id, index)).ToDictionary(pair => pair.Id, pair => pair.index);
        var stepIndex = scene.Steps.Select((step, index) => (step.Id, index)).ToDictionary(pair => pair.Id, pair => pair.index);
        string where = $"{path}: scene '{scene.Id}'";

        // allowReserved면 none(없음)·window(UE 창)도 받는다. 상태 줄만 쓴다. allowPreprocessor면 전처리기 기록 줄의
        // preprocessor도 받는다. 기록 줄만 쓴다.
        int Node(string id, bool allowReserved, bool allowPreprocessor = false)
        {
            if (allowPreprocessor && id == PreprocessorNode)
            {
                return PreprocessorIndex;
            }

            if (allowReserved && id == NoneNode)
            {
                return NoneIndex;
            }

            if (allowReserved && id == WindowNode)
            {
                return WindowIndex;
            }

            if (nodeIndex.TryGetValue(id, out int index))
            {
                return index;
            }

            throw new ParityDataException($"{where}: unknown node '{id}' in the baseline");
        }

        int Step(string id)
        {
            if (stepIndex.TryGetValue(id, out int index))
            {
                return index;
            }

            throw new ParityDataException($"{where}: unknown step '{id}' in the baseline");
        }

        text.Append($"inline constexpr NodeDesc {name}Nodes[] = {{\n");
        foreach (NodeModel node in scene.Nodes)
        {
            var parts = new List<string>
            {
                $".id = \"{node.Id}\"",
                $".type = NodeType::{node.Type}",
                $".parent = {Index(node.Parent)}",
                $".visibility = ParityVisibility::{node.Visibility}",
            };
            if (!node.Enabled)
            {
                parts.Add(".enabled = false");
            }

            UeUiParitySchema.PropsSchema props = UeUiParitySchema.Props[node.Type];
            if (props.Group is not null)
            {
                parts.Add($".{props.Group} = {UeUiParitySchema.Initializer(props.Fields, node.Props)}");
            }

            if (node.Slot is not null)
            {
                parts.Add($".slot = {UeUiParitySchema.Initializer(UeUiParitySchema.Slots[node.ParentType!], node.Slot)}");
            }

            text.Append($"    {{{string.Join(", ", parts)}}},\n");
        }

        text.Append("};\n");
        if (scene.Steps.Count > 0)
        {
            text.Append($"inline constexpr StepDesc {name}Steps[] = {{\n");
            foreach (StepModel step in scene.Steps)
            {
                int target = step.Node.Length == 0 ? NoneIndex : Node(step.Node, allowReserved: false);
                string handles = step.Handles.Count == 0 ? "0" : string.Join(" | ", step.Handles.Select(handle => $"EventBit(ParityEvent::{handle})"));
                text.Append($"    {{\"{step.Id}\", StepKind::{StepKinds[step.Kind]}, {Float(step.X)}, {Float(step.Y)}, ParityButton::{step.Button}, " +
                            $"\"{step.Key}\", {Index(target)}, {step.User}, {Float(step.Dpi)}, {handles}, " +
                            $"ParityVisibility::{step.Visibility}, {(step.Enabled ? "true" : "false")}, {(step.Focus ? "true" : "false")}}},\n");
            }

            text.Append("};\n");
        }

        // 마디 기하는 장면 마디 순서(앞 순회)로 놓는다.
        var layout = new SortedDictionary<int, string>();
        foreach (JsonElement line in baseline.GetProperty("layout").EnumerateArray())
        {
            int node = Node(line.GetProperty("node").GetString() ?? "", allowReserved: false);
            string value = $"    {{{node}, {Float(line.GetProperty("x").GetDouble())}, {Float(line.GetProperty("y").GetDouble())}, " +
                           $"{Float(line.GetProperty("w").GetDouble())}, {Float(line.GetProperty("h").GetDouble())}, " +
                           $"{Float(line.GetProperty("scale").GetDouble())}}},\n";
            if (!layout.TryAdd(node, value))
            {
                throw new ParityDataException($"{where}: node '{scene.Nodes[node].Id}' has two layout lines");
            }
        }

        // 줄이 없는 마디는 정확히 접힌 마디와 그 자손이어야 한다(47.3절). 지금 마디 종류는 모두 자식을
        // 전부 배치하므로, 다르면 덤프 걸음의 잘못이다(차이 표로 흘려보내지 않는다). 기하는 단계를 모두
        // 돈 뒤에 읽으므로 보이기는 마지막 setVisibility 값이다.
        var absent = new bool[scene.Nodes.Count];
        for (int index = 0; index < scene.Nodes.Count; ++index)
        {
            NodeModel model = scene.Nodes[index];
            string visibility = scene.Steps.LastOrDefault(step => step.Kind == "setVisibility" && step.Node == model.Id)?.Visibility ?? model.Visibility;
            // 메뉴 내용(Menu 둘째 자식)과 그 자손도 줄이 없다(팝업 자리는 UV1 밖 — 47.3.4절).
            bool menuContent = model.Parent >= 0 && scene.Nodes[model.Parent].Type == UeUiParitySchema.MenuType &&
                               scene.Nodes.Take(index).Count(node => node.Parent == model.Parent) == 1;
            absent[index] = visibility == "Collapsed" || menuContent || (model.Parent >= 0 && absent[model.Parent]);
            if (absent[index] == layout.ContainsKey(index))
            {
                throw new ParityDataException($"{where}: node '{model.Id}' " +
                                              (absent[index] ? "is collapsed or menu content but has a layout line" : "has no layout line but is not collapsed"));
            }
        }

        text.Append($"inline constexpr LayoutLine {name}Layout[] = {{\n");
        foreach (string line in layout.Values)
        {
            text.Append(line);
        }

        text.Append("};\n");
        var records = baseline.GetProperty("records").EnumerateArray().ToList();
        if (records.Count > 0)
        {
            text.Append($"inline constexpr RecordLine {name}Records[] = {{\n");
            foreach (JsonElement record in records)
            {
                text.Append($"    {{{Step(record.GetProperty("step").GetString() ?? "")}, " +
                            $"{Index(Node(record.GetProperty("node").GetString() ?? "", allowReserved: false, allowPreprocessor: true))}, " +
                            $"ParityEvent::{Name(record, "event", RecordEvents, where)}, ParityPhase::{Name(record, "phase", Phases, where)}, " +
                            $"ParityResult::{RecordResult(record, where)}}},\n");
            }

            text.Append("};\n");
        }

        // Navigation 줄의 결과는 OnNavigation이 돌려준 규칙 이름이고, 다른 줄은 처리 여부다(47.3절 기록 줄 어휘).
        string RecordResult(JsonElement record, string at)
        {
            bool navigation = record.GetProperty("event").GetString() == "Navigation";
            return Name(record, "result", navigation ? UeUiParitySchema.NavigationRules : Results, at);
        }

        var states = baseline.GetProperty("states").EnumerateArray().ToList();
        if (states.Count != scene.Steps.Count)
        {
            throw new ParityDataException($"{where}: {states.Count} state lines for {scene.Steps.Count} steps");
        }

        if (states.Count > 0)
        {
            text.Append($"inline constexpr UserLine {name}Users[] = {{\n");
            foreach (JsonElement state in states)
            {
                var users = state.GetProperty("users").EnumerateArray().ToList();
                if (users.Count != scene.Users)
                {
                    throw new ParityDataException($"{where}: state line has {users.Count} user lines for {scene.Users} users");
                }

                for (int user = 0; user < users.Count; ++user)
                {
                    JsonElement line = users[user];
                    if (line.GetProperty("user").GetInt32() != user)
                    {
                        throw new ParityDataException($"{where}: user line {user} names another user");
                    }

                    int capture = Node(line.GetProperty("capture").GetString() ?? "", allowReserved: true);
                    int focus = Node(line.GetProperty("node").GetString() ?? "", allowReserved: true);
                    string cause = line.GetProperty("cause").GetString() ?? "";
                    string mapped;
                    if (focus == NoneIndex)
                    {
                        mapped = cause.Length == 0 ? "None" : throw new ParityDataException($"{where}: focus cause '{cause}' without focus");
                    }
                    else
                    {
                        mapped = FocusCauses.GetValueOrDefault(cause) ??
                                 throw new ParityDataException($"{where}: UE focus cause '{cause}' has no Rocks counterpart (record it as a difference)");
                    }

                    text.Append($"    {{{user}, {Index(capture)}, {Index(focus)}, ParityFocusCause::{mapped}}},\n");
                }
            }

            text.Append("};\n");
            text.Append($"inline constexpr StateLine {name}States[] = {{\n");
            for (int index = 0; index < states.Count; ++index)
            {
                JsonElement state = states[index];
                int step = Step(state.GetProperty("step").GetString() ?? "");
                if (step != index)
                {
                    throw new ParityDataException($"{where}: state line {index} belongs to step '{scene.Steps[step].Id}'");
                }

                // 열린 Menu 마디다(47.3절 상태 줄 — 없으면 none).
                int menu = Node(state.GetProperty("menu").GetString() ?? "", allowReserved: true);
                if (menu == WindowIndex || (menu >= 0 && scene.Nodes[menu].Type != UeUiParitySchema.MenuType))
                {
                    throw new ParityDataException($"{where}: state line {index} names a non-menu node as the open menu");
                }

                text.Append($"    {{{step}, Span<const UserLine>({name}Users + {index * scene.Users}, {scene.Users}), {Index(menu)}}},\n");
            }

            text.Append("};\n");
        }

        string Optional(string suffix, bool present) => present ? $"{name}{suffix}" : "{}";
        text.Append($"inline constexpr SceneDesc {name}Scene = {{\"{name}\", ParitySuite::{scene.Suite}, {Float(scene.WindowX)}, " +
                    $"{Float(scene.WindowY)}, {Float(scene.Dpi)}, {Float(scene.AppScale)}, {scene.Users}, {name}Nodes, {Optional("Steps", scene.Steps.Count > 0)}, " +
                    $"{name}Layout, {Optional("Records", records.Count > 0)}, {Optional("States", states.Count > 0)}}};\n\n");
    }

    private static string Name(JsonElement record, string field, string[] allowed, string where)
    {
        string value = record.GetProperty(field).GetString() ?? "";
        return allowed.Contains(value) ? value : throw new ParityDataException($"{where}: unknown {field} '{value}' in the baseline");
    }

    private static string Index(int index) => index switch
    {
        NoneIndex => "NoIndex",
        WindowIndex => "WindowIndex",
        PreprocessorIndex => "PreprocessorIndex",
        _ => index.ToString(CultureInfo.InvariantCulture),
    };

    private static string Float(double value) => UeUiParitySchema.Float(value);

    // 장면 원본 하나를 읽는다. 모르는 키·잘못된 값은 파일 이름과 장면·마디 id를 담아 실패한다.
    private sealed class SceneReader(string file)
    {
        public JsonElement Object(JsonElement element, string where, string[] keys)
        {
            if (element.ValueKind != JsonValueKind.Object)
            {
                throw Fail($"{where} must be an object");
            }

            foreach (JsonProperty property in element.EnumerateObject().Where(property => !keys.Contains(property.Name)))
            {
                throw Fail($"{where} has unknown key '{property.Name}'");
            }

            return element;
        }

        public IEnumerable<JsonElement> Array(JsonElement owner, string key, bool required)
        {
            if (!owner.TryGetProperty(key, out JsonElement value))
            {
                return required ? throw Fail($"missing '{key}'") : [];
            }

            return value.ValueKind == JsonValueKind.Array ? value.EnumerateArray().ToList() : throw Fail($"'{key}' must be an array");
        }

        public SceneModel Scene(JsonElement element, string suite)
        {
            Object(element, "scene", ["id", "window", "dpi", "appScale", "users", "root", "steps"]);
            string id = String(element, "id", "scene", required: true);
            if (!SceneIdPattern.IsMatch(id))
            {
                throw Fail($"scene id '{id}' must match {SceneIdPattern}");
            }

            string where = $"scene '{id}'";
            (double windowX, double windowY) = Pair(element, "window", where, required: true);
            if (windowX <= 0 || windowY <= 0)
            {
                throw Fail($"{where}: window size must be positive");
            }

            double dpi = Number(element, "dpi", where, 1);
            double appScale = Number(element, "appScale", where, 1);
            int users = Integer(element, "users", where, 1);
            if (appScale <= 0 || users < 1 || users > MaxUsers)
            {
                throw Fail($"{where}: appScale must be positive and users 1..{MaxUsers}");
            }

            WindowPixels(windowX, windowY, dpi, where);

            if (!element.TryGetProperty("root", out JsonElement root))
            {
                throw Fail($"{where}: missing 'root'");
            }

            var nodes = new List<NodeModel>();
            ReadNode(root, -1, null, where, nodes);
            // navigation 대상은 장면 마디다(47.3.5절).
            foreach (NodeModel node in nodes.Where(node => node.Props.ContainsKey("navigation")))
            {
                foreach (var entry in (List<UeUiParitySchema.NavigationEntry>)node.Props["navigation"]!)
                {
                    if (entry.Target.Length != 0 && nodes.All(other => other.Id != entry.Target))
                    {
                        throw Fail($"{where} node '{node.Id}' navigation {entry.Direction}: unknown target '{entry.Target}'");
                    }
                }
            }

            var steps = new List<StepModel>();
            // 사용자별 커서 자리다. 누름·뗌은 그 자리에서만 한다. OS는 누르기 전에 늘 이동을 보내고, 이동 없는 누름의 hover
            // 갱신은 UE(다음 프레임 합성 이동)와 Rocks(그 사건에서)가 시점이 달라 실제 마우스에 없는 차이가 된다(47.3절).
            var cursors = new Dictionary<int, (double X, double Y)>();
            // 사용자별로 누른 버튼이다. 겹쳐 누름·안 누른 뗌은 실제 장치에 없는 입력이다.
            var pressed = new HashSet<(int User, string Button)>();
            // 입력 단계가 있던 사용자다. UE는 주 사용자(0)만 시작 때 만들고(SlateApplication.cpp 946행) 다른 사용자는 입력 때
            // 만든다. 없는 사용자의 SetUserFocus는 아무것도 하지 않으므로(2721–2724행) 사용자 1 이상의 초점 설정·초점을 넣어
            // 여는 메뉴는 그 사용자의 입력 뒤에만 둔다(47.3.4절·47.3.5절).
            var inputUsers = new HashSet<int> { PrimaryUser };
            // 누른 보조 키와 보조 키를 쓴 사용자다. UE 플랫폼 보조 키 상태는 사용자 구분이 없어 한 사용자만 쓴다(47.3.5절).
            var modifiers = new HashSet<string>();
            int modifierUser = -1;
            foreach (JsonElement step in Array(element, "steps", required: false))
            {
                StepModel model = ReadStep(step, where, nodes, users);
                if (steps.Any(other => other.Id == model.Id))
                {
                    throw Fail($"{where}: step id '{model.Id}' is used twice");
                }

                if (model.Kind is "move" or "down" or "up" or "keyDown" or "keyUp")
                {
                    inputUsers.Add(model.User);
                }
                else if ((model.Kind == "focus" || (model.Kind == "openMenu" && model.Focus)) && !inputUsers.Contains(model.User))
                {
                    throw Fail($"{where} step '{model.Id}': a focus step or a focusing openMenu of user {model.User} needs an earlier input step of that user (UE creates users other than 0 on input)");
                }

                // 보조 키가 눌린 동안 다른 사용자의 키는 UE에서 그 보조 키를 함께 받는다(전역 상태) — Rocks는 사용자별이라 거부한다.
                if (model.Kind is "keyDown" or "keyUp" && modifiers.Count != 0 && modifierUser != model.User)
                {
                    throw Fail($"{where} step '{model.Id}': a key step of user {model.User} while user {modifierUser} holds modifier keys (UE modifier state is global)");
                }

                if (model.Kind is "keyDown" or "keyUp" && ModifierKeys.Contains(model.Key))
                {
                    if (modifierUser >= 0 && modifierUser != model.User)
                    {
                        throw Fail($"{where} step '{model.Id}': modifier keys are used by one user only (UE modifier state is global)");
                    }

                    modifierUser = model.User;
                    if (model.Kind == "keyDown" ? !modifiers.Add(model.Key) : !modifiers.Remove(model.Key))
                    {
                        throw Fail($"{where} step '{model.Id}': modifier {model.Key} is {(model.Kind == "keyDown" ? "already down" : "not down")}");
                    }
                }

                if (model.Kind == "move")
                {
                    cursors[model.User] = (model.X, model.Y);
                }
                else if (model.Kind is "down" or "up" &&
                         (!cursors.TryGetValue(model.User, out var cursor) || cursor.X != model.X || cursor.Y != model.Y))
                {
                    throw Fail($"{where} step '{model.Id}': press and release need an earlier move step to the same position");
                }

                if (model.Kind == "down" && !pressed.Add((model.User, model.Button)))
                {
                    throw Fail($"{where} step '{model.Id}': button {model.Button} of user {model.User} is already down");
                }

                if (model.Kind == "up" && !pressed.Remove((model.User, model.Button)))
                {
                    throw Fail($"{where} step '{model.Id}': button {model.Button} of user {model.User} is not down");
                }

                // 전처리기는 장면에 하나다. 덤프·Rocks 모두 장면이 끝날 때 뗀다(47.3절).
                if (model.Kind == "preprocessor" && steps.Any(other => other.Kind == "preprocessor"))
                {
                    throw Fail($"{where} step '{model.Id}': a scene registers at most one preprocessor");
                }

                if (model.Kind == "setDpi")
                {
                    WindowPixels(windowX, windowY, model.Dpi, $"{where} step '{model.Id}'");
                }

                steps.Add(model);
            }

            if (modifiers.Count != 0)
            {
                throw Fail($"{where}: modifier keys {string.Join(", ", modifiers)} are still down at the end of the scene");
            }

            return new SceneModel(id, suite, windowX, windowY, dpi, appScale, users, nodes, steps);
        }

        // 창 OS 크기(창 크기 x dpi)는 정수 픽셀이어야 한다. OS가 반올림하면 덤프 끝 크기 확인에서야 실패한다(47.3절).
        // 양쪽이 쓰는 float 곱으로 보고, float 반올림 오차만 받는다.
        private void WindowPixels(double windowX, double windowY, double dpi, string where)
        {
            if (dpi <= 0 || !double.IsFinite(dpi))
            {
                throw Fail($"{where}: dpi must be positive");
            }

            float pixelsX = (float)windowX * (float)dpi;
            float pixelsY = (float)windowY * (float)dpi;
            if (MathF.Abs(pixelsX - MathF.Round(pixelsX)) > WholePixelTolerance ||
                MathF.Abs(pixelsY - MathF.Round(pixelsY)) > WholePixelTolerance)
            {
                throw Fail($"{where}: window size x dpi ({pixelsX}, {pixelsY}) must be whole pixels");
            }
        }

        private void ReadNode(JsonElement element, int parent, string? parentType, string scene, List<NodeModel> nodes)
        {
            Object(element, $"{scene} node", ["id", "type", "visibility", "enabled", "props", "slot", "children"]);
            string id = String(element, "id", $"{scene} node", required: true);
            string where = $"{scene} node '{id}'";
            if (!NodeIdPattern.IsMatch(id) || nodes.Any(node => node.Id == id))
            {
                throw Fail($"{where}: id must match {NodeIdPattern} and be unique in the scene");
            }

            if (ReservedNodeIds.Contains(id))
            {
                throw Fail($"{where}: '{id}' is reserved for baseline states (47.6)");
            }

            string type = String(element, "type", where, required: true);
            if (!UeUiParitySchema.Props.TryGetValue(type, out UeUiParitySchema.PropsSchema? schema))
            {
                throw Fail($"{where}: unknown type '{type}' (expected {string.Join(", ", UeUiParitySchema.NodeTypes)})");
            }

            string visibility = String(element, "visibility", where, required: false);
            visibility = visibility.Length == 0 ? "Visible" : visibility;
            if (!UeUiParitySchema.Visibilities.Contains(visibility))
            {
                throw Fail($"{where}: unknown visibility '{visibility}' (expected {string.Join(", ", UeUiParitySchema.Visibilities)})");
            }

            // UE SWidget::SetEnabled·Rocks Element::SetEnabled다(47.3.3절). 기본은 참이다.
            bool enabled = true;
            if (element.TryGetProperty("enabled", out JsonElement enabledValue))
            {
                enabled = enabledValue.ValueKind is JsonValueKind.True or JsonValueKind.False
                    ? enabledValue.GetBoolean()
                    : throw Fail($"{where}: 'enabled' must be a boolean");
            }

            JsonElement props = element.TryGetProperty("props", out JsonElement value) ? value : default;
            if (props.ValueKind != JsonValueKind.Undefined)
            {
                Object(props, $"{where} props", [.. schema.Fields.Select(field => field.Key)]);
            }

            SortedDictionary<string, object?> propValues = UeUiParitySchema.ReadFields(props, schema.Fields, $"{where} props", Fail);
            // UE SDPIScaler는 0 배율을 ensure로 막고 Rocks ScaleLayer::SetScale은 거부한다.
            if (type == "Scale" && (double)propValues["scale"]! <= 0)
            {
                throw Fail($"{where} props 'scale' must be greater than 0");
            }

            // UE SScaleBox는 거의 0인 배율에서 자식을 배치하지 않는다(OnArrangeChildren의 IsNearlyZero).
            // Rocks는 배율 0으로 배치하므로 비교할 기하가 없다.
            if (type == "Fit" && (double)propValues["userScale"]! <= 0)
            {
                throw Fail($"{where} props 'userScale' must be greater than 0");
            }

            SortedDictionary<string, object?>? slotValues = null;
            UeUiParitySchema.Field[]? slotFields = parentType is null ? null : UeUiParitySchema.Slots.GetValueOrDefault(parentType);
            if (element.TryGetProperty("slot", out JsonElement slot))
            {
                if (slotFields is null)
                {
                    throw Fail($"{where}: slot is only allowed under {string.Join(", ", UeUiParitySchema.Slots.Keys)}");
                }

                Object(slot, $"{where} slot", [.. slotFields.Select(field => field.Key)]);
            }

            if (slotFields is not null)
            {
                slotValues = UeUiParitySchema.ReadFields(slot, slotFields, $"{where} slot", Fail);
                // UE SOverlay::AddSlot은 INDEX_NONE(-1)을 지정 없음으로 받아 맨 뒤에 붙인다(SOverlay.cpp 238–244행).
                // 지정한 -1과 지정 없음이 UE에서 같아지므로 받지 않는다(47.3.1절).
                if (slotValues.TryGetValue("zOrder", out object? zOrder) && zOrder is int order && order == UeIndexNone)
                {
                    throw Fail($"{where}: zOrder {UeIndexNone} is UE INDEX_NONE (unset); leave zOrder out or use another value");
                }

                // Rocks CanvasSlot::IsValid는 거꾸로 된 anchor를 받지 않는다(47.3.1절).
                if (slotValues.TryGetValue("anchors", out object? anchors) && anchors is double[] range && (range[0] > range[2] || range[1] > range[3]))
                {
                    throw Fail($"{where}: anchors must be [minX, minY, maxX, maxY] with min <= max");
                }
            }

            int index = nodes.Count;
            nodes.Add(new NodeModel(id, type, parent, visibility, enabled, propValues, slotValues, parentType));
            var children = Array(element, "children", required: false).ToList();
            if (UeUiParitySchema.SingleChildTypes.Contains(type) && children.Count > 1)
            {
                throw Fail($"{where}: a {type} has at most one child");
            }

            // 메뉴는 내용과 메뉴 내용 둘이다(47.3.4절).
            if (type == UeUiParitySchema.MenuType && children.Count != 2)
            {
                throw Fail($"{where}: a {type} has exactly two children (content, then menu content)");
            }

            foreach (JsonElement child in children)
            {
                ReadNode(child, index, type, scene, nodes);
            }
        }

        private StepModel ReadStep(JsonElement element, string scene, List<NodeModel> nodes, int users)
        {
            Object(element, $"{scene} step", ["id", "kind", "pos", "button", "key", "node", "user", "dpi", "handles", "visibility", "enabled", "focus"]);
            string id = String(element, "id", $"{scene} step", required: true);
            string where = $"{scene} step '{id}'";
            if (!NodeIdPattern.IsMatch(id))
            {
                throw Fail($"{where}: id must match {NodeIdPattern}");
            }

            string kind = String(element, "kind", where, required: true);
            if (!StepKinds.ContainsKey(kind))
            {
                throw Fail($"{where}: unknown kind '{kind}'");
            }

            Object(element, $"{where} ({kind})", StepKeys[kind]);
            bool pointer = kind is "move" or "down" or "up";
            (double x, double y) = Pair(element, "pos", where, required: pointer);
            string button = String(element, "button", where, required: false);
            button = button.Length == 0 ? "Left" : button;
            if (!Buttons.Contains(button))
            {
                throw Fail($"{where}: unknown button '{button}'");
            }

            string key = String(element, "key", where, required: kind is "keyDown" or "keyUp");
            if (key.Length != 0 && !KeyPattern.IsMatch(key))
            {
                throw Fail($"{where}: key '{key}' must match {KeyPattern} (a UE FKey name)");
            }

            string node = String(element, "node", where, required: kind is "focus" or "setVisibility" or "setEnabled" or "openMenu");
            if (node.Length != 0 && nodes.All(model => model.Id != node))
            {
                throw Fail($"{where}: unknown node '{node}'");
            }

            if (kind == "openMenu" && nodes.First(model => model.Id == node).Type != UeUiParitySchema.MenuType)
            {
                throw Fail($"{where}: openMenu needs a {UeUiParitySchema.MenuType} node");
            }

            int user = Integer(element, "user", where, 0);
            if (user < 0 || user >= users)
            {
                throw Fail($"{where}: user must be below {users}");
            }

            double dpi = kind == "setDpi"
                ? element.TryGetProperty("dpi", out _) ? Number(element, "dpi", where, 0) : throw Fail($"{where}: missing 'dpi'")
                : 0;
            // 전처리기가 처리할 사건이다. Probe handles와 같은 이름 표를 쓴다(47.3절).
            var handles = new List<string>();
            if (kind == "preprocessor")
            {
                handles = (List<string>)UeUiParitySchema.ReadFields(element, [PreprocessorHandles], where, Fail)["handles"]!;
            }

            // 장면 중 보이기·활성 바꿈이다(47.3.3절). 이름은 마디 visibility와 같은 표다.
            string visibility = kind == "setVisibility" ? String(element, "visibility", where, required: true) : "Visible";
            if (!UeUiParitySchema.Visibilities.Contains(visibility))
            {
                throw Fail($"{where}: unknown visibility '{visibility}' (expected {string.Join(", ", UeUiParitySchema.Visibilities)})");
            }

            bool enabled = true;
            if (kind == "setEnabled")
            {
                enabled = element.TryGetProperty("enabled", out JsonElement enabledValue) &&
                          enabledValue.ValueKind is JsonValueKind.True or JsonValueKind.False
                    ? enabledValue.GetBoolean()
                    : throw Fail($"{where}: 'enabled' must be a boolean");
            }

            // 메뉴에 초점을 넣는지다(UE SetIsOpen의 bFocusMenu — 47.3.4절). 기본은 참이다.
            bool focus = true;
            if (element.TryGetProperty("focus", out JsonElement focusValue))
            {
                focus = focusValue.ValueKind is JsonValueKind.True or JsonValueKind.False
                    ? focusValue.GetBoolean()
                    : throw Fail($"{where}: 'focus' must be a boolean");
            }

            return new StepModel(id, kind, x, y, button, key, node, user, dpi, handles, visibility, enabled, focus);
        }

        private string String(JsonElement owner, string key, string where, bool required)
        {
            if (!owner.TryGetProperty(key, out JsonElement value))
            {
                return required ? throw Fail($"{where}: missing '{key}'") : "";
            }

            string text = value.ValueKind == JsonValueKind.String ? value.GetString() ?? "" : throw Fail($"{where}: '{key}' must be a string");
            return text.All(char.IsAscii) ? text : throw Fail($"{where}: '{key}' must be ASCII");
        }

        private double Number(JsonElement owner, string key, string where, double fallback)
        {
            if (!owner.TryGetProperty(key, out JsonElement value))
            {
                return fallback;
            }

            return value.ValueKind == JsonValueKind.Number ? value.GetDouble() : throw Fail($"{where}: '{key}' must be a number");
        }

        private int Integer(JsonElement owner, string key, string where, int fallback)
        {
            if (!owner.TryGetProperty(key, out JsonElement value))
            {
                return fallback;
            }

            return value.ValueKind == JsonValueKind.Number && value.TryGetInt32(out int number)
                ? number
                : throw Fail($"{where}: '{key}' must be an integer");
        }

        private (double, double) Pair(JsonElement owner, string key, string where, bool required)
        {
            if (!owner.TryGetProperty(key, out JsonElement value))
            {
                return required ? throw Fail($"{where}: missing '{key}'") : (0, 0);
            }

            if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() != 2 ||
                value.EnumerateArray().Any(item => item.ValueKind != JsonValueKind.Number))
            {
                throw Fail($"{where}: '{key}' must be [x, y]");
            }

            return (value[0].GetDouble(), value[1].GetDouble());
        }

        private ParityDataException Fail(string message) => new($"{file}: {message}");
    }
}
