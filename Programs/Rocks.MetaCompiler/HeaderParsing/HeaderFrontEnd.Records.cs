using System.Globalization;
using System.Numerics;

namespace Rocks.MetaCompiler;

// HeaderFrontEnd 중 클래스·struct·enum 모델 구성이다(clang 앞단 ClangAstParser.Visit·VisitEnum과 같은 규칙·진단).
internal sealed partial class HeaderFrontEnd
{
    private void BuildRecord(ModuleInput input, ParsedType type)
    {
        bool isStruct = type.Kind == ParsedTypeKind.Struct;
        string qualified = type.QualifiedName;
        SourceSite markerSite = new(type.File, type.MarkerLine);
        SourceSite classSite = new(type.File, type.Line);
        ClassSpec? classSpec;
        StructSpec? structSpec;
        try
        {
            classSpec = isStruct ? null : Specifiers.Class(type.Arguments, qualified);
            structSpec = isStruct ? Specifiers.Struct(type.Arguments, qualified) : null;
        }
        catch (MetadataException error) when (error.Site is null)
        {
            throw error.At(markerSite);
        }

        string id = Identity("type", qualified);
        if (isStruct)
        {
            if (type.Bases.Any(item => item.Access != "public" || item.Virtual))
            {
                throw new MetadataException($"{qualified}: a ROCKS_STRUCT base must be public and nonvirtual", "RMC2301",
                    "Derive publicly and without virtual: struct Derived : public Base { ... }.").At(classSite);
            }

            if (structSpec!.Binds.Length != 0 && type.Bases.Count != 0)
            {
                throw new MetadataException($"{qualified}: a Binds mirror cannot have a base", "RMC2301",
                    "Declare every mirrored member in the mirror itself; a Binds mirror describes one real type without inheritance.").At(classSite);
            }

            // 본문의 virtual 함수는 메타 때 거부한다(clang 앞단과 같은 진단). 다형적인 비리플렉션 base는 생성 static_assert(!IsPolymorphicV)가 잡는다(2.3절).
            if (type.OtherFunctions.Any(function => function.Virtual) || type.Functions.Any(function => function.Virtual))
            {
                throw new MetadataException($"{qualified}: a ROCKS_STRUCT cannot have virtual functions", "RMC2301",
                    "Reflected structs are plain values; hold polymorphic values in rocks::InstancedStruct<Base> instead.").At(classSite);
            }
        }

        if (!isStruct && (type.Bases.Count == 0 || type.Bases[0].Access != "public" || type.Bases[0].Virtual))
        {
            throw new MetadataException($"{qualified}: exactly one public nonvirtual Object/reflected base is required").At(classSite);
        }

        // 데이터 base 뒤 base는 구현 interface다(Docs/Design/InterfaceReflection.ko.md IR-D4 — 모양만, interface인지는 SchemaValidator가 이름으로 본다).
        if (!isStruct && type.Bases.Skip(1).Any(item => item.Access != "public" || item.Virtual))
        {
            throw new MetadataException($"{qualified}: an interface base after the reflected data base must be public and nonvirtual", "RMC3307",
                "List implemented interfaces after the data base: class C : public Base, public IFoo, public IBar { ... }.").At(classSite);
        }

        // base는 클래스를 둘러싼 범위에서 찾는다.
        List<string> enclosing = Scopes(qualified, []);
        List<string> baseSpellings = [.. type.Bases.Select(item => isStruct ? ResolveStructBase(item.TypeTokens, enclosing, qualified) : Resolve(item.TypeTokens, enclosing, qualified))];
        bool exported = false;
        if (!isStruct && type.ApiMacro is string api)
        {
            string own = "ROCKS_" + module.ToUpperInvariant() + "_API";
            if (module.Length != 0 && api != own)
            {
                throw new MetadataException($"{qualified}: {api} is the API macro of another module; a class of module {module} is exported with {own}", "RMC2007",
                    $"Use the macro of the module that defines the class: class {own} {qualified.Split("::")[^1]} (Docs/Design/BuildTargets section 3.8 BS8d3).")
                    .At(classSite);
            }

            exported = true;
        }

        ClassModel model = new()
        {
            Name = qualified,
            Id = id,
            Site = classSite,
            Version = classSpec?.Version ?? structSpec!.Version,
            Base = isStruct ? "" : baseSpellings[0],
            // 추상성은 지정자로만 정한다(HPD5 — 생성 static_assert가 실제 추상성과 대조한다).
            Abstract = classSpec?.Abstract ?? false,
            DeclaredAbstract = classSpec?.Abstract ?? false,
            Final = !isStruct && type.Final,
            Exported = exported,
            WorldOnly = classSpec?.WorldOnly ?? false,
            Transient = classSpec?.Transient ?? false,
            Deprecated = classSpec?.Deprecated ?? false,
            EditorOnly = classSpec?.EditorOnly ?? false,
            NoDefaultRoot = classSpec?.NoDefaultRoot ?? false,
            WithinSpelling = classSpec?.Within ?? "",
            SubobjectListSpelling = classSpec?.SubobjectList ?? "",
            SubobjectRootSpelling = classSpec?.SubobjectRoot ?? "",
            SubobjectAttachSpelling = classSpec?.SubobjectAttach ?? "",
            SubobjectClassSpellings = classSpec?.SubobjectClasses ?? [],
            Header = input.Include,
            Private = input.Private,
            IsStruct = isStruct,
            Atomic = structSpec?.Atomic ?? false,
            NetInput = structSpec?.NetInput ?? false,
            SettingsBranch = structSpec?.SettingsBranch ?? "",
            SettingsSection = structSpec?.SettingsSection ?? "",
            ToolName = (classSpec?.ToolName ?? structSpec!.ToolName) is string toolName && toolName != TypeToolName.Default(qualified) ? toolName : "",
            BindsSpelling = structSpec?.Binds ?? "",
            BindsSite = structSpec is { Binds.Length: > 0 } ? markerSite : null,
            Script = classSpec?.Script ?? structSpec!.Script,
            Editor = classSpec?.Editor ?? structSpec!.Editor
        };
        if (isStruct)
        {
            model.StructBaseSpellings.AddRange(baseSpellings);
        }
        else
        {
            model.InterfaceBaseSpellings.AddRange(baseSpellings.Skip(1));
        }

        // clang 앞단의 Binds·Within 해석과 같다: 완전 한정 철자의 정규형(같은 문서 2.5절 — 생성 IsSameV가 실제 형식과 대조한다).
        if (model.BindsSpelling.Length != 0)
        {
            model.Binds = CanonicalBinds(model.BindsSpelling);
        }

        if (model.WithinSpelling.Length != 0)
        {
            model.WithinResolved = NormalizeSpelling(model.WithinSpelling);
        }

        // 상속 subobject 교체 형(Docs/Design/Prefab 16.40절)도 Within과 같은 완전 한정 철자 규칙이다.
        model.SubobjectClassResolved = [.. model.SubobjectClassSpellings.Select(entry => NormalizeSpelling(entry.Spelling))];

        bool generatedBody = type.GeneratedBodyLines.Count != 0;
        model.HasGeneratedBody = generatedBody;
        if (requireGeneratedBody && !generatedBody && (structSpec is null || structSpec.Binds.Length == 0))
        {
            throw new MetadataException($"{qualified}: a reflected {(isStruct ? "struct" : "class")} must contain ROCKS_GENERATED_BODY()", "RMC2211",
                "Write ROCKS_GENERATED_BODY() as the first line inside the type. It marks the type as reflected so that using it " +
                "in reflection templates without its generated header is a compile error.").At(classSite);
        }

        CheckHooks(model, type, isStruct, generatedBody);
        if (!isStruct)
        {
            // 표지 없는 멤버 함수(RMC2716·2717 — clang 앞단 ParseUnreflectedFunctions와 같은 범위: 생성자·소멸자·연산자·변환 함수 제외).
            string shortName = qualified[(qualified.LastIndexOf(':') + 1)..];
            foreach (ParsedMemberFunction function in type.OtherFunctions.Where(function => !function.Destructor && !function.Operator && function.Name != shortName))
            {
                model.UnreflectedFunctions.Add(new(function.Name, new(type.File, function.Line), function.Override, function.Final));
            }
        }

        List<string> memberScopes = Scopes(qualified, baseSpellings);
        foreach ((string name, int line) in type.UnannotatedDataMembers)
        {
            throw new MetadataException($"{qualified}::{name}: every nonstatic field requires a PROPERTY or NATIVE annotation").At(new(type.File, line));
        }

        foreach (ParsedMember member in type.Members)
        {
            BuildMember(model, type, member, memberScopes, generatedBody, structSpec is { Binds.Length: > 0 });
        }

        BuildFunctions(model, type, isStruct, generatedBody, memberScopes);
        BuildAccessors(model, type, isStruct);
        BuildRpcSenders(model, type, isStruct);
        classes.Add(qualified, model);
    }

