using Rocks.Tooling.Common;

namespace Rocks.MetaCompiler;

internal sealed record SourceSite(string File, int Line);

internal sealed class MetadataException(string message, string code = "RMC2000", string? hint = null) : Exception(message)
{
    public string Code { get; } = code;

    public string Hint { get; } = hint ?? "Correct the named declaration using the supported CLASS/PROPERTY syntax; unsupported constructs must be replaced or explicitly implemented.";

    public SourceSite? Site { get; private set; }

    public MetadataException At(SourceSite site)
    {
        Site ??= site;
        return this;
    }
}

internal sealed class FieldModel
{
    public required string Id { get; init; }

    public required SourceSite Site { get; init; }

    public required string Name { get; init; }

    public required string Owner { get; init; }

    // 필드 형식의 Clang 정규 철자다. 첫 실행 철자로 시작하고 정규 형식 탐침이 바꾼다(Docs/Design/ClangVersionSupport.ko.md 4절 —
    // PROPERTY bitfield는 "bool"이다).
    public required string NativeSpelling { get; set; }

    // 폭 1 부호 없는 정수 bitfield를 Bool로 받은 필드다(리플렉션 B9m — Docs/Design/ReflectionExtensions.ko.md 14절). 생성 코드는
    // 멤버 포인터 대신 GeneratedType<Owner>::Get_·Set_ 접근자를 쓰고, descriptor는 `"bitfield": true`로 의존 모듈에 알린다.
    public bool Bitfield { get; init; }

    // C 배열 PROPERTY의 정규 철자(`원소[N]` — 원소는 Clang 정규 형식)다. 원소·크기는 정규 형식 탐침이 Clang 형판으로 나눠 채운다
    // (리플렉션 B9g, Docs/Design/ClangVersionSupport.ko.md 4.7절). 배열이 아니면 null이다.
    public string? CanonicalSpelling { get; set; }

    public required PropertySpec Spec { get; init; }

    // 선언한 클래스의 Replicated 필드 가운데 선언 순서다(Docs/Design/GameNetworking 6.16절 — FieldNetMeta::order). 이 모듈 필드는
    // NetSpecifiers.Validate가, import 필드는 descriptor가 채운다.
    public uint NetOrder { get; set; }

    // 값 종류(ValueKind 이름)다. 배열 필드는 "Array", Optional 필드는 "Optional", Map·Set 필드는 "Map"·"Set"이고 원소·내부·값 종류는
    // ElementKind, Map 키 종류는 KeyKind다.
    public string Kind { get; set; } = "Opaque";

    // 배열 필드(Kind "Array")의 원소 값 종류, Optional 필드(Kind "Optional" — 리플렉션 B9e)의 내부 값 종류다(그 밖은 null).
    // 배열·Optional의 value.type은 항상 0이므로 원소·내부의 대상(enum·struct·참조 대상)은 Reference·ReferenceId에 둔다
    // (Docs/Design/ReflectionFoundations.ko.md 5.6절 — 대상을 찾는 지점이 배열에서 null 역참조나 조용한 건너뜀이 되지 않게
    // 별도 칸을 두지 않는다).
    public string? ElementKind { get; set; }

    // Map 필드(Kind "Map" — 리플렉션 B9f2)의 키 값 종류다(그 밖은 null). 키의 대상(Enum의 enum·ClassRef의 Base·Soft의 기대 타입)은
    // KeyReference·KeyReferenceId에 둔다(원소·값의 대상과 따로 — 런타임 FieldSchema::key).
    public string? KeyKind { get; set; }

    // Map 키 대상의 정규 이름이다(이 모듈 필드, rocks::Object 포함). import 필드는 Enum 키만 LinkImported가 채운다.
    public string? KeyReference { get; set; }

    // Map 키 대상 타입 ID(32자리 16진, Object는 null)다. import 필드는 descriptor key.type에서 온다.
    public string? KeyReferenceId { get; set; }

    // 이 모듈 Map 필드의 키 C++ 철자다(진단용, 그 밖은 "").
    public string KeySpelling { get; set; } = "";

    // 배열 필드의 길이 상한이다(MaxElements 지정자, 없으면 ArrayRules.DefaultMaxElements). 정적 배열(리플렉션 B9g)은 정확한 원소 수 N이다.
    // 그 밖은 0이다.
    // import 필드는 descriptor 값을 그대로 보존한다(파생 클래스 스키마가 상속 maxElements를 같은 값으로 내야 한다).
    public uint MaxElements { get; set; }

    // 이 모듈 배열 필드의 C++ 철자가 쓴 컨테이너(ArrayRules.Array·ObjectRefArray·StructRefArray)다. 파생 속성
    // ContainerOf와 다르면 RMC2304다. import 필드와 배열이 아닌 필드는 null이다(import 필드의 컨테이너는 원소
    // 종류와 원소 struct 형질로 복원한다).
    public string? SpelledContainer { get; set; }

    // 이 모듈 배열 필드의 원소·Optional 필드의 내부 C++ 철자다(진단용, 그 밖은 "").
    public string ElementSpelling { get; set; } = "";

    // 이 모듈 안에서 해석한 참조 대상의 정규 이름이다(rocks::Object 포함, 배열이면 원소의 대상). import 필드는
    // null이고, import 필드의 Enum·Struct 대상(원소 포함)만 import를 읽을 때 대상 ID로 채운다(상속한 enum·struct
    // 필드와 import struct의 멤버를 생성·검사할 때 쓴다 — SchemaValidator.LinkImported).
    public string? Reference { get; set; }

    // 리플렉션 이벤트 필드(rocks::Event<Args...> — Docs/Design/EventReflection.ko.md ED18)다. 값 종류(Kind)는 Opaque이고 인자는
    // EventParameters(Params 이름·Args 형식의 합성 칸 — 함수 매개변수와 같은 칸 규칙)다. 값 연산 테이블·Trace·로그 방문에서 빠진다.
    public bool IsEvent { get; set; }

    public List<FieldModel> EventParameters { get; } = [];

    // 참조 대상 타입 ID(32자리 16진, Object는 null, 배열이면 원소의 대상)다. import 필드는 descriptor에서 바로 온다.
    public string? ReferenceId { get; set; }

    // 단일 ObjectRef 필드다(배열 원소는 IsObjectReferenceFieldKind).
    public bool IsReference => Kind == "ObjectReference";

    // 리플렉션 struct 값 필드다(중첩 Record — struct 원소 배열은 StructTarget).
    public bool IsStruct => Kind == "Struct";

    // 배열 필드(Array·ObjectRefArray·StructRefArray)다.
    public bool IsArray => Kind == "Array";

    // Optional<T> 필드다(리플렉션 B9e — Docs/Design/ReflectionExtensions.ko.md 6절).
    public bool IsOptional => Kind == OptionalRules.Optional;

    // OrderedMap<K, V> 필드다(리플렉션 B9f2 — Docs/Design/ReflectionExtensions.ko.md 7.2절).
    public bool IsMap => Kind == MapRules.Map;

    // OrderedSet<T> 필드다(리플렉션 B9f2).
    public bool IsSet => Kind == MapRules.Set;

    // 정적 배열 T x[N] 필드다(리플렉션 B9g — Docs/Design/ReflectionExtensions.ko.md 8절). 원소 종류는 ElementKind, N은 MaxElements다.
    public bool IsStaticArray => Kind == StaticArrayRules.StaticArray;

    // 원소·내부·값 형식(런타임 FieldSchema::element)을 갖는 컨테이너 필드다(배열·정적 배열·Optional·Map·Set — 성질 테이블 Container).
    public bool HasElement => IsArray || IsStaticArray || IsOptional || IsMap || IsSet;

    // 원소 수 상한(MaxElements 지정자)을 갖는 컨테이너 필드다(배열·Map·Set). 정적 배열의 MaxElements는 지정자가 아니라 N이다.
    public bool IsCounted => IsArray || IsMap || IsSet;

    // FieldValue로 통째 읽고 쓰지 않는 필드다(런타임 FieldIsAggregate와 같은 규칙): struct 값, 배열, 값 struct 내부의 Optional,
    // Map·Set. 생성 함수표는 read·write·writeStaged 없이 codec과(Map·Set 말고) 경로 thunk를 싣는다.
    public bool IsAggregate => IsStruct || IsArray || IsStaticArray || (IsOptional && ElementKind == "Struct") || IsMap || IsSet || IsInstancedStruct ||
        IsPropertyBag;

    // InstancedStruct<> 필드다(리플렉션 B9j — Docs/Design/ReflectionExtensions.ko.md 11절). 원소·Map 값 자리는 TargetKind로 본다.
    public bool IsInstancedStruct => Kind == "InstancedStruct";

    // PropertyBag 필드다(리플렉션 B9n — Docs/Design/ReflectionExtensions.ko.md 28절). 원소·Map 값 자리는 TargetKind로 본다.
    public bool IsPropertyBag => Kind == "PropertyBag";

