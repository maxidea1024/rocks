using System.Globalization;
using System.Text.Json;

namespace Rocks.MetaCompiler;

// CLASS 지정자 결과다. Version은 Record schema version(없으면 1), WorldOnly는 이 선언이 직접 쓴 값이다(상속은
// SchemaValidator가 base에서 더한다). ToolName은 Name="…"의 타입 도구 이름(없으면 "" — 기본은 한정하지 않은 C++ 이름,
// Docs/Design/ReflectionExtensions.ko.md 5.2절)이다.
internal sealed record ClassSpec(bool Abstract, uint Version, bool WorldOnly, string ToolName = "")
{
    // 타입 편집 메타데이터(EditorMetadata 2.9절)다.
    public TypeEditorSpec Editor { get; init; } = TypeEditorSpec.None;

    // 클래스 플래그 지정자다(리플렉션 B9h2 — Docs/Design/ReflectionExtensions.ko.md 9.2절): 저장 불가 클래스(Transient·Deprecated —
    // 상속된다)와 Within="…"(Outer가 그 클래스 또는 파생이어야 한다 — 철자는 Clang이 정규 이름으로 푼다).
    public bool Transient { get; init; }

    public bool Deprecated { get; init; }

    // 쿠킹 데이터에 없는 클래스(TypeFlags::EditorOnly — 상속된다, Docs/Design/AssetSystem 10.2절 A4e2a)다.
    public bool EditorOnly { get; init; }

    // 스크립트 파생이 기본 뿌리 component를 받지 않는 클래스(TypeFlags::NoDefaultRoot — 상속된다, Docs/Design/ScriptRuntime/08-EI2f9.ko.md
    // f9-D2)다.
    public bool NoDefaultRoot { get; init; }

    public string Within { get; init; } = "";

    // 소유 구조 클래스 지정자다(Docs/Design/Prefab 10.2절): 선언 subobject를 담는 소유 목록(SubobjectList), Root subobject를 넣는 필드
    // (SubobjectRoot), 이 타입이 subobject일 때의 부착 부모 필드(SubobjectAttach). 값은 이 클래스 필드의 실효 도구 이름이고 쓰지
    // 않았으면 ""다. 상속은 SchemaValidator가 정한다.
    public string SubobjectList { get; init; } = "";

    public string SubobjectRoot { get; init; } = "";

    public string SubobjectAttach { get; init; } = "";

    // 상속 subobject 형 교체다(Docs/Design/Prefab 16.40절 PF1f — UE SetDefaultSubobjectClass): SubobjectClass(<상속 subobject 필드 도구 이름> =
    // "<형 C++ 철자>", …). 필드 도구 이름 순서로 둔다(쓰지 않았으면 빈 목록). 형 철자는 Within처럼 앞단이 정규 이름으로 푼다.
    public IReadOnlyList<SubobjectClassSpec> SubobjectClasses { get; init; } = [];

    // Sparks 노출 지정자다(Docs/Design/SparksBinding.ko.md B1 — UE BlueprintType·NotBlueprintType·Blueprintable·NotBlueprintable).
    // 선언이 직접 쓴 값이고, 상속을 합친 실효 값은 SparksBinding.Resolve가 정한다.
    public ScriptTypeSpec Script { get; init; } = ScriptTypeSpec.None;
}

// 상속 subobject 형 교체 하나다(Docs/Design/Prefab 16.40절): Field는 상속 subobject 필드의 도구 이름, Spelling은 교체 형의 원문 C++ 철자다.
internal sealed record SubobjectClassSpec(string Field, string Spelling);

// 타입의 Sparks 노출 지정자다(Docs/Design/SparksBinding.ko.md B1). Extensible·NotExtensible은 클래스만 쓴다.
internal sealed record ScriptTypeSpec(bool Type, bool NotType, bool Extensible, bool NotExtensible)
{
    public static readonly ScriptTypeSpec None = new(false, false, false, false);

    // ScriptWorldAccess다(클래스만 — Docs/Design/SparksBinding.ko.md B1). 객체가 World 안에만 있어 파생 Sparks class가 문맥 이름 World·Session·Time을
    // 쓴다.
    public bool WorldAccess { get; init; }
}

// STRUCT 지정자 결과다. Version은 Record schema version(없으면 1)이다. Binds는 미러 선언이 결합하는 실제 C++ 타입의
// 원문 철자다(Core 값 타입 결합 — Docs/Design/ReflectionFoundations.ko.md 4.5절, 없으면 ""). 정규 철자는 Clang이
// 정한다(문자열로 비교하지 않는다). Atomic은 TypeFlags::Atomic(값이 통째 단위 — Docs/Design/ReflectionExtensions.ko.md
// 3.1절)이고 struct 전용이다(CLASS 지정자 테이블에는 없으므로 ROCKS_CLASS(Atomic)은 모르는 지정자다). ToolName은 Name="…"의
// 타입 도구 이름(없으면 "")이다.
// INTERFACE 지정자 결과다(Docs/Design/InterfaceReflection.ko.md IR-D2). ToolName은 Name="…"의 값(없으면 "")이다. Script는 Sparks 노출
// 지정자(ScriptType·NotScriptType — 클래스와 같이 base interface에서 상속하고 NotScriptType이 끊는다, IF2 10절)다.
internal sealed record InterfaceSpec(string ToolName, bool NativeOnly, bool EditorOnly)
{
    public ScriptTypeSpec Script { get; init; } = ScriptTypeSpec.None;
}

internal sealed record StructSpec(uint Version, string Binds, bool Atomic, string ToolName = "")
{
    // 타입 편집 메타데이터(표시 문자열만 — EditorMetadata 2.9절)다.
    public TypeEditorSpec Editor { get; init; } = TypeEditorSpec.None;

    // 클라이언트가 tick마다 보내는 입력이다(Docs/Design/GameNetworking 9.19절).
    public bool NetInput { get; init; }

    // 설정 struct 지정자 Settings(Branch="…", Section="…")다(Docs/Design/ConfigSystem.ko.md 7절). 둘 다 비어 있으면 설정 struct가 아니다.
    // 생성 GeneratedType이 SettingsSchema(Meta/SettingsSchema.h)를 더 낸다.
    public string SettingsBranch { get; init; } = "";

    public string SettingsSection { get; init; } = "";

    // Sparks 노출 지정자다(ScriptType·NotScriptType — Docs/Design/SparksBinding.ko.md B1).
    public ScriptTypeSpec Script { get; init; } = ScriptTypeSpec.None;
}

// PROPERTY 지정자 결과다. ToolName은 Name="…"의 값이고 필드 이름과 같거나 없으면 ""다(기본 도구 이름은 필드
// 이름이다). MaxElements는 배열 필드 전용이라 0이 아니면 SchemaValidator가 배열이 아닌 필드에서 거부한다.
internal sealed record PropertySpec(bool Transient, bool ReadOnly, string Category, string DisplayName)
{
    public bool EditorOnly { get; init; }

    public bool Required { get; init; }

    // 필드 플래그 지정자다(리플렉션 B9h1 — Docs/Design/ReflectionExtensions.ko.md 9.1절): 복제 저장·복사 텍스트에서 뺀다
    // (DuplicateTransient), Tryout이 아닌 복제·텍스트에서 뺀다(NonTryoutDuplicateTransient), 세이브게임 저장 포함 필터(SaveGame — 멤버마다
    // 표시), 복사 텍스트에서 뺀다(TextExportTransient).
    public bool DuplicateTransient { get; init; }

    public bool NonTryoutDuplicateTransient { get; init; }

    public bool SaveGame { get; init; }

    public bool TextExportTransient { get; init; }

    // JSON import가 이 Map을 키별로 병합한다(TextMapMergeByKey — Map 필드만, SchemaValidator RMC2202, Docs/Design/AssetSystem 10.3.1절).
    public bool TextMapMergeByKey { get; init; }

    // World 데이터의 Soft 참조를 레벨·prefab과 함께 읽지 않고 필요할 때 읽는다(LazyLoad — 소프트 참조·struct·InstancedStruct·PropertyBag 값과 그
    // 컨테이너만, SchemaValidator RMC2202, Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.4절 — UE TSoftObjectPtr의 지연 의미).
    public bool LazyLoad { get; init; }

    // 숫자 struct 배열을 그래프에 묶음 하나로 저장한다(Packed — 잎이 모두 숫자인 struct의 Array만, SchemaValidator RMC2215,
    // Docs/Design/PackedStructArray.ko.md 2.2절 — UE TArray::BulkSerialize).
    public bool Packed { get; init; }

    public string ToolName { get; init; } = "";

    // 편집 메타데이터 지정자다(Docs/Design/EditorMetadata 2장 — 노출·편집 위치·도움말·표시 플래그·숫자 범위·단위·배열 제목·표시 순서).
    public FieldEditorSpec Editor { get; init; } = FieldEditorSpec.None;

    public uint MaxElements { get; init; }

    // 에셋 bundle 이름 목록 AssetBundles="a,b"(Docs/Design/AssetSystem 10.2절 A4e2a — UE meta=(AssetBundles=…))의 정규 텍스트다
    // (이름 앞뒤 공백을 뗀 쉼표 목록, 없으면 ""). 문법은 Specifiers.CanonicalAssetBundles(RMC2212), 필드 종류는 SchemaValidator(RMC2202)가 본다.
    public string AssetBundles { get; init; } = "";

