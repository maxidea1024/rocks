namespace Rocks.MetaCompiler;

// HeaderFrontEnd 중 리플렉션 함수·hook·접근자 모델 구성이다(clang 앞단 ParseFunctions·CheckValidateHook·CheckSubobjectDefaultsHook·ParseAccessors와
// 같은 규칙·진단). 정확한 함수 형식(hook 시그니처)은 생성 static_assert가 본 컴파일에서 대조한다(Docs/Design/ReflectionHeaderParser.ko.md 2.3절).
internal sealed partial class HeaderFrontEnd
{
    private static void CheckHooks(ClassModel model, ParsedType type, bool isStruct, bool generatedBody)
    {
        string qualified = model.Name;
        foreach (ParsedMemberFunction function in type.OtherFunctions)
        {
            SourceSite site = new(type.File, function.Line);
            if (!isStruct && function.Name == "Trace")
            {
                throw new MetadataException($"{qualified}: manual Trace conflicts with complete generated field tracing").At(site);
            }

            // struct·클래스의 Migrate는 이 타입이 직접 선언한 것만 연결한다(Docs/Design/Prefab/27-Pf7g0ClassMigrate.ko.md G4).
            if (function.Name == "Migrate")
            {
                if (function.Access != "public" && !generatedBody)
                {
                    throw new MetadataException($"{qualified}::Migrate: private/protected Migrate requires ROCKS_GENERATED_BODY",
                        hint: "Make Migrate public or add ROCKS_GENERATED_BODY() to the type so the generated registration can take its address.").At(site);
                }

                model.HasMigrate = true;
                model.MigrateSite ??= site;
            }

            if (isStruct && function.Name == "Validate")
            {
                const string hint = "Declare exactly one `static rocks::Result<void> Validate(const S& value) noexcept;` (public, or private with ROCKS_GENERATED_BODY).";
                string reason = function.Template ? "cannot be a function template"
                    : model.HasValidate ? "cannot be overloaded"
                    : !function.Static ? "must be a static member function"
                    : function.Consteval ? "cannot be consteval"
                    : "";
                if (reason.Length != 0)
                {
                    throw new MetadataException($"{qualified}::Validate: the struct validation hook {reason}", "RMC2309", hint).At(site);
                }

                if (function.Access != "public" && !generatedBody)
                {
                    throw new MetadataException($"{qualified}::Validate: a private/protected struct validation hook requires ROCKS_GENERATED_BODY", "RMC2309", hint).At(site);
                }

                model.HasValidate = true;
                model.ValidateSite ??= site;
            }

            if (!isStruct && function.Name == "InitSubobjectDefaults")
            {
                const string hint = "Declare exactly one `static rocks::Result<void> InitSubobjectDefaults(rocks::SubobjectDefaultsContext& context) noexcept;`.";
                if (function.Template || model.HasInitSubobjectDefaults || !function.Static || function.Consteval)
                {
                    throw new MetadataException($"{qualified}::InitSubobjectDefaults: the subobject defaults hook must be one static non-template member function", "RMC3003", hint)
                        .At(site);
                }

                if (function.Access != "public" && !generatedBody)
                {
                    throw new MetadataException($"{qualified}::InitSubobjectDefaults: a private/protected hook requires ROCKS_GENERATED_BODY", "RMC3003", hint).At(site);
                }

                model.HasInitSubobjectDefaults = true;
                model.InitSubobjectDefaultsSite ??= site;
            }
        }

        if (isStruct && type.FriendFunctions.FirstOrDefault(item => item.Name == "Validate") is { Name: not null } friend)
        {
            throw new MetadataException($"{qualified}: a friend Validate is not a struct validation hook", "RMC2309",
                "Declare `static rocks::Result<void> Validate(const S& value) noexcept;` as a member instead.").At(new(type.File, friend.Line));
        }

        if (isStruct && type.UsingDeclarations.FirstOrDefault(item => item.Name == "Validate") is { Name: not null } usingValidate)
        {
            throw new MetadataException($"{qualified}: a using-declaration of Validate is not supported", "RMC2309",
                "Remove it: a reflected base's Validate hook already runs before the derived struct's own hook.").At(new(type.File, usingValidate.Line));
        }
    }

    private void BuildFunctions(ClassModel model, ParsedType type, bool isStruct, bool generatedBody, List<string> scopes)
    {
        var overloads = new Dictionary<string, int>(StringComparer.Ordinal);
        foreach (string name in type.Functions.Select(function => function.Name).Concat(type.OtherFunctions.Select(function => function.Name)))
        {
            overloads[name] = overloads.GetValueOrDefault(name) + 1;
        }

        foreach (ParsedFunction parsed in type.Functions)
        {
            string name = parsed.Name;
            string symbol = model.Name + "::" + name;
            SourceSite site = new(type.File, parsed.NameLine);
            try
            {
                BuildFunction(model, parsed, symbol, isStruct, generatedBody, overloads, scopes, site);
            }
            catch (MetadataException error) when (error.Site is null)
            {
                throw error.At(site);
            }
        }
    }