    // 실행 중 정해지는 struct 내용을 담는 값(InstancedStruct·PropertyBag)이 필드 값이나 대상(원소·Map 값)인지다. 런타임 등록 형질
    // ContainsInstancedStruct를 전파하고 호출·이벤트 frame에 둘 수 없다.
    public bool HoldsInstancedContent => TargetKind is "InstancedStruct" or "PropertyBag";

    // 필드 값의 대상 종류다: 배열이면 원소 종류, Optional이면 내부 종류, Map이면 값 종류, Set이면 원소 종류, 아니면 값 종류(런타임
    // FieldTargetType과 같은 규칙). Map 키는 KeyKind다.
    public string TargetKind => HasElement ? ElementKind ?? "Opaque" : Kind;

    // Map 키가 대상 타입 ID를 쓰는 종류다(Enum·ClassReference·SoftObjectReference — 성질 테이블 HasTargetType).
    public bool KeyHasTargetType => KeyKind is not null && ValueKindTable.Has(KeyKind, ValueKindProperty.HasTargetType);

    // struct 필드이거나 struct 원소 배열이다(깊이·순위·형질·생성 헤더 include의 간선).
    public bool StructTarget => TargetKind == "Struct";

    // FieldKind::ObjectReference인 필드다: ObjectRef 필드이거나 ObjectRefArray(원소 ObjectReference). StructRefArray는
    // 아니다(값 필드이고 원소 struct가 참조를 담는다).
    public bool IsObjectReferenceFieldKind => TargetKind == "ObjectReference";

    // 대상 타입 ID를 쓰는 종류다(배열이면 원소 — 성질 테이블 HasTargetType): 강한 참조·소프트 참조의 기대 타입, Enum의 enum ID,
    // Struct의 struct ID. 스키마·descriptor에는 배열이면 element.type, 아니면 value.type으로 나간다.
    public bool HasTargetType => ValueKindTable.Has(TargetKind, ValueKindProperty.HasTargetType);

    // Required를 쓸 수 있는 종류다(성질 테이블 AcceptsRequired): 강한 참조와 소프트 참조, 그리고 그 원소의 배열(원소마다 non-null).
    // Optional은 대상 종류가 내부 종류이고 Optional 내부 종류는 모두 Required를 받지 않는다(성질 테이블 불변식 — ToolTests
    // Meta.ValueKindTableMatchesRuntime). 원본 선언은 SchemaValidator가 Optional 전용 문구로 먼저 거부한다.
    public bool AcceptsRequired => ValueKindTable.Has(TargetKind, ValueKindProperty.AcceptsRequired);

    // AssetBundles를 쓸 수 있는 종류다(Docs/Design/AssetSystem 10.2절 A4e2a): 대상 종류가 소프트 참조·struct·내용 값(InstancedStruct·
    // PropertyBag — 리플렉션 B9n4)이거나 Map 키가 소프트 참조다(런타임 등록 검사와 같은 규칙). AssetId 값은 참조 간선이 아니라 받지 않는다.
    public bool AcceptsAssetBundles =>
        TargetKind is "SoftObjectReference" or "Struct" or "InstancedStruct" or "PropertyBag" || KeyKind == "SoftObjectReference";

    // 배열 필드의 컨테이너다(저장하지 않는 파생 속성 — Docs/Design/ReflectionFoundations.ko.md 5.6절): 원소가
    // ObjectReference면 ObjectRefArray, 원소가 Struct이고 그 struct가 ContainsStrongReference면 StructRefArray, 그
    // 밖은 Array. 배열이 아니면 null이다. find는 원소 struct의 정규 이름으로 모델을 찾는다.
    public string? ContainerOf(Func<string, ClassModel> find)
    {
        if (!IsArray)
        {
            return null;
        }

        if (ElementKind == "ObjectReference")
        {
            return ArrayRules.ObjectRefArray;
        }

        return ElementKind == "Struct" && find(Reference!).ContainsStrongReference ? ArrayRules.StructRefArray : ArrayRules.Array;
    }

    // Registry가 관리하는 컨테이너(ObjectRefArray·StructRefArray·ObjectRefMap) 필드다. Map 값이 강한 참조면 ObjectRefMap이다(OrderedMap의
    // 강한 참조 값은 RMC2305로 막힌다 — 리플렉션 B9f4).
    public bool IsRegistryContainer(Func<string, ClassModel> find) =>
        ContainerOf(find) is ArrayRules.ObjectRefArray or ArrayRules.StructRefArray || IsObjectRefMap;

    // ObjectRefMap<K, T> 필드다(Map 필드이고 값이 강한 참조 — 리플렉션 B9f4, Docs/Design/ReflectionExtensions.ko.md 7.4절).
    public bool IsObjectRefMap => IsMap && ElementKind == "ObjectReference";

    // FieldFlags 비트: Transient 1, ReadOnly 2, EditorOnly 4, Required 8, DuplicateTransient 16, NonTryoutDuplicateTransient 32, SaveGame 64,
    // TextExportTransient 128(리플렉션 B9h1), TextMapMergeByKey 256(AssetSystem 10.3.1절), Notify 512(ChangeNotification CN-D1),
    // LazyLoad 1024(LevelPackage 2.4절), Sparks 노출 ScriptReadOnly 2048·ScriptWritable 4096·ScriptAssignable 8192(ScriptRuntime 10장 g-D1),
    // binding 용도 BindInput 16384·BindOutput 32768·BindContext 65536·BindOptional 131072(StateTree 7.3절), Packed 524288(PackedStructArray 2.2절 —
    // 262144는 스크립트 등록만 쓰는 LooseReference다).
    public uint Flags => (Spec.Transient ? 1u : 0u) | (Spec.ReadOnly ? 2u : 0u) | (Spec.EditorOnly ? 4u : 0u) | (Spec.Required ? 8u : 0u) |
        (Spec.DuplicateTransient ? 16u : 0u) | (Spec.NonTryoutDuplicateTransient ? 32u : 0u) | (Spec.SaveGame ? 64u : 0u) |
        (Spec.TextExportTransient ? 128u : 0u) | (Spec.TextMapMergeByKey ? 256u : 0u) | (Spec.Notify ? 512u : 0u) | (Spec.LazyLoad ? 1024u : 0u) |
        (Spec.ScriptReadOnly ? 2048u : 0u) | (Spec.ScriptWritable ? 4096u : 0u) | (Spec.ScriptAssignable ? 8192u : 0u) |
        (Spec.BindInput ? 16384u : 0u) | (Spec.BindOutput ? 32768u : 0u) | (Spec.BindContext ? 65536u : 0u) | (Spec.BindOptional ? 131072u : 0u) |
        (Spec.Packed ? 524288u : 0u);

    // 도구 이름(지정하지 않았으면 필드 이름)이다. 상속 포함 대소문자 무시로 유일해야 한다(RMC2203).
    public string EffectiveToolName => Spec.ToolName.Length != 0 ? Spec.ToolName : Name;
}

// 리플렉션 배열 필드 규칙을 한 곳에 둔다(Docs/Design/ReflectionFoundations.ko.md 5.5·5.6절). 길이 상한은 런타임
// MetaSchema의 DefaultMaxElements·MaxArrayElements와 같은 값이다.
internal static class ArrayRules
{
    public const uint DefaultMaxElements = 65536;

    public const uint MaxArrayElements = 1u << 24;

    public const string Array = "Array";

    public const string ObjectRefArray = "ObjectRefArray";

    public const string StructRefArray = "StructRefArray";

    // C++ 컨테이너 철자의 템플릿 이름(desugar 철자, 앞의 :: 없음)과 컨테이너 이름이다.
    private static readonly (string Template, string Container)[] Containers =
    [
        ("rocks::Array", Array),
        ("rocks::NetArray", Array),
        ("rocks::NetList", Array),
        ("rocks::ObjectRefArray", ObjectRefArray),
        ("rocks::StructRefArray", StructRefArray)
    ];

    // spelling이 rocks::Array<…>(NetArray·NetList 포함)·rocks::ObjectRefArray<…>·rocks::StructRefArray<…>면 (컨테이너, 원소 철자)를 돌려준다
    // (아니면 null). 템플릿 인자는 꺾쇠 깊이로 나누며 인자가 정확히 하나여야 한다(ObjectRefArray<>의 원소 철자는 "").
    public static (string Container, string Element)? Split(string spelling)
    {
        string text = spelling.Trim();
        text = text.StartsWith("::", StringComparison.Ordinal) ? text[2..] : text;
        foreach ((string template, string container) in Containers)
        {
            if (!text.StartsWith(template + "<", StringComparison.Ordinal))
            {
                continue;
            }

            int open = template.Length;
            int depth = 0;
            for (int index = open; index < text.Length; ++index)
            {
                char c = text[index];
                if (c is '<' or '(' or '[')
                {
                    ++depth;
                }
                else if (c is '>' or ')' or ']')
                {
                    --depth;
                    if (depth == 0)
                    {
                        // 닫는 꺾쇠는 철자 끝이어야 하고(rocks::Array<int>::Inner 같은 중첩 이름이 아니게) 인자는 하나다.
                        string argument = text[(open + 1)..index].Trim();
                        return index == text.Length - 1 && !HasTopLevelComma(argument) ? (container, argument) : null;
                    }
                }
            }

            return null;
        }

        return null;
    }