    // 설정 필드 지정자다(Docs/Design/ConfigSystem.ko.md 7절 — 설정 struct의 직접 멤버만, 그 밖은 RMC2210): 사용자 층 쓰기 허용(UserConfig),
    // 콘솔 설정 이름(ConsoleName="render.graph.immediate"), 효력 시점(RestartRequired·StartupOnly — 둘 중 하나), 설정 snapshot에 넣기
    // (RenderRead), 출시 규칙에서 기본값 고정(DevelopmentOnly). 생성 SettingsFieldSchema의 비트는 SettingsFieldFlags다.
    public bool UserConfig { get; init; }

    public string ConsoleName { get; init; } = "";

    public bool RestartRequired { get; init; }

    public bool StartupOnly { get; init; }

    public bool RenderRead { get; init; }

    public bool DevelopmentOnly { get; init; }

    // Sparks 노출 지정자다(Docs/Design/SparksBinding.ko.md B1 — UE BlueprintReadOnly·BlueprintReadWrite, ScriptName은 SL 10.3절).
    // ScriptName은 지정하지 않았으면 ""다.
    public bool ScriptReadOnly { get; init; }

    public bool ScriptWritable { get; init; }

    public string ScriptName { get; init; } = "";

    // 실행 중 변경 통지 대상이다(Docs/Design/ChangeNotification.ko.md CN-D1 — UE FieldNotify). 클래스의 이벤트가 아닌 EditorOnly 아닌 필드만
    // (SchemaValidator RMC2901).
    public bool Notify { get; init; }

    // 생성 setter가 대입 뒤 부르는 같은 클래스의 `void Method() noexcept` 이름이다(Docs/Design/ChangeNotification.ko.md CN-D13 — Apply =
    // "Method", 없으면 ""). ROCKS_SETTER가 없는 필드는 SchemaValidator가 RMC2904로 거부한다.
    public string Apply { get; init; } = "";

    // 리플렉션 읽기가 필드 메모리 대신 부르는 같은 클래스의 함수 이름이다(Docs/Design/ChangeNotification.ko.md CN-D25 — Getter = "Method",
    // 없으면 ""). 모양은 생성 thunk의 static_assert가, 대상은 SchemaValidator가 본다(RMC2905).
    public string Getter { get; init; } = "";

    // 이벤트 필드의 Sparks 노출 지정자다(Docs/Design/SparksBinding.ko.md B20 — UE BlueprintAssignable). 이벤트가 아닌 필드는
    // SchemaValidator가 RMC2603으로 거부한다.
    public bool ScriptAssignable { get; init; }

    // property binding 용도 마커다(Docs/Design/StateTree/07-PropertyBinding.ko.md 7.3절 — UE instance data 속성의 Category="Input"·"Output"·
    // "Context"와 meta=(Optional)). 앞의 셋은 하나까지, BindOptional은 BindInput과 함께만, EditorOnly 필드와 이벤트 필드에는 쓰지 않는다
    // (SchemaValidator RMC2214·RMC2805).
    public bool BindInput { get; init; }

    public bool BindOutput { get; init; }

    public bool BindContext { get; init; }

    public bool BindOptional { get; init; }

    public bool HasBinding => BindInput || BindOutput || BindContext || BindOptional;

    // 복제 지정자다(Docs/Design/GameNetworking 6.2절 — Replicated·NetCondition …).
    public NetFieldSpec Net { get; init; } = NetFieldSpec.None;

    // 이벤트 필드 인자 이름 목록 Params="a,b"(Docs/Design/EventReflection.ko.md ED14·ED18 — Event<…> 필드 전용, 쓰지 않았으면 null)다.
    // 이름 규칙과 수는 SchemaValidator(RMC2803)가 본다.
    public string? Params { get; init; }

    // 선언 subobject 지정자다(Docs/Design/Prefab 10.2절 — UE CreateDefaultSubobject): 이 ObjectRef 필드가 instancing이 만드는 default
    // subobject다(Subobject — 암묵 ReadOnly), 소유 클래스의 SubobjectRoot 필드에 넣는다(Root), 부착 부모 subobject 필드의 도구 이름
    // (AttachParent, 쓰지 않았으면 ""). 소유 클래스·타입 규칙은 SchemaValidator(RMC3002)가 본다.
    public bool Subobject { get; init; }

    public bool SubobjectRoot { get; init; }

    public string AttachParent { get; init; } = "";

    public bool ScriptVisible => ScriptReadOnly || ScriptWritable;

    public bool HasSettings => UserConfig || ConsoleName.Length != 0 || RestartRequired || StartupOnly || RenderRead || DevelopmentOnly;

    // SettingsFieldFlags 비트: UserConfig 1, RestartRequired 2, StartupOnly 4, RenderRead 8, DevelopmentOnly 16.
    public uint SettingsFlags => (UserConfig ? 1u : 0u) | (RestartRequired ? 2u : 0u) | (StartupOnly ? 4u : 0u) | (RenderRead ? 8u : 0u) |
        (DevelopmentOnly ? 16u : 0u);
}

// FUNCTION 지정자 결과다(Docs/Design/FunctionReflection.ko.md FD12). ToolName은 Name="…"의 값이고 함수 이름과 같거나 없으면 ""다.
internal sealed record FunctionSpec(bool Pure, bool EditorOnly, string ToolName)
{
    // Sparks 노출 지정자다(Docs/Design/SparksBinding.ko.md B11 — UE BlueprintCallable). import 함수(descriptor)는 ScriptName에 B13 변환을 마친
    // 최종 Sparks 이름을 담는다.
    public bool ScriptCallable { get; init; }

    public string ScriptName { get; init; } = "";

    // schema effects(정규 순서 — Specifiers.ScriptEffectNames)·oneShot·perSecond 매개변수 이름(쓴 순서)이다.
    public IReadOnlyList<string> ScriptEffects { get; init; } = [];

    // 실행 schema의 FunctionFlags::ScriptIo다(효과 `io` — SparksRelease 7.3절).
    public bool HasIoEffect => ScriptEffects.Contains("io");

    public bool ScriptOneShot { get; init; }

    // 객체 참조 반환을 `?` 없이 싣는다(SparksBinding B14 개정 10 — host가 null을 계약 위반으로 본다, schema 내보내기만 바꾼다).
    public bool ScriptNonNull { get; init; }

    // 요청이 스크립트 단계 끝에 적용된다는 schema 마커 `deferred`다(SparksBinding B11 — 동작은 World가 정한다).
    public bool ScriptStageDeferred { get; init; }

    public IReadOnlyList<string> ScriptPerSecond { get; init; } = [];

    // 계산 값의 변경 통지 대상이다(Docs/Design/ChangeNotification.ko.md CN-D1 — UE FieldNotify 함수). 매개변수가 없고 값을 돌려주는 Pure const
    // 멤버만(SchemaValidator RMC2902).
    public bool Notify { get; init; }

    // 계산 속성의 접근자다(Docs/Design/SparksBinding.ko.md B30 — UE BlueprintGetter·BlueprintSetter). 값은 Sparks 속성 이름이고 아니면 ""다.
    // 둘 중 하나만 쓴다.
    public string ScriptGetter { get; init; } = "";

    public string ScriptSetter { get; init; } = "";

    // Sparks class가 재정의할 수 있는 C++ 가상 함수다(Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md e10-D1 — UE BlueprintNativeEvent·ImplementableEvent).
    // 노출을 포함한다(ScriptCallable 없이도 schema functions에 나온다).
    public bool ScriptOverridable { get; init; }

    // Sparks에 보이는 함수인가(ScriptCallable 또는 ScriptOverridable)다.
    public bool ScriptExposed => ScriptCallable || ScriptOverridable;

    // 계산 속성 접근자의 속성 이름이다(아니면 "").
    public string ScriptProperty => ScriptGetter.Length != 0 ? ScriptGetter : ScriptSetter;

    // 치트 함수 지정자다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.2절 — UE UCheatManager Exec 함수). Help는 치트 함수의 콘솔 도움말(실행
    // schema에 남는다 — FunctionReflection FD12), Authority는 서버 권한 치트다. 소유 클래스·형식 규칙은 SchemaValidator(RMC2707)가 본다.
    public bool Cheat { get; init; }

    public bool Authority { get; init; }

    public string Help { get; init; } = "";

    // 세부 패널 버튼 지정자다(EditorButton·DisplayName·Category·Help·DisplayPriority — Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절). 버튼이 아니면
    // null이다. 버튼은 선언한 클래스의 편집 블록에만 실리므로 descriptor에는 없다(import 함수는 늘 null).
    public EditorButtonSpec? Button { get; init; }

    // RPC 지정자다(Docs/Design/GameNetworking 8.10절). RPC가 아니면 None이다.
    public RpcFunctionSpec Rpc { get; init; } = RpcFunctionSpec.None;
}

// 세부 패널 버튼 함수의 표시 정보다(런타임 EditorButtonMeta — 쓰지 않은 글은 "").
internal sealed record EditorButtonSpec(string DisplayName, string Category, string Help, int Priority);

// ENUM 지정자 결과다. ToolPrefix는 도구 이름 조회가 앞에 붙어 있어도 받는 접두([A-Za-z0-9_]+, 없으면 "")이고,
// Flags는 비트 플래그 enum(값은 선언 값의 OR)이다.
// Binds는 Core enum 미러가 결합하는 실제 enum의 C++ 철자다(CoreTypeBindings만 — 없으면 "", CurveData CV9).
internal sealed record EnumSpec(string ToolPrefix, bool Flags, string Binds = "")
{
    // 타입 편집 메타데이터(표시 문자열만 — EditorMetadata 2.9절)다.
    public TypeEditorSpec Editor { get; init; } = TypeEditorSpec.None;

    // Sparks 노출 지정자 ScriptType이다(enum은 자기 것만 본다 — Docs/Design/SparksBinding.ko.md B1).
    public bool ScriptType { get; init; }
}

