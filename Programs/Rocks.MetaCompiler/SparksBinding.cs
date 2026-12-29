using System.Reflection;
using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;

namespace Rocks.MetaCompiler;

// Sparks 언어 이름 표다(Docs/Design/SparksBinding.ko.md B6). 정본은 Sparks 컴파일러의 목록이고(LanguageNames.cpp·LanguageCatalog.cpp),
// 이 파일(SparksNames.json — embedded resource)이 그것과 같은지는 C++ 시험 SparksBinding_NamesMatchCompiler가 대조한다.
internal sealed record SparksNames(IReadOnlySet<string> LanguageOwned, IReadOnlyList<string> Hooks, IReadOnlySet<string> UnityHookAliases,
    IReadOnlySet<string> Keywords, IReadOnlySet<string> ReservedNames)
{
    private const int NamesSchema = 1;

    private const string ResourceName = "SparksNames.json";

    private const string OnPrefix = "On";

    public static SparksNames Load()
    {
        using Stream stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(ResourceName)
            ?? throw new InvalidOperationException($"embedded resource {ResourceName} is missing");
        using JsonDocument document = JsonDocument.Parse(stream);
        JsonElement root = document.RootElement;
        if (root.GetProperty("schema").GetInt32() != NamesSchema)
        {
            throw new InvalidOperationException($"{ResourceName}: unsupported schema");
        }

        static string[] Strings(JsonElement root, string key) =>
            root.GetProperty(key).EnumerateArray().Select(item => item.GetString() ?? "").ToArray();
        return new(Strings(root, "languageOwnedNames").ToHashSet(StringComparer.Ordinal), Strings(root, "hooks"),
            Strings(root, "unityHookAliases").ToHashSet(StringComparer.Ordinal), Strings(root, "keywords").ToHashSet(StringComparer.Ordinal),
            Strings(root, "reservedNames").ToHashSet(StringComparer.Ordinal));
    }

    // 노출 멤버(필드·함수) 이름으로 쓸 수 없는 예약 이름인지다(컴파일러 IsReservedName과 같은 집합 — 언어 소유 이름, 핵심 엔진 타입, 문맥
    // 이름, RPC 접두, `Changed`. 파생 Sparks class 본문의 이름 해석에서 멤버가 prelude·문맥 이름을 가리게 된다 — SparksBinding B13).
    public bool IsReserved(string name) => LanguageOwned.Contains(name) || ReservedNames.Contains(name);

    // 수명 클래스 멤버로 쓸 수 없는 hook 계열 이름이면 그 hook 이름을, 아니면 null을 돌려준다(컴파일러 HookForMemberName과 같은 집합 —
    // hook, On + hook, Unity hook 별칭).
    public string? HookFor(string name)
    {
        foreach (string hook in Hooks)
        {
            if (name == hook || name == OnPrefix + hook)
            {
                return hook;
            }
        }

        return UnityHookAliases.Contains(name) ? name : null;
    }
}

// C++ 리플렉션에서 Sparks binding schema(`<모듈>.sparkbind.json` — SL 10.2절 형식 1)를 만든다(Docs/Design/SparksBinding.ko.md EI1a).
// Resolve는 이 모듈 타입의 실효 노출(상속·끊기)을 정하고 노출 규칙(RMC26xx)을 검사한다 — descriptor를 쓰기 전에 부른다(descriptor가
// 실효 노출 flag를 싣는다). Write는 검사를 마친 모델을 schema byte로 쓴다.
internal static partial class SparksBinding
{
    private const int FormatVersion = 1;

    private const string Package = "Rocks";

    private const string ObjectRoot = "rocks::Object";

    // rocks::Object를 대상으로 하는 객체 참조의 Sparks 표기다(SL 루트 객체 타입 — ScriptRuntime 49장 ob-D2).
    private const string ObjectRootScriptName = "Object";

    private const string AssetRoot = "rocks::Asset";

    // CoreTypeBindings 수학 미러(Binds 실제 타입의 Clang 정규 철자) → Sparks 내장·prelude 타입이다(B4 — SL 4장, 성분은 float64로 주고받는다).
    private static readonly Dictionary<string, string> MathMirrors = new(StringComparer.Ordinal)
    {
        ["rocks::Vector2<float>"] = "vec2",
        ["rocks::Vector2<double>"] = "vec2",
        ["rocks::Vector3<float>"] = "vec3",
        ["rocks::Vector3<double>"] = "vec3",
        ["rocks::Vector4<float>"] = "vec4",
        ["rocks::Vector4<double>"] = "vec4",
        ["rocks::Quaternion<float>"] = "quat",
        ["rocks::Quaternion<double>"] = "quat",
        ["rocks::Rotator<float>"] = "Rotator",
        ["rocks::Rotator<double>"] = "Rotator",
        ["rocks::Transform"] = "Transform",
        ["rocks::Transform3<float>"] = "Transform",
        ["rocks::Transform3<double>"] = "Transform",
        ["rocks::LinearColor"] = "Color",
    };