    // spelling이 리플렉션 배열 컨테이너 철자인지다(중첩 배열·컨테이너 인자의 배열 판정 — RMC2304).
    public static bool IsContainer(string spelling) => Split(spelling) is not null;

    // 원소 철자가 맨 위에서 cv 한정인지다(Array<const T>·Array<T* const>는 RMC2000). 포인터·참조 대상의 const
    // (Array<const T*>)는 원소 자체의 cv가 아니므로 거짓이다(지원하지 않는 원소 형식으로 진단한다).
    public static bool IsCvQualified(string spelling)
    {
        string text = spelling.Trim();
        if (text.EndsWith(" const", StringComparison.Ordinal) || text.EndsWith(" volatile", StringComparison.Ordinal))
        {
            return true;
        }

        bool qualifiedHead = text.StartsWith("const ", StringComparison.Ordinal) || text.StartsWith("volatile ", StringComparison.Ordinal);
        return qualifiedHead && !text.EndsWith('*') && !text.EndsWith('&');
    }

    // RMC2304 진단의 공통 안내다(Core Array.h의 메시지는 ObjectRuntime 타입 이름을 모르게 중립으로 둔다).
    public const string ElementHint =
        "Hold object references in rocks::ObjectRefArray<T> and reference structs in rocks::StructRefArray<S>; arrays do not nest (wrap an inner array in a ROCKS_STRUCT element instead).";

    private static bool HasTopLevelComma(string text)
    {
        int depth = 0;
        foreach (char c in text)
        {
            if (c is '<' or '(' or '[')
            {
                ++depth;
            }
            else if (c is '>' or ')' or ']')
            {
                --depth;
            }
            else if (c == ',' && depth == 0)
            {
                return true;
            }
        }

        return false;
    }
}

// 리플렉션 정적 배열 필드 규칙을 한 곳에 둔다(리플렉션 B9g — Docs/Design/ReflectionExtensions.ko.md 8·15절). T x[N]은 클래스 필드·struct
// 멤버에만 두고 원소는 성질 테이블의 정적 배열 원소 종류(단일 값·참조·enum·struct — 참조 struct 포함)다. N은 1..MaxStaticArrayElements(UE 생성
// 코드의 uint16 ArrayDim과 같은 상한)이고 다차원·컨테이너·Optional·cv 원소와 N 범위 밖은 RMC2307이다. 런타임 MetaSchema의
// MaxStaticArrayElements와 같은 값이다.
internal static class StaticArrayRules
{
    public const string StaticArray = "StaticArray";

    public const uint MaxStaticArrayElements = 65535;

    // spelling이 C 배열 T[N](Clang 정규 철자 — 크기는 숫자로 출력된다)이면 (원소 철자, 크기 철자)를 돌려준다(아니면 null). 꺾쇠·괄호 밖의
    // 마지막 [..]를 떼므로 다차원 T[M][N]의 원소 철자는 T[M]이다(호출자가 RMC2307로 거부한다). 함수 포인터·참조 철자는 배열이 아니다.
    public static (string Element, string Bound)? Split(string spelling)
    {
        string text = spelling.Trim();
        if (!text.EndsWith(']') || text.Contains("(*)", StringComparison.Ordinal) || text.Contains("(&)", StringComparison.Ordinal))
        {
            return null;
        }

        int depth = 0;
        for (int index = text.Length - 1; index >= 0; --index)
        {
            char c = text[index];
            if (c is '>' or ')')
            {
                ++depth;
            }
            else if (c is '<' or '(')
            {
                --depth;
            }
            else if (c == '[' && depth == 0)
            {
                string element = text[..index].Trim();
                return element.Length == 0 ? null : (element, text[(index + 1)..^1].Trim());
            }
        }

        return null;
    }

    // RMC2307 진단의 공통 안내다.
    public const string Hint =
        "A reflected static array T name[N] holds N (1..65535) scalars, Guid, String, Name, AssetId, ContentHash, ROCKS_ENUM enums, ROCKS_STRUCT structs or " +
        "ObjectRef/WeakObjectRef/SoftObjectRef/ClassRef elements; multi-dimensional arrays, containers, Optional and cv-qualified elements are not reflected " +
        "(wrap an inner array in a ROCKS_STRUCT element, or use rocks::Array<T> for a variable count).";
}

// 리플렉션 Optional 필드 규칙을 한 곳에 둔다(리플렉션 B9e — Docs/Design/ReflectionExtensions.ko.md 6절). Optional<T>는 클래스
// 필드·struct 멤버에만 두고 내부 T는 성질 테이블의 Optional 내부 종류(단일 값·String·Name·enum·값 struct)다.
internal static class OptionalRules
{
    public const string Optional = "Optional";

    // spelling이 rocks::Optional<…>(desugar 철자, 앞의 :: 허용)이면 내부 철자를 돌려준다(아니면 null). 꺾쇠 깊이로 닫는 꺾쇠가
    // 철자 끝인지 본다(rocks::Optional<int>::Inner 같은 중첩 이름이 아니게). Optional의 템플릿 인자는 하나다.
    public static string? Inner(string spelling)
    {
        string text = spelling.Trim();
        text = text.StartsWith("::", StringComparison.Ordinal) ? text[2..] : text;
        const string template = "rocks::Optional<";
        if (!text.StartsWith(template, StringComparison.Ordinal) || !text.EndsWith('>'))
        {
            return null;
        }

        int depth = 0;
        for (int index = template.Length - 1; index < text.Length; ++index)
        {
            char c = text[index];
            depth += c is '<' or '(' or '[' ? 1 : c is '>' or ')' or ']' ? -1 : 0;
            if (depth == 0)
            {
                return index == text.Length - 1 ? text[template.Length..index].Trim() : null;
            }
        }

        return null;
    }

    // RMC2306 진단의 공통 안내다.
    public const string InnerHint =
        "rocks::Optional<T> holds a scalar, Guid, String, Name, AssetId, ContentHash, ROCKS_ENUM enum or a ROCKS_STRUCT without strong references; " +
        "references already use null for 'none', and containers or nested Optionals cannot be wrapped.";
}

// 리플렉션 Map·Set 필드 규칙을 한 곳에 둔다(리플렉션 B9f2 — Docs/Design/ReflectionExtensions.ko.md 7.2·15절). OrderedMap<K, V>·
// OrderedSet<T>는 클래스 필드·struct 멤버에만 두고 키·원소는 성질 테이블의 Map 키·Set 원소 종류, 값은 Map 값 종류(강한 참조는 ObjectRefMap —
// 리플렉션 B9f4)다. 기본 해시·같음 정책만 받는다. HashMap·HashSet은 순서가 없어 저장할 수 없다(RMC2305). ObjectRefMap<K, T>(리플렉션 B9f4 —
// 7.4절)는 키가 Map 키 종류, 값이 T(클래스, 기본 rocks::Object)의 강한 참조인 Map 필드다(Registry 컨테이너 — 클래스 필드·인라인 struct
// 멤버에 둔다).
internal static class MapRules
{
    public const string Map = "Map";

    public const string Set = "Set";

    // C++ 컨테이너 철자의 템플릿 이름, 컨테이너 이름, 키·값 인자 수다. Net… 은 원소 단위로 복제하는 컨테이너다(GameNetworking 6.12절).
    private static readonly (string Template, string Container, int Count)[] Containers =
    [
        ("rocks::OrderedMap", Map, 2),
        ("rocks::OrderedSet", Set, 1),
        ("rocks::NetMap", Map, 2),
        ("rocks::NetSet", Set, 1)
    ];

    // spelling이 rocks::OrderedMap<K, V>·NetMap<K, V>면 (Map, K, V), rocks::OrderedSet<T>·NetSet<T>면 (Set, T, null)을 돌려준다(desugar 철자, 앞의 :: 허용 —
    // 아니면 null). Clang이 기본 템플릿 인자를 출력하면 그 인자가 기본 정책(rocks::SeededHash<K>·rocks::Equal<K>)일 때만 받는다(다른 해시·
    // 같음 정책이면 Unsupported 이유를 policy에 담는다).
    public static (string Container, string Key, string? Value, string? Policy)? Split(string spelling)
    {
        string text = spelling.Trim();
        text = text.StartsWith("::", StringComparison.Ordinal) ? text[2..] : text;
        foreach ((string template, string container, int count) in Containers)
        {
            if (!text.StartsWith(template + "<", StringComparison.Ordinal) || !text.EndsWith('>'))
            {
                continue;
            }

            if (Arguments(text, template.Length) is not { } arguments)
            {
                return null;
            }

            string key = arguments[0];
            string? policy = null;
            if (arguments.Count == count + 2)
            {
                string hash = Normalize(arguments[count]);
                string equal = Normalize(arguments[count + 1]);
                if (hash != $"rocks::SeededHash<{Normalize(key)}>" || equal != $"rocks::Equal<{Normalize(key)}>")
                {
                    policy = $"custom hash or equality policy '{arguments[count]}, {arguments[count + 1]}'";
                }
            }
            else if (arguments.Count != count)
            {
                policy = "custom hash or equality policy";
            }

            return (container, key, container == Map && arguments.Count > 1 ? arguments[1] : null, policy);
        }

        return null;
    }