// ENUMERATOR 지정자 결과다. ToolName은 Name="…"의 값이고 C++ 이름과 같거나 없으면 ""다. Hidden은 저장 값으로는
// 유효하지만 도구 설정이 받지 않는 열거자다.
internal sealed record EnumeratorSpec(string ToolName, string DisplayName, bool Hidden)
{
    // 열거자 도움말(Help — Docs/Design/EditorMetadata 2.8절, UE UMETA(ToolTip))이다. 편집 메타데이터 블록에만 간다.
    public string Help { get; init; } = "";
}

// C++ 원문 파서가 아니다. Clang이 확정한 annotation 문자열의 작은 specifier 문법만 처리한다(Docs/Design/
// ReflectionFoundations.ko.md 2.1절). 값은 JSON escape 문자열 또는 부호 없는 10진 정수(앞자리 0 금지, 1–2³¹−1)다.
internal static class Specifiers
{
    // 값은 문자열(Text)·정수(Number)·묶음(Group — `Settings(Branch="…", Section="…")`처럼 괄호 안의 지정자 목록) 중 하나다. 묶음은
    // 받는 지정자(STRUCT Settings)만 쓰고, 그 밖의 자리에서는 Text·Number가 없어 모르는 값으로 거부된다.
    // Number는 1–2³¹−1 정수 값(MaxElements·Version), Literal은 모든 숫자 토큰의 원문(편집 한정자 Min·Max 등 — 부호·0·소수·지수)이다.
    private sealed record Value(string? Text, uint? Number, Dictionary<string, Value?>? Group = null, string? Literal = null);

    public static ClassSpec Class(string text, string symbol)
    {
        Dictionary<string, Value?> values = Parse(text, symbol);
        foreach ((string key, Value? value) in values)
        {
            bool flag = key is "Abstract" or "WorldOnly" or "Transient" or "Deprecated" or "EditorOnly" or "ScriptType" or "NotScriptType" or
                "ScriptExtensible" or "NotScriptExtensible" or "ScriptWorldAccess" or "HiddenInPicker" or "NotPlaceable" or "CollapseCategories" or "NoDefaultRoot";
            bool number = key is "Version";
            bool label = key is "Name" or "Within" or "SubobjectList" or "SubobjectRoot" or "SubobjectAttach" or "DisplayName" or "Category" or "Help" ||
                EditorSpecifiers.TypeListKeys.Contains(key) || EditorSpecifiers.FieldListKeys.Contains(key);
            bool group = key is "SubobjectClass";
            if ((!flag && !number && !label && !group) || (flag && value is not null) || (number && value?.Number is null) || (label && value?.Text is null) ||
                (group && value?.Group is null))
            {
                throw new MetadataException($"{symbol}: unsupported CLASS specifier/value {key}");
            }
        }

        foreach (string key in (string[])["SubobjectList", "SubobjectRoot", "SubobjectAttach"])
        {
            if (values.GetValueOrDefault(key)?.Text is string field && !IsAsciiIdentifier(field))
            {
                throw new MetadataException($"{symbol}: {key} must name a reflected field of this class by its tool name: \"{field}\"", "RMC3001",
                    $"Write {key} = \"<field tool name>\" (an ASCII identifier — the Name=\"…\" of the field, or its C++ name without Name).");
            }
        }

        string within = values.GetValueOrDefault("Within")?.Text ?? "";
        if (values.ContainsKey("Within") && within.Trim().Length == 0)
        {
            throw new MetadataException($"{symbol}: Within specifier must name a reflected class", "RMC2208",
                "Write Within = \"ns::OuterClass\" with the class every Outer of this class must be (or derive from).");
        }

        return new(values.ContainsKey("Abstract"), values.GetValueOrDefault("Version")?.Number ?? 1, values.ContainsKey("WorldOnly"),
            TypeName(values, symbol))
        {
            Transient = values.ContainsKey("Transient"),
            Deprecated = values.ContainsKey("Deprecated"),
            EditorOnly = values.ContainsKey("EditorOnly"),
            NoDefaultRoot = values.ContainsKey("NoDefaultRoot"),
            Within = within,
            SubobjectList = values.GetValueOrDefault("SubobjectList")?.Text ?? "",
            SubobjectRoot = values.GetValueOrDefault("SubobjectRoot")?.Text ?? "",
            SubobjectAttach = values.GetValueOrDefault("SubobjectAttach")?.Text ?? "",
            SubobjectClasses = values.GetValueOrDefault("SubobjectClass")?.Group is { } replacements ? SubobjectClassGroup(replacements, symbol) : [],
            Script = ScriptType(values, symbol, classes: true),
            Editor = TypeEditor(values, symbol)
        };
    }

    // ROCKS_INTERFACE 지정자다(Docs/Design/InterfaceReflection.ko.md IR-D2): Name="…"(타입 도구 이름)·NativeOnly·EditorOnly. Sparks 노출
    // (ScriptType)은 IF2가 받는다.
    public static InterfaceSpec Interface(string text, string symbol)
    {
        Dictionary<string, Value?> values = Parse(text, symbol);
        foreach ((string key, Value? value) in values)
        {
            bool flag = key is "NativeOnly" or "EditorOnly" or "ScriptType" or "NotScriptType";
            bool label = key is "Name";
            if ((!flag && !label) || (flag && value is not null) || (label && value?.Text is null))
            {
                throw new MetadataException($"{symbol}: unsupported INTERFACE specifier/value {key}",
                    hint: "ROCKS_INTERFACE takes Name=\"<type tool name>\", NativeOnly, EditorOnly, ScriptType and NotScriptType.");
            }
        }

        return new(TypeName(values, symbol), values.ContainsKey("NativeOnly"), values.ContainsKey("EditorOnly"))
        {
            Script = new(values.ContainsKey("ScriptType"), values.ContainsKey("NotScriptType"), false, false)
        };
    }

    public static StructSpec Struct(string text, string symbol)
    {
        const string hint = "ROCKS_STRUCT takes Version=N (an unsigned decimal integer), Atomic (no value), NetInput (no value), Name=\"<type tool name>\" and, in CoreTypeBindings only, Binds=\"<C++ type>\"; CLASS specifiers such as Abstract or WorldOnly do not apply to structs.";
        Dictionary<string, Value?> values;
        try
        {
            values = Parse(text, symbol);
        }
        catch (MetadataException error)
        {
            throw new MetadataException(error.Message, error.Code, hint);
        }

        foreach ((string key, Value? value) in values)
        {
            bool flag = key is "Atomic" or "NetInput" or "ScriptType" or "NotScriptType";
            bool number = key is "Version";
            bool label = key is "Binds" or "Name" or "DisplayName" or "Category" or "Help";
            bool group = key is "Settings";
            if ((!flag && !number && !label && !group) || (flag && value is not null) || (number && value?.Number is null) || (label && value?.Text is null) ||
                (group && value?.Group is null))
            {
                throw new MetadataException($"{symbol}: unsupported STRUCT specifier/value {key}", hint: hint);
            }
        }

        string binds = values.GetValueOrDefault("Binds")?.Text ?? "";
        if (values.ContainsKey("Binds") && !StructRules.IsBindsSpelling(binds))
        {
            throw new MetadataException($"{symbol}: Binds must be a C++ type spelling (qualified names and template arguments only): \"{binds}\"",
                hint: "Write the real type fully qualified from the global scope, e.g. Binds = \"rocks::Vector3<float>\" or Binds = \"rocks::Vec3\".");
        }

        (string branch, string section) = values.GetValueOrDefault("Settings")?.Group is { } settings ? SettingsGroup(settings, symbol) : ("", "");
        return new(values.GetValueOrDefault("Version")?.Number ?? 1, binds, values.ContainsKey("Atomic"), TypeName(values, symbol))
        {
            NetInput = values.ContainsKey("NetInput"),
            SettingsBranch = branch,
            SettingsSection = section,
            Script = ScriptType(values, symbol, classes: false),
            Editor = TypeEditor(values, symbol)
        };
    }

    // SubobjectClass(<필드 도구 이름> = "<형 철자>", …)의 항목이다(Docs/Design/Prefab 16.40절). 묶음이 비었거나 값이 문자열이 아니거나 철자가
    // 비었으면 RMC3001이다. 키 중복은 Parse가 먼저 막는다. 키(필드 도구 이름)가 상속 subobject인지는 SchemaValidator가 본다.
    private static IReadOnlyList<SubobjectClassSpec> SubobjectClassGroup(Dictionary<string, Value?> group, string symbol)
    {
        const string hint = "Write ROCKS_CLASS(SubobjectClass(<inherited subobject field tool name> = \"::ns::DerivedComponent\", …)) with the type spelled fully " +
            "qualified from the global scope and its header included before this class (Docs/Design/Prefab 16.40).";
        if (group.Count == 0)
        {
            throw new MetadataException($"{symbol}: SubobjectClass needs at least one <field> = \"<type>\" entry", "RMC3001", hint);
        }

        List<SubobjectClassSpec> result = [];
        foreach ((string field, Value? value) in group.OrderBy(entry => entry.Key, StringComparer.Ordinal))
        {
            if (value?.Text is not string spelling || spelling.Trim().Length == 0)
            {
                throw new MetadataException($"{symbol}: SubobjectClass entry {field} must be a type spelling string", "RMC3001", hint);
            }

            result.Add(new(field, spelling.Trim()));
        }

        return result;
    }

