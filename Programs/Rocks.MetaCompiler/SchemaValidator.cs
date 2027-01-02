namespace Rocks.MetaCompiler;

internal static partial class SchemaValidator
{
    // Clang이 desugar한 단일 값 철자 → 값 종류다. int8·int16은 signed char·short다(Docs/Design/ReflectionExtensions.ko.md 2절).
    // 평범한 char는 부호가 구현 정의라 넣지 않는다(UnsupportedFieldHint가 int8·uint8을 안내한다). rocks::Name은 리플렉션 B9c2의
    // Name 값 종류다(같은 문서 4절 — wire는 표시 문자열).
    private static readonly Dictionary<string, string> Scalars = new(StringComparer.Ordinal)
    {
        ["bool"] = "Bool",
        ["unsigned char"] = "UInt8",
        ["unsigned short"] = "UInt16",
        ["unsigned int"] = "UInt32",
        ["unsigned long long"] = "UInt64",
        ["signed char"] = "Int8",
        ["short"] = "Int16",
        ["int"] = "Int32",
        ["long long"] = "Int64",
        ["float"] = "Float32",
        ["double"] = "Float64",
        ["rocks::Guid"] = "Guid",
        ["rocks::String"] = "Utf8String",
        ["rocks::Name"] = "Name",
        ["rocks::AssetId"] = "AssetId",
        ["rocks::ContentHash"] = "Digest256",
        // InstancedStruct<>(리플렉션 B9j — Docs/Design/ReflectionExtensions.ko.md 11절)는 대상 없는 값 종류로 푼다(Clang은 기본 인자를
        // 생략한 `<>`로 내고, 명시한 void는 `<void>`로 낸다). InstancedStruct<Base>는 리플렉션 B9k가 연다.
        ["rocks::InstancedStruct<>"] = "InstancedStruct",
        ["rocks::InstancedStruct<void>"] = "InstancedStruct",
        // rocks::Text(리플렉션 B9l — Docs/Design/ReflectionExtensions.ko.md 13절)는 대상 없는 값 종류다.
        ["rocks::Text"] = "Text",
        // rocks::PropertyBag(리플렉션 B9n — Docs/Design/ReflectionExtensions.ko.md 28절)은 대상 없는 값 종류다.
        ["rocks::PropertyBag"] = "PropertyBag"
    };

    private static readonly string[] TargetKinds = ["Enum", "Struct", "ObjectReference", "WeakObjectReference", "SoftObjectReference", "ClassReference"];

    // 원본 선언의 철자 해석(ResolveValue·ResolveArray)이 만들 수 있는 단일 값 종류다: 스칼라 철자(Name 포함), 리플렉션 enum·struct,
    // 강한·weak·소프트 참조, 클래스 참조(ClassRef). ToolTests가 이 집합과 성질 테이블(ValueKindTable)의 Array 원소 열이 같은지 본다(새 종류는 철자 해석과 테이블에 함께 더한다).
    internal static IReadOnlyList<string> SourceValueKinds { get; } = [.. Scalars.Values.Distinct(StringComparer.Ordinal), .. TargetKinds];

    // "prefix<T>" 철자의 T를 돌려준다(아니면 null).
    private static string? TemplateTarget(string spelling, string prefix) =>
        spelling.StartsWith(prefix, StringComparison.Ordinal) && spelling.EndsWith('>') ? spelling[prefix.Length..^1].Trim() : null;

    // 강한 참조(ObjectRef<T>)·weak 참조(WeakObjectRef<T> — 리플렉션 B9d1, Docs/Design/ReflectionExtensions.ko.md 5.1절)·소프트 참조
    // (SoftObjectRef<T>)·클래스 참조(ClassRef<Base> — 리플렉션 B9d2, 같은 문서 5.2절) 철자면 대상 T와 값 종류를 돌려준다(아니면 null).
    private static (string Target, string Kind)? ReferenceSpelling(string spelling)
    {
        if (TemplateTarget(spelling, "rocks::ObjectRef<") is string strong)
        {
            return (strong, "ObjectReference");
        }

        if (TemplateTarget(spelling, "rocks::WeakObjectRef<") is string weak)
        {
            return (weak, "WeakObjectReference");
        }

        if (TemplateTarget(spelling, "rocks::SoftObjectRef<") is string soft)
        {
            return (soft, "SoftObjectReference");
        }

        if (TemplateTarget(spelling, "rocks::ClassRef<") is string classBase)
        {
            return (classBase, "ClassReference");
        }

        return null;
    }