    // spelling이 rocks::ObjectRefMap<K, T>(desugar 철자, 앞의 :: 허용)면 (K, T)를 돌려준다(아니면 null). Clang이 기본 인자를 생략해
    // ObjectRefMap<K>로 출력하면 T는 ""(rocks::Object)다.
    public static (string Key, string Target)? SplitObjectRefMap(string spelling)
    {
        string text = Normalize(spelling);
        const string template = "rocks::ObjectRefMap";
        if (!text.StartsWith(template + "<", StringComparison.Ordinal) || !text.EndsWith('>') || Arguments(text, template.Length) is not { } arguments)
        {
            return null;
        }

        return arguments.Count switch
        {
            1 => (arguments[0], ""),
            2 => (arguments[0], arguments[1]),
            _ => null
        };
    }

    // spelling이 리플렉션 Map·Set 컨테이너 철자인지다(원소·내부·키·값 위치의 중첩 판정 — ObjectRefMap 포함).
    public static bool IsContainer(string spelling) => Split(spelling) is not null || SplitObjectRefMap(spelling) is not null;

    // spelling이 순서 없는 Core 컨테이너(rocks::HashMap·rocks::HashSet)인지다(RMC2305 — 저장할 수 없다).
    public static bool IsUnordered(string spelling)
    {
        string text = spelling.Trim();
        text = text.StartsWith("::", StringComparison.Ordinal) ? text[2..] : text;
        return text.StartsWith("rocks::HashMap<", StringComparison.Ordinal) || text.StartsWith("rocks::HashSet<", StringComparison.Ordinal);
    }

    // RMC2305 진단의 공통 안내다.
    public const string Hint =
        "rocks::OrderedMap<K, V> keys and rocks::OrderedSet<T> elements are integers, bool, ROCKS_ENUM enums, Guid, AssetId, ContentHash, String, Name, " +
        "SoftObjectRef or ClassRef (no floats, object/weak references, structs, Optionals or containers); map values are any single value or a ROCKS_STRUCT " +
        "without strong references (object references go in rocks::ObjectRefMap<K, T>). Containers do not nest; wrap an inner container in a ROCKS_STRUCT value.";

    // 템플릿 인자 목록(꺾쇠 깊이로 나눈다)이다. 닫는 꺾쇠가 철자 끝이 아니면 null이다(중첩 이름이 아니게).
    private static List<string>? Arguments(string text, int open)
    {
        List<string> arguments = [];
        int depth = 0;
        int start = open + 1;
        for (int index = open; index < text.Length; ++index)
        {
            char c = text[index];
            if (c is '<' or '(' or '[')
            {
                ++depth;
            }
            else if (c is '>' or ')' or ']')
            {
                --depth;
                if (depth == 0)
                {
                    if (index != text.Length - 1)
                    {
                        return null;
                    }

                    arguments.Add(text[start..index].Trim());
                    return arguments;
                }
            }
            else if (c == ',' && depth == 1)
            {
                arguments.Add(text[start..index].Trim());
                start = index + 1;
            }
        }

        return null;
    }

    private static string Normalize(string spelling)
    {
        string text = spelling.Trim();
        return text.StartsWith("::", StringComparison.Ordinal) ? text[2..] : text;
    }
}

// enum 규칙을 한 곳에 둔다. 파서·descriptor·생성기가 같이 쓰며 런타임 TypeRegistry::RegisterEnum과 같은 규칙이다.
internal static class EnumRules
{
    public const int MaxEnumerators = 4096;

    // underlying(ValueKind 이름 — UE와 같은 정수 8종)의 값 범위다. 지원하지 않는 underlying이면 null이다. 저장 값이 int64이므로
    // UInt64의 최댓값은 long.MaxValue다(런타임 EnumUnderlyingRange와 같은 테이블).
    public static (long Minimum, long Maximum)? Range(string underlying) => underlying switch
    {
        "UInt8" => (0L, byte.MaxValue),
        "UInt16" => (0L, ushort.MaxValue),
        "UInt32" => (0L, uint.MaxValue),
        "UInt64" => (0L, long.MaxValue),
        "Int8" => (sbyte.MinValue, sbyte.MaxValue),
        "Int16" => (short.MinValue, short.MaxValue),
        "Int32" => (int.MinValue, int.MaxValue),
        "Int64" => (long.MinValue, long.MaxValue),
        _ => null
    };

    // underlying의 rocks 정수 타입 이름이다(생성 static_assert용). underlying은 Range가 받는 8종이어야 한다.
    public static string NativeType(string underlying) => underlying switch
    {
        "UInt8" => "uint8",
        "UInt16" => "uint16",
        "UInt32" => "uint32",
        "UInt64" => "uint64",
        "Int8" => "int8",
        "Int16" => "int16",
        "Int32" => "int32",
        "Int64" => "int64",
        _ => throw new ArgumentException($"unsupported enum underlying {underlying}", nameof(underlying))
    };

    // 접두 유무를 합친 두 도구 이름 집합 {a, prefix+a}와 {b, prefix+b}가 ASCII 대소문자 무시로 겹치는지다.
    public static bool ToolNamesCollide(string left, string right, string prefix) =>
        string.Equals(left, right, StringComparison.OrdinalIgnoreCase) ||
        (prefix.Length != 0 && (string.Equals(prefix + left, right, StringComparison.OrdinalIgnoreCase) ||
                                string.Equals(left, prefix + right, StringComparison.OrdinalIgnoreCase)));
}

// enum 열거자 하나다. ToolName은 Name 지정자(C++ 이름과 같거나 없으면 "")다.
internal sealed record EnumeratorModel(string Name, string ToolName, string DisplayName, long Value, bool Hidden)
{
    // 열거자 도움말이다(편집 메타데이터 — 생성 EnumEditorMeta::enumeratorHelp, descriptor에는 싣지 않는다: enum 스키마는 선언 모듈만 낸다).
    public string Help { get; init; } = "";

    public string EffectiveToolName => ToolName.Length != 0 ? ToolName : Name;
}

// ROCKS_NATIVE 멤버다. Spelling은 Clang 정규 철자(정규 형식 탐침)이고, 직접 타입이 리플렉션 struct면 Struct가 그
// 정규 이름이다(SchemaValidator가 채운다 — 생성 코드가 그 struct의 생성 형질로 RMC2205·2206을 한 번 더 확인한다).
internal sealed class NativeMemberModel
{
    public required string Name { get; init; }

    // 정수·bool bitfield 멤버다(리플렉션 B9m — 생성 struct 값 복사가 참조 대신 대입을 쓴다).
    public bool Bitfield { get; init; }

    public required string Spelling { get; set; }

    public required SourceSite Site { get; init; }

    // ROCKS_NATIVE(WorldOnly) 지정이다(Docs/Design/ReflectionHeaderParser.ko.md 6.3절). 새 앞단은 이 지정으로 WorldOnly 소유자 형질을 정하고, clang 앞단은
    // 탐침이 찾은 형질과 다르면 RMC2206이다.
    public bool DeclaredWorldOnly { get; init; }

    // C 배열 멤버의 모든 차원을 벗긴 원소 정규 철자다(정규 형식 탐침 — 리플렉션 B9g). 배열이 아니면 null이다.
    public string? ElementSpelling { get; set; }

    public string? Struct { get; set; }
}

// 리플렉션 struct 규칙을 한 곳에 둔다(Docs/Design/ReflectionFoundations.ko.md 4.6절). 런타임 MaxStructDepth와
// 같은 값이다.
internal static class StructRules
{
    public const int MaxDepth = 16;

    // 묶음 배열 원소의 구성 노드 수 상한이다(Serialization/PackedRecordLayout.h MaxPackedRecordNodes와 같은 값).
    public const int MaxPackedNodes = 4096;

    // Binds(Core 값 타입 결합)를 둘 수 있는 유일한 모듈이다(Docs/Design/ReflectionFoundations.ko.md 4.5·4.6절 — 무관한
    // 두 모듈이 같은 타입을 묶으면 ODR 위반·런타임 AlreadyExists가 된다).
    public const string BindingModule = "CoreTypeBindings";