    // 태그 저장 값 struct(Tags 모듈 — TagDictionary 6절)의 C++ 이름이다. ScriptType 없이 이름으로 알아보고 언어 타입 `Tag`·`TagSet`으로
    // 싣는다(B4 태그 행 — ScriptRuntime 18장 22.5절 a2-D1).
    private const string TagStruct = "rocks::tags::Tag";

    private const string TagSetStruct = "rocks::tags::TagSet";

    // 값 종류 → Sparks 표기다(B4 표의 스칼라 행).
    private static readonly Dictionary<string, string> Scalars = new(StringComparer.Ordinal)
    {
        ["Bool"] = "bool",
        ["Int8"] = "int8",
        ["Int16"] = "int16",
        ["Int32"] = "int32",
        ["Int64"] = "int64",
        ["UInt8"] = "uint8",
        ["UInt16"] = "uint16",
        ["UInt32"] = "uint32",
        ["UInt64"] = "uint64",
        ["Float32"] = "float32",
        ["Float64"] = "float64",
        ["Utf8String"] = "string",
        ["Text"] = "Text",
    };

    public static void Resolve(SchemaModel schema, SparksNames names)
    {
        Dictionary<string, bool> visiting = new(StringComparer.Ordinal);
        foreach (ClassModel type in schema.Ordered)
        {
            ResolveType(schema, type, visiting);
        }

        foreach (ClassModel type in schema.Ordered.Where(type => type.ScriptType))
        {
            CheckType(type, names);
        }

        // Sparks class가 구현할 수 있는 노출 interface는 사슬의 모든 리플렉션 함수가 ScriptCallable이다(Docs/Design/InterfaceReflection.ko.md 10절 —
        // 볼 수 없는 함수는 구현할 수 없다, 조용히 scriptImplementable을 끄지 않는다).
        foreach (ClassModel type in schema.Ordered.Where(type => type.IsInterface && type.ScriptType && !type.NativeOnly))
        {
            for (ClassModel? link = type; link is not null; link = link.Base.Length == 0 ? null : schema.Find(link.Base))
            {
                // 사슬의 interface도 모두 노출이어야 한다(비노출 base는 schema `base`를 끊어 그 함수를 Sparks class가 볼 수 없다).
                if (!link.ScriptType)
                {
                    throw new MetadataException($"{type.Name}: Sparks classes can implement this interface but cannot see its base interface {link.Name}", "RMC2610",
                        "Expose the base interface too (drop NotScriptType), or make the interface NativeOnly so only C++ classes implement it.").At(type.Site);
                }

                if (link.Functions.FirstOrDefault(function => !function.Spec.ScriptCallable) is FunctionModel hidden)
                {
                    throw new MetadataException($"{type.Name}: Sparks classes can implement this interface but cannot see {hidden.Owner}::{hidden.Name}", "RMC2610",
                        "Mark the function ScriptCallable, or make the interface NativeOnly so only C++ classes implement it.").At(type.Site);
                }
            }
        }

        CheckTypeNames(schema);
        CheckOverridables(schema);
        foreach (ClassModel type in schema.Ordered.Where(type => !type.IsEnum))
        {
            foreach (FieldModel field in type.OwnFields.Where(field => field.Spec.ScriptVisible))
            {
                CheckField(schema, type, field, names);
            }

            foreach (FunctionModel function in type.Functions.Where(function => function.Spec.ScriptExposed))
            {
                CheckFunction(schema, type, function, names);
            }

            foreach (FieldModel field in type.OwnFields.Where(IsScriptEvent))
            {
                CheckEvent(schema, type, field, names);
            }

            CheckComputed(schema, type, names);

            if (type.ScriptType)
            {
                CheckMemberNames(schema, type);
            }
        }
    }