    private void BuildMember(ClassModel model, ParsedType type, ParsedMember member, List<string> scopes, bool generatedBody, bool mirror)
    {
        string symbol = model.Name + "::" + member.Name;
        SourceSite site = new(type.File, member.NameLine);
        try
        {
            if (member.Native)
            {
                bool declaredWorldOnly = Specifiers.Native(member.Arguments, symbol);
                CheckNativeObjectPointer(member.TypeTokens, scopes, symbol);
                bool resolved = resolver.TryResolve(member.TypeTokens, scopes, out string native, out _);
                bool nativeBitfield = member.BitfieldWidth is not null;
                if (nativeBitfield && !(resolved && IsIntegerSpelling(native)))
                {
                    throw new MetadataException($"{symbol}: a ROCKS_NATIVE bitfield must be an integer or bool", "RMC2207",
                        "Use an integer or bool bitfield, or a plain member.");
                }

                if (member.Access != "public" && !generatedBody)
                {
                    throw new MetadataException($"{symbol}: private/protected NATIVE requires ROCKS_GENERATED_BODY");
                }

                // 비리플렉션 형식은 해석하지 않는다(같은 문서 5절 — 철자가 생성물에 들지 않는다). 쓴 철자를 그대로 둔다. 배열 크기도 같은 이유로 쓴
                // 철자 그대로다(6.2절 — 계산하는 크기는 PROPERTY만, 원소 판정은 ElementSpelling).
                string element = resolved ? native : string.Join(" ", member.TypeTokens.Select(token => token.Text));
                model.NativeMembers.Add(new NativeMemberModel
                {
                    Name = member.Name,
                    Spelling = element + string.Concat(member.Extents.Select(extent => "[" + extent + "]")),
                    ElementSpelling = member.Extents.Count != 0 ? element : null,
                    Site = site,
                    Bitfield = nativeBitfield,
                    DeclaredWorldOnly = declaredWorldOnly
                });
                // WorldOnly 소유자 형질은 지정으로 정한다(6.3절 — 비리플렉션 레코드는 메타가 읽지 않는다). 경로는 쓴 형식 철자다.
                if (declaredWorldOnly)
                {
                    model.WorldOnlyNatives.Add((symbol, element, site));
                }

                return;
            }

            string spelling = Resolve(member.TypeTokens, scopes, symbol);
            bool bitfield = member.BitfieldWidth is not null;
            if (bitfield)
            {
                CheckPropertyBitfield(symbol, spelling, member.BitfieldWidth!, mirror);
                spelling = "bool";
            }

            if (member.Access != "public" && !generatedBody)
            {
                throw new MetadataException($"{symbol}: private/protected PROPERTY requires ROCKS_GENERATED_BODY");
            }

            PropertySpec spec = Specifiers.Property(member.Arguments, symbol, member.Name);
            if (spec.Subobject && member.Access == "private")
            {
                throw new MetadataException($"{symbol}: a Subobject field must be protected or public", "RMC3002",
                    "Derived classes select inherited subobjects with &Base::field in InitSubobjectDefaults; declare the field protected.");
            }

            string extents = string.Concat(member.Extents.Select(extent => "[" + Extent(extent, symbol, scopes) + "]"));
            model.OwnFields.Add(new FieldModel
            {
                Id = Identity(spec.Subobject ? "subobject" : "field", symbol),
                Site = site,
                Name = member.Name,
                Owner = model.Name,
                NativeSpelling = spelling + extents,
                CanonicalSpelling = extents.Length != 0 ? spelling + extents : null,
                Bitfield = bitfield,
                Spec = spec
            });
        }
        catch (MetadataException error) when (error.Site is null)
        {
            throw error.At(site);
        }
    }