    // CoreTypeBindings가 묶는 Core 값 타입(템플릿은 이름)이다. 그 모듈의 descriptor를 import하지 않은 모듈이 이런 필드를
    // 쓰면 진단에 의존을 더하라는 안내를 붙인다. descriptor가 없을 때는 무엇이 묶였는지 알 수 없어 이 목록을 두며,
    // 안내 문구에만 쓰이므로(해석에는 쓰지 않는다) CoreValueTypes.h와 어긋나도 안내가 약해질 뿐이다. descriptor를
    // import한 경우는 그 binds가 기준이다(SchemaValidator의 안내가 묶이지 않은 인스턴스를 알려 준다).
    private static readonly string[] CoreValueTypes =
    [
        "rocks::Vector2<", "rocks::Vector3<", "rocks::Vector4<", "rocks::Quaternion<", "rocks::Rotator<",
        "rocks::Color", "rocks::LinearColor", "rocks::IntVec2", "rocks::IntVec3", "rocks::Transform"
    ];

    public static bool IsCoreValueType(string spelling)
    {
        string text = spelling.StartsWith("::", StringComparison.Ordinal) ? spelling[2..] : spelling;
        return CoreValueTypes.Any(name => name.EndsWith('<') ? text.StartsWith(name, StringComparison.Ordinal) : text == name);
    }

    // Binds 철자(지정자 원문·descriptor binds)의 문법이다: 한정 이름과 템플릿 인자(이름·정수)만, 꺾쇠 짝이 맞고 512자
    // 이하. 합성 번역 단위에 그대로 넣으므로 문장·주석·전처리 문자를 받지 않는다.
    public static bool IsBindsSpelling(string text)
    {
        if (text.Length == 0 || text.Length > 512 || text.Any(c => !(char.IsAsciiLetterOrDigit(c) || c is '_' or ':' or '<' or '>' or ',' or ' ')))
        {
            return false;
        }

        int depth = 0;
        foreach (char c in text)
        {
            depth += c == '<' ? 1 : c == '>' ? -1 : 0;
            // 공백은 템플릿 인자 안(unsigned int 등)에만 둔다.
            if (depth < 0 || (depth == 0 && c is ' ' or ','))
            {
                return false;
            }
        }

        string head = text.StartsWith("::", StringComparison.Ordinal) ? text[2..] : text;
        return depth == 0 && head.Length != 0 && (char.IsAsciiLetter(head[0]) || head[0] == '_') && !text.Contains(":::", StringComparison.Ordinal) &&
            !text.EndsWith(':') && text.Replace("::", "", StringComparison.Ordinal).IndexOf(':') < 0;
    }
}

// 리플렉션 이벤트 필드의 철자 규칙이다(Docs/Design/EventReflection.ko.md ED14·ED18).
internal static class EventRules
{
    public const string Prefix = "rocks::Event<";

    public const string Hint =
        "Declare events as ROCKS_PROPERTY(Params = \"a,b\") rocks::Event<A, B> name; in a reflected class (not in structs, containers, " +
        "Optional, static arrays, function parameters or event arguments).";

    // 정규 철자 `rocks::Event<A, B>`의 인자 철자 목록이다(최상위 쉼표로 나눈다, 인자 없으면 빈 목록). 이벤트가 아니면 null이다.
    public static List<string>? Arguments(string spelling)
    {
        string text = spelling.Trim();
        text = text.StartsWith("::", StringComparison.Ordinal) ? text[2..] : text;
        if (!text.StartsWith(Prefix, StringComparison.Ordinal) || !text.EndsWith('>'))
        {
            return null;
        }

        string inner = text[Prefix.Length..^1].Trim();
        List<string> arguments = [];
        if (inner.Length == 0)
        {
            return arguments;
        }

        int depth = 0;
        int start = 0;
        for (int index = 0; index < inner.Length; ++index)
        {
            char c = inner[index];
            if (c is '<' or '(' or '[')
            {
                ++depth;
            }
            else if (c is '>' or ')' or ']')
            {
                --depth;
            }
            else if (c == ',' && depth == 0)
            {
                arguments.Add(inner[start..index].Trim());
                start = index + 1;
            }
        }

        arguments.Add(inner[start..].Trim());
        return arguments;
    }

    // 정규 철자 어딘가에 rocks::Event<…>가 있는지다(컨테이너·Optional·정적 배열 안 이벤트, NATIVE 이벤트 멤버 거부 — 정규 철자는 늘
    // 한정되어 있어 다른 이름 공간의 Event 템플릿을 잡지 않는다). 이벤트를 가리키는 포인터·참조 NATIVE 멤버(비소유 관찰)도 거부한다 —
    // 이벤트 상태의 주소는 발행자 밖에 두지 않는다.
    public static bool Mentions(string spelling) => CanonicalMention.IsMatch(spelling);

    // 지정자 없는 멤버의 쓴 철자(정규화 전 — 한정하지 않은 Event<…>도)에 이벤트가 있는지다(RMC2801 안내).
    public static bool MentionsWritten(string spelling) => WrittenMention.IsMatch(spelling);

    private static readonly System.Text.RegularExpressions.Regex CanonicalMention =
        new(@"(?<![A-Za-z0-9_:])(?:::)?rocks::Event\s*<", System.Text.RegularExpressions.RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);

    private static readonly System.Text.RegularExpressions.Regex WrittenMention =
        new(@"(?<![A-Za-z0-9_])Event\s*<", System.Text.RegularExpressions.RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);

    // 인자 이름 규칙이다: lowerCamel ASCII([a-z][A-Za-z0-9]*).
    public static bool IsParameterName(string name) =>
        name.Length != 0 && char.IsAsciiLetterLower(name[0]) && name.All(char.IsAsciiLetterOrDigit);
}

// 리플렉션 함수 칸 철자 규칙이다(Docs/Design/FunctionReflection.ko.md FD4·FD5).
internal static class FunctionRules
{
    // 문자열 view 매개변수(호출 frame은 rocks::String으로 잡는다)와 대상 없는 객체 handle의 정규 철자다.
    public const string StringViewSpelling = "rocks::StringView";

    public const string StringSpelling = "rocks::String";

    public const string ObjectHandleSpelling = "rocks::ObjectHandle";

    // 함수 하나의 매개변수 수와 클래스 하나의 자기 함수 수 상한이다(런타임 MaxFunctionParameters·MaxTypeFunctions — TypeSchema.h와 같다).
    public const int MaxParameters = 16;

    public const int MaxFunctions = 4096;

    // 클래스 하나가 선언하는 세부 패널 버튼 수 상한이다(런타임 MaxTypeEditorButtons — EditorMetadata.h와 같다).
    public const int MaxEditorButtons = 256;

    private const string ResultPrefix = "rocks::Result<";

    // `rocks::Result<T>`의 T(void 포함)다. Result가 아니면 null이다.
    public static string? ResultInner(string spelling) =>
        spelling.StartsWith(ResultPrefix, StringComparison.Ordinal) && spelling.EndsWith('>') ? spelling[ResultPrefix.Length..^1].Trim() : null;
}

// 치트 함수 규칙이다(ROCKS_FUNCTION(Cheat) — Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.2절). 콘솔 이름 변환은 World CheatSystem의
// CheatConsoleName과 같은 규칙이다(양쪽 시험이 같은 테이블을 쓴다).
internal static class CheatRules
{
    // 치트 함수를 선언할 수 있는 클래스의 기반이다(World 모듈 CheatSet).
    public const string CheatSetSpelling = "rocks::CheatSet";

    // 도움말 상한이다(편집 Help와 같은 한도 — 런타임 MaxHelpBytes·cvar::MaxVarHelpBytes와 같다).
    public const int MaxHelpBytes = EditorSpecifiers.MaxHelpBytes;

    // 콘솔 이름 전체의 byte 상한이다(런타임 cvar::MaxVarNameBytes와 같다).
    public const int MaxConsoleNameBytes = 128;

    // 콘솔 인자로 읽는 매개변수 값 종류다(단일 값과 struct — 컨테이너·Optional·객체 참조는 콘솔 표기가 없다).
    public static readonly HashSet<string> ArgumentKinds = new(StringComparer.Ordinal)
    {
        "Bool", "Int8", "Int16", "Int32", "Int64", "UInt8", "UInt16", "UInt32", "UInt64", "Float32", "Float64", "Utf8String", "Name", "Text", "Guid",
        "AssetId", "Enum", "ClassReference", "Struct"
    };

    // 도구 이름의 콘솔 이름 `cheat.<소문자 밑줄 형태>`다. 대문자 앞에 `_`를 넣되 앞 글자가 소문자·숫자이거나, 앞 글자가 대문자이고 뒤 글자가
    // 소문자일 때만 넣는다(`GiveItem` → `cheat.give_item`, `SpawnAI` → `cheat.spawn_ai`, `AIDebug` → `cheat.ai_debug`).
    public static string ConsoleName(string toolName)
    {
        System.Text.StringBuilder name = new("cheat.");
        for (int index = 0; index < toolName.Length; ++index)
        {
            char letter = toolName[index];
            if (char.IsAsciiLetterUpper(letter) && index != 0)
            {
                char previous = toolName[index - 1];
                bool nextLower = index + 1 < toolName.Length && char.IsAsciiLetterLower(toolName[index + 1]);
                if (char.IsAsciiLetterLower(previous) || char.IsAsciiDigit(previous) || (char.IsAsciiLetterUpper(previous) && nextLower))
                {
                    name.Append('_');
                }
            }

            name.Append(char.ToLowerInvariant(letter));
        }

        return name.ToString();
    }