    private void BuildFunction(ClassModel model, ParsedFunction parsed, string symbol, bool isStruct, bool generatedBody, Dictionary<string, int> overloads,
        List<string> scopes, SourceSite site)
    {
        string name = parsed.Name;
        if (!AsciiIdentifier().IsMatch(name))
        {
            throw new MetadataException($"{symbol}: a reflected function needs an ASCII identifier name (operators and conversion functions are not reflected)", "RMC2701",
                "Reflect a named member function instead, for example `bool Equals(const T& other) const noexcept` for operator==.");
        }

        if (isStruct)
        {
            throw new MetadataException($"{symbol}: ROCKS_FUNCTION applies to ROCKS_CLASS member functions only", "RMC2701",
                "Reflected functions belong to classes (like UE UFUNCTION); put library functions on a class as static member functions.");
        }

        FunctionSpec spec = Specifiers.Function(parsed.Arguments, symbol, name);
        if (parsed.Access != "public" && !generatedBody)
        {
            throw new MetadataException($"{symbol}: a private/protected reflected function requires ROCKS_GENERATED_BODY", "RMC2701",
                "Make the function public or add ROCKS_GENERATED_BODY() to the class so the generated call can reach it.");
        }

        if (overloads.GetValueOrDefault(name) > 1)
        {
            throw new MetadataException($"{symbol}: a reflected function name cannot be overloaded", "RMC2702",
                "Give the reflected function a name with no other C++ overload (the metadata compiler names its parameter types through &Class::Function).");
        }

        // 닫는 괄호 뒤: [const] [&|&&] [noexcept[(…)]] [-> 반환] [= 0|= delete|= default] [override|final].
        IReadOnlyList<CppToken> trailing = parsed.TrailingTokens;
        int arrow = IndexOf(trailing, "->");
        IReadOnlyList<CppToken> qualifiers = arrow >= 0 ? [.. trailing.Take(arrow)] : trailing;
        int assign = IndexOf(qualifiers, "=");
        if (assign >= 0 && assign + 1 < qualifiers.Count && qualifiers[assign + 1].IsIdentifier("delete"))
        {
            throw new MetadataException($"{symbol}: a deleted function cannot be reflected", "RMC2701", "Remove ROCKS_FUNCTION from the deleted function.");
        }

        int noexceptAt = qualifiers.ToList().FindIndex(token => token.IsIdentifier("noexcept"));
        if (noexceptAt >= 0 && noexceptAt + 1 < qualifiers.Count && qualifiers[noexceptAt + 1].IsPunctuator("("))
        {
            bool unconditional = noexceptAt + 3 < qualifiers.Count && qualifiers[noexceptAt + 2].IsIdentifier("true") && qualifiers[noexceptAt + 3].IsPunctuator(")");
            if (!unconditional)
            {
                throw new MetadataException($"{symbol}: a reflected function must be unconditionally noexcept", "RMC2701",
                    "Write plain noexcept (or noexcept(true)); the generated call cannot propagate exceptions.");
            }
        }

        if (noexceptAt < 0)
        {
            throw new MetadataException($"{symbol}: a reflected function must be noexcept", "RMC2701",
                "Declare the function noexcept; the engine reports failures with Result instead of exceptions.");
        }

        if (qualifiers.Take(noexceptAt).Any(token => token.IsPunctuator("&") || token.IsPunctuator("&&")))
        {
            throw new MetadataException($"{symbol}: a reference-qualified member function cannot be reflected", "RMC2701",
                "Remove the & or && qualifier; the generated call invokes the function on the resolved object.");
        }

        FunctionModel function = new()
        {
            Id = Identity("function", symbol),
            Site = site,
            Name = name,
            Owner = model.Name,
            Spec = spec,
            IsStatic = parsed.Static,
            IsConst = qualifiers.Take(noexceptAt).Any(token => token.IsIdentifier("const")),
            IsVirtual = parsed.Virtual || trailing.Any(token => token.IsIdentifier("override")),
            IsPureVirtual = trailing.Count >= 2 && trailing[^2].IsPunctuator("=") && trailing[^1].Kind == CppTokenKind.Number && trailing[^1].Text == "0",
            IsFinal = trailing.Any(token => token.IsIdentifier("final"))
        };
        foreach ((string? specifiers, IReadOnlyList<CppToken> parameter) in parsed.Parameters)
        {
            int equals = IndexOf(parameter, "=");
            IReadOnlyList<CppToken> declarator = equals >= 0 ? [.. parameter.Take(equals)] : parameter;
            string parameterName = declarator.Count >= 2 && declarator[^1].Kind == CppTokenKind.Identifier ? declarator[^1].Text : "";
            if (parameterName.Length == 0)
            {
                throw new MetadataException($"{symbol}: every parameter of a reflected function needs a name", "RMC2701",
                    "Name the parameter; scripts and bindings refer to arguments by name.");
            }

            if (!AsciiIdentifier().IsMatch(parameterName))
            {
                throw new MetadataException($"{symbol}: parameter name '{parameterName}' must be an ASCII identifier", "RMC2701",
                    "Use [A-Za-z_][A-Za-z0-9_]* for reflected parameter names; descriptors and bindings store them as ASCII.");
            }

            if (equals >= 0)
            {
                throw new MetadataException($"{symbol}: parameter '{parameterName}' has a default argument", "RMC2701",
                    "Remove the default argument; reflected calls pass every argument (UE keeps defaults only as editor metadata).");
            }

            function.Parameters.Add(Slot(function, parameterName, Resolve([.. declarator.Take(declarator.Count - 1)], scopes, symbol),
                Specifiers.Parameter(specifiers, symbol, parameterName)));
        }

        if (function.Parameters.Count > FunctionRules.MaxParameters)
        {
            throw new MetadataException($"{symbol}: a reflected function takes at most {FunctionRules.MaxParameters} parameters", "RMC2701",
                "Group related arguments in a reflected struct parameter.");
        }

        IReadOnlyList<CppToken> returns = arrow >= 0 ? [.. trailing.Skip(arrow + 1).TakeWhile(token => !token.IsPunctuator("="))] : parsed.ReturnTokens;
        string result = Resolve(returns, scopes, symbol);
        if (result != "void")
        {
            function.Result = Slot(function, "", result);
        }

        model.Functions.Add(function);
        if (model.Functions.Count > FunctionRules.MaxFunctions)
        {
            throw new MetadataException($"{model.Name}: a class declares at most {FunctionRules.MaxFunctions} reflected functions", "RMC2701",
                "Split the functions across classes or components.");
        }
    }

