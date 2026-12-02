namespace Rocks.MetaCompiler;

// HeaderFrontEnd 중 ROCKS_INTERFACE 모델 구성이다(clang 앞단 ClangAstParser.VisitInterface와 같은 규칙·진단 — Docs/Design/InterfaceReflection.ko.md IR-D1·IR-D2·IR-D10·
// IR-D13, ReflectionHeaderParser 2.6절). 판정은 토큰 모양(base 목록·멤버 종류·virtual·= 0)으로만 하고 C++ 의미는 생성 static_assert가 본다.
internal sealed partial class HeaderFrontEnd
{
    private const string InterfaceHint =
        "A ROCKS_INTERFACE holds virtual and nonvirtual inline member functions only, derives from at most one public nonvirtual ROCKS_INTERFACE, " +
        "and declares ROCKS_GENERATED_BODY() (Docs/Design/InterfaceReflection.ko.md IR-D1).";

    private void BuildInterface(ModuleInput input, ParsedType type)
    {
        string qualified = type.QualifiedName;
        SourceSite markerSite = new(type.File, type.MarkerLine);
        SourceSite classSite = new(type.File, type.Line);
        InterfaceSpec spec;
        try
        {
            spec = Specifiers.Interface(type.Arguments, qualified);
        }
        catch (MetadataException error) when (error.Site is null)
        {
            throw error.At(markerSite);
        }

        string id = Identity("type", qualified);
        if (type.Bases.Count > 1 || type.Bases.Any(item => item.Access != "public" || item.Virtual))
        {
            throw new MetadataException($"{qualified}: a ROCKS_INTERFACE derives from at most one public nonvirtual ROCKS_INTERFACE", "RMC3301", InterfaceHint).At(classSite);
        }

        bool generatedBody = type.GeneratedBodyLines.Count != 0;
        if (requireGeneratedBody && !generatedBody)
        {
            throw new MetadataException($"{qualified}: a reflected interface must contain ROCKS_GENERATED_BODY()", "RMC2211",
                "Write ROCKS_GENERATED_BODY() as the first line inside the interface.").At(classSite);
        }

        // 선언 순서대로 본다(clang 앞단은 멤버 순서로 처음 걸린 규칙을 알린다).
        var members = new List<(int Line, Action Check)>();
        foreach (ParsedMember member in type.Members)
        {
            members.Add((member.NameLine, () => throw new MetadataException($"{qualified}::{member.Name}: a ROCKS_INTERFACE cannot have data members", "RMC3302",
                InterfaceHint).At(new(type.File, member.NameLine))));
        }

        foreach ((string name, int line) in type.UnannotatedDataMembers)
        {
            members.Add((line, () => throw new MetadataException($"{qualified}::{name}: a ROCKS_INTERFACE cannot have data members", "RMC3302", InterfaceHint)
                .At(new(type.File, line))));
        }

        bool declaredDestructor = false;
        foreach (ParsedMemberFunction function in type.OtherFunctions.Where(function => function.Destructor))
        {
            declaredDestructor = true;
            if (function.Access != "protected" || function.Virtual)
            {
                members.Add((function.Line, () => throw new MetadataException($"{qualified}: the destructor of a ROCKS_INTERFACE must be protected and nonvirtual", "RMC3306",
                    "Declare `protected: ~IName() = default;` (objects are destroyed through their type, never through an interface pointer).").At(new(type.File, function.Line))));
            }
        }

        // interface의 ROCKS_FUNCTION은 public virtual 멤버 함수다(IF1c — 토큰 규칙).
        foreach (ParsedFunction function in type.Functions)
        {
            SourceSite site = new(type.File, function.NameLine);
            if (!function.Virtual)
            {
                members.Add((function.NameLine, () => throw new MetadataException($"{qualified}::{function.Name}: a ROCKS_FUNCTION of a ROCKS_INTERFACE must be a virtual member function",
                    "RMC3303", "Declare it `virtual` (pure or with a default body); implementers override it and calls dispatch virtually.").At(site)));
            }
            else if (function.Access != "public")
            {
                members.Add((function.NameLine, () => throw new MetadataException($"{qualified}::{function.Name}: a ROCKS_FUNCTION of a ROCKS_INTERFACE must be public", "RMC3303",
                    "Interface functions are called through the interface; declare them under public:.").At(site)));
            }
        }

        foreach ((int _, Action check) in members.OrderBy(member => member.Line))
        {
            check();
        }

        bool hasVirtual = type.OtherFunctions.Any(function => function.Virtual) || type.Functions.Any(function => function.Virtual);
        if (hasVirtual && !declaredDestructor)
        {
            throw new MetadataException($"{qualified}: a ROCKS_INTERFACE with virtual functions must declare a protected nonvirtual destructor", "RMC3306",
                "Declare `protected: ~IName() = default;` so the implicit public destructor cannot delete objects through the interface.").At(classSite);
        }

        // 리플렉션하지 않은 순수 가상 함수는 Sparks가 구현할 slot이 없다(IR-D2).
        if (type.OtherFunctions.Any(function => function.Pure && !function.Destructor) && !spec.NativeOnly)
        {
            throw new MetadataException($"{qualified}: a ROCKS_INTERFACE with unreflected pure virtual functions must be NativeOnly", "RMC3304",
                "Add NativeOnly (Sparks classes cannot implement functions that are not reflected), or reflect every pure virtual function.").At(classSite);
        }

        List<string> enclosing = Scopes(qualified, []);
        string baseName = type.Bases.Count == 0 ? "" : Resolve(type.Bases[0].TypeTokens, enclosing, qualified);
        ClassModel model = new()
        {
            Name = qualified,
            Id = id,
            Site = classSite,
            Version = 1,
            Base = baseName,
            Abstract = false,
            IsInterface = true,
            NativeOnly = spec.NativeOnly,
            EditorOnly = spec.EditorOnly,
            Header = input.Include,
            Private = input.Private,
            // 기본 도구 이름(한정하지 않은 C++ 이름)과 같은 Name은 지정하지 않은 것과 같다.
            ToolName = spec.ToolName != TypeToolName.Default(qualified) ? spec.ToolName : "",
            HasGeneratedBody = generatedBody,
            Script = spec.Script
        };

        // interface 함수(IF1c — IR-D3)는 클래스 함수와 같은 해석기로 읽는다. 통지 대상과 계산 속성 접근자는 interface 함수가 될 수 없다(RMC3303).
        BuildFunctions(model, type, false, generatedBody, Scopes(qualified, baseName.Length == 0 ? [] : [baseName]));
        foreach (FunctionModel function in model.Functions)
        {
            if (function.Spec.Notify || function.Spec.ScriptProperty.Length != 0)
            {
                throw new MetadataException($"{qualified}::{function.Name}: {(function.Spec.Notify ? "Notify" : "ScriptGetter/ScriptSetter")} does not apply to interface functions",
                    "RMC3303", "Interface functions are plain virtual calls; keep change notification and computed properties on classes.").At(function.Site);
            }
        }

        classes.Add(qualified, model);
    }
}