    // 치트 도움말 문자열 규칙이다: 비어 있지 않고, 편집 Help와 같은 표시 문자열(제어 문자는 줄바꿈만, MaxHelpBytes 이하)이다. 런타임
    // 동적 명령 등록(NUL 없는 UTF-8)보다 좁으므로 컴파일을 지난 help는 CheatSystem의 AddCommandHandler에서 거부되지 않는다.
    public static bool IsHelpText(string help) => help.Length != 0 && EditorSpecifiers.IsDisplayText(help, MaxHelpBytes, allowNewline: true);

    // 콘솔 이름 문법(런타임 config::IsConsoleSettingName — 점으로 나눈 마디가 `[a-z][a-z0-9_]*`)에 맞는가다.
    public static bool IsConsoleName(string name) =>
        name.Length <= MaxConsoleNameBytes && name.Split('.').All(part => part.Length != 0 && char.IsAsciiLetterLower(part[0]) &&
            part.All(letter => char.IsAsciiLetterLower(letter) || char.IsAsciiDigit(letter) || letter == '_'));
}

// 리플렉션 함수 하나다(ROCKS_FUNCTION — Docs/Design/FunctionReflection.ko.md). 매개변수·반환은 합성 FieldModel이다(이름·소유자·철자 —
// 정규 형식 탐침과 값 종류 판정을 필드와 같은 경로로 지난다, FD9). Result는 반환 값 칸(void·Result<void>면 null)이고 ReturnsResult는
// 반환이 Result<…>인지다. import 함수(descriptor)는 이름·ID·flag만 채운다(다른 모듈의 상속 이름 검사용).
internal sealed class FunctionModel
{
    public required string Id { get; init; }

    public required SourceSite Site { get; init; }

    public required string Name { get; init; }

    public required string Owner { get; init; }

    public required FunctionSpec Spec { get; init; }

    public bool IsStatic { get; init; }

    public bool IsConst { get; init; }

    public List<FieldModel> Parameters { get; } = [];

    public FieldModel? Result { get; set; }

    public bool ReturnsResult { get; set; }

    // 값으로 받는 매개변수의 위치다(SchemaValidator가 채운다). Invoke는 같은 frame으로 여러 번 부를 수 있어 인자를 옮기지 않고 복사로
    // 넘기므로, 생성 코드가 복사 생성 가능을 static_assert로 확인한다(String·컨테이너·SoftObjectRef는 const&로 받는다 — RMC2704).
    public HashSet<int> ByValueParameters { get; } = [];

    // const 참조로 받는 매개변수의 위치다(SchemaValidator가 채운다). 생성 코드가 같은 모양의 함수를 정의할 때 쓴다(보내는 함수).
    public HashSet<int> ReferenceParameters { get; } = [];

    public bool Imported { get; init; }

    // C++ 가상성이다(Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md 33.6절 a-D1). IsVirtual은 `virtual` 키워드나 `override`를 썼는가, IsPureVirtual은
    // `= 0`, IsFinal은 `final`이다. import 함수는 descriptor flag(ScriptOverridable·ScriptAbstract)에서 채운다.
    public bool IsVirtual { get; init; }

    public bool IsPureVirtual { get; init; }

    public bool IsFinal { get; init; }

    // IR-D14 재정의(구현 interface 함수와 이름이 같은 클래스 함수)의 interface 함수 ID와 interface 정규 이름이다(아니면 ""). ScriptOverridable
    // 함수만 채운다(SchemaValidator — import는 descriptor). 재정의 dispatch 키는 interface 함수 ID다(a-D1).
    public string InterfaceFunction { get; set; } = "";

    public string InterfaceType { get; set; } = "";

    // 재정의 dispatch 키다(IR-D14면 interface 함수 ID, 아니면 자기 ID).
    public string DispatchId => InterfaceFunction.Length != 0 ? InterfaceFunction : Id;

    // 세부 패널 버튼의 이름이다. Sparks 클래스가 재정의하며 버튼 표시를 다시 달면 같은 이름으로 접히도록, 재정의 가능 함수는 Sparks 이름을
    // 쓴다(ScriptRuntime 55장 13b-D4).
    public string ButtonName => Spec.ScriptOverridable ? SparksBinding.ScriptFunctionName(this) : EffectiveToolName;

    // 순수 가상 재정의 가능 함수(FunctionFlags::ScriptAbstract)다.
    public bool ScriptAbstract => Spec.ScriptOverridable && IsPureVirtual;

    // 실효 도구 이름이다(Name="…", 없으면 C++ 이름 — FD2).
    public string EffectiveToolName => Spec.ToolName.Length != 0 ? Spec.ToolName : Name;

    // 실행 schema의 FunctionFlags 비트다(Static 1, Const 2, Pure 4, EditorOnly 8, ReturnsResult 16, Notify 32 — ChangeNotification CN-D1,
    // Sparks 노출 ScriptCallable 64·ScriptGetter 128·ScriptSetter 256 — ScriptRuntime 10장 g-D1, ScriptOverridable 512·ScriptAbstract 1024 —
    // ScriptRuntime 40장 a-D2, Cheat 2048·Authority 4096 — CVarSystem 24.2절, ScriptIo 8192 — SparksRelease 7.3절).
    public uint Flags => (IsStatic ? 1u : 0u) | (IsConst ? 2u : 0u) | (Spec.Pure ? 4u : 0u) | (Spec.EditorOnly ? 8u : 0u) |
        (ReturnsResult ? 16u : 0u) | (Spec.Notify ? 32u : 0u) | (Spec.ScriptCallable ? 64u : 0u) |
        (Spec.ScriptGetter.Length != 0 ? 128u : 0u) | (Spec.ScriptSetter.Length != 0 ? 256u : 0u) |
        (Spec.ScriptOverridable ? 512u : 0u) | (ScriptAbstract ? 1024u : 0u) | (Spec.Cheat ? 2048u : 0u) | (Spec.Authority ? 4096u : 0u) |
        (Spec.HasIoEffect ? 8192u : 0u);
}

// 리플렉션 클래스가 선언한 마커 없는 멤버 함수 하나다(이름·자리·`override`·`final` — ScriptRuntime 40장 a-D1 RMC2716·2717). 이 모듈 클래스만 채운다.
internal sealed record UnreflectedFunctionModel(string Name, SourceSite Site, bool Override, bool Final);

// 리플렉션 타입(ROCKS_CLASS 클래스, ROCKS_STRUCT struct, ROCKS_ENUM enum) 모델이다. enum은 IsEnum이고 Base는 "",
// 필드는 없으며 Underlying·FlagsEnum·ToolPrefix·Enumerators를 쓴다. struct는 IsStruct이고 Base는 ""이며
// 형질(ContainsStrongReference·RequiresWorldOnlyOwner)과 중첩 깊이(Depth)를 갖는다. 셋 모두 같은 이름·ID 공간과
// descriptor·inventory 경로를 쓴다.
internal sealed class ClassModel
{
    public required string Name { get; init; }

    public required string Id { get; init; }

    public required SourceSite Site { get; init; }

    public required uint Version { get; init; }

    public required string Base { get; set; }

    public required bool Abstract { get; init; }

    // 클래스 전체를 모듈 API 매크로로 export하는가(선언부 원문에 ROCKS_<M>_API — Docs/Design/BuildTargets 3.8절 BS8d3). 이 모듈
    // 클래스는 ClangAstParser가, import 클래스는 descriptor flags의 Exported가 채운다. 다른 모듈이 상속하는 기반은 true여야 한다(RMC2002).
    public bool Exported { get; init; }

    // TypeFlags::WorldOnly. 선언이 직접 쓰거나 base에서 상속된다(SchemaValidator가 base를 보고 채운다).
    public bool WorldOnly { get; set; }

    // TypeFlags::NoDefaultRoot. 선언이 직접 쓰거나 base에서 상속된다(SchemaValidator).
    public bool NoDefaultRoot { get; set; }

    // TypeFlags::Atomic(struct 전용 — ROCKS_STRUCT(Atomic), import struct는 descriptor flags의 Atomic). 값이 통째
    // 단위다(Docs/Design/ReflectionExtensions.ko.md 3.1절). 형질과 달리 선언 값이라 멤버에서 계산하거나 대조하지 않는다.
    public bool Atomic { get; set; }

    // TypeFlags::NetInput(struct 전용 — ROCKS_STRUCT(NetInput)). Atomic처럼 base에서 상속된다.
    public bool NetInput { get; set; }