    private static FieldModel Slot(FunctionModel function, string name, string spelling, NetFieldSpec? net = null) => new()
    {
        Id = "",
        Site = function.Site,
        Name = name,
        Owner = function.Owner,
        NativeSpelling = spelling,
        Spec = new(false, false, "", "") { Net = net ?? NetFieldSpec.None }
    };

    private static void BuildAccessors(ClassModel model, ParsedType type, bool isStruct)
    {
        foreach (ParsedAccessor accessor in type.Accessors)
        {
            SourceSite site = new(type.File, accessor.Line);
            string symbol = model.Name + "::" + accessor.Name;
            string macro = accessor.Setter ? "ROCKS_SETTER" : "ROCKS_GETTER";
            if (isStruct)
            {
                throw new MetadataException($"{symbol}: {macro} applies to ROCKS_CLASS fields only", "RMC2903",
                    "A struct value is written through the class field that holds it; put the setter on that class field.").At(site);
            }

            if (!AsciiIdentifier().IsMatch(accessor.Field))
            {
                throw new MetadataException($"{symbol}: {macro} needs the plain name of a field of this class", "RMC2903",
                    $"Write {macro}({(accessor.Name.Length == 0 ? "Name" : accessor.Name)}, field) with the C++ name of a ROCKS_PROPERTY field declared above it.").At(site);
            }

            if (!AsciiIdentifier().IsMatch(accessor.Name))
            {
                throw new MetadataException($"{symbol}: the {macro} function name must be an ASCII identifier", "RMC2903",
                    "Use [A-Za-z_][A-Za-z0-9_]* for the function name.").At(site);
            }

            model.Accessors.Add(new AccessorModel(accessor.Name, accessor.Field, accessor.Setter, site));
        }
    }

    private static void BuildRpcSenders(ClassModel model, ParsedType type, bool isStruct)
    {
        foreach (ParsedRpcSender sender in type.RpcSenders)
        {
            SourceSite site = new(type.File, sender.Line);
            try
            {
                RpcSpecifiers.CheckSender($"{model.Name}::{sender.Name}", sender.Name, sender.Rpc, isStruct);
            }
            catch (MetadataException error)
            {
                throw error.At(site);
            }

            model.RpcSenders.Add(new RpcSenderModel(sender.Name, sender.Rpc, site));
        }
    }

    private static int IndexOf(IReadOnlyList<CppToken> tokens, string punctuator)
    {
        for (int index = 0; index < tokens.Count; ++index)
        {
            if (tokens[index].IsPunctuator(punctuator))
            {
                return index;
            }
        }

        return -1;
    }
}