    // Settings(Branch="…", Section="…")의 두 값이다(Docs/Design/ConfigSystem.ko.md 3.2·7절). 둘 다 필수인 ASCII 식별자이고 Section
    // `Settings`는 콘솔 설정 이름 → 값 섹션으로 예약이다(대소문자 무시). branch 이름 테이블 판정은 설정 계층이 등록 때 한다(플러그인이 branch를
    // 더할 수 있다).
    private static (string Branch, string Section) SettingsGroup(Dictionary<string, Value?> group, string symbol)
    {
        const string hint = "Write ROCKS_STRUCT(Settings(Branch = \"Render\", Section = \"RenderGraph\")): Branch is the config file name and Section is the top-level key of that file; both are ASCII identifiers.";
        foreach ((string key, Value? value) in group)
        {
            if (key is not ("Branch" or "Section") || value?.Text is null)
            {
                throw new MetadataException($"{symbol}: unsupported Settings specifier/value {key}", "RMC2210", hint);
            }
        }

        string branch = group.GetValueOrDefault("Branch")?.Text ?? "";
        string section = group.GetValueOrDefault("Section")?.Text ?? "";
        if (!IsAsciiIdentifier(branch) || !IsAsciiIdentifier(section))
        {
            throw new MetadataException($"{symbol}: Settings needs Branch and Section as ASCII identifiers ([A-Za-z_][A-Za-z0-9_]*): Branch=\"{branch}\", Section=\"{section}\"", "RMC2210", hint);
        }

        if (string.Equals(section, "Settings", StringComparison.OrdinalIgnoreCase))
        {
            throw new MetadataException($"{symbol}: Section \"{section}\" is reserved for console setting values", "RMC2210",
                "Choose another section name; the \"Settings\" key of a config file maps console setting names to values.");
        }

        return (branch, section);
    }

    // 콘솔 설정 이름 문법이다(Docs/Design/ConfigSystem.ko.md 5.1절 — 결정 D7): 소문자 점 경로 `[a-z][a-z0-9_]*('.' [a-z][a-z0-9_]*)+`(마디
    // 둘 이상). 첫 마디(영역 이름 공간)가 등록 테이블에 있는지는 설정 계층이 등록 때 본다. 런타임 IsConsoleSettingName과 같은 규칙이다.
    public static bool IsConsoleName(string text)
    {
        string[] segments = text.Split('.');
        return segments.Length >= 2 && segments.All(segment => segment.Length != 0 && char.IsAsciiLetterLower(segment[0]) &&
            segment.All(c => char.IsAsciiLetterLower(c) || char.IsAsciiDigit(c) || c == '_'));
    }

    public static PropertySpec Property(string text, string symbol, string fieldName)
    {
        Dictionary<string, Value?> values = Parse(text, symbol);
        foreach ((string key, Value? value) in values)
        {
            bool flag = key is "Transient" or "ReadOnly" or "EditorOnly" or "Required" or "DuplicateTransient" or "NonTryoutDuplicateTransient" or
                "SaveGame" or "TextExportTransient" or "TextMapMergeByKey" or "UserConfig" or "RestartRequired" or "StartupOnly" or "RenderRead" or "DevelopmentOnly" or
                "ScriptReadOnly" or "ScriptWritable" or "ScriptAssignable" or "Notify" or "Subobject" or "Root" or "LazyLoad" or "BindInput" or
                "BindOutput" or "BindContext" or "BindOptional" or "Packed";
            bool label = key is "Category" or "DisplayName" or "Name" or "ConsoleName" or "AssetBundles" or "ScriptName" or "Params" or "AttachParent" or "Apply" or "Getter";
            bool number = key is "MaxElements";
            // 편집 메타데이터 지정자(Docs/Design/EditorMetadata 2장)는 값 모양만 여기서 본다(규칙은 EditorSpecifiers·SchemaValidator.Editor).
            bool editorFlag = EditorSpecifiers.IsFlagKey(key);
            bool editorText = EditorSpecifiers.IsTextKey(key);
            bool editorNumber = EditorSpecifiers.NumberKeys.Contains(key);
            // 복제 지정자(Docs/Design/GameNetworking 6.2절)도 값 모양만 여기서 본다(규칙은 NetSpecifiers).
            flag = flag || NetSpecifiers.IsFlagKey(key);
            label = label || NetSpecifiers.IsTextKey(key);
            editorNumber = editorNumber || NetSpecifiers.IsNumberKey(key);
            if ((!flag && !label && !number && !editorFlag && !editorText && !editorNumber) || ((flag || editorFlag) && value is not null) ||
                ((label || editorText) && value?.Text is null) || (number && value?.Number is null) || (editorNumber && value?.Literal is null))
            {
                throw new MetadataException($"{symbol}: unsupported PROPERTY specifier/value {key}");
            }
        }

        // 표시 문자열 규칙(EditorMetadata 1.2절 — 하위 호환 없이 좁혔다): 범주 경로 문법, 표시 이름은 비어 있지 않고 제어 문자 없음·128 byte 이하.
        if (values.GetValueOrDefault("Category")?.Text is string categoryText && (categoryText.Length == 0 || !EditorSpecifiers.IsCategoryPath(categoryText)))
        {
            throw new MetadataException($"{symbol}: Category must be a category path (segments separated by '|', no empty segment, no leading or trailing space, at most {EditorSpecifiers.MaxCategoryDepth} segments)", "RMC3405",
                "Write Category = \"A|B\" (Docs/Design/UiToolkit/07-CorePrerequisites.ko.md 7.3 (d)).");
        }

        if (values.GetValueOrDefault("DisplayName")?.Text is string displayText &&
            (displayText.Length == 0 || !EditorSpecifiers.IsDisplayText(displayText, EditorSpecifiers.MaxDisplayNameBytes, allowNewline: false)))
        {
            throw new MetadataException($"{symbol}: DisplayName must be non-empty UTF-8 text without control characters and at most {EditorSpecifiers.MaxDisplayNameBytes} bytes", "RMC3404");
        }

        FieldEditorSpec editor = EditorSpecifiers.ParseField(
            values.Where(pair => EditorSpecifiers.IsTextKey(pair.Key)).ToDictionary(pair => pair.Key, pair => pair.Value?.Text),
            values.Where(pair => EditorSpecifiers.NumberKeys.Contains(pair.Key)).ToDictionary(pair => pair.Key, pair => pair.Value?.Literal),
            values.Keys.Where(EditorSpecifiers.IsFlagKey).ToHashSet(StringComparer.Ordinal), symbol);

        NetFieldSpec net = NetSpecifiers.Parse(
            values.Keys.Where(NetSpecifiers.IsFlagKey).ToHashSet(StringComparer.Ordinal),
            values.Where(pair => NetSpecifiers.IsTextKey(pair.Key)).ToDictionary(pair => pair.Key, pair => pair.Value!.Text!, StringComparer.Ordinal),
            values.Where(pair => NetSpecifiers.IsNumberKey(pair.Key)).ToDictionary(pair => pair.Key, pair => pair.Value!.Literal!, StringComparer.Ordinal),
            symbol);

        string toolName = values.GetValueOrDefault("Name")?.Text ?? "";
        if (values.ContainsKey("Name") && !IsAsciiIdentifier(toolName))
        {
            throw new MetadataException($"{symbol}: Name specifier must be a non-empty ASCII identifier ([A-Za-z_][A-Za-z0-9_]*): \"{toolName}\"", "RMC2203",
                "Use an ASCII identifier for the tool name, or omit Name to use the field name.");
        }

        string apply = values.GetValueOrDefault("Apply")?.Text ?? "";
        if (values.ContainsKey("Apply") && !IsAsciiIdentifier(apply))
        {
            throw new MetadataException($"{symbol}: Apply must name a member function of the class with an ASCII identifier: \"{apply}\"", "RMC2904",
                "Write Apply = \"Method\" where Method is `void Method() noexcept` of the same class; the generated setter calls it after a change.");
        }

        string getter = values.GetValueOrDefault("Getter")?.Text ?? "";
        if (values.ContainsKey("Getter") && !IsAsciiIdentifier(getter))
        {
            throw new MetadataException($"{symbol}: Getter must name a member function of the class with an ASCII identifier: \"{getter}\"", "RMC2905",
                "Write Getter = \"Method\" where Method is `T Method() const noexcept`, `const T& Method() const noexcept` or `Result<void> Method(T& out) const noexcept`.");
        }

        string consoleName = values.GetValueOrDefault("ConsoleName")?.Text ?? "";
        if (values.ContainsKey("ConsoleName") && !IsConsoleName(consoleName))
        {
            throw new MetadataException($"{symbol}: ConsoleName must be a lowercase dotted path with at least two segments ([a-z][a-z0-9_]* joined by '.'): \"{consoleName}\"", "RMC2210",
                "Write the console setting name as <area>.<name>, e.g. ConsoleName = \"render.graph.immediate\".");
        }

        string assetBundles = "";
        if (values.GetValueOrDefault("AssetBundles")?.Text is string bundleText)
        {
            assetBundles = CanonicalAssetBundles(bundleText) ?? throw new MetadataException(
                $"{symbol}: AssetBundles must list 1 to {AssetBundleMaxNames} distinct ASCII identifiers of at most {AssetBundleNameMaxBytes} bytes separated by commas: \"{bundleText}\"",
                "RMC2212", "Write AssetBundles = \"UI,Game\" with identifier names ([A-Za-z_][A-Za-z0-9_]*) and no repeated name.");
        }

        // Sparks 노출 지정자다(Docs/Design/SparksBinding.ko.md B1·B10·B20 — RMC2603·RMC2604).
        bool scriptReadOnly = values.ContainsKey("ScriptReadOnly");
        bool scriptWritable = values.ContainsKey("ScriptWritable");
        bool scriptAssignable = values.ContainsKey("ScriptAssignable");
        string scriptName = values.GetValueOrDefault("ScriptName")?.Text ?? "";
        if (scriptReadOnly && scriptWritable)
        {
            throw new MetadataException($"{symbol}: ScriptReadOnly and ScriptWritable cannot be combined", "RMC2603",
                "Choose ScriptReadOnly (scripts read the field) or ScriptWritable (scripts read and write it).");
        }

        if (scriptAssignable && (scriptReadOnly || scriptWritable))
        {
            throw new MetadataException($"{symbol}: ScriptAssignable cannot be combined with ScriptReadOnly or ScriptWritable", "RMC2603",
                "ScriptAssignable exposes an Event field to Sparks 'on' handlers; ScriptReadOnly and ScriptWritable expose value fields.");
        }

        if (values.ContainsKey("ScriptName") && !scriptReadOnly && !scriptWritable && !scriptAssignable)
        {
            throw new MetadataException($"{symbol}: ScriptName needs ScriptReadOnly, ScriptWritable or ScriptAssignable", "RMC2603",
                "ScriptName renames a field or event that scripts can see; add ScriptReadOnly or ScriptWritable (an event: ScriptAssignable), or remove ScriptName.");
        }

        if (values.ContainsKey("ScriptName") && !IsScriptName(scriptName))
        {
            throw new MetadataException($"{symbol}: ScriptName must be a PascalCase ASCII name (an uppercase letter, then letters and digits): \"{scriptName}\"", "RMC2604",
                "Write the Sparks name as letters and digits starting with an uppercase letter, e.g. ScriptName = \"MaxHealth\".");
        }

        if (values.ContainsKey("RestartRequired") && values.ContainsKey("StartupOnly"))
        {
            throw new MetadataException($"{symbol}: RestartRequired and StartupOnly cannot be combined", "RMC2210",
                "Choose one apply timing: RestartRequired (a change takes effect at the next start) or StartupOnly (the value cannot change after startup).");
        }

        // 선언 subobject(Docs/Design/Prefab 10.2절 — RMC3001): Root·AttachParent는 Subobject와만, 둘을 함께 쓰지 않는다. 정체성은 graph
        // 노드 종류가, 생성은 instancing이 정하므로 저장·통지·Sparks 지정자와 섞지 않는다.
        bool subobject = values.ContainsKey("Subobject");
        string attachParent = values.GetValueOrDefault("AttachParent")?.Text ?? "";
        const string subobjectHint = "Write ROCKS_PROPERTY(Subobject[, Root | AttachParent = \"<subobject field tool name>\"][, Name = \"…\"][, Category/DisplayName]) on an ObjectRef<T> field.";
        if (!subobject && (values.ContainsKey("Root") || values.ContainsKey("AttachParent")))
        {
            throw new MetadataException($"{symbol}: Root and AttachParent need Subobject", "RMC3001", subobjectHint);
        }

        if (values.ContainsKey("Root") && values.ContainsKey("AttachParent"))
        {
            throw new MetadataException($"{symbol}: a Root subobject has no AttachParent", "RMC3001", subobjectHint);
        }

        if (values.ContainsKey("AttachParent") && !IsAsciiIdentifier(attachParent))
        {
            throw new MetadataException($"{symbol}: AttachParent must name a subobject field by its tool name: \"{attachParent}\"", "RMC3001", subobjectHint);
        }

        string[] subobjectConflicts = ["Transient", "EditorOnly", "Required", "Notify", "ScriptReadOnly", "ScriptWritable", "ScriptAssignable", "ScriptName",
            "MaxElements", "Params", "DuplicateTransient", "NonTryoutDuplicateTransient", "SaveGame", "TextExportTransient", "AssetBundles", "UserConfig",
            "ConsoleName", "RestartRequired", "StartupOnly", "RenderRead", "DevelopmentOnly", "TextMapMergeByKey", "LazyLoad", "Packed"];
        if (subobject && subobjectConflicts.FirstOrDefault(values.ContainsKey) is string conflict)
        {
            throw new MetadataException($"{symbol}: Subobject cannot be combined with {conflict}", "RMC3001", subobjectHint);
        }

        return new(values.ContainsKey("Transient"), values.ContainsKey("ReadOnly") || subobject,
            values.GetValueOrDefault("Category")?.Text ?? "", values.GetValueOrDefault("DisplayName")?.Text ?? "")
        {
            Editor = editor,
            Net = net,
            Subobject = subobject,
            SubobjectRoot = values.ContainsKey("Root"),
            AttachParent = attachParent,
            EditorOnly = values.ContainsKey("EditorOnly"),
            Required = values.ContainsKey("Required"),
            DuplicateTransient = values.ContainsKey("DuplicateTransient"),
            NonTryoutDuplicateTransient = values.ContainsKey("NonTryoutDuplicateTransient"),
            SaveGame = values.ContainsKey("SaveGame"),
            TextExportTransient = values.ContainsKey("TextExportTransient"),
            TextMapMergeByKey = values.ContainsKey("TextMapMergeByKey"),
            LazyLoad = values.ContainsKey("LazyLoad"),
            Packed = values.ContainsKey("Packed"),
            // 필드 이름과 같은 Name은 지정하지 않은 것과 같다(모듈 사이 상속 필드의 도구 이름이 같은 바이트가 되게).
            ToolName = toolName == fieldName ? "" : toolName,
            MaxElements = values.GetValueOrDefault("MaxElements")?.Number ?? 0,
            AssetBundles = assetBundles,
            UserConfig = values.ContainsKey("UserConfig"),
            ConsoleName = consoleName,
            RestartRequired = values.ContainsKey("RestartRequired"),
            StartupOnly = values.ContainsKey("StartupOnly"),
            RenderRead = values.ContainsKey("RenderRead"),
            DevelopmentOnly = values.ContainsKey("DevelopmentOnly"),
            ScriptReadOnly = scriptReadOnly,
            ScriptWritable = scriptWritable,
            ScriptName = scriptName,
            ScriptAssignable = scriptAssignable,
            BindInput = values.ContainsKey("BindInput"),
            BindOutput = values.ContainsKey("BindOutput"),
            BindContext = values.ContainsKey("BindContext"),
            BindOptional = values.ContainsKey("BindOptional"),
            Notify = values.ContainsKey("Notify"),
            Apply = apply,
            Getter = getter,
            Params = values.GetValueOrDefault("Params")?.Text
        };
    }