    // NATIVE raw pointer·참조의 대상이 리플렉션 클래스(Object 파생)면 RMC2205다(6.4절 — 메타 때 판정, clang 앞단 NativeMemberProbe와 같은 진단). 리플렉션이 아닌
    // Object 파생 대상(수동 등록·별칭·템플릿)은 HP4의 ROCKS_NATIVE_POINTEE 선언 검사가 잡는다. 그때까지는 검증 체인의 shadow(clang 탐침)가 본다.
    private void CheckNativeObjectPointer(IReadOnlyList<CppToken> tokens, IReadOnlyList<string> scopes, string symbol)
    {
        bool indirect = tokens.Any(token => token.IsPunctuator("*") || token.IsPunctuator("&") || token.IsPunctuator("&&"));
        if (!indirect)
        {
            return;
        }

        List<CppToken> pointee = [.. tokens.Where(token => !(token.IsPunctuator("*") || token.IsPunctuator("&") || token.IsPunctuator("&&") ||
            token.IsIdentifier("const") || token.IsIdentifier("volatile") || token.IsIdentifier("__restrict")))];
        if (pointee.Count == 0 || !resolver.TryResolve(pointee, scopes, out string target, out _))
        {
            return;
        }

        bool objectClass = target == "rocks::Object" ||
            (moduleKinds.TryGetValue(target, out ParsedTypeKind kind) && kind == ParsedTypeKind.Class) ||
            (imported.TryGetValue(target, out ClassModel? external) && !external.IsStruct && !external.IsEnum && !external.IsInterface);
        if (objectClass)
        {
            throw new MetadataException($"{symbol}: ROCKS_NATIVE member holds a strong object reference (raw pointer to Object-derived {target})", "RMC2205",
                "Native members are not traced; store ObjectRef/RootRef/Object pointers in ROCKS_PROPERTY fields or use WeakObjectRef/ObjectHandle.");
        }
    }