    // 실효 노출을 정한다: 클래스·struct는 기반에서 상속되고 NotScriptType이 끊는다(UE IsScriptExposedClass·Struct), enum은 자기 것만 본다.
    // 확장 가능은 노출과 따로 기반에서 내려가고 NotScriptExtensible만 끊는다(UE Blueprintable — NotBlueprintType 아래에서도 이어진다).
    // ScriptExtensible에는 그 확장 상속 값을 두고, schema는 노출된 타입에만 쓴다. EditorOnly 타입은 어느 쪽도 상속받지 않고,
    // ScriptExtensible을 스스로 적은 클래스만 노출된다(인스턴스가 쿠킹에서 빠질 뿐 클래스는 게임 빌드에도 등록된다). 그 밖의 지정자를 쓰면
    // RMC2607이다.
    private static void ResolveType(SchemaModel schema, ClassModel type, Dictionary<string, bool> visiting)
    {
        if (type.Imported || visiting.ContainsKey(type.Name))
        {
            return;
        }

        visiting[type.Name] = true;
        ScriptTypeSpec script = type.Script;
        bool declared = script.Type || script.Extensible;
        bool editorBase = type.EditorOnly && script.Extensible && !script.NotType && !script.NotExtensible;
        if ((declared || script.WorldAccess) && type.EditorOnly && !editorBase)
        {
            throw new MetadataException($"{type.Name}: an EditorOnly type is visible to Sparks only as a class that Sparks classes extend", "RMC2607",
                "Objects of EditorOnly types are not in cooked games. Write ScriptExtensible on the class if scripts derive editor-only classes from it; " +
                "otherwise remove ScriptType/ScriptWorldAccess or EditorOnly.").At(type.Site);
        }

        if (declared && type.Binds.Length != 0)
        {
            throw new MetadataException($"{type.Name}: a Binds mirror cannot be a Sparks type", "RMC2607",
                "Math mirrors (vectors, quat, Rotator, Transform, LinearColor) map to Sparks builtin types without ScriptType; other mirrors cannot be shown to Sparks.").At(type.Site);
        }

        if (type.IsEnum)
        {
            type.ScriptType = script.Type;
            return;
        }

        bool baseType = false;
        bool baseExtensible = false;
        string baseName = type.Base;
        if (baseName.Length != 0 && baseName != ObjectRoot)
        {
            ClassModel parent = schema.Find(baseName);
            ResolveType(schema, parent, visiting);
            baseType = parent.ScriptType;
            baseExtensible = parent.ScriptExtensible;
        }

        if (type.EditorOnly && !editorBase)
        {
            type.ScriptType = false;
            type.ScriptExtensible = false;
            return;
        }

        type.ScriptType = !script.NotType && (declared || baseType);
        // interface는 확장(상속) 대상이 아니다 — Sparks class가 구현하는지는 scriptImplementable이 정한다(Docs/Design/InterfaceReflection.ko.md 10절).
        type.ScriptExtensible = !type.IsStruct && !type.IsInterface && !script.NotExtensible && (script.Extensible || baseExtensible);
        CheckWorldAccess(schema, type);
    }

    // ScriptWorldAccess는 노출된 object 클래스에만 쓴다. 노출되지 않으면 schema에 실을 자리가 없고(RMC2608), 에셋은 World 밖에서도 산다(RMC2607).
    private static void CheckWorldAccess(SchemaModel schema, ClassModel type)
    {
        if (!type.Script.WorldAccess)
        {
            return;
        }

        if (!type.ScriptType)
        {
            throw new MetadataException($"{type.Name}: ScriptWorldAccess is on a class that is not a Sparks type", "RMC2608",
                "Add ScriptType (or ScriptExtensible) to the class, or remove ScriptWorldAccess.").At(type.Site);
        }

        if (Kind(schema, type) != "object")
        {
            throw new MetadataException($"{type.Name}: an asset class cannot have ScriptWorldAccess", "RMC2607",
                "Assets live outside any World; remove ScriptWorldAccess and pass the World object in.").At(type.Site);
        }
    }

    // 노출 타입 하나의 이름·종류 규칙이다.
    private static void CheckType(ClassModel type, SparksNames names)
    {
        string name = TypeName(type);
        if (!Specifiers.IsScriptName(name))
        {
            throw new MetadataException($"{type.Name}: Sparks type name '{name}' must be a PascalCase ASCII name (letters and digits)", "RMC2604",
                "Give the type a tool name of letters and digits starting with an uppercase letter (Name = \"...\"), or keep it hidden from Sparks.").At(type.Site);
        }

        if (names.LanguageOwned.Contains(name))
        {
            throw new MetadataException($"{type.Name}: Sparks type name '{name}' is owned by the Sparks language", "RMC2606",
                "Rename the type with Name = \"...\", or keep it hidden from Sparks (NotScriptType).").At(type.Site);
        }

        if (type.IsEnum)
        {
            if (type.FlagsEnum)
            {
                throw new MetadataException($"{type.Name}: a Flags enum cannot be a Sparks type (a Sparks enum value is one case)", "RMC2607",
                    "Remove ScriptType from the Flags enum; expose the individual options as bool fields instead.").At(type.Site);
            }

            List<EnumeratorModel> cases = type.Enumerators.Where(value => !value.Hidden).ToList();
            if (cases.Count == 0)
            {
                throw new MetadataException($"{type.Name}: a Sparks enum needs at least one case that is not Hidden", "RMC2607",
                    "Show at least one enumerator, or remove ScriptType.").At(type.Site);
            }

            foreach (EnumeratorModel value in cases.Where(value => !Specifiers.IsScriptName(value.EffectiveToolName)))
            {
                throw new MetadataException($"{type.Name}: Sparks enum case '{value.EffectiveToolName}' must be a PascalCase ASCII name", "RMC2604",
                    "Name the enumerator (or give it Name = \"...\") with letters and digits starting with an uppercase letter, or mark it Hidden.").At(type.Site);
            }
        }
    }