    // ROCKS_FUNCTION 지정자다(Pure·EditorOnly·Name·Notify, Sparks 지정자, 치트 Cheat·Authority·Help(CVarSystem 24.2절), RPC 지정자(RpcSpecifiers), 세부 패널 버튼
    // EditorButton·DisplayName·Category·Help·DisplayPriority(ScriptRuntime 55.4절)).
    public static FunctionSpec Function(string text, string symbol, string functionName)
    {
        Dictionary<string, Value?> values = Parse(text, symbol);
        foreach ((string key, Value? value) in values)
        {
            bool flag = key is "Pure" or "EditorOnly" or "ScriptCallable" or "ScriptOverridable" or "ScriptOneShot" or "ScriptStageDeferred" or "ScriptNonNull" or "Notify" or
                "Cheat" or "Authority" or "EditorButton";
            bool label = key is "Name" or "ScriptName" or "ScriptEffects" or "ScriptPerSecond" or "ScriptGetter" or "ScriptSetter" or "Help" or "DisplayName" or
                "Category";
            flag = flag || RpcSpecifiers.IsFlagKey(key);
            label = label || RpcSpecifiers.IsTextKey(key);
            bool number = key is "DisplayPriority" || RpcSpecifiers.IsNumberKey(key);
            if ((!flag && !label && !number) || (flag && value is not null) || (label && value?.Text is null) || (number && value?.Literal is null))
            {
                throw new MetadataException($"{symbol}: unsupported FUNCTION specifier/value {key}",
                    hint: "ROCKS_FUNCTION takes Pure, EditorOnly, Notify, Name=\"<tool name>\", the Sparks specifiers ScriptCallable, ScriptOverridable, ScriptName, " +
                        "ScriptEffects, ScriptOneShot, ScriptStageDeferred, ScriptNonNull, ScriptPerSecond, ScriptGetter and ScriptSetter, the cheat specifiers Cheat, " +
                        "Authority and Help=\"<console help>\", the details panel button specifiers EditorButton, DisplayName, Category, Help and " +
                        "DisplayPriority=<number>, and the network specifiers Rpc=\"Server|OwnerClient|AllClients\", Reliable, Unreliable, SkipOwner, " +
                        "NetRateLimit, NetBurst and Validate=\"<function>\".");
            }
        }

        EditorButtonSpec? button = Button(values, symbol);

        // 치트 지정자(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.2절): Authority·Help는 Cheat와 함께만(RMC2708 — Help는 버튼 함수도 받는다),
        // 치트 함수는 Sparks 노출·재정의·계산 속성·Notify·Pure·EditorOnly와 함께 쓰지 않는다(RMC2707 — 콘솔에서 상태를 바꾸는 개발 빌드 함수다).
        bool cheat = values.ContainsKey("Cheat");
        string? needsCheat = new[] { "Authority", "Help" }
            .FirstOrDefault(key => values.ContainsKey(key) && !(key == "Help" && button is not null));
        if (needsCheat is not null && !cheat)
        {
            throw new MetadataException($"{symbol}: {needsCheat} needs Cheat{(needsCheat == "Help" ? " or EditorButton" : "")}", "RMC2708",
                needsCheat == "Help" ? "Help on a function is the console help of a cheat or the tooltip of a details panel button; add Cheat or EditorButton, or remove Help."
                    : "Authority marks a cheat that needs server authority; add Cheat, or remove Authority.");
        }

        string? cheatConflict = new[] { "EditorOnly", "Pure", "Notify", "ScriptCallable", "ScriptOverridable", "ScriptGetter", "ScriptSetter" }
            .FirstOrDefault(values.ContainsKey);
        if (cheat && cheatConflict is not null)
        {
            throw new MetadataException($"{symbol}: Cheat cannot be combined with {cheatConflict}", "RMC2707",
                $"A cheat is a console command of development game builds on a CheatSet instance; remove {cheatConflict} or Cheat.");
        }

        RpcFunctionSpec rpc = RpcSpecifiers.Parse(values.Keys.ToHashSet(StringComparer.Ordinal),
            values.Where(pair => RpcSpecifiers.IsTextKey(pair.Key)).ToDictionary(pair => pair.Key, pair => pair.Value!.Text!, StringComparer.Ordinal),
            values.Where(pair => RpcSpecifiers.IsNumberKey(pair.Key)).ToDictionary(pair => pair.Key, pair => pair.Value!.Literal!, StringComparer.Ordinal),
            symbol);

        // Sparks 노출 지정자(Docs/Design/SparksBinding.ko.md B11): 부속 지정자는 ScriptCallable(또는 노출을 포함하는 ScriptOverridable)과 함께만,
        // Pure와 효과·일회성은 함께 쓸 수 없다. ScriptNonNull은 ScriptGetter와도 쓴다(개정 14 — B32, null 아님 계산 속성).
        bool scriptCallable = values.ContainsKey("ScriptCallable");
        bool overridable = values.ContainsKey("ScriptOverridable");
        bool getterSpecified = values.ContainsKey("ScriptGetter");
        string? lone = new[] { "ScriptName", "ScriptEffects", "ScriptOneShot", "ScriptStageDeferred", "ScriptNonNull", "ScriptPerSecond" }
            .FirstOrDefault(key => values.ContainsKey(key) && !(key == "ScriptNonNull" && getterSpecified));
        if (lone is not null && !scriptCallable && !overridable)
        {
            throw new MetadataException($"{symbol}: {lone} needs ScriptCallable", "RMC2603",
                $"{lone} describes a function that scripts can call; add ScriptCallable, or remove {lone}.");
        }

        // 재정의 가능 함수의 금지 조합(Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md e10-D1·a-D1 RMC2713): EditorOnly(게임 빌드에 대리 칸이 없다),
        // Pure(Sparks 본문이 상태 불변을 지킨다는 보장이 없다), Notify(Pure 전용), 계산 속성 접근자, ScriptCallable(노출을 이미 포함한다).
        // static은 모델을 보고 SparksBinding이 거부한다.
        string? conflict = new[] { "EditorOnly", "Pure", "Notify", "ScriptGetter", "ScriptSetter", "ScriptCallable" }.FirstOrDefault(values.ContainsKey);
        if (overridable && conflict is not null)
        {
            throw new MetadataException($"{symbol}: ScriptOverridable cannot be combined with {conflict}", "RMC2713",
                conflict == "ScriptCallable" ? "ScriptOverridable already lets scripts call the function; remove ScriptCallable."
                    : $"A Sparks class overrides the function at run time in game builds; remove {conflict} or ScriptOverridable.");
        }

        // 계산 속성 접근자(B30·B32): getter·setter 중 하나, 함수 노출(ScriptCallable)과 함께 쓰지 않는다(부속 지정자는 위에서 ScriptCallable을
        // 요구한다). 값은 Try 접두가 없는 PascalCase 속성 이름이다.
        string scriptGetter = values.GetValueOrDefault("ScriptGetter")?.Text ?? "";
        string scriptSetter = values.GetValueOrDefault("ScriptSetter")?.Text ?? "";
        if (values.ContainsKey("ScriptGetter") && values.ContainsKey("ScriptSetter"))
        {
            throw new MetadataException($"{symbol}: a function is either a ScriptGetter or a ScriptSetter", "RMC2603",
                "Declare the getter and the setter as two functions.");
        }

        string? accessor = new[] { "ScriptGetter", "ScriptSetter" }.FirstOrDefault(values.ContainsKey);
        if (accessor is not null && scriptCallable)
        {
            throw new MetadataException($"{symbol}: {accessor} cannot be combined with ScriptCallable", "RMC2603",
                $"Scripts use the property, not the accessor function (SL 10.3); remove ScriptCallable, or remove {accessor}.");
        }

        string property = scriptGetter.Length != 0 ? scriptGetter : scriptSetter;
        if (accessor is not null && (!IsScriptName(property) || SparksBinding.StartsWithTry(property)))
        {
            throw new MetadataException($"{symbol}: {accessor} must name a PascalCase ASCII property without a Try prefix: \"{property}\"", "RMC2604",
                "Use a property name like \"RelativeLocation\".");
        }

        string scriptName = values.GetValueOrDefault("ScriptName")?.Text ?? "";
        if (values.ContainsKey("ScriptName") && !IsScriptName(scriptName))
        {
            throw new MetadataException($"{symbol}: ScriptName must be a PascalCase ASCII name (an uppercase letter, then letters and digits): \"{scriptName}\"", "RMC2604",
                "Use a name like \"RequestDestroy\".");
        }

        List<string> effects = [];
        foreach (string effect in SplitList(values.GetValueOrDefault("ScriptEffects")?.Text, symbol))
        {
            if (!ScriptEffectNames.Contains(effect, StringComparer.Ordinal) || effects.Contains(effect, StringComparer.Ordinal))
            {
                throw new MetadataException($"{symbol}: ScriptEffects entry '{effect}' is unknown or listed twice", "RMC2603",
                    "List each of spawn, acquire, readiness, io and wallClock at most once, separated by commas (SL 3.13).");
            }

            effects.Add(effect);
        }

        List<string> perSecond = [];
        foreach (string parameter in SplitList(values.GetValueOrDefault("ScriptPerSecond")?.Text, symbol))
        {
            if (perSecond.Contains(parameter, StringComparer.Ordinal))
            {
                throw new MetadataException($"{symbol}: ScriptPerSecond lists '{parameter}' twice", "RMC2603", "List each per-second parameter once.");
            }

            perSecond.Add(parameter);
        }

        bool pure = values.ContainsKey("Pure");
        if (pure && (effects.Count != 0 || values.ContainsKey("ScriptOneShot") || values.ContainsKey("ScriptStageDeferred")))
        {
            throw new MetadataException($"{symbol}: a Pure function has no effects, one-shot effect or stage-deferred request", "RMC2603",
                "Remove Pure, or remove ScriptEffects, ScriptOneShot and ScriptStageDeferred (Pure functions only read state).");
        }

        string toolName = values.GetValueOrDefault("Name")?.Text ?? "";
        if (values.ContainsKey("Name") && !IsAsciiIdentifier(toolName))
        {
            throw new MetadataException($"{symbol}: Name specifier must be a non-empty ASCII identifier ([A-Za-z_][A-Za-z0-9_]*): \"{toolName}\"", "RMC2703",
                "Use an ASCII identifier for the function tool name, or omit Name to use the C++ name.");
        }

        return new(pure, values.ContainsKey("EditorOnly"), toolName == functionName ? "" : toolName)
        {
            ScriptCallable = scriptCallable,
            ScriptOverridable = overridable,
            ScriptName = scriptName,
            ScriptEffects = [.. ScriptEffectNames.Where(name => effects.Contains(name, StringComparer.Ordinal))],
            ScriptOneShot = values.ContainsKey("ScriptOneShot"),
            ScriptStageDeferred = values.ContainsKey("ScriptStageDeferred"),
            ScriptNonNull = values.ContainsKey("ScriptNonNull"),
            ScriptPerSecond = perSecond,
            Notify = values.ContainsKey("Notify"),
            ScriptGetter = scriptGetter,
            ScriptSetter = scriptSetter,
            Cheat = cheat,
            Authority = values.ContainsKey("Authority"),
            Help = cheat ? values.GetValueOrDefault("Help")?.Text ?? "" : "",
            Button = button,
            Rpc = rpc
        };
    }