    // PROPERTY C 배열 크기: 정수 상수식(리터럴과 리플렉션 상수 — 6.2절). 상수 이름은 멤버 선언의 찾기 범위(scopes)로 찾는다.
    private string Extent(string text, string symbol, IReadOnlyList<string> scopes)
    {
        IReadOnlyList<CppToken> tokens = CppTokenizer.Tokenize(symbol, text);
        if (!IntegerConstantEvaluator.TryEvaluate(tokens, new Dictionary<string, BigInteger>(), ResolveForConstant, out BigInteger value, out string? error,
            name => FindConstant(name, scopes)))
        {
            throw new MetadataException($"{symbol}: array extent '{text}' is not an integer constant expression the metadata compiler can evaluate ({error})", "RMC2307",
                "Write the extent as an integer literal or a ROCKS_CONSTANT reflected constant (Docs/Design/ReflectionHeaderParser.ko.md section 6.2).");
        }

        return value.ToString(CultureInfo.InvariantCulture);
    }

    // Binds 실제 타입의 정규 철자다(별칭 인자까지 푼다 — InterpCurvePoint<Vec3d> → InterpCurvePoint<rocks::Vector3<double>>). 해석할 수 없으면 철자 정규형이다.
    private string CanonicalBinds(string spelling) =>
        resolver.TryResolve(CppTokenizer.Tokenize("Binds", spelling), [""], out string resolved, out _) ? resolved : NormalizeSpelling(spelling);

    private string? ResolveForConstant(IReadOnlyList<CppToken> tokens) =>
        resolver.TryResolve(tokens, ["rocks", ""], out string spelling, out _) ? spelling : null;

