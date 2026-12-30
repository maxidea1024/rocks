using System.Text.Json;

namespace Rocks.MetaCompiler;

// ClangAstParser 중 ROCKS_INTERFACE 레코드다(Docs/Design/InterfaceReflection.ko.md IR-D1·IR-D2·IR-D10·IR-D13 — IF1a). 판정은 선언 이름과
// 원문에 보이는 모양(base 목록·멤버 종류·`= 0`)으로만 하고 C++ 의미(데이터 멤버 없음)는 생성 코드의 static_assert가 본다(헤더 파서가 같은
// 규칙을 따른다 — IR-D13).
internal sealed partial class ClangAstParser
{
    private const string InterfaceHint =
        "A ROCKS_INTERFACE holds virtual and nonvirtual inline member functions only, derives from at most one public nonvirtual ROCKS_INTERFACE, " +
        "and declares ROCKS_GENERATED_BODY() (Docs/Design/InterfaceReflection.ko.md IR-D1).";

    private void VisitInterface(JsonElement node, string qualified, ModuleInput owner, string specifiers, SourceSite site)
    {
        InterfaceSpec spec = Specifiers.Interface(specifiers, qualified);
        string id = Identity("type", qualified);
        currentSite = site;
        JsonElement[] bases = node.TryGetProperty("bases", out JsonElement baseArray) ? baseArray.EnumerateArray().ToArray() : [];
        if (bases.Length > 1 || bases.Any(item => Text(item, "access") != "public" || Flag(item, "isVirtual")))
        {
            throw new MetadataException($"{qualified}: a ROCKS_INTERFACE derives from at most one public nonvirtual ROCKS_INTERFACE", "RMC3301", InterfaceHint);
        }

        JsonElement[] members = Children(node).ToArray();
        bool generatedBody = members.Any(member => Annotation(member, "rocks.generated") is not null);
        bool selfMarker = members.Any(member => Text(member, "kind") == "CXXMethodDecl" && Text(member, "name") == ReflectedSelfMarker);
        if (requireGeneratedBody && !(generatedBody && selfMarker))
        {
            throw new MetadataException($"{qualified}: a reflected interface must contain ROCKS_GENERATED_BODY()", "RMC2211",
                "Write ROCKS_GENERATED_BODY() as the first line inside the interface.");
        }

        bool unreflectedPure = false;
        bool hasVirtual = false;
        bool declaredDestructor = false;
        string access = Text(node, "tagUsed") == "class" ? "private" : "public";
        foreach (JsonElement member in members)
        {
            UpdateSite(member);
            string memberKind = Text(member, "kind");
            if (memberKind == "AccessSpecDecl")
            {
                access = Text(member, "access");
                continue;
            }

            // 소멸자는 protected 비가상이다(IR-D1 — 객체 소멸은 타입 연산표만, interface 포인터로 지우지 않는다).
            if (memberKind == "CXXDestructorDecl" && !Flag(member, "isImplicit"))
            {
                declaredDestructor = true;
                if (access != "protected" || Flag(member, "virtual"))
                {
                    throw new MetadataException($"{qualified}: the destructor of a ROCKS_INTERFACE must be protected and nonvirtual", "RMC3306",
                        "Declare `protected: ~IName() = default;` (objects are destroyed through their type, never through an interface pointer).");
                }
            }

            if (memberKind == "FieldDecl" || HasFieldAnnotation(member) || Annotation(member, "rocks.field.native") is not null)
            {
                throw new MetadataException($"{qualified}::{Text(member, "name")}: a ROCKS_INTERFACE cannot have data members", "RMC3302", InterfaceHint);
            }

            // interface의 ROCKS_FUNCTION은 public virtual 멤버 함수다(IF1c — 토큰 규칙: `virtual` 키워드, 접근 지정자). 형식 규칙은 클래스 함수와
            // 같다(ParseFunctions).
            bool reflected = Annotation(member, "rocks.function") is not null;
            if (reflected && (memberKind != "CXXMethodDecl" || !Flag(member, "virtual")))
            {
                throw new MetadataException($"{qualified}::{Text(member, "name")}: a ROCKS_FUNCTION of a ROCKS_INTERFACE must be a virtual member function",
                    "RMC3303", "Declare it `virtual` (pure or with a default body); implementers override it and calls dispatch virtually.");
            }

            if (reflected && access != "public")
            {
                throw new MetadataException($"{qualified}::{Text(member, "name")}: a ROCKS_FUNCTION of a ROCKS_INTERFACE must be public", "RMC3303",
                    "Interface functions are called through the interface; declare them under public:.");
            }

            if (!reflected && memberKind == "CXXMethodDecl" && Flag(member, "pure"))
            {
                unreflectedPure = true;
            }

            hasVirtual |= memberKind == "CXXMethodDecl" && Flag(member, "virtual");
        }

        currentSite = site;
        if (hasVirtual && !declaredDestructor)
        {
            throw new MetadataException($"{qualified}: a ROCKS_INTERFACE with virtual functions must declare a protected nonvirtual destructor", "RMC3306",
                "Declare `protected: ~IName() = default;` so the implicit public destructor cannot delete objects through the interface.");
        }

        // 리플렉션하지 않은 순수 가상 함수는 Sparks가 구현할 slot이 없다(IR-D2 — UiToolkit 7.3 (f)).
        if (unreflectedPure && !spec.NativeOnly)
        {
            throw new MetadataException($"{qualified}: a ROCKS_INTERFACE with unreflected pure virtual functions must be NativeOnly", "RMC3304",
                "Add NativeOnly (Sparks classes cannot implement functions that are not reflected), or reflect every pure virtual function.");
        }

        ClassModel model = new()
        {
            Name = qualified,
            Id = id,
            Site = site,
            Version = 1,
            Base = bases.Length == 0 ? "" : TypeSpelling(bases[0]),
            Abstract = false,
            IsInterface = true,
            NativeOnly = spec.NativeOnly,
            EditorOnly = spec.EditorOnly,
            Header = owner.Include,
            Private = owner.Private,
            // 기본 도구 이름(한정하지 않은 C++ 이름)과 같은 Name은 지정하지 않은 것과 같다.
            ToolName = spec.ToolName != TypeToolName.Default(qualified) ? spec.ToolName : "",
            HasGeneratedBody = generatedBody,
            Script = spec.Script
        };

        // interface 함수(IF1c — IR-D3)는 클래스 함수와 같은 해석기로 읽는다. 통지 대상(Notify — 번호는 클래스마다)과 계산 속성 접근자
        // (ScriptGetter·ScriptSetter)는 interface 함수가 될 수 없다(RMC3303).
        ParseFunctions(model, members, qualified, false, Text(node, "tagUsed") == "class" ? "private" : "public", generatedBody);
        foreach (FunctionModel function in model.Functions)
        {
            if (function.Spec.Notify || function.Spec.ScriptProperty.Length != 0)
            {
                throw new MetadataException($"{qualified}::{function.Name}: {(function.Spec.Notify ? "Notify" : "ScriptGetter/ScriptSetter")} does not apply to interface functions",
                    "RMC3303", "Interface functions are plain virtual calls; keep change notification and computed properties on classes.").At(function.Site);
            }
        }

        currentSite = site;
        classes.Add(qualified, model);
    }
}