    // 세부 패널 버튼 지정자다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절): 부속 지정자는 EditorButton과 함께만(RMC2718), 치트·값을 돌려주는
    // 함수의 지정자와는 함께 쓰지 않는다(RMC2719). 표시 글 규칙은 타입·필드와 같다(RMC3404·RMC3405). 함수 모양은 SchemaValidator가 본다.
    private static EditorButtonSpec? Button(Dictionary<string, Value?> values, string symbol)
    {
        if (!values.ContainsKey("EditorButton"))
        {
            string? lone = new[] { "DisplayName", "Category", "DisplayPriority" }.FirstOrDefault(values.ContainsKey);
            return lone is null ? null
                : throw new MetadataException($"{symbol}: {lone} needs EditorButton", "RMC2718",
                    $"{lone} on a function describes its details panel button; add EditorButton, or remove {lone}.");
        }

        string? conflict = new[] { "Cheat", "Pure", "Notify", "ScriptGetter", "ScriptSetter" }.FirstOrDefault(values.ContainsKey);
        if (conflict is not null)
        {
            throw new MetadataException($"{symbol}: EditorButton cannot be combined with {conflict}", "RMC2719",
                conflict == "Cheat" ? "A cheat is a console command of development game builds; declare a separate function for the details panel button."
                    : $"A details panel button changes the selected object and returns no value; remove {conflict} or EditorButton.");
        }

        Dictionary<string, string?> texts = new[] { "DisplayName", "Category", "Help" }.Where(values.ContainsKey)
            .ToDictionary(key => key, key => values[key]?.Text, StringComparer.Ordinal);
        TypeEditorSpec display = EditorSpecifiers.ParseType(texts, new HashSet<string>(StringComparer.Ordinal), symbol);
        int priority = 0;
        if (values.TryGetValue("DisplayPriority", out Value? number) &&
            !int.TryParse(number?.Literal, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out priority))
        {
            throw new MetadataException($"{symbol}: DisplayPriority must be a 32-bit integer: {number?.Literal}", "RMC2718",
                "Use a whole number; buttons with a smaller number come first in their category (the default is 0).");
        }

        return new(display.DisplayName, display.Category, display.Help, priority);
    }