    private static void CheckPropertyBitfield(string symbol, string spelling, string width, bool mirror)
    {
        if (mirror)
        {
            throw new MetadataException($"{symbol}: a Binds mirror cannot declare a bitfield", "RMC2207",
                "Mirror the real type's members as plain members; Core value types have no bitfields.");
        }

        if (width != "1")
        {
            throw new MetadataException($"{symbol}: a ROCKS_PROPERTY bitfield must have width 1", "RMC2207",
                "Declare reflected bitfields as `uint8 name : 1` (reflected as bool); use a plain integer member for wider values.");
        }

        if (spelling == "bool")
        {
            throw new MetadataException($"{symbol}: `bool name : 1` cannot be a ROCKS_PROPERTY (as in UE)", "RMC2207",
                "Declare the bitfield as `uint8 name : 1`; it is reflected as bool.");
        }

        if (!UnsignedBitfieldSpellings.Contains(spelling, StringComparer.Ordinal))
        {
            throw new MetadataException($"{symbol}: a ROCKS_PROPERTY bitfield must be an unsigned integer (uint8, uint16, uint32 or uint64)", "RMC2207",
                "Declare the bitfield as `uint8 name : 1`; signed integers, enums and floating types cannot be reflected bitfields.");
        }
    }

    private static bool IsIntegerSpelling(string spelling) => spelling is "bool" or "char" or "signed char" or "unsigned char" or "short" or
        "unsigned short" or "int" or "unsigned int" or "long" or "unsigned long" or "long long" or "unsigned long long";