    // 한 패키지의 노출 타입 이름은 대소문자 무시로 겹치지 않는다(이 모듈과 import한 모듈 — B5).
    private static void CheckTypeNames(SchemaModel schema)
    {
        Dictionary<string, ClassModel> seen = new(StringComparer.OrdinalIgnoreCase);
        foreach (ClassModel type in schema.Imported.Values.Where(type => type.ScriptType).OrderBy(type => type.Name, StringComparer.Ordinal))
        {
            seen.TryAdd(TypeName(type), type);
        }

        foreach (ClassModel type in schema.Ordered.Where(type => type.ScriptType))
        {
            if (!seen.TryAdd(TypeName(type), type))
            {
                ClassModel other = seen[TypeName(type)];
                throw new MetadataException($"{type.Name}: Sparks type name '{TypeName(type)}' is also used by {other.Name} (module {other.Module})", "RMC2605",
                    "Give one of the types a different tool name (Name = \"...\"), or hide one from Sparks.").At(type.Site);
            }
        }
    }

    // Sparks에 보이지 않는 EditorOnly 타입이다(ResolveType이 정한 뒤에 본다).
    private static bool IsHiddenEditorOnly(ClassModel owner) => owner.EditorOnly && !owner.ScriptType;

    // 노출 필드 하나의 규칙이다: 노출 타입의 필드, EditorOnly 아님, 이름, hook 이름 충돌, 타입 표기.
    private static void CheckField(SchemaModel schema, ClassModel owner, FieldModel field, SparksNames names)
    {
        string symbol = owner.Name + "::" + field.Name;
        if (IsHiddenEditorOnly(owner))
        {
            throw new MetadataException($"{symbol}: a field of the EditorOnly type {owner.Name} cannot be visible to Sparks", "RMC2607",
                "Only EditorOnly classes that declare ScriptExtensible are visible to Sparks; remove ScriptReadOnly/ScriptWritable from the field.").At(field.Site);
        }

        if (!owner.ScriptType)
        {
            throw new MetadataException($"{symbol}: the field is visible to Sparks but {owner.Name} is not a Sparks type", "RMC2608",
                "Add ScriptType (or ScriptExtensible) to the type, or remove ScriptReadOnly/ScriptWritable from the field.").At(field.Site);
        }

        if (field.Spec.EditorOnly)
        {
            throw new MetadataException($"{symbol}: an EditorOnly field cannot be visible to Sparks", "RMC2607",
                "Editor-only fields are not in shipping builds; remove ScriptReadOnly/ScriptWritable or EditorOnly.").At(field.Site);
        }

        string name = FieldName(field) ?? throw new MetadataException(
            $"{symbol}: Sparks field name from '{field.EffectiveToolName}' must be letters and digits; name it with ScriptName", "RMC2604",
            "Add ScriptName = \"PascalName\" (SL 10.3: underscores other than a trailing one need an explicit Sparks name).").At(field.Site);
        if (names.IsReserved(name))
        {
            throw new MetadataException($"{symbol}: Sparks field name '{name}' is a reserved Sparks name", "RMC2606",
                "Rename the field for Sparks with ScriptName = \"...\" (prelude, built-in, core engine type and context names cannot be member names).").At(field.Site);
        }

        if (Kind(schema, owner) == "object" && names.HookFor(name) is string hook)
        {
            throw new MetadataException($"{symbol}: Sparks field name '{name}' collides with the lifecycle hook '{hook}'", "RMC2606",
                "Rename the field for Sparks with ScriptName = \"...\" (hook names, On + hook and Unity hook names are reserved on engine object types).").At(field.Site);
        }

        _ = Notation(schema, field, symbol, topLevel: true);
    }