    // 매개변수 지정자(ROCKS_PARAMETER — Docs/Design/GameNetworking 8.10절)다. 값의 모양만 보고, 자리와 종류는 RpcSpecifiers가 본다. text가 null이면
    // 매크로가 없는 매개변수다.
    public static NetFieldSpec Parameter(string? text, string symbol, string name)
    {
        if (text is null)
        {
            return NetFieldSpec.None;
        }

        string parameter = $"{symbol}: parameter '{name}'";
        Dictionary<string, Value?> values = Parse(text, parameter);
        foreach ((string key, Value? value) in values)
        {
            if (!NetSpecifiers.IsValueKey(key) || (NetSpecifiers.IsNumberKey(key) ? value?.Literal is null : value?.Text is null))
            {
                throw new MetadataException($"{parameter}: unsupported PARAMETER specifier/value {key}",
                    hint: "ROCKS_PARAMETER takes NetRange, NetPrecision, NetQuantize, NetBits, NetMaxCount and NetMaxElementBytes.");
            }
        }

        if (values.Count == 0)
        {
            throw new MetadataException($"{parameter}: ROCKS_PARAMETER is empty", "RMC3513", "Add a specifier such as NetPrecision = 0.01, or remove ROCKS_PARAMETER.");
        }

        return NetSpecifiers.Parse(new HashSet<string>(),
            values.Where(pair => pair.Value!.Text is not null).ToDictionary(pair => pair.Key, pair => pair.Value!.Text!, StringComparer.Ordinal),
            values.Where(pair => pair.Value!.Text is null).ToDictionary(pair => pair.Key, pair => pair.Value!.Literal!, StringComparer.Ordinal), parameter);
    }

    // ROCKS_NATIVE 지정자는 WorldOnly 하나다(Docs/Design/ReflectionHeaderParser.ko.md 6.3절 — 비리플렉션 레코드를 거쳐 WorldOnly 소유자를 요구하는 멤버를
    // 적는다. 메타가 그 형질을 이 지정으로 정한다). 돌려주는 값은 WorldOnly 지정 여부다.
    public static bool Native(string text, string symbol)
    {
        Dictionary<string, Value?> values = Parse(text, symbol);
        foreach ((string key, Value? value) in values)
        {
            if (key != "WorldOnly" || value is not null)
            {
                throw new MetadataException($"{symbol}: unsupported NATIVE specifier {key}", hint: "ROCKS_NATIVE takes only WorldOnly (a member that requires a WorldOnly owner).");
            }
        }

        return values.ContainsKey("WorldOnly");
    }

    public static EnumSpec Enum(string text, string symbol)
    {
        Dictionary<string, Value?> values = Parse(text, symbol);
        foreach ((string key, Value? value) in values)
        {
            bool flag = key is "Flags" or "ScriptType";
            bool label = key is "ToolPrefix" or "Binds" or "DisplayName" or "Category" or "Help";
            if ((!flag && !label) || (flag && value is not null) || (label && value?.Text is null))
            {
                throw new MetadataException($"{symbol}: unsupported ENUM specifier/value {key}");
            }
        }

        string prefix = values.GetValueOrDefault("ToolPrefix")?.Text ?? "";
        if (values.ContainsKey("ToolPrefix") && !IsEnumToolName(prefix))
        {
            throw new MetadataException($"{symbol}: ToolPrefix must be non-empty [A-Za-z0-9_]+: \"{prefix}\"", "RMC2203",
                "Use letters, digits and underscores for the tool name prefix, or omit ToolPrefix.");
        }

        string binds = values.GetValueOrDefault("Binds")?.Text ?? "";
        if (values.ContainsKey("Binds") && !StructRules.IsBindsSpelling(binds))
        {
            throw new MetadataException($"{symbol}: Binds must be a C++ type spelling (qualified names and template arguments only): \"{binds}\"",
                hint: "Write the real enum fully qualified from the global scope, e.g. Binds = \"rocks::InterpCurveMode\".");
        }

        return new(prefix, values.ContainsKey("Flags"), binds) { ScriptType = values.ContainsKey("ScriptType"), Editor = TypeEditor(values, symbol) };
    }

    // 타입 편집 지정자(EditorMetadata 2.9절)를 읽는다. 받는 키는 호출자의 지정자 테이블이 이미 걸렀다.
    private static TypeEditorSpec TypeEditor(Dictionary<string, Value?> values, string symbol) =>
        EditorSpecifiers.ParseType(
            values.Where(pair => pair.Key is "DisplayName" or "Category" or "Help" || EditorSpecifiers.TypeListKeys.Contains(pair.Key) ||
                    EditorSpecifiers.FieldListKeys.Contains(pair.Key))
                .ToDictionary(pair => pair.Key, pair => pair.Value?.Text),
            values.Keys.Where(key => key is "HiddenInPicker" or "NotPlaceable" or "CollapseCategories").ToHashSet(), symbol);

    public static EnumeratorSpec Enumerator(string text, string symbol, string name)
    {
        Dictionary<string, Value?> values = Parse(text, symbol);
        foreach ((string key, Value? value) in values)
        {
            bool flag = key is "Hidden";
            bool label = key is "Name" or "DisplayName" or "Help";
            if ((!flag && !label) || (flag && value is not null) || (label && value?.Text is null))
            {
                throw new MetadataException($"{symbol}: unsupported ENUMERATOR specifier/value {key}");
            }
        }

        string toolName = values.GetValueOrDefault("Name")?.Text ?? "";
        if (values.ContainsKey("Name") && !IsEnumToolName(toolName))
        {
            throw new MetadataException($"{symbol}: Name specifier must be non-empty [A-Za-z0-9_]+: \"{toolName}\"", "RMC2203",
                "Use letters, digits and underscores for the enumerator tool name (a leading digit is allowed), or omit Name.");
        }

        string help = values.GetValueOrDefault("Help")?.Text ?? "";
        if (values.ContainsKey("Help") && (help.Length == 0 || !EditorSpecifiers.IsDisplayText(help, EditorSpecifiers.MaxHelpBytes, allowNewline: true)))
        {
            throw new MetadataException($"{symbol}: Help must be non-empty UTF-8 text without control characters (except new line) and at most {EditorSpecifiers.MaxHelpBytes} bytes", "RMC3404");
        }

        // C++ 이름과 같은 Name은 지정하지 않은 것과 같다.
        return new(toolName == name ? "" : toolName, values.GetValueOrDefault("DisplayName")?.Text ?? "", values.ContainsKey("Hidden")) { Help = help };
    }

    // CLASS·STRUCT의 Sparks 노출 지정자다. 같은 축의 켜기·끄기를 함께 쓰면 RMC2603이다(Docs/Design/SparksBinding.ko.md B10).
    private static ScriptTypeSpec ScriptType(Dictionary<string, Value?> values, string symbol, bool classes)
    {
        ScriptTypeSpec spec = new(values.ContainsKey("ScriptType"), values.ContainsKey("NotScriptType"),
            classes && values.ContainsKey("ScriptExtensible"), classes && values.ContainsKey("NotScriptExtensible"))
        {
            WorldAccess = classes && values.ContainsKey("ScriptWorldAccess")
        };
        if (spec.Type && spec.NotType)
        {
            throw new MetadataException($"{symbol}: ScriptType and NotScriptType cannot be combined", "RMC2603",
                "Keep ScriptType to show the type to scripts, or NotScriptType to hide it and its derived types.");
        }

        if (spec.Extensible && spec.NotExtensible)
        {
            throw new MetadataException($"{symbol}: ScriptExtensible and NotScriptExtensible cannot be combined", "RMC2603",
                "Keep ScriptExtensible to let Sparks classes derive from the class, or NotScriptExtensible to stop that.");
        }

        if (spec.Extensible && spec.NotType)
        {
            throw new MetadataException($"{symbol}: ScriptExtensible and NotScriptType cannot be combined", "RMC2603",
                "A class Sparks can derive from is visible to scripts; remove NotScriptType or ScriptExtensible.");
        }

        if (spec.WorldAccess && spec.NotType)
        {
            throw new MetadataException($"{symbol}: ScriptWorldAccess and NotScriptType cannot be combined", "RMC2603",
                "ScriptWorldAccess gives World, Session and Time to the Sparks classes that derive from the class; remove NotScriptType or ScriptWorldAccess.");
        }

        return spec;
    }

    // Sparks 효과 이름이다(SL 3.13 — schema effects의 정규 순서).
    public static readonly IReadOnlyList<string> ScriptEffectNames = ["spawn", "acquire", "readiness", "io", "wallClock"];

    // 쉼표로 나눈 목록 지정자 값의 항목이다(앞뒤 공백을 뗀다, 빈 항목은 RMC2603 — symbol은 진단의 선언 이름이다).
    private static IEnumerable<string> SplitList(string? text, string symbol)
    {
        if (text is null)
        {
            yield break;
        }

        foreach (string part in text.Split(','))
        {
            string item = part.Trim();
            if (item.Length == 0)
            {
                throw new MetadataException($"{symbol}: empty entry in the list \"{text}\"", "RMC2603", "Separate entries with single commas.");
            }

            yield return item;
        }
    }