    // base·참조 대상은 이 모듈 타입 → import 타입 순으로 정규 이름을 찾는다. 다른 모듈의 private 타입은
    // 쓸 수 없다(RMC2006). base·참조 대상은 클래스여야 하고, Enum·Struct 필드의 타입은 리플렉션 enum·struct여야
    // 한다. import 타입은 LinkImported로 이미 이어져 있다.
    public static SchemaModel Validate(Dictionary<string, ClassModel> classes, IReadOnlyDictionary<string, ClassModel> imported, bool engineModule = false)
    {
        string Resolve(string spelling, string owner, SourceSite site)
        {
            string resolved = ResolveType(spelling, owner, site);
            // interface는 데이터 base·참조 대상이 될 수 없다(Docs/Design/InterfaceReflection.ko.md IR-D1·IR-D10 — 구현 base 목록은 IF1b).
            if (resolved != "rocks::Object" && Find(resolved).IsInterface)
            {
                throw new MetadataException($"{owner}: base/reference type '{resolved}' is a reflected interface, not a class", "RMC3305",
                    "An interface cannot be the reflected data base or a reference target; derive from a reflected class and list interfaces after it: class C : public Base, public IFoo.").At(site);
            }

            if (resolved != "rocks::Object" && (Find(resolved).IsEnum || Find(resolved).IsStruct))
            {
                string what = Find(resolved).IsEnum ? "enum" : "struct";
                throw new MetadataException($"{owner}: base/reference type '{resolved}' is a reflected {what}, not a class", "RMC2003",
                    "Use a reflected class as the base or reference target; enums and structs are values (hold a struct as a field instead).").At(site);
            }

            return resolved;
        }

        // Binds 실제 타입의 정규 철자 → 미러다(이 모듈과 import). 한 실제 타입은 미러 하나만 묶고(RMC2004), 리플렉션
        // 타입·미러를 묶을 수 없다(RMC2004).
        Dictionary<string, ClassModel> mirrors = new(StringComparer.Ordinal);
        foreach (ClassModel mirror in imported.Values.Where(model => model.Binds.Length != 0))
        {
            mirrors.TryAdd(mirror.Binds, mirror);
        }

        foreach (ClassModel mirror in classes.Values.Where(model => model.Binds.Length != 0).OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            if (classes.ContainsKey(mirror.Binds) || imported.ContainsKey(mirror.Binds))
            {
                throw new MetadataException($"{mirror.Name}: Binds target {mirror.Binds} is itself a reflected type", "RMC2004",
                    "Bind only non-reflected Core value types; reflected types already have their own metadata.").At(mirror.BindsSite ?? mirror.Site);
            }

            if (!mirrors.TryAdd(mirror.Binds, mirror))
            {
                throw new MetadataException($"{mirror.Name}: {mirrors[mirror.Binds].Name} already binds {mirror.Binds}", "RMC2004",
                    "Keep exactly one Binds mirror per real type; aliases such as rocks::Vec3 and rocks::Vector3<float> name the same type.").At(mirror.BindsSite ?? mirror.Site);
            }

            // 미러의 멤버는 실제 타입의 공개 데이터 멤버와 1:1이다(생성 static_assert가 이름·형식·개수·순서를 대조한다).
            // NATIVE 멤버·Migrate는 실제 타입에 둘 수 없으므로 받지 않는다(그 멤버 위치로 보고한다).
            // enum 미러(CurveData CV9)는 열거자를 실제 enum의 같은 이름·값으로 나열한다(생성 static_assert가 대조한다).
            if (mirror.IsEnum)
            {
                continue;
            }

            (string? invalid, SourceSite site) = mirror.NativeMembers.Count != 0
                ? ("a Binds mirror lists only persistent members (ROCKS_NATIVE is not allowed)", mirror.NativeMembers[0].Site)
                : mirror.HasMigrate ? ("a Binds mirror cannot declare Migrate (the real type owns its layout)", mirror.MigrateSite ?? mirror.Site)
                : mirror.OwnFields.Count == 0 ? ("a Binds mirror needs the real type's public data members as ROCKS_PROPERTY fields", mirror.Site)
                : ((string?)null, mirror.Site);
            if (invalid is not null)
            {
                throw new MetadataException($"{mirror.Name}: {invalid}",
                    hint: "Mirror every public data member of the real type, in declaration order, with ROCKS_PROPERTY and the same type.").At(site);
            }
        }

        // 리플렉션 enum(structs면 struct) 철자(desugar된 정규 이름)면 그 모델을 돌려준다(아니면 null). struct는 Binds
        // 실제 타입의 정규 철자로도 미러를 찾고, 미러 타입을 직접 쓰면 거부한다. 다른 모듈의 private 타입은 RMC2006이다.
        ClassModel? ValueType(string spelling, bool structs, string owner, SourceSite site)
        {
            string name = spelling.StartsWith("::", StringComparison.Ordinal) ? spelling[2..] : spelling;
            if ((classes.TryGetValue(name, out ClassModel? named) || imported.TryGetValue(name, out named)) && named.Binds.Length != 0 &&
                named.IsEnum == !structs)
            {
                throw new MetadataException($"{owner}: '{name}' is a Binds mirror declaration; use the real type {named.Binds}", "RMC2000",
                    $"Declare the field with the real type ({named.Binds}); the mirror only describes it to the metadata compiler.").At(site);
            }

            if (!classes.ContainsKey(name) && !imported.ContainsKey(name) && mirrors.TryGetValue(name, out ClassModel? mirror) &&
                mirror.IsEnum == !structs)
            {
                name = mirror.Name;
            }

            if (classes.TryGetValue(name, out ClassModel? own))
            {
                return (structs ? own.IsStruct : own.IsEnum) ? own : null;
            }

            if (!imported.TryGetValue(name, out ClassModel? external) || (structs ? !external.IsStruct : !external.IsEnum))
            {
                return null;
            }

            if (external.Private)
            {
                throw new MetadataException($"{owner}: '{name}' is a private reflected type of module {external.Module}", "RMC2006",
                    "Move the type to a public header of its module or keep the reference inside that module.").At(site);
            }

            return external;
        }

        string ResolveType(string spelling, string owner, SourceSite site)
        {
            spelling = spelling.StartsWith("::", StringComparison.Ordinal) ? spelling[2..] : spelling;
            string? Candidate(string name)
            {
                if (classes.ContainsKey(name))
                {
                    return name;
                }

                if (!imported.TryGetValue(name, out ClassModel? external))
                {
                    return null;
                }

                if (external.Private)
                {
                    throw new MetadataException($"{owner}: '{name}' is a private reflected type of module {external.Module}", "RMC2006",
                        "Move the type to a public header of its module or keep the reference inside that module.").At(site);
                }

                return name;
            }

            if (spelling == "rocks::Object")
            {
                return spelling;
            }

            // base·참조 대상 철자는 Clang 정규 철자(완전 한정)다(Docs/Design/ClangVersionSupport.ko.md 4.3절 — 둘러싼 이름공간 순 근사 탐색은
            // 하지 않는다).
            if (Candidate(spelling) is string direct)
            {
                return direct;
            }

            throw new MetadataException($"{owner}: base/reference type '{spelling}' is not reflected in this module or its imported dependencies",
                "RMC2003", "Reflect the base/reference type in this module or in a dependency module whose descriptor is imported.").At(site);
        }

        ClassModel Find(string name) => classes.TryGetValue(name, out ClassModel? own) ? own : imported[name];

        // 지원하지 않는 필드 형식의 안내다. Core 값 타입(Vector3·Color·Transform 등)은 CoreTypeBindings의 Binds 미러로
        // 리플렉션된다: 그 descriptor를 import했으면 같은 템플릿의 묶인 인스턴스를 알려 주고(예: Vector3<int>는 묶이지
        // 않았다), import하지 않았으면 그 모듈에 의존하라고 안내한다.
        string UnsupportedFieldHint(string spelling)
        {
            // 평범한 char는 signed char·unsigned char와 다른 형식이고 부호가 구현 정의라 받지 않는다(Docs/Design/ReflectionExtensions.ko.md 2절).
            if (spelling == "char")
            {
                return "Plain char has implementation-defined signedness; use rocks::int8 (signed char) or rocks::uint8 (unsigned char).";
            }

            static string Template(string text) => text.IndexOf('<') is int open and > 0 ? text[..open] : text;
            string[] bound = imported.Values.Where(model => model.Binds.Length != 0).Select(model => model.Binds).ToArray();
            string[] siblings = bound.Where(binds => Template(binds) == Template(spelling)).Order(StringComparer.Ordinal).ToArray();
            if (siblings.Length != 0)
            {
                return $"This instantiation is not bound by {StructRules.BindingModule}; use a bound type such as {string.Join(", ", siblings)}.";
            }

            if (bound.Length == 0 && StructRules.IsCoreValueType(spelling))
            {
                return $"Core value types are reflected by the {StructRules.BindingModule} module: depend on {StructRules.BindingModule} (add it to the module's PublicDependencies, or PrivateDependencies when only private headers use it) so its descriptor is imported.";
            }

            return "Use a supported scalar, Guid, String, Name, AssetId, ContentHash, ROCKS_ENUM enum, ROCKS_STRUCT struct, ObjectRef, WeakObjectRef, SoftObjectRef, ClassRef, rocks::InstancedStruct<>, rocks::PropertyBag, rocks::Optional, rocks::OrderedMap/OrderedSet or rocks::Array/ObjectRefArray/StructRefArray field; raw pointers/other containers/cv-qualified fields need an explicit codec extension.";
        }

        // 단일 값 형식 철자 하나를 (값 종류, 대상 정규 이름, 대상 ID)로 푼다(필드와 Array<T> 원소가 같은 해석을 쓴다).
        // 지원하지 않는 형식이면 null이다.
        (string Kind, string? Reference, string? ReferenceId)? ResolveValue(string spelling, string owner, SourceSite site)
        {
            if (Scalars.TryGetValue(spelling, out string? kind))
            {
                return (kind, null, null);
            }

            if (ValueType(spelling, false, owner, site) is ClassModel enumeration)
            {
                return ("Enum", enumeration.Name, enumeration.Id);
            }

            if (ValueType(spelling, true, owner, site) is ClassModel structure)
            {
                return ("Struct", structure.Name, structure.Id);
            }

            if (ReferenceSpelling(spelling) is { } reference)
            {
                // 강한 참조와 weak·소프트 참조(GC 간선이 아님) 모두 대상이 리플렉션 클래스(또는 Object)여야 한다(아니면 RMC2003).
                string target = Resolve(reference.Target.Length == 0 ? "rocks::Object" : reference.Target, owner, site);
                // ClassRef의 Base는 리플렉션 클래스여야 한다 — 대상 ID가 필수라 Object 자체는 Base가 될 수 없다(RMC2003).
                if (reference.Kind == "ClassReference" && target == "rocks::Object")
                {
                    throw new MetadataException($"{owner}: ClassRef base must be a reflected class, not rocks::Object", "RMC2003",
                        "Use the most general reflected class the field accepts as the ClassRef base (rocks::ClassRef<MyBase>).").At(site);
                }

                return (reference.Kind, target, target == "rocks::Object" ? null : Find(target).Id);
            }

            // InstancedStruct<Base>(리플렉션 B9k): Base는 리플렉션 struct여야 한다(RMC2308 — 담을 수 있는 struct인지는 형질 계산
            // 뒤 CheckInstanced가 본다). InstancedStruct<>·<void>는 Scalars가 먼저 받는다.
            if (TemplateTarget(spelling, "rocks::InstancedStruct<") is string instancedBase)
            {
                if (ValueType(instancedBase, true, owner, site) is not ClassModel baseStruct)
                {
                    throw new MetadataException($"{owner}: InstancedStruct base '{instancedBase}' is not a reflected ROCKS_STRUCT", "RMC2308",
                        "Use rocks::InstancedStruct<> or name a reflected ROCKS_STRUCT as the base (rocks::InstancedStruct<RowBase>).").At(site);
                }

                return ("InstancedStruct", baseStruct.Name, baseStruct.Id);
            }

            return null;
        }

        // 배열 필드의 원소를 푼다(Docs/Design/ReflectionFoundations.ko.md 5.6절 MetaCompiler). 중첩 배열·컨테이너 인자의 배열은
        // RMC2304(ObjectRefArray·StructRefArray 인자는 RMC2003보다 먼저), cv 원소는 RMC2000, ObjectRefArray<T>의 T는 클래스
        // (기본 인자 생략 출력 ObjectRefArray<>는 rocks::Object — 아니면 RMC2003), StructRefArray<S>의 S는 리플렉션 struct
        // (아니면 RMC2304), Array<T>의 T는 단일 필드와 같은 해석(지원하지 않으면 원소 철자를 담은 RMC2000)이다. 원소
        // struct 형질에 따른 컨테이너 대조(RMC2304)는 형질을 계산한 뒤 CheckContainer가 한다.
        void ResolveArray(FieldModel field, string container, string element)
        {
            string symbol = $"{field.Owner}::{field.Name}";
            field.Kind = ArrayRules.Array;
            field.SpelledContainer = container;
            field.ElementSpelling = element;
            if (ArrayRules.IsContainer(element))
            {
                throw new MetadataException($"{symbol}: {container} element '{element}' is itself an array", "RMC2304", ArrayRules.ElementHint).At(field.Site);
            }

            // Map·Set(순서 없는 HashMap·HashSet 포함)은 배열 원소가 될 수 없다(컨테이너 쪽 코드 — Docs/Design/ReflectionExtensions.ko.md 15절).
            if (MapRules.IsContainer(element) || MapRules.IsUnordered(element))
            {
                throw new MetadataException($"{symbol}: {container} element '{element}' is a map or set", "RMC2304", ArrayRules.ElementHint).At(field.Site);
            }

            // Optional은 필드·멤버 자리에만 둔다(원소 위치는 컨테이너 쪽 코드 — Docs/Design/ReflectionExtensions.ko.md 15절).
            if (OptionalRules.Inner(element) is not null)
            {
                throw new MetadataException($"{symbol}: {container} element '{element}' is an Optional", "RMC2304",
                    "rocks::Optional<T> can only be a class field or struct member; store elements without Optional (a reference uses null, a ROCKS_STRUCT element can hold an Optional member).").At(field.Site);
            }

            if (ArrayRules.IsCvQualified(element))
            {
                throw new MetadataException($"{symbol}: cv-qualified array element '{element}' is unsupported",
                    hint: "Remove const/volatile from the element type; array elements are plain values.").At(field.Site);
            }

            if (container == ArrayRules.ObjectRefArray)
            {
                string target = Resolve(element.Length == 0 ? "rocks::Object" : element, field.Owner, field.Site);
                field.ElementKind = "ObjectReference";
                field.Reference = target;
                field.ReferenceId = target == "rocks::Object" ? null : Find(target).Id;
                return;
            }

            if (container == ArrayRules.StructRefArray)
            {
                ClassModel? structure = ValueType(element, true, field.Owner, field.Site);
                if (structure is null)
                {
                    throw new MetadataException($"{symbol}: StructRefArray element '{element}' is not a reflected ROCKS_STRUCT", "RMC2304",
                        "StructRefArray<S> holds reflected reference structs (ROCKS_STRUCT with ObjectRef members); " + ArrayRules.ElementHint).At(field.Site);
                }

                field.ElementKind = "Struct";
                field.Reference = structure.Name;
                field.ReferenceId = structure.Id;
                return;
            }

            if (ResolveValue(element, field.Owner, field.Site) is not { } value)
            {
                throw new MetadataException($"{symbol}: unsupported array element type '{element}'",
                    hint: UnsupportedFieldHint(element) + " If rocks::Array, ObjectRefArray or StructRefArray is explicitly instantiated (template class / extern template), Clang may print the written element spelling; remove the explicit instantiation.").At(field.Site);
            }

            field.ElementKind = value.Kind;
            field.Reference = value.Reference;
            field.ReferenceId = value.ReferenceId;
        }

        // 정적 배열 필드의 원소를 푼다(리플렉션 B9g — Docs/Design/ReflectionExtensions.ko.md 8·15절). 원소는 단일 필드와 같은 해석(ObjectRef<T>도
        // 그대로 — 원소가 소유 저장소 안이라 Registry 컨테이너가 필요 없다)이고 위치 규칙은 모두 RMC2307이다: N이 1..65535 밖, 다차원(원소가
        // 다시 C 배열), 컨테이너(배열·Map·Set·Optional) 원소, cv 원소, 지원하지 않는 원소 형식, 성질 테이블의 정적 배열 원소가 아닌 종류. Registry
        // 컨테이너를 담은 원소 struct는 struct 형질을 계산한 뒤 CheckStaticArray가 RMC2307로 거부한다.
        void ResolveStaticArray(FieldModel field, string element, string bound)
        {
            string symbol = $"{field.Owner}::{field.Name}";
            field.Kind = StaticArrayRules.StaticArray;
            field.ElementSpelling = element;
            if (!uint.TryParse(bound, System.Globalization.NumberStyles.None, System.Globalization.CultureInfo.InvariantCulture, out uint count) ||
                count < 1 || count > StaticArrayRules.MaxStaticArrayElements)
            {
                throw new MetadataException($"{symbol}: static array size [{bound}] is outside 1..{StaticArrayRules.MaxStaticArrayElements}", "RMC2307",
                    StaticArrayRules.Hint).At(field.Site);
            }

            field.MaxElements = count;
            string? reason = StaticArrayRules.Split(element) is not null ? "is itself an array (multi-dimensional arrays are not reflected)"
                : ArrayRules.IsContainer(element) || MapRules.IsContainer(element) || MapRules.IsUnordered(element) || MapRules.SplitObjectRefMap(element) is not null
                    ? "is a container (containers do not nest)"
                : OptionalRules.Inner(element) is not null ? "is an Optional"
                : ArrayRules.IsCvQualified(element) ? "is cv-qualified" : null;
            if (reason is not null)
            {
                throw new MetadataException($"{symbol}: static array element '{element}' {reason}", "RMC2307", StaticArrayRules.Hint).At(field.Site);
            }

            if (ResolveValue(element, field.Owner, field.Site) is not { } value)
            {
                throw new MetadataException($"{symbol}: unsupported static array element type '{element}'", "RMC2307",
                    StaticArrayRules.Hint + " " + UnsupportedFieldHint(element)).At(field.Site);
            }

            if (!ValueKindTable.Has(value.Kind, ValueKindProperty.StaticArrayElement))
            {
                throw new MetadataException($"{symbol}: {value.Kind} cannot be a static array element", "RMC2307", StaticArrayRules.Hint).At(field.Site);
            }

            field.ElementKind = value.Kind;
            field.Reference = value.Reference;
            field.ReferenceId = value.ReferenceId;
        }

        // Optional 필드의 내부를 푼다(리플렉션 B9e — Docs/Design/ReflectionExtensions.ko.md 6·15절). 내부는 단일 필드와 같은 해석이고
        // 성질 테이블의 Optional 내부 종류여야 한다: 배열·중첩 Optional·참조(강한·weak·소프트·클래스)·지원하지 않는 형식·cv 내부는 RMC2306이다.
        // 참조 struct 내부는 struct 형질을 계산한 뒤 CheckOptional이 RMC2306으로 거부한다.
        void ResolveOptional(FieldModel field, string inner)
        {
            string symbol = $"{field.Owner}::{field.Name}";
            field.Kind = OptionalRules.Optional;
            field.ElementSpelling = inner;
            string? reason = ArrayRules.IsContainer(inner) ? "is an array"
                : MapRules.IsContainer(inner) || MapRules.IsUnordered(inner) ? "is a map or set"
                : OptionalRules.Inner(inner) is not null ? "is itself an Optional (Optionals do not nest)"
                : ArrayRules.IsCvQualified(inner) ? "is cv-qualified" : null;
            if (reason is not null)
            {
                throw new MetadataException($"{symbol}: Optional inner type '{inner}' {reason}", "RMC2306", OptionalRules.InnerHint).At(field.Site);
            }

            if (ResolveValue(inner, field.Owner, field.Site) is not { } value)
            {
                throw new MetadataException($"{symbol}: unsupported Optional inner type '{inner}'", "RMC2306",
                    OptionalRules.InnerHint + " " + UnsupportedFieldHint(inner)).At(field.Site);
            }

            if (!ValueKindTable.Has(value.Kind, ValueKindProperty.OptionalInner))
            {
                throw new MetadataException($"{symbol}: {value.Kind} cannot be an Optional inner type", "RMC2306", OptionalRules.InnerHint).At(field.Site);
            }

            field.ElementKind = value.Kind;
            field.Reference = value.Reference;
            field.ReferenceId = value.ReferenceId;
        }

        // Map·Set 필드의 키·값·원소를 푼다(리플렉션 B9f2 — Docs/Design/ReflectionExtensions.ko.md 7.2·15절). 키·원소·값은 단일 필드와
        // 같은 해석이고 위치 규칙은 모두 RMC2305다: 컨테이너(배열·Map·Set·Optional — 직접 중첩)·cv·지원하지 않는 형식, 성질 테이블의 Map 키·
        // Set 원소가 아닌 키·원소(실수·참조·struct), Map 값이 아닌 값, OrderedMap의 강한 참조 값(ObjectRefMap에 담는다), 기본이 아닌
        // 해시·같음 정책. 참조 struct 값은 struct 형질을 계산한 뒤 CheckMap이 RMC2305로 거부한다. objectTarget이 있으면
        // ObjectRefMap<K, T>(리플렉션 B9f4)이고 값은 objectClass(호출자가 푼 T — 빈 철자는 rocks::Object)의 강한 참조다.
        void ResolveMap(FieldModel field, string container, string key, string? value, string? policy, string? objectTarget = null, string? objectClass = null)
        {
            string symbol = $"{field.Owner}::{field.Name}";
            bool set = container == MapRules.Set;
            field.Kind = container;
            field.KeySpelling = set ? "" : key;
            if (policy is not null)
            {
                throw new MetadataException($"{symbol}: {(set ? "OrderedSet" : "OrderedMap")} with a {policy} cannot be reflected", "RMC2305",
                    "Use the default hash and equality policies; reflected maps and sets hash keys with SeededHash and compare them with their key equality.").At(field.Site);
            }

            (string Kind, string? Reference, string? ReferenceId) Resolve(string spelling, string position, ValueKindProperty property)
            {
                string? reason = ArrayRules.IsContainer(spelling) || MapRules.IsContainer(spelling) || MapRules.IsUnordered(spelling) ? "is a container (containers do not nest)"
                    : OptionalRules.Inner(spelling) is not null ? "is an Optional"
                    : ArrayRules.IsCvQualified(spelling) ? "is cv-qualified" : null;
                if (reason is not null)
                {
                    throw new MetadataException($"{symbol}: {position} type '{spelling}' {reason}", "RMC2305", MapRules.Hint).At(field.Site);
                }

                if (ResolveValue(spelling, field.Owner, field.Site) is not { } resolved)
                {
                    throw new MetadataException($"{symbol}: unsupported {position} type '{spelling}'", "RMC2305",
                        MapRules.Hint + " " + UnsupportedFieldHint(spelling)).At(field.Site);
                }

                if (property == ValueKindProperty.MapValue && resolved.Kind == "ObjectReference")
                {
                    throw new MetadataException($"{symbol}: map value '{spelling}' is a strong object reference", "RMC2305",
                        "Hold object references by key in rocks::ObjectRefMap<K, T> (Registry container); rocks::OrderedMap values cannot be ObjectRef.").At(field.Site);
                }

                if (!ValueKindTable.Has(resolved.Kind, property))
                {
                    throw new MetadataException($"{symbol}: {resolved.Kind} cannot be a {position}", "RMC2305", MapRules.Hint).At(field.Site);
                }

                return resolved;
            }

            if (set)
            {
                field.ElementSpelling = key;
                (string kind, string? reference, string? referenceId) = Resolve(key, "set element", ValueKindProperty.SetElement);
                field.ElementKind = kind;
                field.Reference = reference;
                field.ReferenceId = referenceId;
                return;
            }

            (string keyKind, string? keyReference, string? keyReferenceId) = Resolve(key, "map key", ValueKindProperty.MapKey);
            if (objectTarget is not null)
            {
                string target = objectClass!;
                field.ElementSpelling = objectTarget;
                field.KeyKind = keyKind;
                field.KeyReference = keyReference;
                field.KeyReferenceId = keyReferenceId;
                field.ElementKind = "ObjectReference";
                field.Reference = target;
                field.ReferenceId = target == "rocks::Object" ? null : Find(target).Id;
                return;
            }

            field.ElementSpelling = value!;
            (string valueKind, string? valueReference, string? valueReferenceId) = Resolve(value!, "map value", ValueKindProperty.MapValue);
            field.KeyKind = keyKind;
            field.KeyReference = keyReference;
            field.KeyReferenceId = keyReferenceId;
            field.ElementKind = valueKind;
            field.Reference = valueReference;
            field.ReferenceId = valueReferenceId;
        }

        // struct base 철자(Clang 정규 철자)를 리플렉션 struct(이 모듈·import) 하나와 필드 없는 비리플렉션 base로 나눈다(리플렉션 B9k).
        // 리플렉션 base가 둘 이상이거나 Binds 미러면 RMC2301이다.
        ClassModel? StructBase(string spelling, string owner, SourceSite site) =>
            ValueType(spelling.StartsWith("::", StringComparison.Ordinal) ? spelling[2..] : spelling, true, owner, site);

        foreach (ClassModel model in classes.Values.Where(model => !model.IsEnum))
        {
            // interface의 base는 interface 하나다(IR-D1 — RMC3301).
            if (model.IsInterface)
            {
                if (model.Base.Length != 0)
                {
                    string resolved = ResolveType(model.Base, model.Name, model.Site);
                    if (resolved == "rocks::Object" || !Find(resolved).IsInterface)
                    {
                        throw new MetadataException($"{model.Name}: the base of a ROCKS_INTERFACE must be a ROCKS_INTERFACE, not '{resolved}'", "RMC3301",
                            "Derive an interface only from another ROCKS_INTERFACE (or from nothing).").At(model.Site);
                    }

                    model.Base = resolved;
                }

                // interface 함수(IF1c)는 클래스 함수와 같은 칸 해석·이름 규칙을 거친다(base interface 사슬 이름 겹침은 RMC2703).
                ValidateFunctions(model);
                continue;
            }

            if (!model.IsStruct)
            {
                model.Base = Resolve(model.Base, model.Name, model.Site);
            }
            else
            {
                foreach (string spelling in model.StructBaseSpellings)
                {
                    ClassModel? reflected;
                    try
                    {
                        reflected = StructBase(spelling, model.Name, model.Site);
                    }
                    catch (MetadataException) when (spelling.Length != 0)
                    {
                        throw new MetadataException($"{model.Name}: base {spelling} is a Binds mirror", "RMC2301",
                            "A Binds mirror cannot be a base; derive from a reflected ROCKS_STRUCT or hold the bound value as a field.").At(model.Site);
                    }

                    if (reflected is null)
                    {
                        // 리플렉션 클래스(Object 파생)는 struct의 base가 될 수 없다.
                        string bare = spelling.StartsWith("::", StringComparison.Ordinal) ? spelling[2..] : spelling;
                        if ((classes.GetValueOrDefault(bare) ?? imported.GetValueOrDefault(bare)) is { IsInterface: true })
                        {
                            throw new MetadataException($"{model.Name}: base type '{bare}' is a reflected interface, not a struct", "RMC3305",
                                "A ROCKS_STRUCT cannot derive from an interface; interfaces are implemented by reflected classes (IF1b).").At(model.Site);
                        }

                        if (bare == "rocks::Object" || classes.GetValueOrDefault(bare) is { IsStruct: false, IsEnum: false } ||
                            imported.GetValueOrDefault(bare) is { IsStruct: false, IsEnum: false })
                        {
                            throw new MetadataException($"{model.Name}: a ROCKS_STRUCT cannot derive from reflected class {bare}", "RMC2301",
                                "Structs are plain values; derive from a reflected ROCKS_STRUCT or hold an ObjectRef to the class instead.").At(model.Site);
                        }

                        model.EmptyBases.Add(spelling);
                        continue;
                    }

                    if (reflected.Binds.Length != 0)
                    {
                        throw new MetadataException($"{model.Name}: base {reflected.Name} is a Binds mirror", "RMC2301",
                            "A Binds mirror cannot be a base; derive from a reflected ROCKS_STRUCT or hold the bound value as a field.").At(model.Site);
                    }

                    if (model.Base.Length != 0)
                    {
                        throw new MetadataException($"{model.Name}: a ROCKS_STRUCT can have only one reflected base ({model.Base}, {reflected.Name})", "RMC2301",
                            "Derive from one reflected ROCKS_STRUCT and hold the other as a nested field.").At(model.Site);
                    }

                    model.Base = reflected.Name;
                }
            }

            // 필드(와 함수 매개변수·반환 칸 — FunctionReflection FD9)의 철자에서 값 종류·대상을 정한다.
            void ResolveKind(FieldModel field)
            {
                // 이벤트 필드(Docs/Design/EventReflection.ko.md ED18)다. 합성 칸(함수 매개변수·반환·이벤트 인자 — ID 없음)은 이벤트일 수 없다.
                if (EventRules.Arguments(field.NativeSpelling) is List<string> eventArguments)
                {
                    if (field.Id.Length == 0)
                    {
                        throw new MetadataException($"{field.Owner}::{field.Name}: an Event cannot be a function parameter, return value or event argument",
                            "RMC2802", EventRules.Hint).At(field.Site);
                    }

                    ResolveEvent(field, eventArguments);
                    return;
                }

                // ScriptAssignable은 이벤트 필드의 Sparks 노출이다(Docs/Design/SparksBinding.ko.md B20).
                if (field.Spec.ScriptAssignable)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: ScriptAssignable applies only to an Event field", "RMC2603",
                        "Use ScriptReadOnly or ScriptWritable to show a value field to Sparks; ScriptAssignable exposes rocks::Event<...> fields to 'on' handlers.").At(field.Site);
                }

                if (EventRules.Mentions(field.CanonicalSpelling ?? field.NativeSpelling))
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: an Event cannot be held in a container, Optional or static array ('{field.NativeSpelling}')",
                        "RMC2802", EventRules.Hint).At(field.Site);
                }

                if (MapRules.IsUnordered(field.NativeSpelling))
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: unordered container '{field.NativeSpelling}' cannot be reflected", "RMC2305",
                        "Use rocks::OrderedMap<K, V> or rocks::OrderedSet<T>; HashMap and HashSet iterate in hash order, which is not a stable saved state.").At(field.Site);
                }

                if (StaticArrayRules.Split(field.CanonicalSpelling ?? field.NativeSpelling) is (string fixedElement, string bound))
                {
                    ResolveStaticArray(field, fixedElement, bound);
                }
                else if (OptionalRules.Inner(field.NativeSpelling) is string inner)
                {
                    ResolveOptional(field, inner);
                }
                else if (MapRules.SplitObjectRefMap(field.NativeSpelling) is (string refKey, string refTarget))
                {
                    // ObjectRefMap<K, T>의 T는 ObjectRefArray<T>와 같이 클래스다(빈 철자는 rocks::Object — 아니면 RMC2003).
                    ResolveMap(field, MapRules.Map, refKey, null, null, refTarget, Resolve(refTarget.Length == 0 ? "rocks::Object" : refTarget, field.Owner, field.Site));
                }
                else if (MapRules.Split(field.NativeSpelling) is (string mapContainer, string key, var mapValue, var policy))
                {
                    ResolveMap(field, mapContainer, key, mapValue, policy);
                }
                else if (ArrayRules.Split(field.NativeSpelling) is (string container, string element))
                {
                    ResolveArray(field, container, element);
                }
                else if (ResolveValue(field.NativeSpelling, field.Owner, field.Site) is { } value)
                {
                    field.Kind = value.Kind;
                    field.Reference = value.Reference;
                    field.ReferenceId = value.ReferenceId;
                }
                else
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: unsupported field type '{field.NativeSpelling}'",
                    hint: UnsupportedFieldHint(field.NativeSpelling)).At(field.Site);
                }
            }

            // 이벤트 필드 하나다(ED14·ED18): struct 멤버·값 필드 지정자를 거부하고 Params 이름(lowerCamel, 겹침 없음, 수 = Args 수)과
            // 인자 칸(함수 매개변수 규칙 + StringView 거부)을 정한다.
            void ResolveEvent(FieldModel field, List<string> arguments)
            {
                string symbol = $"{field.Owner}::{field.Name}";
                if (Find(field.Owner).IsStruct)
                {
                    throw new MetadataException($"{symbol}: an Event cannot be a struct member", "RMC2802",
                        "Structs are values and an Event cannot be copied; declare the event in the owning reflected class.").At(field.Site);
                }

                PropertySpec spec = field.Spec;
                string? rejected = spec.ReadOnly ? "ReadOnly" : spec.Required ? "Required" : spec.TextExportTransient ? "TextExportTransient"
                    : spec.TextMapMergeByKey ? "TextMapMergeByKey" : spec.MaxElements != 0 ? "MaxElements" : spec.AssetBundles.Length != 0 ? "AssetBundles"
                    : spec.HasSettings ? "settings specifiers" : spec.ScriptVisible ? "ScriptReadOnly/ScriptWritable"
                    : spec.HasBinding ? "binding specifiers" : spec.Packed ? "Packed" : null;
                if (rejected is not null)
                {
                    throw new MetadataException($"{symbol}: {rejected} cannot apply to an Event field", "RMC2805",
                        "An Event field takes Params, Name, Category, DisplayName, Transient, SaveGame, DuplicateTransient, NonTryoutDuplicateTransient, " +
                        "EditorOnly and, for Sparks, ScriptAssignable with ScriptName (SparksBinding B20).").At(field.Site);
                }

                if (arguments.Count > FunctionRules.MaxParameters)
                {
                    throw new MetadataException($"{symbol}: an Event has at most {FunctionRules.MaxParameters} arguments", "RMC2803",
                        "Group related arguments into a reflected struct passed as const&.").At(field.Site);
                }

                string[] names = spec.Params is null || spec.Params.Trim().Length == 0
                    ? []
                    : spec.Params.Split(',').Select(name => name.Trim()).ToArray();
                if (names.Length != arguments.Count)
                {
                    throw new MetadataException(
                        $"{symbol}: Params names {names.Length} argument(s) but the Event has {arguments.Count}", "RMC2803",
                        "Name every event argument in order, e.g. ROCKS_PROPERTY(Params = \"killer,amount\") rocks::Event<WeakObjectRef<Actor>, int32> died;").At(field.Site);
                }

                HashSet<string> seen = new(StringComparer.Ordinal);
                foreach (string name in names)
                {
                    if (!EventRules.IsParameterName(name) || !seen.Add(name))
                    {
                        throw new MetadataException($"{symbol}: event argument name '{name}' must be a distinct lowerCamel ASCII name ([a-z][A-Za-z0-9]*)",
                            "RMC2803", "Write Params as comma-separated lowerCamel names, one per event argument, without repeats.").At(field.Site);
                    }
                }

                for (int index = 0; index < arguments.Count; ++index)
                {
                    FieldModel slot = new()
                    {
                        Id = "",
                        Site = field.Site,
                        Name = names[index],
                        Owner = field.Owner,
                        NativeSpelling = arguments[index],
                        Spec = new(false, false, "", "")
                    };
                    ResolveEventSlot(field, slot);
                    field.EventParameters.Add(slot);
                }

                field.IsEvent = true;
                field.Kind = "Opaque";
            }

            // 이벤트 인자 칸 하나다(ED1·ED14): 값 또는 const&(포인터·rvalue·비const 참조 거부), StringView 거부, ObjectHandle은 대상 없는 약한
            // 참조 칸, 그 밖은 값 종류 판정 뒤 frame에 둘 수 없는 형식(강한 참조·InstancedStruct·정적 배열)을 거부한다. 복사에 할당이 드는
            // 값(String·컨테이너·SoftObjectRef)은 const&로만 받는다(값 인자는 nothrow 복사여야 한다 — C++ static_assert가 그 밖을 본다).
            void ResolveEventSlot(FieldModel field, FieldModel slot)
            {
                MetadataException Unsupported(string reason) => new MetadataException(
                    $"{field.Owner}::{field.Name}: event argument '{slot.Name}' of type '{slot.NativeSpelling}' {reason}", "RMC2804",
                    "Use a nothrow-copyable value or a const& of a reflected value type (no StringView, ObjectRef or containers of it, InstancedStruct, " +
                    "C arrays, pointers or non-const references); pass objects as ObjectHandle, WeakObjectRef<T> or SoftObjectRef<T> (const&).").At(field.Site);
                string spelling = slot.NativeSpelling.Trim();
                if (spelling.EndsWith("&&", StringComparison.Ordinal) || spelling.EndsWith('*'))
                {
                    throw Unsupported("is a pointer or rvalue reference");
                }

                bool byReference = spelling.EndsWith('&');
                if (byReference)
                {
                    if (!spelling.StartsWith("const ", StringComparison.Ordinal))
                    {
                        throw Unsupported("is a non-const reference");
                    }

                    spelling = spelling["const ".Length..^1].Trim();
                }
                else if (spelling.StartsWith("const ", StringComparison.Ordinal))
                {
                    spelling = spelling["const ".Length..].Trim();
                }

                slot.NativeSpelling = spelling;
                if (spelling == FunctionRules.StringViewSpelling)
                {
                    throw Unsupported("is a string view; pass const rocks::String& (subscribers may outlive the viewed storage)");
                }

                if (spelling == FunctionRules.ObjectHandleSpelling)
                {
                    slot.Kind = "WeakObjectReference";
                    slot.Reference = "rocks::Object";
                    return;
                }

                try
                {
                    ResolveKind(slot);
                }
                catch (MetadataException error) when (error.Code is not ("RMC2804" or "RMC2802"))
                {
                    throw Unsupported("is not a reflected value type an event can carry (" + error.Message + ")");
                }

                if (slot.IsStaticArray || slot.HoldsInstancedContent || slot.IsObjectReferenceFieldKind ||
                    slot.Kind == "ObjectReference" || slot.KeyKind == "ObjectReference")
                {
                    throw Unsupported("cannot live in an event frame");
                }

                if (!byReference && (slot.Kind is "Utf8String" or "SoftObjectReference" || slot.IsArray || slot.IsMap || slot.IsSet))
                {
                    throw Unsupported("copies with an allocation; pass it as const&");
                }

                if (slot.IsCounted)
                {
                    slot.MaxElements = ArrayRules.DefaultMaxElements;
                }
            }

            foreach (FieldModel field in model.OwnFields)
            {
                ResolveKind(field);
                // 변경 통지 대상은 클래스의 이벤트가 아닌 EditorOnly 아닌 필드다(Docs/Design/ChangeNotification.ko.md CN-D1).
                if (field.Spec.Notify && (model.IsStruct || field.IsEvent || field.Spec.EditorOnly))
                {
                    string where = model.IsStruct ? "a struct member" : field.IsEvent ? "an Event field" : "an EditorOnly field";
                    throw new MetadataException($"{field.Owner}::{field.Name}: Notify cannot apply to {where}", "RMC2901",
                        "Notify marks class fields whose changes are announced at run time; a struct value is announced through the class field " +
                        "that holds it, events are not values, and editor-only fields are not in game builds.").At(field.Site);
                }

                // binding 용도 마커(Docs/Design/StateTree/07-PropertyBinding.ko.md 7.3절)는 하나까지, BindOptional은 BindInput과 함께만, EditorOnly
                // 필드에는 쓰지 않는다(등록 ValidBindingFieldFlags와 같은 규칙). 클래스 필드·struct 멤버 모두 받는다 — 뜻은 binding 소비자가 정한다.
                CheckBindingUsage(field);

                // Getter는 클래스 필드만이다(Docs/Design/ChangeNotification.ko.md CN-D25 — struct 값은 담은 필드의 getter로 읽는다).
                if (field.Spec.Getter.Length != 0 && model.IsStruct)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: Getter cannot apply to a struct member", "RMC2905",
                        "Put the Getter on the class field that holds the struct; reflection reads the whole struct through it.").At(field.Site);
                }

                if (field.IsEvent)
                {
                    continue;
                }

                if (field.Spec.Params is not null)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: Params applies only to Event fields", "RMC2803",
                        "Remove Params; it names the arguments of a rocks::Event<...> field.").At(field.Site);
                }

                // 철자 해석이 정한 종류가 성질 테이블에서 그 자리(배열이면 원소, 그리고 클래스 필드·struct 멤버)에 허용되는지 본다. 해석이
                // 만드는 종류는 지금 모두 테이블이 허용하므로 늘 통과한다 — 새 종류를 더할 때 철자 해석과 테이블이 갈라지지 않게 하는 확인이다.
                if (field.IsArray && !ValueKindTable.Has(field.ElementKind!, ValueKindProperty.ArrayElement))
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: {field.ElementKind} cannot be an array element", "RMC2304",
                        ArrayRules.ElementHint).At(field.Site);
                }

                if (!ValueKindTable.Has(field.Kind, model.IsStruct ? ValueKindProperty.StructMember : ValueKindProperty.Field))
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: value kind {field.Kind} cannot be a {(model.IsStruct ? "struct member" : "class field")}",
                        hint: UnsupportedFieldHint(field.NativeSpelling)).At(field.Site);
                }

                // 지정자를 그 필드 종류에 쓸 수 있는지 본다(RMC2202 — 종류를 먼저 판정하고 값 범위는 그 뒤에 본다).
                if (field.Spec.Required && field.IsOptional)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: Required cannot apply to an Optional field", "RMC2202",
                        "Remove Required; an unset Optional is a valid value (use a non-Optional field when the value must always exist).").At(field.Site);
                }

                if (field.Spec.Required && !field.AcceptsRequired)
                {
                    // WeakObjectRef는 대상이 죽으면 저절로 null이 되므로 Required를 지킬 수 없다(Docs/Design/ReflectionExtensions.ko.md 5.1절). Map은 값마다,
                    // Set은 원소마다 non-null이다(키에는 Required가 없다 — 리플렉션 B9f2).
                    throw new MetadataException($"{field.Owner}::{field.Name}: Required applies only to object, soft object and class reference fields, arrays, static arrays and sets of them and maps with such values", "RMC2202",
                        "Remove Required or change the field to ObjectRef, SoftObjectRef, ClassRef, ObjectRefArray, ObjectRefMap, Array<SoftObjectRef>, Array<ClassRef>, a static array of ObjectRef/SoftObjectRef/ClassRef, OrderedSet<SoftObjectRef/ClassRef> or OrderedMap<K, SoftObjectRef/ClassRef>; a WeakObjectRef becomes null when its target dies, so it cannot be Required.").At(field.Site);
                }

                // Required와 복제 제외 플래그는 함께 쓸 수 없다(리플렉션 B9h1 — 복제본이 늘 null을 가져 패키지 저장의 rejectMissingRequired가
                // 실패한다).
                if (field.Spec.Required && (field.Spec.DuplicateTransient || field.Spec.NonTryoutDuplicateTransient))
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: Required cannot be combined with DuplicateTransient or NonTryoutDuplicateTransient", "RMC2202",
                        "A duplicate never carries this field, so a Required check on the duplicate would always fail; remove Required or the duplicate-transient specifier.").At(field.Site);
                }

                if (!field.IsCounted && field.Spec.MaxElements != 0)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: MaxElements applies only to array, map and set fields", "RMC2202",
                        "Remove MaxElements; it limits the element count of reflected array, map and set fields (a static array T name[N] always holds exactly N elements).").At(field.Site);
                }

                // TextMapMergeByKey(AssetSystem 10.3.1절)는 Map 필드에만 쓴다(JSON import의 Map 병합 의미다).
                if (field.Spec.TextMapMergeByKey && !field.IsMap)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: TextMapMergeByKey applies only to map fields", "RMC2202",
                        "Remove TextMapMergeByKey; it makes JSON import merge a reflected map field by key instead of replacing it.").At(field.Site);
                }

                // AssetBundles(에셋 A4e2a)는 소프트 참조·struct·InstancedStruct·PropertyBag 값에만, EditorOnly가 아닌 필드에만 쓴다 — 쿠킹 패키지에서
                // 빠지는 참조는 bundle 구성원(그 항목의 런타임 의존)이 될 수 없다. EditorOnly struct 필드 안 멤버의 목록은 막지 않는다(같은 struct를
                // 다른 자리에 쓸 수 있고 Registry도 볼 수 없다) — 태그 수집이 EditorOnly 경로를 건너뛴다(A4e2b).
                if (field.Spec.AssetBundles.Length != 0 && !field.AcceptsAssetBundles)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: AssetBundles applies only to soft object reference, struct, instanced struct and property bag fields and containers of them", "RMC2202",
                        "Put AssetBundles on a SoftObjectRef field (or an array, static array, set, optional or map of them) or on a struct field that holds such fields; an AssetId value is not a reference and cannot be a bundle member.").At(field.Site);
                }

                // LazyLoad(LevelPackage 2.4절)는 AssetBundles와 같은 값 종류(소프트 참조·struct·InstancedStruct·PropertyBag과 그 컨테이너)에만
                // 쓴다 — struct 필드에 달면 안쪽 소프트 참조로 전파된다(유효 플래그).
                if (field.Spec.LazyLoad && !field.AcceptsAssetBundles)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: LazyLoad applies only to soft object reference, struct, instanced struct and property bag fields and containers of them", "RMC2202",
                        "Put LazyLoad on a SoftObjectRef field (or an array, static array, set or map of them) or on a struct field that holds such fields; it makes a level or prefab load the target on demand instead of with the package.").At(field.Site);
                }

                if (field.Spec.EditorOnly && field.Spec.AssetBundles.Length != 0)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: AssetBundles cannot apply inside an EditorOnly field", "RMC2202",
                        "Cooked packages drop EditorOnly fields, so their soft references cannot be bundle members; remove EditorOnly or the AssetBundles specifier.").At(field.Site);
                }

                CheckSettingsField(model, field);
                if (field.IsCounted)
                {
                    // 0과 2³¹ 이상은 지정자 문법(RMC2000)이 이미 막는다.
                    field.MaxElements = field.Spec.MaxElements == 0 ? ArrayRules.DefaultMaxElements : field.Spec.MaxElements;
                    if (field.MaxElements > ArrayRules.MaxArrayElements)
                    {
                        throw new MetadataException($"{field.Owner}::{field.Name}: MaxElements={field.MaxElements} exceeds {ArrayRules.MaxArrayElements} (MaxArrayElements)",
                            hint: $"Use MaxElements between 1 and {ArrayRules.MaxArrayElements}; large byte or numeric data belongs in bulk data.").At(field.Site);
                    }
                }
            }

            ValidateFunctions(model);

            // 리플렉션 함수(클래스·interface — interface 분기도 부른다, Docs/Design/InterfaceReflection.ko.md IF1c)의 칸 해석과 이름 규칙이다.
            void ValidateFunctions(ClassModel model)
            {
                // 리플렉션 함수의 매개변수·반환 칸(Docs/Design/FunctionReflection.ko.md FD4·FD5·FD14)이다. 정규 철자의 cv·참조를 벗기고 값 종류를
                // 정한 뒤, 호출 frame에 값으로 둘 수 없는 형식(강한 참조와 그것을 담는 컨테이너·InstancedStruct·정적 배열)과 출력·참조 반환을
                // 거부한다. 강한 참조를 담는 struct는 생성 static_assert가 막는다(struct 형질은 아직 계산 전이다).
                foreach (FunctionModel function in model.Functions)
                {
                    for (int index = 0; index < function.Parameters.Count; ++index)
                    {
                        FieldModel slot = function.Parameters[index];
                        bool byReference = slot.NativeSpelling.TrimEnd().EndsWith('&');
                        ResolveFunctionSlot(function, slot, false);
                        if (byReference)
                        {
                            function.ReferenceParameters.Add(index);
                        }

                        if (!byReference && slot.NativeSpelling != FunctionRules.StringViewSpelling)
                        {
                            function.ByValueParameters.Add(index);
                        }
                    }

                    if (function.Result is FieldModel result)
                    {
                        ResolveFunctionSlot(function, result, true);
                    }

                    if (function.Spec.Pure && function.Result is null)
                    {
                        throw new MetadataException($"{function.Owner}::{function.Name}: a Pure function must return a value", "RMC2705",
                            "Remove Pure or return the computed value (Pure functions only read state and produce a result).").At(function.Site);
                    }

                    // 계산 값의 변경 통지 대상은 매개변수 없이 값을 돌려주는 Pure const 멤버다(Docs/Design/ChangeNotification.ko.md CN-D1 —
                    // UE FieldNotify 함수 조건).
                    if (function.Spec.Notify && (!function.Spec.Pure || !function.IsConst || function.IsStatic || function.Spec.EditorOnly ||
                        function.Result is null || function.Parameters.Count != 0))
                    {
                        throw new MetadataException($"{function.Owner}::{function.Name}: Notify needs a Pure const member function without parameters that " +
                            "returns a value and is not EditorOnly", "RMC2902",
                            "Notify on a function marks a computed value; declare it as ROCKS_FUNCTION(Pure, Notify) T Name() const noexcept.").At(function.Site);
                    }

                    if (function.Spec.Cheat)
                    {
                        ValidateCheat(model, function);
                    }

                    // 세부 패널 버튼(ScriptRuntime 55장 13b-D1)은 고른 객체마다 인자 없이 부르는 클래스 멤버 함수다.
                    if (function.Spec.Button is not null && (model.IsInterface || function.IsStatic || function.Parameters.Count != 0 || function.Result is not null))
                    {
                        throw new MetadataException($"{function.Owner}::{function.Name}: EditorButton needs a non-static class member function without parameters " +
                            "that returns void or Result<void>", "RMC2719",
                            "The details panel calls the function on each selected object; declare it as ROCKS_FUNCTION(EditorButton) void Name() noexcept " +
                            "(on the class, not on an interface).").At(function.Site);
                    }
                }

                FunctionModel[] buttons = [.. model.Functions.Where(function => function.Spec.Button is not null)];
                if (buttons.Length > FunctionRules.MaxEditorButtons)
                {
                    throw new MetadataException($"{model.Name}: a class declares at most {FunctionRules.MaxEditorButtons} EditorButton functions", "RMC2719",
                        "Move some buttons to another class.").At(buttons[FunctionRules.MaxEditorButtons].Site);
                }

                HashSet<string> buttonNames = new(StringComparer.Ordinal);
                if (buttons.FirstOrDefault(function => !buttonNames.Add(function.ButtonName)) is { } repeated)
                {
                    throw new MetadataException($"{repeated.Owner}::{repeated.Name}: another EditorButton function of the class is also named '{repeated.ButtonName}'",
                        "RMC2719", "Give one of the functions a different Name or ScriptName.").At(repeated.Site);
                }

                // 함수 이름(실효 도구 이름)은 클래스와 기반 체인(import 포함 — descriptor)의 함수 사이에서 대소문자 무시로 유일하다(FD2). 필드와는
                // 이름 공간이 다르다.
                Dictionary<string, FunctionModel> functionNames = new(StringComparer.OrdinalIgnoreCase);
                foreach (FunctionModel function in model.Functions)
                {
                    if (!functionNames.TryAdd(function.EffectiveToolName, function))
                    {
                        throw new MetadataException($"{function.Owner}::{function.Name}: function name '{function.EffectiveToolName}' is also used by {functionNames[function.EffectiveToolName].Name}", "RMC2703",
                            "Give one of the functions a different name or tool name (Name = \"...\"); names compare without case.").At(function.Site);
                    }
                }

                for (string ancestor = model.IsStruct ? "" : model.Base; functionNames.Count != 0 && ancestor.Length != 0 && ancestor != "rocks::Object";
                     ancestor = Find(ancestor).Base)
                {
                    foreach (FunctionModel inherited in Find(ancestor).Functions)
                    {
                        if (functionNames.TryGetValue(inherited.EffectiveToolName, out FunctionModel? own))
                        {
                            throw new MetadataException($"{own.Owner}::{own.Name}: function name '{own.EffectiveToolName}' is already a reflected function of the base {ancestor}", "RMC2703",
                                "Override the base function in C++ without ROCKS_FUNCTION (the base declaration is reflected once), or give this function another name.").At(own.Site);
                        }
                    }
                }

                // 치트 함수 규칙(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.2절 RMC2707): CheatSet 파생 클래스의 인스턴스 멤버, 반환 void·
                // Result<void>, 필수 Help(UTF-8 1024 byte 이하), 콘솔 이름 문법, 콘솔에서 읽는 매개변수 형식. 지정자 조합은 Specifiers가 봤다.
                void ValidateCheat(ClassModel owner, FunctionModel function)
                {
                    string symbol = $"{function.Owner}::{function.Name}";
                    MetadataException Fail(string reason, string hint) => new MetadataException($"{symbol}: {reason}", "RMC2707", hint).At(function.Site);
                    bool derived = false;
                    for (string ancestor = owner.Base; ancestor.Length != 0 && ancestor != "rocks::Object"; ancestor = Find(ancestor).Base)
                    {
                        if (ancestor == CheatRules.CheatSetSpelling)
                        {
                            derived = true;
                            break;
                        }
                    }

                    if (!derived)
                    {
                        throw Fail($"a Cheat function must be declared in a class derived from {CheatRules.CheatSetSpelling}",
                            "Move the cheat into a CheatSet subclass (World/CheatSet.h); CheatSystem creates one instance of it per game World.");
                    }

                    if (function.IsStatic)
                    {
                        throw Fail("a Cheat function cannot be static", "Cheats run on the CheatSet instance of the World; remove static.");
                    }

                    if (function.Result is not null)
                    {
                        throw Fail("a Cheat function must return void or Result<void>", "Write output with CheatSet::Print and report failure through Result<void>.");
                    }

                    if (!CheatRules.IsHelpText(function.Spec.Help))
                    {
                        throw Fail($"a Cheat function needs Help=\"…\" of 1 to {CheatRules.MaxHelpBytes} bytes without control characters (except new line)",
                            "Add Help=\"<what the cheat does>\"; the console shows it for `cheat.<name> ?` and cvar.find.");
                    }

                    string console = CheatRules.ConsoleName(function.EffectiveToolName);
                    if (!CheatRules.IsConsoleName(console))
                    {
                        throw Fail($"the console name '{console}' is not a valid console name",
                            "Use a tool name made of ASCII letters and digits that starts with a letter (Name = \"...\"), so the console name is cheat.<lower_snake_case>.");
                    }

                    // 콘솔 이름은 클래스와 기반 사슬(import 포함)의 치트 사이에서 유일하다. 도구 이름이 달라도 밑줄만 다르면(`GiveItem`·`Give_Item`)
                    // 같은 콘솔 이름이 된다 — 런타임은 앞 것만 남기므로 컴파일 때 막는다.
                    for (string holder = owner.Name; holder.Length != 0 && holder != "rocks::Object"; holder = Find(holder).Base)
                    {
                        foreach (FunctionModel other in Find(holder).Functions)
                        {
                            if (other != function && other.Spec.Cheat && CheatRules.ConsoleName(other.EffectiveToolName) == console)
                            {
                                throw Fail($"the console name '{console}' is also used by the cheat {holder}::{other.Name}",
                                    "Give one of the cheats a different tool name (Name = \"...\"); console names ignore case and underscores before capitals.");
                            }
                        }
                    }

                    foreach (FieldModel slot in function.Parameters)
                    {
                        if (!CheatRules.ArgumentKinds.Contains(slot.Kind) || slot.NativeSpelling.Contains(FunctionRules.ObjectHandleSpelling, StringComparison.Ordinal))
                        {
                            throw Fail($"parameter '{slot.Name}' '{slot.NativeSpelling}' cannot be read from the console",
                                "Cheat parameters are bool, integers, float, double, String/StringView, Name, Text, Guid, AssetId, reflected enums, ClassRef<T> or " +
                                "reflected structs; containers, Optional and object references have no console form.");
                        }
                    }
                }

                void ResolveFunctionSlot(FunctionModel function, FieldModel slot, bool isResult)
                {
                    string what = isResult ? "return type" : $"parameter '{slot.Name}'";
                    MetadataException Unsupported(string reason) => new MetadataException(
                        $"{function.Owner}::{function.Name}: {what} '{slot.NativeSpelling}' {reason}", "RMC2704",
                        "Use a value or const& input of a reflected value type (no ObjectRef or containers of it, InstancedStruct, C arrays, pointers or output references); " +
                        "pass objects as ObjectHandle, WeakObjectRef<T> or SoftObjectRef<T>.").At(function.Site);
                    string spelling = slot.NativeSpelling.Trim();
                    // void를 typedef로 쓴 반환이다(정규 철자 void — 결과 칸이 없다).
                    if (isResult && spelling == "void")
                    {
                        function.Result = null;
                        return;
                    }

                    if (isResult && FunctionRules.ResultInner(spelling) is string inner)
                    {
                        function.ReturnsResult = true;
                        if (inner == "void")
                        {
                            function.Result = null;
                            return;
                        }

                        spelling = inner;
                    }

                    if (spelling.EndsWith("&&", StringComparison.Ordinal) || spelling.EndsWith('*'))
                    {
                        throw Unsupported("is a pointer or rvalue reference");
                    }

                    if (spelling.EndsWith('&'))
                    {
                        if (isResult || !spelling.StartsWith("const ", StringComparison.Ordinal))
                        {
                            throw Unsupported(isResult ? "is a reference" : "is a non-const reference (an output parameter)");
                        }

                        spelling = spelling["const ".Length..^1].Trim();
                    }
                    else if (spelling.StartsWith("const ", StringComparison.Ordinal))
                    {
                        spelling = spelling["const ".Length..].Trim();
                    }

                    slot.NativeSpelling = spelling;
                    if (spelling == FunctionRules.StringViewSpelling)
                    {
                        // 반환 view는 호출이 소유하지 않는 저장소를 가리킨다(frame이 담는 동안 대상이 바뀌거나 사라질 수 있다).
                        if (isResult)
                        {
                            throw Unsupported("is a string view; return rocks::String (a view would point into storage the call does not own)");
                        }

                        slot.Kind = "Utf8String";
                        return;
                    }

                    if (spelling == FunctionRules.ObjectHandleSpelling)
                    {
                        // 대상 타입 없는 객체 참조다(rocks::Object — 호출 frame은 handle을 그대로 담는다).
                        slot.Kind = "WeakObjectReference";
                        slot.Reference = "rocks::Object";
                        return;
                    }

                    // 값 종류 판정의 실패(지원하지 않는 형식·컨테이너 안 ObjectHandle 등)는 필드 진단이 아니라 함수 칸 진단이다.
                    try
                    {
                        ResolveKind(slot);
                    }
                    catch (MetadataException error) when (error.Code is not ("RMC2704" or "RMC2802"))
                    {
                        throw Unsupported("is not a reflected value type a call frame can hold (" + error.Message + ")");
                    }

                    if (slot.IsStaticArray || slot.HoldsInstancedContent || slot.IsObjectReferenceFieldKind ||
                        slot.Kind == "ObjectReference" || slot.KeyKind == "ObjectReference")
                    {
                        throw Unsupported("cannot live in a call frame");
                    }

                    if (slot.IsCounted)
                    {
                        slot.MaxElements = ArrayRules.DefaultMaxElements;
                    }
                }
            }

            // NATIVE 멤버의 직접 타입이 리플렉션 struct면 생성 코드가 그 struct의 형질로 RMC2205·2206을 한 번 더 확인한다.
            foreach (NativeMemberModel native in model.NativeMembers)
            {
                // 이벤트는 ROCKS_PROPERTY로만 둔다(저장·Sparks·도구가 보지 못하는 이벤트를 막는다 — ED14).
                if (EventRules.Mentions(native.Spelling))
                {
                    throw new MetadataException($"{model.Name}::{native.Name}: an Event member must be declared with ROCKS_PROPERTY, not ROCKS_NATIVE", "RMC2801",
                        EventRules.Hint).At(native.Site);
                }

                // C 배열 멤버는 모든 차원을 벗긴 원소로 본다(StaticArrayProbe — `RefStruct cache[2]`도 원소 struct 형질로 확인한다).
                native.Struct = ValueType(ClangAstParser.CleanType(native.ElementSpelling ?? native.Spelling), true, model.Name, native.Site)?.Name;
            }
        }

        // 필드 목록은 상속 포함 안정 ID 순이다. 4096개 이하, 도구 이름은 대소문자 무시로 유일하다(RMC2203).
        List<FieldModel> BuildFields(ClassModel model, IEnumerable<FieldModel> inherited)
        {
            List<FieldModel> fields = inherited.Concat(model.OwnFields).OrderBy(field => field.Id, StringComparer.Ordinal).ToList();
            if (fields.Count > 4096)
            {
                throw new MetadataException($"{model.Name}: {(model.IsStruct ? "" : "inherited ")}field count exceeds 4096",
                    hint: "Split the type; a reflected class (including inherited fields) or struct has at most 4096 fields.").At(model.Site);
            }

            Dictionary<string, FieldModel> toolNames = new(StringComparer.OrdinalIgnoreCase);
            foreach (FieldModel field in fields)
            {
                if (!toolNames.TryAdd(field.EffectiveToolName, field))
                {
                    FieldModel other = toolNames[field.EffectiveToolName];
                    // import 필드의 위치는 descriptor이므로 이 모듈 쪽 필드 위치로 보고한다.
                    SourceSite site = model.OwnFields.Contains(field) ? field.Site : model.OwnFields.Contains(other) ? other.Site : model.Site;
                    throw new MetadataException($"{model.Name}: tool name '{field.EffectiveToolName}' of {field.Owner}::{field.Name} collides with {other.Owner}::{other.Name} (case-insensitive)",
                        "RMC2203", "Give the field a distinct Name=\"...\" specifier; tool names are unique per type including inherited fields.").At(site);
                }
            }

            return fields;
        }

        // Packed는 잎이 모두 숫자인 struct의 Array에만 쓴다(RMC2215 — Docs/Design/PackedStructArray.ko.md 2.2절, 런타임 등록과 같은 규칙).
        // 저장마다 빠질 수 있는 멤버도 거부해 구성이 타입마다 하나가 되게 한다.
        void CheckPacked(FieldModel field)
        {
            if (!field.Spec.Packed)
            {
                return;
            }

            string symbol = $"{field.Owner}::{field.Name}";
            if (!field.IsArray || field.ElementKind != "Struct")
            {
                throw new MetadataException($"{symbol}: Packed applies only to an Array of reflected structs", "RMC2215",
                    "Remove Packed; numeric arrays are already stored contiguously and other containers have no packed form.").At(field.Site);
            }

            int nodes = 0;
            Visit(field.Reference!);

            void Visit(string name)
            {
                ClassModel element = Find(name);
                if (element.Fields.Count == 0)
                {
                    throw Reject($"struct {name} has no reflected members");
                }

                foreach (FieldModel member in element.Fields)
                {
                    string at = $"{name}::{member.Name}";
                    string? flag = member.Spec.Transient ? "Transient" : member.Spec.EditorOnly ? "EditorOnly"
                        : member.Spec.DuplicateTransient ? "DuplicateTransient"
                        : member.Spec.NonTryoutDuplicateTransient ? "NonTryoutDuplicateTransient" : null;
                    if (flag is not null)
                    {
                        throw Reject($"{at} is {flag}");
                    }

                    if (++nodes > StructRules.MaxPackedNodes)
                    {
                        throw Reject($"the element has more than {StructRules.MaxPackedNodes} members");
                    }

                    if (member.IsStruct)
                    {
                        Visit(member.Reference!);
                    }
                    else if (member.Kind is not ("Bool" or "Int8" or "Int16" or "Int32" or "Int64" or "UInt8" or "UInt16" or "UInt32" or "UInt64" or
                             "Enum" or "Float32" or "Float64"))
                    {
                        throw Reject($"{at} is not a number, bool, enum or struct of them");
                    }
                }
            }

            MetadataException Reject(string reason) => new MetadataException($"{symbol}: Packed cannot store {field.Reference}: {reason}", "RMC2215",
                "Packed stores one shared layout and raw numbers for every element, like BulkSerialize. Remove Packed, or keep only always-saved " +
                "numeric members in the element struct.").At(field.Site);
        }

        // 이 모듈 배열 필드의 C++ 철자 컨테이너가 원소 종류·원소 struct 형질로 정해지는 파생 컨테이너와 같아야 한다(RMC2304):
        // Array<ObjectRef<T>>는 ObjectRefArray<T>, 참조 struct 원소는 StructRefArray<S>(noexcept 이동을 직접 정의해 Clang의
        // Array static_assert를 지나는 Array<참조 struct>도 여기서 막는다), 참조 없는 struct 원소는 Array<S>다. StructRefArray의
        // 원소 struct는 Registry 컨테이너를 (중첩까지) 담지 않는다(원소 블록이 owner 저장소 밖이다).
        void CheckContainer(FieldModel field)
        {
            if (!field.IsArray || field.SpelledContainer is null)
            {
                return;
            }

            string symbol = $"{field.Owner}::{field.Name}";
            string derived = field.ContainerOf(Find)!;
            // 참조 struct 원소가 Registry 컨테이너를 담으면 어느 컨테이너로도 쓸 수 없으므로 철자 불일치보다 먼저 알린다(StructRefArray로
            // 바꾸라는 안내가 다음 실행에서 다시 실패하지 않게).
            if (derived == ArrayRules.StructRefArray && Find(field.Reference!).ContainsReferenceArray)
            {
                throw new MetadataException($"{symbol}: {field.SpelledContainer} element struct {field.Reference} holds ObjectRefArray, StructRefArray or ObjectRefMap members", "RMC2304",
                    "Keep reference containers out of array element structs (directly or nested); store them in the owning class instead.").At(field.Site);
            }

            if (derived != field.SpelledContainer)
            {
                string reason = derived switch
                {
                    ArrayRules.ObjectRefArray => $"object reference elements '{field.ElementSpelling}' need rocks::ObjectRefArray<T>",
                    ArrayRules.StructRefArray => $"element struct {field.Reference} holds strong object references and needs rocks::StructRefArray<S>",
                    _ => $"element struct {field.Reference} holds no strong object references and needs rocks::Array<S>"
                };
                throw new MetadataException($"{symbol}: {field.SpelledContainer} element '{field.ElementSpelling}' cannot be used: {reason}", "RMC2304",
                    ArrayRules.ElementHint).At(field.Site);
            }
        }

        // Optional<S>의 S는 값 struct다(강한 참조를 담는 struct는 null이 이미 "없음"이고 Optional 안의 간선은 GC·관찰자 계수가 따라가지
        // 않는다 — RMC2306, 런타임 등록도 거부한다). S의 형질을 계산한 뒤에 본다.
        void CheckOptional(FieldModel field)
        {
            if (field.IsOptional && field.StructTarget && Find(field.Reference!).ContainsStrongReference)
            {
                throw new MetadataException($"{field.Owner}::{field.Name}: Optional inner struct {field.Reference} holds strong object references", "RMC2306",
                    OptionalRules.InnerHint).At(field.Site);
            }
        }

        // 정적 배열의 원소 struct는 Registry 컨테이너(ObjectRefArray·StructRefArray·ObjectRefMap — 중첩 포함)를 담지 않는다(RMC2307 — 런타임
        // 등록도 거부한다, Docs/Design/ReflectionExtensions.ko.md 8절 "구현(B9g)에서 정한 점"). 참조 struct 원소는 받는다. 원소 struct의
        // 형질을 계산한 뒤에 본다.
        void CheckStaticArray(FieldModel field)
        {
            if (field.IsStaticArray && field.StructTarget && Find(field.Reference!).ContainsReferenceArray)
            {
                throw new MetadataException($"{field.Owner}::{field.Name}: static array element struct {field.Reference} holds ObjectRefArray, StructRefArray or ObjectRefMap members", "RMC2307",
                    "Keep reference containers out of static array element structs (directly or nested); store them in the owning class instead.").At(field.Site);
            }
        }

        // InstancedStruct<Base>의 Base(리플렉션 B9k)는 담을 수 있는 struct여야 하고(강한 참조·Registry 컨테이너·InstancedStruct·Required·
        // WorldOnly 소유자 요구 없음 — RMC2308) struct 멤버 자리면 1 + Base 깊이가 MaxStructDepth 이하여야 한다(RMC2303 — 그 struct가 최상위
        // 필드일 때의 위치 깊이 합, 더 깊은 자리는 런타임 깊이 합 규칙이 본다). Base의 형질을 계산한 뒤에 본다.
        void CheckInstanced(ClassModel owner, FieldModel field)
        {
            if (field.TargetKind != "InstancedStruct" || field.Reference is null)
            {
                return;
            }

            ClassModel baseStruct = Find(field.Reference);
            if (baseStruct.ContainsStrongReference || baseStruct.ContainsReferenceArray || ContainsInstancedStructTrait(baseStruct, Find) ||
                ContainsRequiredTrait(baseStruct, Find) || baseStruct.RequiresWorldOnlyOwner)
            {
                throw new MetadataException($"{field.Owner}::{field.Name}: InstancedStruct base {baseStruct.Name} cannot be held (strong references, reference containers, InstancedStruct or Required members)", "RMC2308",
                    "Use a plain value ROCKS_STRUCT as the InstancedStruct base.").At(field.Site);
            }

            if (owner.IsStruct && 1 + baseStruct.Depth > StructRules.MaxDepth)
            {
                throw new MetadataException($"{field.Owner}::{field.Name}: InstancedStruct base {baseStruct.Name} nesting depth {1 + baseStruct.Depth} exceeds {StructRules.MaxDepth}", "RMC2303",
                    "Flatten the base struct or hold the InstancedStruct in a class field.").At(field.Site);
            }
        }

        // Map 값 struct는 값 struct다(강한 참조를 담는 struct는 ObjectRefMap·인라인 struct 멤버로 둔다 — RMC2305, 런타임 등록도 거부한다).
        // 값 struct의 형질을 계산한 뒤에 본다.
        void CheckMap(FieldModel field)
        {
            if (field.IsMap && field.StructTarget && Find(field.Reference!).ContainsStrongReference)
            {
                throw new MetadataException($"{field.Owner}::{field.Name}: map value struct {field.Reference} holds strong object references", "RMC2305",
                    MapRules.Hint).At(field.Site);
            }
        }

        // struct: 필드 목록 → 순환·깊이(DFS, Order·생성 전 — PROPERTY struct 멤버·struct 원소 배열 멤버·Optional<struct> 멤버) → 순위
        // (PROPERTY·NATIVE struct 멤버와 원소·내부 struct) → 형질(쓰는 struct가 먼저 계산되도록 순위 순)·컨테이너 대조.
        ClassModel[] structs = classes.Values.Where(model => model.IsStruct).OrderBy(model => model.Name, StringComparer.Ordinal).ToArray();
        // struct 상속(리플렉션 B9k)은 base 필드를 펼친다: base(이 모듈이면 먼저 만든다, import면 descriptor의 상속 포함 전체 필드)
        // 필드 + 자기 필드이고 Atomic과 NetInput은 base에서 상속된다.
        HashSet<string> builtStructs = new(StringComparer.Ordinal);
        HashSet<string> buildingStructs = new(StringComparer.Ordinal);
        void BuildStruct(ClassModel model)
        {
            if (builtStructs.Contains(model.Name))
            {
                return;
            }

            if (!buildingStructs.Add(model.Name))
            {
                throw new MetadataException($"{model.Name}: struct inheritance cycle", "RMC2301").At(model.Site);
            }

            List<FieldModel> inherited = [];
            if (model.Base.Length != 0)
            {
                ClassModel baseModel = classes.TryGetValue(model.Base, out ClassModel? ownBase) ? ownBase : imported[model.Base];
                if (ownBase is not null)
                {
                    BuildStruct(ownBase);
                }

                inherited.AddRange(baseModel.Fields);
                model.Atomic |= baseModel.Atomic;
                model.NetInput |= baseModel.NetInput;
            }

            model.Fields = BuildFields(model, inherited);
            buildingStructs.Remove(model.Name);
            builtStructs.Add(model.Name);
        }

        foreach (ClassModel model in structs)
        {
            BuildStruct(model);
        }

        ComputeDepths(structs, Find);
        ComputeRanks(structs, classes);
        ClassModel[] orderedStructs = structs.OrderBy(model => model.Rank).ThenBy(model => model.Name, StringComparer.Ordinal).ToArray();
        foreach (ClassModel model in orderedStructs)
        {
            // Transient 참조도 GC가 추적하므로 강한 참조로 센다. ObjectRefArray·ObjectRefMap 필드와 참조 struct 원소
            // 배열(StructRefArray)도 강한 참조다.
            model.ContainsStrongReference = model.Fields.Any(field => field.IsObjectReferenceFieldKind || (field.StructTarget && Find(field.Reference!).ContainsStrongReference));
            // NATIVE 멤버의 WorldOnly 소유자 형질은 struct에서는 오류가 아니라 형질로 전파된다(Docs/Design/
            // ReflectionFoundations.ko.md 2.4절). 원소 struct의 형질도 전파된다.
            model.RequiresWorldOnlyOwner = model.WorldOnlyNatives.Count != 0 ||
                model.Fields.Any(field => field.StructTarget && Find(field.Reference!).RequiresWorldOnlyOwner) ||
                model.NativeMembers.Any(native => native.Struct is not null && Find(native.Struct).RequiresWorldOnlyOwner) ||
                (model.Base.Length != 0 && Find(model.Base).RequiresWorldOnlyOwner); // base의 NATIVE 멤버 형질도 상속된다(리플렉션 B9k)
            model.ContainsReferenceArray = ContainsReferenceArray(model, Find);
            // 설정 struct는 값이다(설정 계층이 리플렉션 struct 값 대상으로 읽는다 — Docs/Design/ConfigSystem.ko.md 7절). 강한 참조를 담으면
            // 값 대상이 될 수 없다.
            if (model.IsSettings && (model.ContainsStrongReference || model.ContainsReferenceArray))
            {
                throw new MetadataException($"{model.Name}: a Settings struct cannot hold strong object references or reference arrays", "RMC2210",
                    "Settings structs are plain values read from config files; refer to assets by SoftObjectRef or AssetId instead.").At(model.Site);
            }

            // 검증 hook(Docs/Design/CurveData/README.ko.md 9.1절)은 순수 함수라 Registry를 읽지 못하고, 리플렉션 쓰기는 hook struct를 통째로
            // 복사해 검증한 뒤 게시한다. 그래서 hook struct는 참조 없는 값이어야 한다.
            if (model.HasValidate && (model.ContainsStrongReference || model.ContainsReferenceArray))
            {
                throw new MetadataException($"{model.Name}: a struct with a Validate hook cannot hold strong object references or reference arrays", "RMC2309",
                    "Keep validated structs plain values; validate reference-holding data where it is used instead.").At(model.ValidateSite ?? model.Site);
            }

            foreach (FieldModel field in model.OwnFields)
            {
                CheckOptional(field);
                CheckMap(field);
                CheckStaticArray(field);
                CheckContainer(field);
                CheckPacked(field);
                CheckInstanced(model, field);
                // struct 멤버에는 setter가 없으므로 ReadOnly와 ScriptWritable을 함께 쓸 수 없다(RMC2603 — 클래스 필드는 CheckAccessors).
                if (field.Spec.ScriptWritable && field.Spec.ReadOnly)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: a ReadOnly field without a ROCKS_SETTER cannot be ScriptWritable", "RMC2603",
                        "Reflection writes refuse ReadOnly fields without a setter; use ScriptReadOnly or remove ReadOnly.").At(field.Site);
                }
            }
        }

        foreach (ClassModel model in classes.Values.Where(model => model.IsClass).OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            foreach (FieldModel field in model.OwnFields)
            {
                CheckOptional(field);
                CheckMap(field);
                CheckStaticArray(field);
                CheckContainer(field);
                CheckPacked(field);
                CheckInstanced(model, field);
            }

            CheckAccessors(model);
            CheckCheatStructs(model);
        }

        // 치트의 struct 매개변수는 강한 참조·참조 배열이 없어야 한다(CVarSystem 24.2절 RMC2707 — 콘솔 인자는 AssignmentTarget::Value 대입
        // 묶음이라 참조를 담은 struct를 받지 않는다). struct 형질은 위 struct 순회가 채운 뒤에 본다.
        void CheckCheatStructs(ClassModel model)
        {
            foreach (FunctionModel function in model.Functions.Where(function => function.Spec.Cheat))
            {
                foreach (FieldModel slot in function.Parameters.Where(slot => slot.StructTarget && slot.Reference is not null))
                {
                    ClassModel structure = Find(slot.Reference!);
                    if (structure.ContainsStrongReference || structure.ContainsReferenceArray)
                    {
                        throw new MetadataException($"{function.Owner}::{function.Name}: parameter '{slot.Name}' struct {structure.Name} holds object references " +
                            "and cannot be read from the console", "RMC2707",
                            "Cheat struct parameters are plain values; pass an AssetId or Name instead of an object reference.").At(function.Site);
                    }
                }
            }
        }

        // 생성 setter·getter의 대상과 Apply 지정자다(Docs/Design/ChangeNotification.ko.md CN-D13 — RMC2903·RMC2904). 대상은 그 클래스가 선언한
        // PROPERTY 필드이고, setter는 이벤트·bitfield·Registry 참조를 담는 필드(사본을 만들 수 없다 — Registry API로 제자리에 쓴다)에 쓸 수
        // 없다. Apply는 setter가 있는 필드만 받는다(리플렉션 쓰기는 setter를 거칠 때만 Apply를 부른다).
        void CheckAccessors(ClassModel model)
        {
            HashSet<(string Field, bool Setter)> seen = [];
            foreach (AccessorModel accessor in model.Accessors)
            {
                string macro = accessor.Setter ? "ROCKS_SETTER" : "ROCKS_GETTER";
                string symbol = $"{model.Name}::{accessor.Name}";
                FieldModel? field = model.OwnFields.FirstOrDefault(own => own.Name == accessor.Field);
                if (field is null)
                {
                    string why = model.NativeMembers.Any(native => native.Name == accessor.Field) ? "is a ROCKS_NATIVE member"
                        : model.Fields.Any(any => any.Name == accessor.Field) ? "is inherited from a base class" : "is not a field of the class";
                    throw new MetadataException($"{symbol}: {macro} target '{accessor.Field}' {why}", "RMC2903",
                        $"{macro} names a ROCKS_PROPERTY field declared by the same class; put the setter or getter on the class that declares the field.").At(accessor.Site);
                }

                if (!seen.Add((accessor.Field, accessor.Setter)))
                {
                    throw new MetadataException($"{symbol}: field '{accessor.Field}' already has a {macro}", "RMC2903",
                        $"Keep one {macro} per field; reflection, path and edit writes call exactly one setter.").At(accessor.Site);
                }

                string? refused = field.IsEvent ? "an Event field" : field.Bitfield ? "a bitfield" : null;
                if (refused is null && accessor.Setter && (field.IsObjectReferenceFieldKind || field.IsRegistryContainer(Find) ||
                    (field.StructTarget && Find(field.Reference!).ContainsStrongReference)))
                {
                    refused = "a field that holds Registry references (ObjectRef, ObjectRefArray, ObjectRefMap, StructRefArray or a reference struct)";
                }

                if (refused is not null)
                {
                    throw new MetadataException($"{symbol}: {macro} cannot target {refused}", "RMC2903",
                        field.IsEvent ? "Events are not values; bind them with ScriptAssignable or the event API."
                        : field.Bitfield ? "A bitfield has no member pointer; write it in code and announce it with ObjectRegistry::Notify."
                        : "Registry reference fields are written in place through the ObjectRegistry API, which also announces Notify fields.").At(accessor.Site);
                }
            }

            // 리플렉션 ReadOnly 필드는 setter 없이 ScriptWritable일 수 없다(Docs/Design/SparksBinding.ko.md B1 — setter가 있으면 리플렉션 쓰기가
            // setter로 가서 ReadOnly가 막지 않는다, ChangeNotification CN-D14).
            foreach (FieldModel field in model.OwnFields.Where(own => own.Spec.ScriptWritable && own.Spec.ReadOnly && !seen.Contains((own.Name, true))))
            {
                throw new MetadataException($"{field.Owner}::{field.Name}: a ReadOnly field without a ROCKS_SETTER cannot be ScriptWritable", "RMC2603",
                    "Reflection writes refuse ReadOnly fields without a setter; use ScriptReadOnly, remove ReadOnly, or declare ROCKS_SETTER for the field.").At(field.Site);
            }

            // Getter의 대상이다(CN-D25 — RMC2905): 이벤트·bitfield·Registry 참조를 담는 필드(상자에 담을 수 없다)는 거부한다. setter 유무는
            // 묻지 않는다(setter 없는 getter 필드의 변경은 getter 값 상자에서 연산해 메모리에 붙인다 — UE와 같다).
            foreach (FieldModel field in model.OwnFields.Where(own => own.Spec.Getter.Length != 0))
            {
                string? refused = field.IsEvent ? "an Event field" : field.Bitfield ? "a bitfield"
                    : field.IsObjectReferenceFieldKind || field.IsRegistryContainer(Find) || (field.StructTarget && Find(field.Reference!).ContainsStrongReference)
                        ? "a field that holds Registry references (ObjectRef, ObjectRefArray, ObjectRefMap, StructRefArray or a reference struct)" : null;
                if (refused is not null)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: Getter cannot target {refused}", "RMC2905",
                        field.IsEvent ? "Events are not values; bind them with ScriptAssignable or the event API."
                        : field.Bitfield ? "A bitfield has no member pointer; read it in code."
                        : "Registry reference fields cannot be copied into a detached value; read the reference through the field itself.").At(field.Site);
                }
            }

            foreach (FieldModel field in model.OwnFields.Where(own => own.Spec.Apply.Length != 0))
            {
                if (!seen.Contains((field.Name, true)))
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: Apply needs a ROCKS_SETTER for the field", "RMC2904",
                        "Declare ROCKS_SETTER(SetName, field) after the field; the generated setter calls the Apply method after a change.").At(field.Site);
                }
            }
        }

        // name이 ancestor 자신이거나 base 사슬에 ancestor가 있는지다(이 모듈과 import 클래스 — Within 상속 판정, 리플렉션 B9h2). rocks::Object는
        // 클래스 표에 없지만 모든 리플렉션 클래스의 base다.
        bool DerivesFrom(string name, string ancestor)
        {
            if (ancestor == "rocks::Object")
            {
                return true;
            }

            for (string? current = name; current is not null && current != "rocks::Object";)
            {
                if (current == ancestor)
                {
                    return true;
                }

                current = classes.TryGetValue(current, out ClassModel? own) ? own.Base : imported.GetValueOrDefault(current)?.Base;
            }

            return false;
        }

        List<ClassModel> ordered = [];
        HashSet<string> visiting = new(StringComparer.Ordinal);
        HashSet<string> visited = new(StringComparer.Ordinal);
        void Order(ClassModel model)
        {
            if (visited.Contains(model.Name))
            {
                return;
            }

            if (!visiting.Add(model.Name))
            {
                throw new MetadataException($"{model.Name}: inheritance cycle").At(model.Site);
            }

            List<FieldModel> inherited = [];
            if (model.Base != "rocks::Object")
            {
                ClassModel baseModel;
                if (classes.TryGetValue(model.Base, out ClassModel? ownBase))
                {
                    Order(ownBase);
                    baseModel = ownBase;
                }
                else
                {
                    baseModel = imported[model.Base]; // import 타입의 Fields는 상속 포함 전체다
                    // 다른 모듈의 기반과 그 위 조상(rocks::Object 아래까지)은 클래스 전체를 export해야 한다(BS8d3 — 파생 클래스가 기반 사슬의
                    // 생성자·소멸자·out-of-line 가상 함수를 링크한다, Modular에서 export가 없으면 링크 오류). import 조상은 모두 descriptor에 있다.
                    for (ClassModel? ancestor = baseModel; ancestor is not null;
                         ancestor = ancestor.Base == "rocks::Object" ? null : imported.GetValueOrDefault(ancestor.Base))
                    {
                        if (!ancestor.Exported)
                        {
                            string macro = "ROCKS_" + ancestor.Module.ToUpperInvariant() + "_API";
                            throw new MetadataException($"{model.Name}: base {ancestor.Name} is defined in module {ancestor.Module} without a class-level " +
                                $"export, but a derived class in another module links its constructor, destructor and virtual functions", "RMC2002",
                                $"Export the whole base class in its declaration: class {macro} {ancestor.Name.Split("::")[^1]} ... (Docs/Design/BuildTargets section 3.8 BS8d3).")
                                .At(model.Site);
                        }
                    }
                }

                inherited.AddRange(baseModel.Fields);
                // WorldOnly는 상속된다(파생에 다시 쓰지 않아도 된다).
                model.WorldOnly |= baseModel.WorldOnly;
                // Transient·Deprecated도 상속된다(끄는 지정자는 없다 — 리플렉션 B9h2).
                model.Transient |= baseModel.Transient;
                model.Deprecated |= baseModel.Deprecated;
                // EditorOnly도 상속된다(에셋 A4e2a — UE IsEditorOnly 재정의를 파생이 물려받는 것과 같다).
                model.EditorOnly |= baseModel.EditorOnly;
                model.NoDefaultRoot |= baseModel.NoDefaultRoot;
                model.Within = baseModel.Within;
                model.WithinId = baseModel.WithinId;
            }

            // Within(리플렉션 B9h2): 지정하면 리플렉션 클래스여야 하고(RMC2003) base의 Within이 있으면 그 클래스 또는 파생이어야 한다
            // (RMC2208). 지정하지 않으면 base의 것을 이어받는다. 자기 자신을 Within으로 둘 수 있다(UE와 같다).
            if (model.WithinResolved is string within)
            {
                string resolved = within == model.Name ? within : Resolve(within, model.Name, model.Site);
                if (resolved == "rocks::Object")
                {
                    throw new MetadataException($"{model.Name}: Within must be a reflected class, not rocks::Object", "RMC2208",
                        "Remove Within (every Outer is an Object) or name the reflected class every Outer must be.").At(model.Site);
                }

                if (model.Within is string baseWithin && !DerivesFrom(resolved, baseWithin))
                {
                    throw new MetadataException($"{model.Name}: Within {resolved} must be {baseWithin} or derive from it (the base class Within)", "RMC2208",
                        "A derived class can only narrow the Within of its base; name the base Within class or one of its subclasses.").At(model.Site);
                }

                model.Within = resolved;
                model.WithinId = resolved == model.Name ? model.Id : Find(resolved).Id;
            }

            model.Fields = BuildFields(model, inherited);

            // WorldOnly 소유자 형질을 담는 NATIVE 멤버는 WorldOnly 클래스(상속 포함)에만 둔다(RMC2206).
            foreach ((string symbol, string path, SourceSite site) in model.WorldOnlyNatives)
            {
                if (!model.WorldOnly)
                {
                    throw new MetadataException($"{symbol}: NATIVE member requires a WorldOnly owner ({path})", "RMC2206",
                        "Mark the class ROCKS_CLASS(WorldOnly) or move the member to a World-side type.").At(site);
                }
            }

            // 그 형질을 가진 struct를 (상속 필드·원소 struct·NATIVE 멤버 포함) 담는 클래스도 WorldOnly여야 한다(RMC2206).
            FieldModel? worldOnlyField = model.WorldOnly ? null
                : model.Fields.FirstOrDefault(field => field.StructTarget && Find(field.Reference!).RequiresWorldOnlyOwner);
            if (worldOnlyField is not null)
            {
                throw new MetadataException($"{worldOnlyField.Owner}::{worldOnlyField.Name}: struct {worldOnlyField.Reference} requires a WorldOnly owner", "RMC2206",
                    "Mark the class ROCKS_CLASS(WorldOnly) or move the struct field to a World-side type.")
                    .At(model.OwnFields.Contains(worldOnlyField) ? worldOnlyField.Site : model.Site);
            }

            NativeMemberModel? worldOnlyNative = model.WorldOnly ? null
                : model.NativeMembers.FirstOrDefault(native => native.Struct is not null && Find(native.Struct).RequiresWorldOnlyOwner);
            if (worldOnlyNative is not null)
            {
                throw new MetadataException($"{model.Name}::{worldOnlyNative.Name}: NATIVE member struct {worldOnlyNative.Struct} requires a WorldOnly owner", "RMC2206",
                    "Mark the class ROCKS_CLASS(WorldOnly) or move the member to a World-side type.").At(worldOnlyNative.Site);
            }

            // 상속 subobject 교체 형(Docs/Design/Prefab 16.40절)을 리플렉션 클래스로 확정하고, 이 모듈 클래스면 소유 클래스보다 먼저
            // 등록한다(등록이 테이블의 모든 형 레코드를 의존으로 잡는다 — 교체 형은 파생 클래스의 필드가 아니라 아래 필드 방문에 걸리지 않는다).
            if (model.SubobjectClassResolved.Count != model.SubobjectClassSpellings.Count)
            {
                throw new MetadataException($"{model.Name}: the front end did not resolve every SubobjectClass type spelling", "RMC2001",
                    "Use the supported Clang/toolchain or header front end; every SubobjectClass entry must be resolved before validation.").At(model.Site);
            }

            // 리플렉션되지 않은 교체 형과 리플렉션 struct·enum은 두 앞단이 같은 코드(RMC3002 — Clang 별칭 probe 실패와 같다)를 내도록
            // Resolve(RMC2003) 전에 거부한다.
            foreach (string name in model.SubobjectClassResolved)
            {
                string bare = name.StartsWith("::", StringComparison.Ordinal) ? name[2..] : name;
                ClassModel? found = classes.TryGetValue(bare, out ClassModel? own) ? own : imported.GetValueOrDefault(bare);
                if (found is null || found.IsStruct || found.IsEnum)
                {
                    throw new MetadataException($"{model.Name}: SubobjectClass type '{name}' is not a reflected class in this module or its imported dependencies",
                        "RMC3002", "Name a reflected component class with its fully qualified spelling, e.g. SubobjectClass(body = \"::ns::DerivedComponent\").")
                        .At(model.Site);
                }
            }

            model.SubobjectClassTypes = [.. model.SubobjectClassResolved.Select(name => Resolve(name, model.Name, model.Site))];
            foreach (string target in model.SubobjectClassTypes)
            {
                if (classes.TryGetValue(target, out ClassModel? replacement) && !replacement.IsStruct && !replacement.IsEnum && !visiting.Contains(target))
                {
                    Order(replacement);
                }
            }

            // 선언 subobject 타입(이 모듈 클래스)은 소유 클래스보다 먼저 등록한다(Docs/Design/Prefab 10.6절 —
            // 등록이 subobject 타입 레코드를 의존으로 잡는다, struct 필드 타입과 같다).
            foreach (FieldModel field in model.OwnFields.Where(field => field.Spec.Subobject))
            {
                // 방문 중인 타입(자기 자신·조상 사슬)은 건너뛴다 — 잘못된 subobject 타입은 ResolveSubobjects가 RMC3002로 거부한다.
                if (field.Reference is string target && classes.TryGetValue(target, out ClassModel? subobjectType) && !subobjectType.IsStruct &&
                    !subobjectType.IsEnum && !visiting.Contains(target))
                {
                    Order(subobjectType);
                }
            }

            visiting.Remove(model.Name);
            visited.Add(model.Name);
            ordered.Add(model);
        }

        CheckTypeToolNames(classes, imported);

        // enum은 그 enum을 쓰는 타입보다, struct는 그 struct를 쓰는 struct·클래스보다 먼저 등록해야 하므로 앞에 둔다.
        // struct는 깊이 순(멤버 struct가 먼저)이고 같은 깊이는 이름 순이다.
        ordered.AddRange(classes.Values.Where(model => model.IsEnum).OrderBy(model => model.Name, StringComparer.Ordinal));
        ordered.AddRange(orderedStructs);
        // interface는 struct 다음, 클래스 전에 base interface 먼저 등록한다(IR-D3 — 등록이 base를 의존으로 잡는다).
        HashSet<string> placedInterfaces = new(StringComparer.Ordinal);
        void PlaceInterface(ClassModel model)
        {
            if (!placedInterfaces.Add(model.Name))
            {
                return;
            }

            if (model.Base.Length != 0)
            {
                if (classes.TryGetValue(model.Base, out ClassModel? baseInterface))
                {
                    PlaceInterface(baseInterface);
                }

                // EditorOnly·NativeOnly는 base interface에서 상속된다(IR-D2 — 등록이 빠진 상속을 거부하고, NativeOnly base의 리플렉션하지
                // 않은 순수 가상을 파생 구현자도 떠안는다).
                ClassModel parent = Find(model.Base);
                model.EditorOnly |= parent.EditorOnly;
                model.NativeOnly |= parent.NativeOnly;
            }

            // EditorOnly가 아닌 interface의 EditorOnly 함수는 게임·에디터 빌드의 slot 번호를 다르게 만든다(IF1c — RMC3303).
            if (!model.EditorOnly && model.Functions.FirstOrDefault(function => function.Spec.EditorOnly) is FunctionModel editorOnly)
            {
                throw new MetadataException($"{model.Name}::{editorOnly.Name}: an EditorOnly function needs an EditorOnly interface", "RMC3303",
                    "Interface slots must match in every build; make the whole interface EditorOnly or drop EditorOnly from the function.").At(editorOnly.Site);
            }

            ordered.Add(model);
        }

        foreach (ClassModel model in classes.Values.Where(model => model.IsInterface).OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            PlaceInterface(model);
        }

        foreach (ClassModel model in classes.Values.Where(model => model.IsClass).OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            Order(model);
        }

        ResolveSubobjects(ordered, Find, DerivesFrom);

        // interface 구현 테이블(Docs/Design/InterfaceReflection.ko.md IR-D4·IR-D10): base 클래스 테이블 뒤에 자기 base 목록의 interface마다 조상
        // interface를 뿌리부터 그 interface까지 싣는다. 같은 interface가 두 번이면 C++ 하위 객체가 둘이라 static_cast가 모호하다(RMC3308).
        // base 클래스가 먼저 배치되므로(ordered) 그 테이블이 이미 정해져 있다(import base는 descriptor가 준다).
        foreach (ClassModel model in ordered.Where(type => type.IsClass))
        {
            List<string> table = model.Base == "rocks::Object" ? [] : [.. Find(model.Base).Interfaces];
            foreach (string spelling in model.InterfaceBaseSpellings)
            {
                string resolved = ResolveType(spelling, model.Name, model.Site);
                ClassModel? target = resolved == "rocks::Object" ? null : Find(resolved);
                if (target is not { IsInterface: true })
                {
                    throw new MetadataException($"{model.Name}: base '{resolved}' after the reflected data base is not a ROCKS_INTERFACE", "RMC3307",
                        "Only the first base is the data base; every later base must be a reflected interface: class C : public Base, public IFoo.").At(model.Site);
                }

                if (target.EditorOnly && !model.EditorOnly)
                {
                    throw new MetadataException($"{model.Name}: implements the EditorOnly interface {target.Name} but is not EditorOnly", "RMC3309",
                        "Builds without editor data drop EditorOnly interfaces; mark the class ROCKS_CLASS(EditorOnly) or implement a non-EditorOnly interface.").At(model.Site);
                }

                List<string> chain = [];
                for (ClassModel? link = target; link is not null; link = link.Base.Length == 0 ? null : Find(link.Base))
                {
                    chain.Insert(0, link.Name);
                }

                foreach (string name in chain)
                {
                    if (table.Contains(name, StringComparer.Ordinal))
                    {
                        string via = name != target.Name ? $" (through the base interface chain of {target.Name})" : "";
                        throw new MetadataException($"{model.Name}: implements the interface {name} twice{via}", "RMC3308",
                            "Each interface is implemented once per class: drop the repeated base (a base class or a derived interface already brings it).").At(model.Site);
                    }

                    table.Add(name);
                }
            }

            if (table.Count > MaxClassInterfaces)
            {
                throw new MetadataException($"{model.Name}: implements {table.Count} interfaces including inherited ones; the limit is {MaxClassInterfaces}", "RMC3307",
                    "Implement fewer interfaces (TypeRegistry MaxClassInterfaces).").At(model.Site);
            }

            model.Interfaces = table;

            // 구현 interface 함수(IF1c — Docs/Design/InterfaceReflection.ko.md 8절): 구현한 interface들의 함수 실효 이름은 서로 겹치지 않고
            // (RMC3312 — 이름 조회가 모호하다), 그 이름과 같은 클래스(기반 사슬 포함) 리플렉션 함수는 같은 C++ 이름의 override이고 실효
            // 이름을 바꾸지 않는다(RMC3311 — 시그니처는 생성 static_assert가 본다).
            Dictionary<string, (string Interface, FunctionModel Function)> provided = new(StringComparer.OrdinalIgnoreCase);
            foreach (string name in table)
            {
                foreach (FunctionModel function in Find(name).Functions)
                {
                    if (!provided.TryAdd(function.EffectiveToolName, (name, function)))
                    {
                        throw new MetadataException($"{model.Name}: the interfaces {provided[function.EffectiveToolName].Interface} and {name} both declare the function " +
                            $"'{function.EffectiveToolName}'", "RMC3312",
                            "Implement interfaces whose reflected functions have distinct names (Name = \"...\" renames one), so name lookups stay unambiguous.").At(model.Site);
                    }
                }
            }

            for (ClassModel? link = provided.Count == 0 ? null : model; link is not null;
                 link = link.Base == "rocks::Object" ? null : Find(link.Base))
            {
                foreach (FunctionModel function in link.Functions)
                {
                    (string Interface, FunctionModel Function)? match = provided.TryGetValue(function.EffectiveToolName, out var byToolName) ? byToolName
                        : provided.Values.Where(entry => entry.Function.Name == function.Name).Select(entry => ((string, FunctionModel)?)entry).FirstOrDefault();
                    // 기반 클래스의 함수는 그 기반이 같은 interface를 구현할 때만 override다(구현하지 않는 기반의 같은 이름 함수는 이름
                    // 조회에서 interface 함수를 가로챈다).
                    if (match is { } found && (found.Function.Name != function.Name ||
                        !string.Equals(found.Function.EffectiveToolName, function.EffectiveToolName, StringComparison.OrdinalIgnoreCase) ||
                        (link != model && !link.Interfaces.Contains(found.Interface, StringComparer.Ordinal))))
                    {
                        throw new MetadataException($"{function.Owner}::{function.Name}: reflected function '{function.EffectiveToolName}' clashes with the interface function " +
                            $"{found.Interface}::{found.Function.Name} ('{found.Function.EffectiveToolName}')", "RMC3311",
                            "A class function that shares a name with an implemented interface function must be its override: same C++ name, same Name and same signature.").At(function.Site);
                    }

                    // IR-D14 재정의 가능 override의 dispatch 키는 interface 함수 ID다(ScriptRuntime 40장 a-D1 — C::F의 schema ID는 그대로).
                    if (match is { } implemented && link == model && function.Spec.ScriptOverridable)
                    {
                        function.InterfaceFunction = implemented.Function.Id;
                        function.InterfaceType = implemented.Interface;
                    }
                }
            }
        }

        // Deprecated가 아닌 타입의 PROPERTY는 Deprecated 클래스를 가리키지 않는다(RMC2209 — UE도 막는다, 리플렉션 B9h2): 강한·weak·소프트
        // 참조와 ClassRef(그 컨테이너 원소·Map 값 포함)의 대상, Map 키의 Soft·ClassRef 대상. Deprecated 타입 자신의 필드와 NATIVE 멤버는
        // 보지 않는다. 상속 플래그가 정해진 뒤에 본다.
        bool IsDeprecatedClass(string? name) =>
            name is not null && name != "rocks::Object" && (classes.TryGetValue(name, out ClassModel? own) ? own : imported.GetValueOrDefault(name)) is { IsEnum: false, IsStruct: false, Deprecated: true };
        foreach (ClassModel model in classes.Values.Where(model => !model.IsEnum && !model.Deprecated).OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            foreach (FieldModel field in model.OwnFields)
            {
                bool referenceTarget = field.TargetKind is "ObjectReference" or "WeakObjectReference" or "SoftObjectReference" or "ClassReference";
                string? deprecated = referenceTarget && IsDeprecatedClass(field.Reference) ? field.Reference
                    : field.KeyKind is "SoftObjectReference" or "ClassReference" && IsDeprecatedClass(field.KeyReference) ? field.KeyReference : null;
                if (deprecated is not null)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: refers to Deprecated class {deprecated}", "RMC2209",
                        "Retire this field (ids retire) or mark its owner Deprecated; move old data with Version and Migrate instead of referring to a Deprecated class.").At(field.Site);
                }
            }
        }

        // SoftObjectRef<T>(그 컨테이너 원소·Map 값과 Soft Map 키 포함)의 T는 WorldOnly 클래스(상속 포함)일 수 없다(RMC2213 —
        // Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.3절). World 객체는 에셋 패키지 export가 아니라 AssetId + 객체
        // 경로로 풀리지 않고, World 객체 참조 형식은 SoftEntityId 하나다. 상속 플래그가 정해진 뒤에 본다.
        bool IsWorldOnlyClass(string? name) =>
            name is not null && name != "rocks::Object" && (classes.TryGetValue(name, out ClassModel? own) ? own : imported.GetValueOrDefault(name)) is { IsEnum: false, IsStruct: false, WorldOnly: true };
        foreach (ClassModel model in classes.Values.Where(model => !model.IsEnum).OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            foreach (FieldModel field in model.OwnFields)
            {
                string? world = field.TargetKind == "SoftObjectReference" && IsWorldOnlyClass(field.Reference) ? field.Reference
                    : field.KeyKind == "SoftObjectReference" && IsWorldOnlyClass(field.KeyReference) ? field.KeyReference : null;
                if (world is not null)
                {
                    throw new MetadataException($"{field.Owner}::{field.Name}: SoftObjectRef cannot target WorldOnly class {world}; use SoftEntityId", "RMC2213",
                        "World objects are not package exports and cannot be found by AssetId and object path; refer to them with SoftEntityId " +
                        "(Docs/Design/WorldEditing.ko.md 2.5).").At(field.Site);
                }
            }
        }

        // 편집 메타데이터 지정자의 형식별 규칙(Docs/Design/EditorMetadata 4.1절 — 상속 필드까지 모은 뒤에 본다: DisplayAfter).
        // 타입 편집 메타 병합이 먼저다(필드 범주 대소문자 검사가 병합한 범주 목록을 본다).
        ValidateTypeEditors(classes, name => classes.TryGetValue(name, out ClassModel? own) ? own : imported.GetValueOrDefault(name));
        NetSpecifiers.Validate(classes.Values.Where(model => !model.IsEnum && !model.Imported).OrderBy(model => model.Name, StringComparer.Ordinal), Find);
        RpcSpecifiers.Validate(classes.Values.Where(model => (model.IsClass || model.IsInterface) && !model.Imported).OrderBy(model => model.Name, StringComparer.Ordinal), Find);
        ValidateEditorFields(classes, Find, name => classes.TryGetValue(name, out ClassModel? own) ? own : imported.GetValueOrDefault(name), engineModule);
        return new(classes, ordered, imported);
    }

    // 선언 subobject(Docs/Design/Prefab 10.2절 — RMC3002)를 푼다. ordered는 base가 먼저인 이 모듈 타입 순서다. 클래스마다 소유 구조 지정자
    // (SubobjectList·Root·Attach — base에서 상속, 다시 지정 불가)의 필드 ID와 펼친 테이블(base 테이블 뒤에 자기 항목 — 자기 Root가 맨 앞, 나머지는
    // 선언 순서)를 정한다. import 클래스는 descriptor가 같은 값을 준다.
    private static void ResolveSubobjects(List<ClassModel> ordered, Func<string, ClassModel> find, Func<string, string, bool> derivesFrom)
    {
        const string hint = "Declare ROCKS_PROPERTY(Subobject[, Root | AttachParent = \"<subobject field>\"]) ObjectRef<T> fields in a class whose hierarchy " +
            "has ROCKS_CLASS(SubobjectList = \"…\") (an Actor), with T a concrete, non-EditorOnly element type of that list (Docs/Design/Prefab 10.2).";
        // Core NameComponent의 장치 예약어(COM0–9·LPT0–9 포함)와 같다.
        string[] reserved = ["CON", "PRN", "AUX", "NUL", "COM0", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
            "LPT0", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"];
        foreach (ClassModel model in ordered.Where(type => !type.IsEnum && !type.IsInterface))
        {
            if (model.IsStruct)
            {
                if (model.OwnFields.FirstOrDefault(field => field.Spec.Subobject) is FieldModel structField)
                {
                    throw new MetadataException($"{structField.Owner}::{structField.Name}: a struct member cannot be a Subobject", "RMC3002", hint).At(structField.Site);
                }

                continue;
            }

            ClassModel? baseModel = model.Base == "rocks::Object" ? null : find(model.Base);
            string? ResolveSpecifier(string key, string spelling, string? inherited, Func<FieldModel, bool> shape, string shapeText)
            {
                if (spelling.Length == 0)
                {
                    return inherited;
                }

                if (inherited is not null)
                {
                    throw new MetadataException($"{model.Name}: {key} is inherited from {model.Base} and cannot be specified again", "RMC3002", hint).At(model.Site);
                }

                // 자기 필드만 받는다(생성 접근자가 이 클래스에서 필드를 읽는다 — base의 private 필드는 읽을 수 없다).
                FieldModel field = model.OwnFields.FirstOrDefault(candidate => candidate.EffectiveToolName == spelling) ??
                    throw new MetadataException($"{model.Name}: {key} = \"{spelling}\" does not name a reflected field declared in this class", "RMC3002", hint).At(model.Site);
                // EditorOnly 필드는 에디터 데이터 없는 빌드의 스키마에서 빠지므로 소유 구조 지정자가 가리킬 수 없다.
                if (!shape(field) || field.Spec.EditorOnly)
                {
                    throw new MetadataException($"{model.Name}: {key} field {field.Name} must be {shapeText} and not EditorOnly", "RMC3002", hint).At(model.Site);
                }

                return field.Id;
            }

            model.SubobjectListId = ResolveSpecifier("SubobjectList", model.SubobjectListSpelling, baseModel?.SubobjectListId,
                field => field.Kind == "Array" && field.ElementKind == "ObjectReference", "an ObjectRefArray<T>");
            model.SubobjectRootId = ResolveSpecifier("SubobjectRoot", model.SubobjectRootSpelling, baseModel?.SubobjectRootId,
                field => field.Kind == "ObjectReference", "an ObjectRef<T>");
            model.SubobjectAttachId = ResolveSpecifier("SubobjectAttach", model.SubobjectAttachSpelling, baseModel?.SubobjectAttachId,
                field => field.Kind == "WeakObjectReference", "a WeakObjectRef<T>");
        }

        // 테이블은 모든 클래스의 지정자가 정해진 뒤에 만든다(subobject 타입의 SubobjectAttach를 본다 — 이름 순서와 무관하게).
        foreach (ClassModel model in ordered.Where(type => type.IsClass))
        {
            ClassModel? baseModel = model.Base == "rocks::Object" ? null : find(model.Base);
            // subobject 타입의 부착 필드(WeakObjectRef<T>)의 T다(지정자가 없거나 T가 없으면 null).
            string? AttachTarget(ClassModel subobjectType) =>
                subobjectType.SubobjectAttachId is string attachId ? subobjectType.Fields.FirstOrDefault(candidate => candidate.Id == attachId)?.Reference : null;

            List<SubobjectModel> table = [.. baseModel?.Subobjects ?? []];
            // 상속 subobject의 소유 필드(protected)는 생성 접근자가 이 클래스의 friend로 읽는다(GENERATED_BODY 필요).
            if (table.Count != 0 && !model.HasGeneratedBody)
            {
                throw new MetadataException($"{model.Name}: a class that inherits subobjects must contain ROCKS_GENERATED_BODY()", "RMC3002", hint).At(model.Site);
            }

            ApplySubobjectClasses(model, table, find, derivesFrom);

            // 자기 Root가 자기 항목의 맨 앞이다(생략한 AttachParent가 앞쪽 index만 가리키도록).
            IEnumerable<FieldModel> own = model.OwnFields.Where(field => field.Spec.Subobject).OrderBy(field => field.Spec.SubobjectRoot ? 0 : 1);
            foreach (FieldModel field in own)
            {
                string symbol = field.Owner + "::" + field.Name;
                FieldModel? list = model.SubobjectListId is string listId ? model.Fields.First(candidate => candidate.Id == listId) : null;
                if (list is null)
                {
                    throw new MetadataException($"{symbol}: Subobject needs ROCKS_CLASS(SubobjectList = \"…\") in the class hierarchy", "RMC3002", hint).At(field.Site);
                }

                if (field.Kind != "ObjectReference" || field.Reference is not string target)
                {
                    throw new MetadataException($"{symbol}: a Subobject field must be ObjectRef<T>", "RMC3002", hint).At(field.Site);
                }

                if (field.Id == model.SubobjectRootId)
                {
                    throw new MetadataException($"{symbol}: the SubobjectRoot field itself cannot be a Subobject (mark a separate field Root)", "RMC3002", hint)
                        .At(field.Site);
                }

                ClassModel targetModel = find(target);
                if (list.Reference is string element && !derivesFrom(target, element))
                {
                    throw new MetadataException($"{symbol}: subobject type {target} must derive from {element} (the {list.Name} element type)", "RMC3002", hint).At(field.Site);
                }

                if (targetModel.Abstract || targetModel.EditorOnly)
                {
                    throw new MetadataException($"{symbol}: subobject type {target} must be a concrete, non-EditorOnly class", "RMC3002", hint).At(field.Site);
                }

                // 객체 이름 규칙(NameComponent — 첫 글자는 글자·숫자, 64 byte 이하, 장치 예약어 아님)이다.
                string name = field.EffectiveToolName;
                if (System.Text.Encoding.UTF8.GetByteCount(name) > SubobjectNameMaxBytes || !char.IsAsciiLetterOrDigit(name[0]) ||
                    reserved.Contains(name.ToUpperInvariant()))
                {
                    throw new MetadataException($"{symbol}: subobject object name \"{name}\" must start with a letter or digit, be at most {SubobjectNameMaxBytes} bytes " +
                        "and not be a reserved device name", "RMC3002", hint).At(field.Site);
                }

                if (table.Any(entry => entry.ToolName == name))
                {
                    throw new MetadataException($"{symbol}: subobject object name \"{name}\" is already used by another subobject", "RMC3002", hint).At(field.Site);
                }

                int parent = -1;
                bool root = field.Spec.SubobjectRoot;
                if (root)
                {
                    FieldModel? rootField = model.SubobjectRootId is string rootId ? model.Fields.First(candidate => candidate.Id == rootId) : null;
                    if (rootField is null || table.Any(entry => entry.Root))
                    {
                        throw new MetadataException($"{symbol}: Root needs ROCKS_CLASS(SubobjectRoot = \"…\") and at most one Root subobject in the hierarchy", "RMC3002", hint)
                            .At(field.Site);
                    }

                    if (rootField.Reference is string rootType && !derivesFrom(target, rootType))
                    {
                        throw new MetadataException($"{symbol}: Root subobject type {target} must derive from {rootType}", "RMC3002", hint).At(field.Site);
                    }
                }
                else if (field.Spec.AttachParent.Length != 0)
                {
                    parent = table.FindIndex(entry => entry.ToolName == field.Spec.AttachParent);
                    if (parent < 0)
                    {
                        throw new MetadataException($"{symbol}: AttachParent \"{field.Spec.AttachParent}\" must name a subobject declared in a base class or above this field",
                            "RMC3002", hint).At(field.Site);
                    }

                    if (targetModel.SubobjectAttachId is null || find(table[parent].Type).SubobjectAttachId is null)
                    {
                        throw new MetadataException($"{symbol}: AttachParent needs ROCKS_CLASS(SubobjectAttach = \"…\") on both subobject types", "RMC3002", hint).At(field.Site);
                    }

                    if (AttachTarget(targetModel) is string expected && !derivesFrom(table[parent].Type, expected))
                    {
                        throw new MetadataException($"{symbol}: AttachParent {field.Spec.AttachParent} is {table[parent].Type}, not a {expected} (the attach field type)",
                            "RMC3002", hint).At(field.Site);
                    }
                }
                else if (targetModel.SubobjectAttachId is not null)
                {
                    // 생략하면 Root에 붙는다 — Root 타입이 부착 필드 타입의 파생일 때만(아니면 붙지 않는다).
                    int rootIndex = table.FindIndex(entry => entry.Root);
                    parent = rootIndex >= 0 && (AttachTarget(targetModel) is not string expected || derivesFrom(table[rootIndex].Type, expected)) ? rootIndex : -1;
                }

                table.Add(new SubobjectModel(field.Id, field.Name, name, target, targetModel.Id, parent, root, model.Name));
            }

            if (table.Count > MaxClassSubobjects)
            {
                throw new MetadataException($"{model.Name}: {table.Count} subobjects exceed the limit {MaxClassSubobjects}", "RMC3002", hint).At(model.Site);
            }

            model.Subobjects = table;
        }
    }

    // 상속 subobject 형 교체(SubobjectClass — Docs/Design/Prefab 16.40절 SC3·SC4)를 base에서 복사한 테이블(table — 아직 상속 항목뿐)에 적용한다.
    // 키는 상속 항목의 도구 이름이고, 교체 형은 그 항목 실효 형(base 사슬 교체 포함)의 엄격한 파생인 구체·비EditorOnly 클래스다. 테이블 모양
    // (순서·id·attachParent·Root)은 그대로이고 형 칸만 바뀐다. 자기 항목 검사(부착 부모 형)는 이 뒤에 하므로 실효 형을 본다.
    private static void ApplySubobjectClasses(ClassModel model, List<SubobjectModel> table, Func<string, ClassModel> find, Func<string, string, bool> derivesFrom)
    {
        const string hint = "Write ROCKS_CLASS(SubobjectClass(<inherited subobject field tool name> = \"::ns::DerivedComponent\")) in a class that inherits that " +
            "subobject; the type must be a concrete, non-EditorOnly reflected class strictly derived from the subobject's current type (Docs/Design/Prefab 16.40).";
        for (int index = 0; index < model.SubobjectClassSpellings.Count; ++index)
        {
            string key = model.SubobjectClassSpellings[index].Field;
            string replacement = model.SubobjectClassTypes[index];
            int entry = table.FindIndex(candidate => candidate.ToolName == key);
            if (entry < 0)
            {
                bool own = model.OwnFields.Any(field => field.Spec.Subobject && field.EffectiveToolName == key);
                throw new MetadataException(own
                        ? $"{model.Name}: SubobjectClass {key} names a subobject declared in this class (declare the field with the derived type instead)"
                        : $"{model.Name}: SubobjectClass {key} does not name a subobject inherited from {model.Base}", "RMC3002", hint).At(model.Site);
            }

            ClassModel replacementModel = find(replacement);
            string current = table[entry].Type;
            if (replacement == current || !derivesFrom(replacement, current))
            {
                throw new MetadataException($"{model.Name}: SubobjectClass {key} type {replacement} must strictly derive from {current} (the subobject's current type)",
                    "RMC3002", hint).At(model.Site);
            }

            if (replacementModel.Abstract || replacementModel.EditorOnly)
            {
                throw new MetadataException($"{model.Name}: SubobjectClass {key} type {replacement} must be a concrete, non-EditorOnly class", "RMC3002", hint)
                    .At(model.Site);
            }

            table[entry] = table[entry] with { Type = replacement, TypeId = replacementModel.Id };
        }
    }

    // 선언 subobject 객체 이름의 byte 상한(Core MaxNameComponentBytes)과 클래스 하나의 펼친 테이블 상한(MetaSchema MaxClassSubobjects)이다.
    private const int SubobjectNameMaxBytes = 64;
    private const int MaxClassSubobjects = 256;

    // 클래스 하나의 interface 구현 테이블(펼친 테이블) 상한이다(MetaSchema MaxClassInterfaces — Docs/Design/InterfaceReflection.ko.md IR-D4).
    internal const int MaxClassInterfaces = 64;

    // 콘솔 설정·설정 snapshot이 담을 수 있는 필드 종류다(Docs/Design/ConfigSystem.ko.md 5.1절 — bool·int32·int64·float·double·String·Name·
    // 리플렉션 enum). Optional·컨테이너·struct는 받지 않는다.
    private static readonly string[] ConsoleKinds = ["Bool", "Int32", "Int64", "Float32", "Float64", "Utf8String", "Name", "Enum"];

    // 설정 필드 지정자를 검사한다(Docs/Design/ConfigSystem.ko.md 7절): 설정 struct의 직접 멤버만 쓸 수 있고(RMC2210), ConsoleName·RenderRead는
    // 콘솔 설정 종류의 필드에만 쓴다(RMC2202). ConsoleName은 한 struct 안에서 유일하다(RMC2210 — 모듈·실행 사이 유일성은 설정 계층이 등록 때
    // 본다).
    private static void CheckSettingsField(ClassModel model, FieldModel field)
    {
        if (!field.Spec.HasSettings)
        {
            return;
        }

        if (!model.IsStruct || !model.IsSettings)
        {
            throw new MetadataException($"{field.Owner}::{field.Name}: settings specifiers (UserConfig, ConsoleName, RestartRequired, StartupOnly, RenderRead, DevelopmentOnly) apply only to members of a ROCKS_STRUCT(Settings(...))", "RMC2210",
                "Declare the owner as ROCKS_STRUCT(Settings(Branch = \"...\", Section = \"...\")) or remove the settings specifiers.").At(field.Site);
        }

        if ((field.Spec.ConsoleName.Length != 0 || field.Spec.RenderRead) && !ConsoleKinds.Contains(field.Kind, StringComparer.Ordinal))
        {
            throw new MetadataException($"{field.Owner}::{field.Name}: ConsoleName and RenderRead apply only to bool, int32, int64, float, double, String, Name and reflected enum fields", "RMC2202",
                "Expose a single value field; containers, Optional and structs cannot be console settings or snapshot values.").At(field.Site);
        }

        if (field.Spec.ConsoleName.Length != 0 &&
            model.OwnFields.Any(other => other != field && string.Equals(other.Spec.ConsoleName, field.Spec.ConsoleName, StringComparison.Ordinal)))
        {
            throw new MetadataException($"{field.Owner}::{field.Name}: ConsoleName \"{field.Spec.ConsoleName}\" is used by another field of {model.Name}", "RMC2210",
                "Give every console setting a distinct name; a console name maps to exactly one value.").At(field.Site);
        }
    }

    // 타입 도구 이름(클래스·struct — Docs/Design/ReflectionExtensions.ko.md 5.2절)을 검사한다(RMC2203): 실효 이름이 형식에 맞고
    // (none 예약 — 기본 이름이 none이면 Name 지정자가 필요하다), 이 모듈의 타입끼리와 이 모듈 타입·import 타입 사이에서 대소문자
    // 무시로 유일하다(런타임 TypeRegistry 등록이 AlreadyExists로 막는 충돌을 먼저 잡는다). import 타입끼리의 충돌은
    // CompilerDriver.LoadImports가 RMC2203으로 먼저 막는다.
    private static void CheckTypeToolNames(Dictionary<string, ClassModel> classes, IReadOnlyDictionary<string, ClassModel> imported)
    {
        const string hint = "Give one of the types a distinct ROCKS_CLASS(Name=\"...\") or ROCKS_STRUCT(Name=\"...\"); type tool names are unique across a module and its imports (case-insensitive).";
        Dictionary<string, ClassModel> names = new(StringComparer.OrdinalIgnoreCase);
        // 이 모듈이 같은 정규 이름을 다시 선언한 import 타입은 뺀다(그 재정의는 CompilerDriver가 RMC2004로 알린다).
        foreach (ClassModel external in imported.Values.Where(model => !model.IsEnum && !classes.ContainsKey(model.Name))
            .OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            names.TryAdd(external.EffectiveToolName, external);
        }

        foreach (ClassModel model in classes.Values.Where(model => !model.IsEnum).OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            string toolName = model.EffectiveToolName;
            if (!TypeToolName.IsValid(toolName))
            {
                throw new MetadataException($"{model.Name}: type tool name '{toolName}' is not a valid tool name ('none' is reserved)", "RMC2203",
                    "Rename the type or give it ROCKS_CLASS(Name=\"...\")/ROCKS_STRUCT(Name=\"...\") with ASCII identifier segments joined by dots.").At(model.Site);
            }

            if (names.TryGetValue(toolName, out ClassModel? other))
            {
                string where = other.Imported ? $" of module {other.Module}" : "";
                throw new MetadataException($"{model.Name}: type tool name '{toolName}' collides with {other.Name}{where} (case-insensitive)", "RMC2203", hint).At(model.Site);
            }

            names.Add(toolName, model);
        }
    }

    // binding 용도 지정자 조합을 본다(RMC2214).
    private static void CheckBindingUsage(FieldModel field)
    {
        PropertySpec spec = field.Spec;
        int usages = (spec.BindInput ? 1 : 0) + (spec.BindOutput ? 1 : 0) + (spec.BindContext ? 1 : 0);
        if (usages > 1)
        {
            throw new MetadataException($"{field.Owner}::{field.Name}: BindInput, BindOutput and BindContext cannot be combined", "RMC2214",
                "Choose one binding usage: BindInput (a binding is required), BindOutput (the node writes the value) or BindContext (bound to matching " +
                "context data when there is no binding).").At(field.Site);
        }

        if (spec.BindOptional && !spec.BindInput)
        {
            throw new MetadataException($"{field.Owner}::{field.Name}: BindOptional needs BindInput", "RMC2214",
                "BindOptional lets a BindInput field stay unbound; add BindInput or remove BindOptional.").At(field.Site);
        }

        if (spec.HasBinding && spec.EditorOnly)
        {
            throw new MetadataException($"{field.Owner}::{field.Name}: a binding specifier cannot apply to an EditorOnly field", "RMC2214",
                "Bindings are compiled into game data and EditorOnly fields are not in game builds; remove EditorOnly or the binding specifier.").At(field.Site);
        }
    }
}