    // struct의 C++ base 철자(Clang — 리플렉션 B9k)다. SchemaValidator가 리플렉션 struct 하나를 Base로, 나머지를 필드 없는 비리플렉션
    // base(EmptyBases — 생성 static_assert가 비었고 다형적이지 않은지 확인한다)로 나눈다. import struct는 비어 있다.
    public List<string> StructBaseSpellings { get; } = [];

    public List<string> EmptyBases { get; } = [];

    // 설정 struct(ROCKS_STRUCT(Settings(Branch="…", Section="…")) — Docs/Design/ConfigSystem.ko.md 7절)의 branch·섹션 이름이다(설정 struct가
    // 아니면 둘 다 ""). 이 모듈 struct만 채운다(descriptor에 싣지 않는다 — import struct의 생성 SettingsSchema는 그 모듈의 생성 헤더에 있다).
    public string SettingsBranch { get; init; } = "";

    public string SettingsSection { get; init; } = "";

    public bool IsSettings => SettingsSection.Length != 0;

    // TypeFlags::Transient·Deprecated(클래스 — 리플렉션 B9h2). 선언이 직접 쓰거나 base에서 상속된다(SchemaValidator가 채운다).
    public bool Transient { get; set; }

    public bool Deprecated { get; set; }

    // TypeFlags::EditorOnly(클래스 — Docs/Design/AssetSystem 10.2절 A4e2a). 선언이 직접 쓰거나 base에서 상속된다.
    public bool EditorOnly { get; set; }

    // Within="…" 지정자의 원문 철자다(이 모듈 클래스, 없으면 ""). CompilerDriver가 Clang으로 정규 이름(WithinResolved)을 얻는다.
    public string WithinSpelling { get; init; } = "";

    // Clang이 푼 Within 철자의 정규 이름이다(지정하지 않았으면 null).
    public string? WithinResolved { get; set; }

    // 실효 Within 클래스의 정규 이름·ID다(지정했거나 base에서 상속 — 없으면 null). 생성 스키마의 withinType과 descriptor의 within이다.
    public string? Within { get; set; }

    public string? WithinId { get; set; }

    // 소유 구조 클래스 지정자의 원문(이 모듈 클래스가 직접 쓴 필드 도구 이름 — 없으면 "", Docs/Design/Prefab 10.2절)이다.
    public string SubobjectListSpelling { get; init; } = "";

    public string SubobjectRootSpelling { get; init; } = "";

    public string SubobjectAttachSpelling { get; init; } = "";

    // 상속 subobject 형 교체 지정자(SubobjectClass — Docs/Design/Prefab 16.40절)의 원문이다(이 모듈 클래스가 직접 쓴 것, 필드 도구 이름 순서).
    public IReadOnlyList<SubobjectClassSpec> SubobjectClassSpellings { get; init; } = [];

    // 앞단이 푼 교체 형 철자의 정규 이름이다(SubobjectClassSpellings와 같은 순서 — clang 앞단은 CompilerDriver, header 앞단은 정규화).
    public List<string> SubobjectClassResolved { get; set; } = [];

    // SchemaValidator가 리플렉션 클래스로 확정한 교체 형 이름이다(같은 순서). 모듈 안 등록 순서와 펼친 테이블이 쓴다.
    public List<string> SubobjectClassTypes { get; set; } = [];

    // 실효 소유 구조 지정자(상속 포함)의 필드 ID다(없으면 null). 생성 스키마의 subobjectListField·RootField·AttachField와 descriptor다.
    public string? SubobjectListId { get; set; }

    public string? SubobjectRootId { get; set; }

    public string? SubobjectAttachId { get; set; }

    // 펼친 선언 subobject 테이블(base 테이블 뒤에 자기 항목 — Docs/Design/Prefab 10.2절)이다. SchemaValidator가 채우고 import 클래스는
    // descriptor에서 온다.
    public List<SubobjectModel> Subobjects { get; set; } = [];

    // 클래스 본문에 ROCKS_GENERATED_BODY가 있는지다(상속 subobject의 protected 소유 필드를 생성 접근자가 이 클래스의 friend로 읽는다 —
    // Docs/Design/Prefab 10.2절, RMC3002).
    public bool HasGeneratedBody { get; set; }

    // static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext&) noexcept를 선언했는지다(Prefab 10.2절 — 자기 선언만).
    public bool HasInitSubobjectDefaults { get; set; }

    public SourceSite? InitSubobjectDefaultsSite { get; set; }

    // TypeFlags 비트: Abstract 1, WorldOnly 2, Transient 4, Deprecated 8, EditorOnly 32(클래스·interface), Atomic 16(struct),
    // NativeOnly 64(interface), NoDefaultRoot 512(클래스), NetInput 1024(struct). 생성 스키마의 flags다.
    public uint Flags => (Abstract ? 1u : 0u) | (WorldOnly ? 2u : 0u) | (Transient ? 4u : 0u) | (Deprecated ? 8u : 0u) | (Atomic ? 16u : 0u) |
        (EditorOnly ? 32u : 0u) | (NativeOnly ? 64u : 0u) | (NoDefaultRoot ? 512u : 0u) |
        (NetInput ? 1024u : 0u);

    // ROCKS_INTERFACE 타입이다(Docs/Design/InterfaceReflection.ko.md IR-D1). 필드·함수가 없고(IF1a — 함수는 IF1c) Base는 base interface의
    // 정규 이름이거나 ""다. 객체를 만들지 않으며 TypeRegistry::RegisterInterface로 등록한다.
    public bool IsInterface { get; init; }

    // interface만: Sparks 클래스가 구현할 수 없다(ROCKS_INTERFACE(NativeOnly) — IR-D2). base interface에서 상속된다(SchemaValidator).
    public bool NativeOnly { get; set; }

    // Object 파생 클래스(ROCKS_CLASS)다 — enum·struct·interface가 아니다.
    public bool IsClass => !IsEnum && !IsStruct && !IsInterface;

    // 클래스만: 데이터 base 뒤 base 목록의 원문 철자다(구현 interface — Docs/Design/InterfaceReflection.ko.md IR-D4, 선언 순서). 이 모듈
    // 클래스만 채우고 SchemaValidator가 Interfaces로 푼다.
    public List<string> InterfaceBaseSpellings { get; } = [];

    // 클래스만: interface 구현 테이블의 interface 정규 이름이다(펼친 테이블 — base 클래스 테이블 뒤에 자기 base 목록의 interface마다 조상 interface를
    // 뿌리부터, IR-D4). 이 모듈 클래스는 SchemaValidator가, import 클래스는 descriptor `interfaces`가 정한다.
    public List<string> Interfaces { get; set; } = [];

    // 클래스만: ROCKS_CLASS(Abstract) 지정자를 썼다(clang의 isAbstract 추론과 따로 — 누락 구현 static_assert RMC3310의 예외, IR-D10).
    public bool DeclaredAbstract { get; init; }

    // 클래스만: C++ `final` 클래스다(Sparks 대리 클래스가 상속할 수 없다 — ScriptRuntime 40장 RMC2711). 이 모듈 클래스만 채운다.
    public bool Final { get; init; }

    // 클래스만: 마커 없는 멤버 함수 목록이다(재정의 가능 함수의 가림·final 재구현 검사 — RMC2716·2717). 이 모듈 클래스만 채운다.
    public List<UnreflectedFunctionModel> UnreflectedFunctions { get; } = [];

    // Name="…" 지정자의 타입 도구 이름이다(클래스·struct — 한정하지 않은 C++ 이름과 같거나 없으면 ""). import 타입은 descriptor의
    // toolName에서 온다(기본 이름과 같으면 "").
    public string ToolName { get; init; } = "";

    // 실효 타입 도구 이름이다(Docs/Design/ReflectionExtensions.ko.md 5.2절 — 지정하지 않았으면 한정하지 않은 C++ 이름). 생성 스키마의
    // TypeSchema::toolName과 descriptor의 toolName이다. 형식(TypeToolName.IsValid)과 모듈·import 범위의 대소문자 무시 유일성은
    // SchemaValidator가 본다(RMC2203).
    public string EffectiveToolName => ToolName.Length != 0 ? ToolName : TypeToolName.Default(Name);

    // 타입 편집 메타데이터다(Docs/Design/EditorMetadata 2.9절): Editor는 이 모듈 선언이 쓴 값, EffectiveEditor는 부모와 병합한 값이다
    // (SchemaValidator가 채우고 생성 블록·descriptor가 쓴다 — import 클래스는 descriptor에서 온 병합 값).
    public TypeEditorSpec Editor { get; init; } = TypeEditorSpec.None;

    public TypeEditorSpec EffectiveEditor { get; set; } = TypeEditorSpec.None;

    // ROCKS_NATIVE 멤버다(스키마에 넣지 않고 생성 코드의 static_assert만 받는다).
    public List<NativeMemberModel> NativeMembers { get; } = [];