    // 노출 타입의 보이는 사슬(자기와 노출된 기반 — 끊긴 곳에서 멈춘다)의 노출 필드·이벤트·함수 이름은 한 이름 공간에서 겹치지 않는다
    // (B5·B13·B22 — SL 3.1절·10.2절).
    private static void CheckMemberNames(SchemaModel schema, ClassModel type)
    {
        // 자기부터 기반 쪽으로의 순서를 지킨다(함수 겹침은 기반부터 본다).
        List<string> chain = [type.Name];
        for (ClassModel current = type; current.Base.Length != 0 && current.Base != ObjectRoot;)
        {
            ClassModel parent = schema.Find(current.Base);
            if (!parent.ScriptType)
            {
                break;
            }

            chain.Add(parent.Name);
            current = parent;
        }

        Dictionary<string, FieldModel> seen = new(StringComparer.Ordinal);
        foreach (FieldModel field in type.Fields.Where(field => (field.Spec.ScriptVisible || IsScriptEvent(field)) && chain.Contains(field.Owner)))
        {
            string? name = FieldName(field);
            if (name is null)
            {
                continue;
            }

            if (!seen.TryAdd(name, field))
            {
                FieldModel other = seen[name];
                throw new MetadataException($"{type.Name}: Sparks member name '{name}' is used by {Member(other)} and {Member(field)}", "RMC2605",
                    "Fields and events share one Sparks name space; give one of them a different Sparks name with ScriptName = \"...\".").At(field.Owner == type.Name ? field.Site : type.Site);
            }
        }

        // 계산 속성도 같은 이름 공간이다(B32 — 접근자는 선언한 타입에만 있다).
        Dictionary<string, FunctionModel> properties = CheckComputedNames(schema, type, chain, seen);

        // 함수는 선언한 타입에만 있으므로 사슬의 타입마다 자기 함수를 본다(기반부터 — 겹침은 파생 쪽 함수 위치로 알린다).
        Dictionary<string, FunctionModel> functions = new(StringComparer.Ordinal);
        foreach (ClassModel owner in Enumerable.Reverse(chain).Select(schema.Find))
        {
            foreach (FunctionModel function in owner.Functions.Where(function => function.Spec.ScriptExposed))
            {
                string? name = FunctionName(function);
                if (name is null)
                {
                    continue;
                }

                string? clash = seen.TryGetValue(name, out FieldModel? field) ? Member(field)
                    : properties.TryGetValue(name, out FunctionModel? getter) ? $"the property of {getter.Owner}::{getter.Name}"
                    : functions.TryGetValue(name, out FunctionModel? other) ? $"the function {other.Owner}::{other.Name}" : null;
                if (clash is not null)
                {
                    throw new MetadataException($"{type.Name}: Sparks member name '{name}' of {function.Owner}::{function.Name} is also used by {clash}", "RMC2605",
                        "Fields, events and functions share one Sparks name space; rename one with ScriptName = \"...\".").At(function.Owner == type.Name ? function.Site : type.Site);
                }

                functions.Add(name, function);
            }
        }

        // 쓰기 가능한 속성 X(필드·계산 속성)가 있으면 같은 값을 쓰는 SetX는 노출하지 않는다(SL 10.3절).
        foreach ((string name, FunctionModel function) in functions)
        {
            if (name.Length <= SetterPrefix.Length || !name.StartsWith(SetterPrefix, StringComparison.Ordinal))
            {
                continue;
            }

            string target = name[SetterPrefix.Length..];
            string? writable = seen.TryGetValue(target, out FieldModel? property) && property.Spec.ScriptWritable
                ? $"the Sparks-writable field {property.Owner}::{property.Name}"
                : properties.TryGetValue(target, out FunctionModel? getter) &&
                  schema.Find(getter.Owner).Functions.Any(setter => setter.Spec.ScriptSetter == target)
                    ? $"the Sparks-writable property {target} of {getter.Owner}" : null;
            if (writable is not null)
            {
                throw new MetadataException($"{type.Name}: {function.Owner}::{function.Name} ({name}) writes {writable}", "RMC2605",
                    "Remove ScriptCallable from the setter; scripts assign the writable property directly (SL 10.3).").At(function.Owner == type.Name ? function.Site : type.Site);
            }
        }
    }

    private const string SetterPrefix = "Set";

    // 진단 문구의 필드·이벤트 표기다.
    private static string Member(FieldModel field) => $"the {(field.IsEvent ? "event" : "field")} {field.Owner}::{field.Name}";

    // 타입의 Sparks 이름이다(실효 타입 도구 이름 — B5).
    private static string TypeName(ClassModel type) => type.EffectiveToolName;

    // 필드의 Sparks 이름이다: ScriptName, 없으면 도구 이름(끝의 `_`를 뗀 것)의 첫 글자를 대문자로 바꾼 것. 그 밖의 `_`가 있거나 형식이
    // 맞지 않으면 null이다(B5 — SL 10.3절).
    private static string? FieldName(FieldModel field)
    {
        if (field.Spec.ScriptName.Length != 0)
        {
            return field.Spec.ScriptName;
        }

        string tool = field.EffectiveToolName;
        if (tool.EndsWith('_'))
        {
            tool = tool[..^1];
        }

        if (tool.Length == 0 || !char.IsAsciiLetter(tool[0]))
        {
            return null;
        }

        string name = char.ToUpperInvariant(tool[0]) + tool[1..];
        return Specifiers.IsScriptName(name) ? name : null;
    }

    // 필드 노출을 거두는 안내다(함수는 FunctionRemedy).
    private const string FieldRemedy = "remove ScriptReadOnly/ScriptWritable from the field";