    private void BuildEnum(ModuleInput input, ParsedType type)
    {
        string qualified = type.QualifiedName;
        SourceSite markerSite = new(type.File, type.MarkerLine);
        SourceSite enumSite = new(type.File, type.Line);
        EnumSpec spec;
        try
        {
            spec = Specifiers.Enum(type.Arguments, qualified);
        }
        catch (MetadataException error) when (error.Site is null)
        {
            throw error.At(markerSite);
        }

        string id = Identity("type", qualified);
        if (type.Keyword == "enum")
        {
            throw new MetadataException($"{qualified}: ROCKS_ENUM requires a scoped enum (enum class)", "RMC2401",
                "Declare the reflected enum as 'enum class Name : rocks::uint8 { ... }'.").At(enumSite);
        }

        if (type.Underlying.Count == 0)
        {
            throw new MetadataException($"{qualified}: ROCKS_ENUM requires an explicitly written integer underlying type", "RMC2401",
                "Write the underlying type directly after the enum name, e.g. 'enum class Name : rocks::uint8'.").At(enumSite);
        }

        string underlyingSpelling = resolver.TryResolve(type.Underlying, Scopes(qualified, []), out string resolved, out _)
            ? resolved
            : string.Join(" ", type.Underlying.Select(token => token.Text));
        string? underlying = underlyingSpelling switch
        {
            "unsigned char" => "UInt8",
            "unsigned short" => "UInt16",
            "unsigned int" => "UInt32",
            "unsigned long long" => "UInt64",
            "signed char" => "Int8",
            "short" => "Int16",
            "int" => "Int32",
            "long long" => "Int64",
            _ => null
        };
        if (underlying is null)
        {
            throw new MetadataException($"{qualified}: unsupported ROCKS_ENUM underlying type '{underlyingSpelling}'", "RMC2401",
                "Use rocks::uint8, uint16, uint32, uint64, int8, int16, int32 or int64; plain char, bool and long are unsupported.").At(enumSite);
        }

        (long minimum, long maximum) = EnumRules.Range(underlying)!.Value;
        List<EnumeratorModel> enumerators = [];
        var values = new Dictionary<string, BigInteger>(StringComparer.Ordinal);
        BigInteger next = BigInteger.Zero;
        foreach (ParsedEnumerator constant in type.Enumerators)
        {
            SourceSite site = new(type.File, constant.Line);
            string symbol = qualified + "::" + constant.Name;
            if (!Specifiers.IsAsciiIdentifier(constant.Name))
            {
                throw new MetadataException($"{symbol}: reflected enumerator names must be ASCII identifiers", "RMC2401",
                    "Rename the enumerator with [A-Za-z_][A-Za-z0-9_]*; use DisplayName for localized text.").At(site);
            }

            if (enumerators.Count == EnumRules.MaxEnumerators)
            {
                throw new MetadataException($"{qualified}: a reflected enum has at most {EnumRules.MaxEnumerators} enumerators", "RMC2401",
                    "Split the enum or keep it unreflected.").At(site);
            }

            BigInteger value = next;
            if (constant.Initializer.Count != 0 &&
                !IntegerConstantEvaluator.TryEvaluate(constant.Initializer, values, ResolveForConstant, out value, out string? failure))
            {
                throw new MetadataException($"{symbol}: the enumerator initializer is not an integer constant expression the metadata compiler can evaluate ({failure})",
                    "RMC2001", "Use integer literals, earlier enumerators, integer casts and NumericLimits (Docs/Design/ReflectionHeaderParser.ko.md section 6.1).")
                    .At(site);
            }

            if (underlying == "UInt64" && value > maximum)
            {
                throw new MetadataException($"{symbol}: value {value} exceeds the int64 maximum {maximum} that UInt64 enumerators can store", "RMC2401",
                    "Keep uint64 enumerator values at most 0x7fffffffffffffff (Flags enums use bits 0-62); stored enum values are int64.").At(site);
            }

            if (value < minimum || value > maximum || (spec.Flags && value < 0))
            {
                throw new MetadataException($"{symbol}: value {value} is outside the {underlying} range{(spec.Flags ? " or negative in a Flags enum" : "")}", "RMC2401",
                    "Keep enumerator values within the underlying type; Flags enums use non-negative bit values.").At(site);
            }

            EnumeratorSpec enumeratorSpec;
            try
            {
                enumeratorSpec = Specifiers.Enumerator(constant.Arguments ?? "", symbol, constant.Name);
            }
            catch (MetadataException error) when (error.Site is null)
            {
                throw error.At(site);
            }

            EnumeratorModel model = new(constant.Name, enumeratorSpec.ToolName, enumeratorSpec.DisplayName, (long)value, enumeratorSpec.Hidden)
            {
                Help = enumeratorSpec.Help
            };
            if (enumerators.FirstOrDefault(other => other.Value == model.Value) is EnumeratorModel alias)
            {
                throw new MetadataException($"{symbol}: value {value} aliases {qualified}::{alias.Name}", "RMC2401",
                    "Give every reflected enumerator a distinct value; aliases make stored values ambiguous for tools.").At(site);
            }

            if (enumerators.FirstOrDefault(other => EnumRules.ToolNamesCollide(other.EffectiveToolName, model.EffectiveToolName, spec.ToolPrefix)) is EnumeratorModel collision)
            {
                throw new MetadataException($"{symbol}: tool name '{model.EffectiveToolName}' collides with {qualified}::{collision.Name} (case-insensitive, with or without ToolPrefix)", "RMC2203",
                    "Give the enumerator a distinct Name=\"...\" specifier.").At(site);
            }

            enumerators.Add(model);
            values[constant.Name] = value;
            next = value + 1;
        }

        if (enumerators.Count == 0)
        {
            throw new MetadataException($"{qualified}: ROCKS_ENUM requires an enum definition with at least one enumerator", "RMC2401",
                "Define the enumerators directly after ROCKS_ENUM; forward declarations and empty enums are unsupported.").At(enumSite);
        }

        classes.Add(qualified, new ClassModel
        {
            Name = qualified,
            Id = id,
            Site = enumSite,
            Version = 1,
            Base = "",
            Abstract = false,
            Header = input.Include,
            Private = input.Private,
            IsEnum = true,
            Underlying = underlying,
            FlagsEnum = spec.Flags,
            Script = spec.ScriptType ? new(true, false, false, false) : ScriptTypeSpec.None,
            ToolPrefix = spec.ToolPrefix,
            Enumerators = enumerators,
            BindsSpelling = spec.Binds,
            BindsSite = spec.Binds.Length != 0 ? markerSite : null,
            Binds = spec.Binds.Length != 0 ? CanonicalBinds(spec.Binds) : "",
            Editor = spec.Editor
        });
        _ = imported;
    }
}