    // RocksRequiresWorldOnlyOwner 형질을 담는 NATIVE 멤버다. 클래스는 상속까지 본 WorldOnly가 아니면 RMC2206이고,
    // struct는 오류가 아니라 RequiresWorldOnlyOwner 형질이 된다.
    public List<(string Symbol, string Path, SourceSite Site)> WorldOnlyNatives { get; } = [];

    public bool IsStruct { get; init; }

    // struct 형질: 강한 참조(ObjectReference 필드 — Transient 포함 — 또는 그런 struct 멤버)를 담는다. 이 모듈
    // struct는 SchemaValidator가 계산하고 import struct는 descriptor flags에서 온다(LinkImported가 필드와 대조한다).
    public bool ContainsStrongReference { get; set; }

    // struct 형질: WorldOnly 소유자를 요구하는 NATIVE 멤버나 그런 struct 멤버(원소 struct 포함)를 담는다. import
    // struct는 descriptor flags에서 온다(NATIVE 멤버는 descriptor에 없으므로 멤버 struct의 형질을 포함하는지만
    // 대조한다).
    public bool RequiresWorldOnlyOwner { get; set; }

    // struct 형질: Registry 컨테이너(ObjectRefArray·StructRefArray) 멤버나 그런 struct 멤버를 (중첩까지) 담는다.
    // StructRefArray의 원소 struct는 이 형질이 거짓이어야 하고(RMC2304), encode 고정이 이 형질에 기댄다. 생성
    // static_assert가 C++ 멤버 타입과 대조한다. import struct는 descriptor flags에서 온다(LinkImported가 대조한다).
    public bool ContainsReferenceArray { get; set; }

    // struct 중첩 깊이다: 1 + 멤버 struct·원소 struct 깊이의 최댓값(없으면 1). StructRules.MaxDepth 이하(RMC2303).
    // NATIVE 멤버는 저장 Record에 들어가지 않으므로 세지 않는다.
    public int Depth { get; set; }

    // 이 모듈 struct의 생성·등록 순위다: 1 + (PROPERTY struct 멤버·struct 원소 배열 멤버와 NATIVE 리플렉션 struct
    // 멤버 중 이 모듈 struct의 순위) 최댓값. 생성 특수화가 쓰는 모든 struct의 GeneratedType이 먼저 나오도록(StructRefArray
    // 원소의 GeneratedType<S>::Trace가 인스턴스화 시점보다 먼저 보이도록) 이 순위·이름 순으로 정렬한다.
    public int Rank { get; set; }

    // struct·클래스가 Migrate라는 이름의 멤버(메서드·함수 템플릿, 접근 무관)를 직접 선언했다. 생성 Ops가 `&T::Migrate`를
    // RuntimeStructOps::migrate·RuntimeTypeOps::migrate에 대입한다(시그니처·noexcept가 다르면 컴파일 오류 — 조용히 빠지지 않는다).
    public bool HasMigrate { get; set; }

    // 첫 Migrate 선언 위치다(진단용).
    public SourceSite? MigrateSite { get; set; }

    // struct가 검증 hook `static Result<void> Validate(const S&) noexcept`를 선언했다(Docs/Design/CurveData/README.ko.md 9.1절). 생성 Ops가
    // RuntimeStructOps::validate·validateTree에 잇는다. 모양 규칙(정적·시그니처·단일 선언·접근)은 ClangAstParser가, 참조 struct·Binds
    // 미러 금지는 SchemaValidator가 RMC2309로 본다.
    public bool HasValidate { get; set; }

    // 첫 Validate 선언 위치다(진단용).
    public SourceSite? ValidateSite { get; set; }

    // Binds="…" 지정자의 원문 철자다(이 모듈 struct만, 없으면 ""). Clang 두 번째 실행이 정규 철자로 푼다.
    public string BindsSpelling { get; init; } = "";

    public SourceSite? BindsSite { get; init; }

    // Binds 미러 선언이 결합하는 실제 C++ 타입의 Clang 정규 철자다(예: rocks::Vector3<float>, 없으면 "").
    // descriptor의 binds 키다(Docs/Design/ReflectionFoundations.ko.md 4.5절).
    public string Binds { get; set; } = "";

    // 생성 코드가 쓰는 C++ 타입 이름이다: Binds 미러면 실제 타입의 정규 철자, 아니면 정규 이름. 스키마 이름(Name)은
    // 미러 이름 그대로다.
    public string NativeName => Binds.Length != 0 ? Binds : Name;

    // 선언이 있는 입력 헤더의 include 철자다(import 타입은 descriptor의 header).
    public string Header { get; set; } = "";

    public bool Private { get; set; }

    // 다른 모듈 descriptor에서 온 타입이다. 생성·inventory 대상이 아니다.
    public bool Imported { get; init; }

    public string Module { get; init; } = "";

    public List<FieldModel> OwnFields { get; } = [];

    public List<FieldModel> Fields { get; set; } = [];

    public bool IsEnum { get; init; }

    // enum underlying의 ValueKind 이름(UInt8·UInt16·UInt32·UInt64·Int8·Int16·Int32·Int64)이다.
    public string Underlying { get; init; } = "";

    // EnumFlags::Flags(비트 플래그 enum)다.
    public bool FlagsEnum { get; init; }

    public string ToolPrefix { get; init; } = "";

    public List<EnumeratorModel> Enumerators { get; init; } = [];

    // 이 타입이 선언한 리플렉션 함수다(클래스만 — FunctionReflection FD1, 선언 순서). import 타입은 descriptor의 함수(이름·ID·flag)다.
    public List<FunctionModel> Functions { get; } = [];

    // 이 모듈 클래스가 선언한 ROCKS_SETTER·ROCKS_GETTER다(Docs/Design/ChangeNotification.ko.md CN-D13, 선언 순서). import 타입은 비어 있다.
    public List<AccessorModel> Accessors { get; } = [];

    // 이 모듈 클래스가 선언한 ROCKS_RPC_SENDER다(Docs/Design/GameNetworking 8.10절, 선언 순서). import 타입은 비어 있다.
    public List<RpcSenderModel> RpcSenders { get; } = [];

    // Sparks 노출 지정자다(Docs/Design/SparksBinding.ko.md B1): 이 모듈 타입이 선언에 직접 쓴 값이다(enum은 Type만, import 타입은 None).
    public ScriptTypeSpec Script { get; init; } = ScriptTypeSpec.None;

    // 실효 Sparks 노출이다(상속·끊기를 합친 값 — 이 모듈 타입은 SparksBinding.Resolve가, import 타입은 descriptor flags가 채운다).
    public bool ScriptType { get; set; }

    // Sparks 확장 가능의 상속 값이다(클래스만 — UE Blueprintable처럼 노출과 따로 내려가 NotScriptType 타입에도 남는다). schema의
    // scriptExtensible은 노출된 타입에서 이 값이다(Docs/Design/SparksBinding.ko.md B1).
    public bool ScriptExtensible { get; set; }
}

// ROCKS_SETTER·ROCKS_GETTER 하나다(CN-D13): Name은 C++ 함수 이름, Field는 대상 필드 C++ 이름, Setter는 setter인지(거짓이면 getter)다.
// setter는 생성 소스가 정의를 쓰고, getter는 매크로가 인라인 정의한다(메타 컴파일러는 대상만 검사한다).
internal sealed record AccessorModel(string Name, string Field, bool Setter, SourceSite Site);

// 펼친 선언 subobject 테이블의 항목 하나다(Docs/Design/Prefab 10.2절). Id는 소유 필드의 FieldId(= SubobjectGuid), Field는 소유 필드 C++
// 이름(생성 접근자), ToolName은 객체 이름이 되는 실효 도구 이름, Type은 만드는 클래스의 정규 이름, AttachParent는 펼친 테이블 index(-1 = 붙이지
// 않음), Owner는 필드를 선언한 클래스다.
internal sealed record SubobjectModel(string Id, string Field, string ToolName, string Type, string TypeId, int AttachParent, bool Root, string Owner);

// Classes는 이 모듈 타입(클래스·struct·enum)만, Imported는 import한 타입(정규 이름 → 모델)이다. Ordered는 이 모듈
// 타입의 생성·등록 순서다(enum, struct는 쓰는 struct 먼저 — Rank·이름 순, 클래스는 base 먼저).
internal sealed record SchemaModel(IReadOnlyDictionary<string, ClassModel> Classes, IReadOnlyList<ClassModel> Ordered,
    IReadOnlyDictionary<string, ClassModel> Imported)
{
    // name의 리플렉션 타입(이 모듈 또는 import)이다. 없으면 null이다.
    public ClassModel? TryFind(string name) =>
        Classes.TryGetValue(name, out ClassModel? own) ? own : Imported.GetValueOrDefault(name);

    public ClassModel Find(string name) =>
        Classes.TryGetValue(name, out ClassModel? own) ? own : Imported[name];
}