    // 필드(와 함수 매개변수·반환 칸 — B14)의 Sparks 표기다(B4 표). 최상위에서만 `?`가 붙는다 — 타입 인자 안의 참조는 `T`·`Soft<T>`다.
    // remedy는 진단 안내의 "노출을 거둔다" 문구다.
    private static string Notation(SchemaModel schema, FieldModel field, string symbol, bool topLevel, string remedy = FieldRemedy)
    {
        string Unsupported(string what) => throw new MetadataException($"{symbol}: {what} cannot be shown to Sparks", "RMC2601",
            $"Sparks has no matching type (SparksBinding B4); {remedy}.").At(field.Site);

        string Element(string kind, string? reference, bool top)
        {
            if (Scalars.TryGetValue(kind, out string? scalar))
            {
                return scalar;
            }

            switch (kind)
            {
                case "Enum":
                    return Target(reference, requireAsset: false);
                case "Struct":
                    {
                        // 엔진 Tag는 빈 Guid가 없음이라 최상위에서 `Tag?`다(Soft와 같다). 컨테이너 안 TagSet은 중첩 컨테이너다.
                        if (reference == TagStruct)
                        {
                            return top ? "Tag?" : "Tag";
                        }

                        if (reference == TagSetStruct)
                        {
                            return top ? "TagSet" : Unsupported("a TagSet inside a container (a nested container)");
                        }

                        ClassModel target = schema.Find(reference ?? "");
                        if (target.Binds.Length != 0)
                        {
                            return MathMirrors.TryGetValue(target.Binds, out string? builtin) ? builtin : Unsupported($"the value type {target.Binds}");
                        }

                        return Target(reference, requireAsset: false);
                    }

                case "ObjectReference":
                case "WeakObjectReference":
                    // 대상이 rocks::Object(ObjectHandle 포함)면 루트 타입 `Object`다(개정 16 — ScriptRuntime 49장 ob-D2).
                    // 대상이 null인 참조는 다른 모듈 descriptor의 ObjectHandle 인자다(ReferenceId가 없다 —
                    // 같은 모듈은 SchemaValidator가 rocks::Object로 채운다). 대상이 없는 참조는 그것뿐이다.
                    return (reference is null || reference == ObjectRoot ? ObjectRootScriptName : Target(reference, requireAsset: false)) + (top ? "?" : "");
                case "SoftObjectReference":
                    return "Soft<" + Target(reference, requireAsset: true) + ">" + (top ? "?" : "");
                case "ClassReference":
                    {
                        // 최상위는 `Class<T>?`(엔진 null이 없음), 타입 인자 안은 `Class<T>`다 — Soft와 같은 모양(B4 개정 12, ScriptRuntime
                        // 23장 27.9절 g4c1-D2). T는 노출 object 클래스다(interface는 SL `Class<T>`의 T가 아니다).
                        string target = Target(reference, requireAsset: false);
                        if (schema.Find(reference ?? "").IsInterface)
                        {
                            return Unsupported("a class reference to an interface");
                        }

                        return "Class<" + target + ">" + (top ? "?" : "");
                    }
                default:
                    return Unsupported($"a {kind} value");
            }
        }

        string Target(string? reference, bool requireAsset)
        {
            if (reference is null || reference == ObjectRoot)
            {
                throw new MetadataException($"{symbol}: the referenced type rocks::Object is not a Sparks type", "RMC2602",
                    "Reference a Sparks-visible class instead of rocks::Object.").At(field.Site);
            }

            ClassModel target = schema.Find(reference);
            if (target.Binds.Length != 0)
            {
                return Unsupported($"the value type {target.Binds}");
            }

            if (!target.ScriptType)
            {
                throw new MetadataException($"{symbol}: the type {target.Name} is not a Sparks type", "RMC2602",
                    $"Add ScriptType to {target.Name}, or {remedy}.").At(field.Site);
            }

            if (requireAsset && Kind(schema, target) != "asset")
            {
                throw new MetadataException($"{symbol}: Soft<T> needs an asset type, but {target.Name} is not an asset", "RMC2602",
                    "Use a soft reference to a class derived from rocks::Asset, or a plain object reference.").At(field.Site);
            }

            return TypeName(target);
        }

        bool IsTag(string? kind, string? reference) => kind == "Struct" && (reference == TagStruct || reference == TagSetStruct);

        switch (field.Kind)
        {
            case "Optional":
                // 빈 Tag가 이미 없음이다(없음이 둘이 된다), 빈 TagSet은 빈 집합이다(B4 태그 행).
                if (IsTag(field.ElementKind, field.Reference))
                {
                    return Unsupported("an Optional tag value (an empty Tag or TagSet already means none)");
                }

                return topLevel ? Element(field.ElementKind ?? "", field.Reference, top: false) + "?" : Unsupported("a nested Optional");
            case "Array":
                return topLevel ? "Array<" + Element(field.ElementKind ?? "", field.Reference, top: false) + ">" : Unsupported("a nested container");
            case "Set":
                // struct 원소·키는 리플렉션이 먼저 막는다(RMC2305) — 태그 집합은 TagSet이다. ClassRef 원소·키는 `Class<T>`다(B4 개정 13 —
                // ScriptRuntime 23장 27.11절 g4d-D4).
                return topLevel ? "Set<" + Element(field.ElementKind ?? "", field.Reference, top: false) + ">" : Unsupported("a nested container");
            case "Map":
                return topLevel
                    ? "Map<" + Element(field.KeyKind ?? "", field.KeyReference, top: false) + ", " + Element(field.ElementKind ?? "", field.Reference, top: false) + ">"
                    : Unsupported("a nested container");
            default:
                return Element(field.Kind, field.Reference, topLevel);
        }
    }