    // Sparks 이름(PascalCase ASCII — SL 10.2절 schema 이름 규칙)이다: 영문 대문자로 시작하는 영문자·숫자.
    public static bool IsScriptName(string text) =>
        text.Length != 0 && char.IsAsciiLetterUpper(text[0]) && text.All(char.IsAsciiLetterOrDigit);

    // CLASS·STRUCT의 Name="…"(타입 도구 이름)이다. 형식은 TypeToolName.IsValid이고 `none`은 예약이다(RMC2203). 없으면 ""다.
    private static string TypeName(Dictionary<string, Value?> values, string symbol)
    {
        string toolName = values.GetValueOrDefault("Name")?.Text ?? "";
        if (values.ContainsKey("Name") && !TypeToolName.IsValid(toolName))
        {
            throw new MetadataException($"{symbol}: Name specifier must be a type tool name ([A-Za-z_][A-Za-z0-9_]* segments joined by '.', not 'none'): \"{toolName}\"", "RMC2203",
                "Use ASCII identifier segments separated by dots (for example Name=\"Weapons.Sword\"); 'none' is reserved for null in tool text.");
        }

        return toolName;
    }

    // enum 도구 이름·접두의 문자 집합이다: [A-Za-z0-9_]+ (UE의 접두를 뗀 이름 "8BitData"처럼 숫자로 시작할 수 있다).
    public static bool IsEnumToolName(string text) =>
        text.Length != 0 && text.All(c => char.IsAsciiLetterOrDigit(c) || c == '_');

    // bundle 이름 byte 상한과 목록 이름 수 상한이다(런타임 AssetBundleNameMaxBytes·AssetBundleMaxNames와 같은 값).
    public const int AssetBundleNameMaxBytes = 64;

    public const int AssetBundleMaxNames = 16;

    // AssetBundles 값의 정규 텍스트다: 쉼표로 나눈 이름마다 앞뒤 ASCII 공백을 떼고 다시 잇는다(UE ParseIntoArrayWS처럼 공백을 받는다).
    // 이름이 ASCII 식별자가 아니거나 길이·수가 상한을 넘거나 같은 이름이 둘이면 null이다(런타임 IsAssetBundleList와 같은 규칙).
    public static string? CanonicalAssetBundles(string text)
    {
        string[] names = text.Split(',').Select(name => name.Trim(' ', '\t')).ToArray();
        bool valid = names.Length <= AssetBundleMaxNames && names.All(name => name.Length <= AssetBundleNameMaxBytes && IsAsciiIdentifier(name)) &&
            names.Distinct(StringComparer.Ordinal).Count() == names.Length;
        return valid ? string.Join(',', names) : null;
    }

    public static bool IsAsciiIdentifier(string text) =>
        text.Length != 0 && (char.IsAsciiLetter(text[0]) || text[0] == '_') && text.All(c => char.IsAsciiLetterOrDigit(c) || c == '_');

    private static Dictionary<string, Value?> Parse(string text, string symbol, bool nested = false)
    {
        Dictionary<string, Value?> result = new(StringComparer.Ordinal);
        int cursor = 0;
        void Space()
        {
            while (cursor < text.Length && char.IsWhiteSpace(text[cursor]))
            {
                ++cursor;
            }
        }

        Space();
        while (cursor < text.Length)
        {
            int start = cursor;
            while (cursor < text.Length && (char.IsAsciiLetterOrDigit(text[cursor]) || text[cursor] == '_'))
            {
                ++cursor;
            }

            if (start == cursor || !char.IsAsciiLetter(text[start]))
            {
                throw new MetadataException($"{symbol}: invalid specifier syntax");
            }

            string name = text[start..cursor];
            Space();
            Value? value = null;
            if (cursor < text.Length && text[cursor] == '=')
            {
                ++cursor;
                Space();
                if (cursor < text.Length && (char.IsAsciiDigit(text[cursor]) || text[cursor] == '-'))
                {
                    string literal = NumberToken(ref cursor, name);
                    value = new(null, CountValue(literal), null, literal);
                }
                else if (cursor < text.Length && text[cursor] == '"')
                {
                    // 이어 쓴 문자열 리터럴("a" "b")은 C++처럼 하나로 잇는다(긴 편집 조건 식을 줄 폭 안에 나눠 쓴다).
                    string quoted = Quoted(ref cursor);
                    Space();
                    while (cursor < text.Length && text[cursor] == '"')
                    {
                        quoted += Quoted(ref cursor);
                        Space();
                    }

                    value = new(quoted, null);
                }
                else
                {
                    throw new MetadataException($"{symbol}: specifier values must be quoted strings or decimal numbers");
                }

                Space();
            }
            else if (cursor < text.Length && text[cursor] == '(')
            {
                // 묶음 값 `Name(...)`이다. 한 단계만 받는다(묶음 안의 묶음은 문법 오류다).
                if (nested)
                {
                    throw new MetadataException($"{symbol}: specifier groups cannot be nested");
                }

                int close = GroupEnd(cursor);
                value = new(null, null, Parse(text[(cursor + 1)..close], symbol, true));
                cursor = close + 1;
                Space();
            }

            if (!result.TryAdd(name, value))
            {
                throw new MetadataException($"{symbol}: duplicate specifier {name}");
            }

            if (cursor == text.Length)
            {
                break;
            }

            if (text[cursor++] != ',')
            {
                throw new MetadataException($"{symbol}: expected comma between specifiers");
            }

            Space();
            if (cursor == text.Length)
            {
                throw new MetadataException($"{symbol}: trailing specifier comma");
            }
        }

        return result;

        // 묶음을 여는 '(' 위치에서 짝이 되는 ')' 위치다(따옴표 안의 괄호·escape는 건너뛴다). 짝이 없으면 문법 오류다.
        int GroupEnd(int open)
        {
            bool quoted = false;
            for (int position = open + 1; position < text.Length; ++position)
            {
                char next = text[position];
                if (quoted)
                {
                    if (next == '\\')
                    {
                        ++position;
                    }
                    else if (next == '"')
                    {
                        quoted = false;
                    }
                }
                else if (next == '"')
                {
                    quoted = true;
                }
                else if (next == ')')
                {
                    return position;
                }
            }

            throw new MetadataException($"{symbol}: unterminated specifier group");
        }

        // 숫자 토큰(-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)? — EditorMetadata 2.3절)을 읽는다. 뒤에 글자·밑줄·점이 붙으면 문법 오류다.
        string NumberToken(ref int position, string key)
        {
            int begin = position;
            while (position < text.Length && (char.IsAsciiDigit(text[position]) || text[position] is '-' or '+' or '.' or 'e' or 'E'))
            {
                ++position;
            }

            string token = text[begin..position];
            if (!EditorSpecifiers.IsNumberToken(token) || (position < text.Length && (char.IsAsciiLetter(text[position]) || text[position] == '_')))
            {
                // 편집 숫자 한정자(Min·Max …)의 잘못된 토큰은 RMC3406이다(EditorMetadata 2.3절).
                throw new MetadataException($"{symbol}: invalid number specifier value {token}",
                    EditorSpecifiers.NumberKeys.Contains(key) ? "RMC3406" : "RMC2000");
            }

            return token;
        }

        // 개수 값(1–2³¹−1, 앞자리 0 없는 정수)이면 그 값, 아니면 null이다(개수 지정자는 null을 거부한다).
        static uint? CountValue(string token) =>
            EditorSpecifiers.IsIntegerToken(token) && token[0] != '-' && token != "0" && token.Length <= 10 && uint.TryParse(token, out uint number) &&
            number <= int.MaxValue ? number : null;

        string Quoted(ref int position)
        {
            int begin = position++;
            bool closed = false;
            while (position < text.Length)
            {
                char next = text[position++];
                if (next == '\\')
                {
                    if (position == text.Length)
                    {
                        break;
                    }

                    ++position;
                }
                else if (next == '"')
                {
                    closed = true;
                    break;
                }
            }

            if (!closed)
            {
                throw new MetadataException($"{symbol}: unterminated specifier value");
            }

            try
            {
                return JsonSerializer.Deserialize<string>(text[begin..position]) ?? throw new MetadataException($"{symbol}: invalid specifier text");
            }
            catch (JsonException)
            {
                throw new MetadataException($"{symbol}: specifier escape must use JSON string spelling");
            }
        }
    }
}

// 타입 도구 이름 규칙이다(Docs/Design/ReflectionExtensions.ko.md 5.2절 — 런타임 Meta/TypeSchema.h IsTypeToolName과 같은 문법):
// `[A-Za-z_][A-Za-z0-9_]*('.' [A-Za-z_][A-Za-z0-9_]*)*`, `none`은 대소문자 무시로 예약이다. 기본값은 한정하지 않은 C++ 타입 이름이고
// ROCKS_CLASS(Name="…")·ROCKS_STRUCT(Name="…")로 바꾼다. 클래스·struct가 한 이름 공간이며 모듈과 import 범위에서 대소문자 무시로
// 유일하다(RMC2203 — SchemaValidator).
internal static class TypeToolName
{
    public static bool IsValid(string text) =>
        text.Length != 0 && !string.Equals(text, "none", StringComparison.OrdinalIgnoreCase) && text.Split('.').All(Specifiers.IsAsciiIdentifier);

    // 한정하지 않은 C++ 이름(정규 이름의 마지막 :: 뒤)이다.
    public static string Default(string qualifiedName)
    {
        int separator = qualifiedName.LastIndexOf("::", StringComparison.Ordinal);
        return separator < 0 ? qualifiedName : qualifiedName[(separator + 2)..];
    }
}