    // schema 타입 종류다(B3): 클래스는 기반 사슬에 rocks::Asset이 있으면 asset, 아니면 object.
    private static string Kind(SchemaModel schema, ClassModel type)
    {
        if (type.IsEnum)
        {
            return "enum";
        }

        if (type.IsInterface)
        {
            return "interface";
        }

        if (type.IsStruct)
        {
            return "struct";
        }

        for (ClassModel current = type; ;)
        {
            if (current.Name == AssetRoot)
            {
                return "asset";
            }

            if (current.Base.Length == 0 || current.Base == ObjectRoot)
            {
                return "object";
            }

            current = schema.Find(current.Base);
        }
    }

    // 검사를 마친 모델의 schema byte다(B8 — 타입은 Sparks 이름 byte 순, 필드는 선언 순서, 기본값인 선택 key는 쓰지 않는다).
    public static byte[] Write(string module, SchemaModel schema)
    {
        using MemoryStream stream = new();
        using (Utf8JsonWriter json = new(stream, new JsonWriterOptions { Indented = true, NewLine = "\n", Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping }))
        {
            json.WriteStartObject();
            json.WriteNumber("format", FormatVersion);
            json.WriteString("package", Package);
            json.WriteString("module", module);
            json.WriteStartArray("types");
            foreach (ClassModel type in schema.Ordered.Where(type => type.ScriptType).OrderBy(TypeName, StringComparer.Ordinal))
            {
                WriteType(json, schema, type);
            }

            json.WriteEndArray();
            json.WriteEndObject();
        }

        string text = new UTF8Encoding(false, true).GetString(stream.ToArray()) + "\n";
        return new UTF8Encoding(false, true).GetBytes(text);
    }

    // 클래스가 schema `interfaces`에 적을 노출 interface다(Docs/Design/InterfaceReflection.ko.md 10절): IF1b 펼친 표의 노출 interface 중 (1) 노출
    // 직접 base(schema `base`)의 펼친 표에 있는 것(그 base의 schema가 이미 닿게 한다 — 같은 최소 집합 규칙의 귀납)과 (2) 남은 다른 노출
    // interface의 schema `base` 사슬(노출 base가 끊기기 전까지)로 닿는 것을 뺀다. 순서는 펼친 표 순서다.
    private static List<ClassModel> ScriptInterfaces(SchemaModel schema, ClassModel type)
    {
        // 노출 base의 펼친 표 전체를 covered로 둔다(비노출 항목은 아래 ScriptType 필터가 어차피 뺀다).
        HashSet<string> covered = new(StringComparer.Ordinal);
        if (type.Base.Length != 0 && type.Base != ObjectRoot && schema.Find(type.Base) is { ScriptType: true } parent)
        {
            covered.UnionWith(parent.Interfaces);
        }

        List<ClassModel> remaining = type.Interfaces.Where(name => !covered.Contains(name)).Select(schema.Find).Where(face => face.ScriptType).ToList();
        HashSet<string> reachable = new(StringComparer.Ordinal);
        foreach (ClassModel face in remaining)
        {
            for (ClassModel link = face; link.Base.Length != 0 && schema.Find(link.Base) is { ScriptType: true } next; link = next)
            {
                reachable.Add(next.Name);
            }
        }

        return remaining.Where(face => !reachable.Contains(face.Name)).ToList();
    }

    // 이 타입을 상속한 Sparks class의 필드·이벤트가 쓸 수 없는 이름이다(`hiddenNames` — SparksBinding 13절 B40). 등록부는 상속 필드의 도구 이름과
    // 대소문자를 무시하고 견주지만, 노출하지 않은 필드는 schema의 `fields`·`events`에 없어 컴파일러가 모른다. 기반이 노출되지 않아 schema의
    // 사슬이 끊긴 타입은 기반의 필드까지 모두 본다(편집 전용 필드도 — B41).
    private static List<string> HiddenNames(SchemaModel schema, ClassModel type)
    {
        HashSet<string> seen = new(StringComparer.OrdinalIgnoreCase);
        foreach (FieldModel field in type.OwnFields.Where(field => field.Spec.ScriptVisible || IsScriptEvent(field)))
        {
            seen.Add(FieldName(field) ?? "");
        }

        seen.UnionWith(ComputedOf(type).Select(property => property.Name));
        bool chained = type.Base.Length == 0 || type.Base == ObjectRoot || schema.Find(type.Base).ScriptType;
        List<string> names = [];
        foreach (FieldModel field in chained ? type.OwnFields : type.Fields)
        {
            string name = field.EffectiveToolName;
            if (name.Length != 0 && name.All(char.IsAsciiLetterOrDigit) && char.IsAsciiLetter(name[0]) && seen.Add(name))
            {
                names.Add(name);
            }
        }

        names.Sort(StringComparer.Ordinal);
        return names;
    }

    // Sparks가 `T(Field: value)`로 만들 수 있는 struct인지다(B3): 노출 필드가 하나 이상이고 기반의 것까지 모두 ScriptWritable이다. 스크립트가 채워
    // 엔진에 넘기는 값만 해당하고, handle처럼 엔진이 만들어 주는 값은 읽기 전용 필드나 필드 없음으로 갈린다.
    private static bool IsConstructible(SchemaModel schema, ClassModel type)
    {
        bool writable = false;
        for (ClassModel link = type; ; link = schema.Find(link.Base))
        {
            if (ComputedOf(link).Count != 0 || link.OwnFields.Any(field => field.Spec.ScriptVisible && !field.Spec.ScriptWritable))
            {
                return false;
            }

            writable |= link.OwnFields.Any(field => field.Spec.ScriptWritable);
            if (link.Base.Length == 0 || !schema.Find(link.Base).ScriptType)
            {
                return writable;
            }
        }
    }

    private static void WriteType(Utf8JsonWriter json, SchemaModel schema, ClassModel type)
    {
        json.WriteStartObject();
        json.WriteString("name", TypeName(type));
        json.WriteString("id", type.Id);
        json.WriteString("kind", Kind(schema, type));
        if (!type.IsEnum && type.Base.Length != 0 && type.Base != ObjectRoot && schema.Find(type.Base).ScriptType)
        {
            json.WriteString("base", TypeName(schema.Find(type.Base)));
        }

        if (type.ScriptExtensible && !type.IsEnum)
        {
            json.WriteBoolean("scriptExtensible", true);
        }

        // 적은 클래스에만 쓴다. 파생은 컴파일러가 base 사슬로 안다(SL 10.2절).
        if (type.Script.WorldAccess)
        {
            json.WriteBoolean("worldAccess", true);
        }

        // NativeOnly interface는 Sparks class가 구현할 수 없다(기본 true라 false만 쓴다 — Docs/Design/InterfaceReflection.ko.md 10절).
        if (type.IsInterface && type.NativeOnly)
        {
            json.WriteBoolean("scriptImplementable", false);
        }

        // 구현한 노출 interface의 최소 집합이다(10절 — 노출 base 사슬·함께 실린 interface 사슬로 닿는 것을 뺀다).
        if (type.IsClass && ScriptInterfaces(schema, type) is { Count: > 0 } implemented)
        {
            json.WriteStartArray("interfaces");
            foreach (ClassModel face in implemented)
            {
                json.WriteStringValue(TypeName(face));
            }

            json.WriteEndArray();
        }

        if (type.IsStruct)
        {
            json.WriteBoolean("constructible", IsConstructible(schema, type));
        }

        if (type.IsEnum)
        {
            json.WriteStartArray("cases");
            foreach (EnumeratorModel value in type.Enumerators.Where(value => !value.Hidden))
            {
                json.WriteStringValue(value.EffectiveToolName);
            }

            json.WriteEndArray();
        }
        else
        {
            List<FieldModel> fields = type.OwnFields.Where(field => field.Spec.ScriptVisible).ToList();
            List<ComputedProperty> computed = ComputedOf(type);
            if (fields.Count != 0 || computed.Count != 0)
            {
                json.WriteStartArray("fields");
                foreach (FieldModel field in fields)
                {
                    json.WriteStartObject();
                    json.WriteString("name", FieldName(field));
                    json.WriteString("id", field.Id);
                    json.WriteString("type", Notation(schema, field, type.Name + "::" + field.Name, topLevel: true));
                    if (field.Spec.ScriptWritable)
                    {
                        json.WriteString("access", "readWrite");
                    }

                    // `X.Changed`를 받을 수 있는 필드다(SL 10.2 — Docs/Design/ChangeNotification.ko.md CN-D22, CN4). 기본 false라 생략한다.
                    if (field.Spec.Notify)
                    {
                        json.WriteBoolean("changed", true);
                    }

                    json.WriteEndObject();
                }

                // 계산 속성은 리플렉션 필드 뒤에 getter 선언 순서로 쓴다(B34).
                foreach (ComputedProperty property in computed)
                {
                    WriteComputed(json, schema, type, property);
                }

                json.WriteEndArray();
            }

            WriteFunctions(json, schema, type);
            WriteEvents(json, schema, type);
            if (type.IsClass && HiddenNames(schema, type) is { Count: > 0 } hidden)
            {
                json.WriteStartArray("hiddenNames");
                foreach (string name in hidden)
                {
                    json.WriteStringValue(name);
                }

                json.WriteEndArray();
            }
        }

        json.WriteEndObject();
    }
}
