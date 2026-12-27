namespace Rocks.MetaCompiler;

// Sparks 재정의 가능 C++ 함수(ROCKS_FUNCTION(ScriptOverridable) — Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md e10-D1·33.6절 a-D1)의 규칙과 대리 클래스
// 대상이다. 실효 ScriptExtensible이 정해진 뒤(Resolve) 이 모듈 타입을 본다. 금지 지정자 조합(RMC2713의 EditorOnly·Pure·Notify·접근자·ScriptCallable)은
// Specifiers.Function이 먼저 거부한다.
internal static partial class SparksBinding
{
    // 대리 클래스가 재정의할 함수 하나다(Function은 선언 클래스의 함수, HasBody는 C++ 구현이 있어 기반 호출 항목을 내는가).
    internal sealed record ProxyFunction(FunctionModel Function, bool HasBody);

    // 이 모듈 타입의 재정의 가능 함수 규칙이다(RMC2710–2714·2716·2717).
    private static void CheckOverridables(SchemaModel schema)
    {
        foreach (ClassModel type in schema.Ordered.Where(type => !type.Imported && !type.IsEnum && !type.IsStruct))
        {
            foreach (FunctionModel function in type.Functions.Where(function => function.Spec.ScriptOverridable))
            {
                string symbol = type.Name + "::" + function.Name;
                if (type.IsInterface)
                {
                    throw new MetadataException($"{symbol}: an interface function cannot be ScriptOverridable", "RMC2714",
                        "Sparks classes implement interface functions directly (Implements); remove ScriptOverridable, or put it on the implementing class's override.")
                        .At(function.Site);
                }

                if (function.IsStatic)
                {
                    throw new MetadataException($"{symbol}: a static function cannot be ScriptOverridable", "RMC2713",
                        "Only virtual member functions can be overridden; remove ScriptOverridable or static.").At(function.Site);
                }

                if (!function.IsVirtual || function.IsFinal)
                {
                    throw new MetadataException($"{symbol}: a ScriptOverridable function must be virtual and not final", "RMC2710",
                        "Declare the function `virtual` (or `override` of a base virtual) without `final`; Sparks classes override it through a generated C++ subclass.")
                        .At(function.Site);
                }

                if (!type.ScriptExtensible || type.Final)
                {
                    throw new MetadataException($"{symbol}: {type.Name} {(type.Final ? "is final" : "is not ScriptExtensible")}, so Sparks classes cannot override the function",
                        "RMC2711", "Add ScriptExtensible to the class (and remove `final`), or remove ScriptOverridable.").At(function.Site);
                }

                if (function.IsPureVirtual && !type.DeclaredAbstract)
                {
                    throw new MetadataException($"{symbol}: a pure virtual ScriptOverridable function needs ROCKS_CLASS(Abstract)", "RMC2712",
                        "Declare the class ROCKS_CLASS(Abstract, ...), or give the function a C++ body.").At(function.Site);
                }

                if (function.IsPureVirtual && !function.ReturnsResult && function.Result is not null)
                {
                    throw new MetadataException($"{symbol}: a pure virtual ScriptOverridable function returns void or Result<T>", "RMC2712",
                        "Without a Sparks override there is no value to return; return Result<T> (the caller gets the reason) or give the function a C++ body.")
                        .At(function.Site);
                }
            }

            // 실효 확장 final 클래스는 대리를 만들 수 없다(물려받은 재정의 가능 함수를 Sparks class가 재정의하지 못한다).
            if (type.IsClass && type.Final && type.ScriptExtensible && ChainOverridables(schema, type).FirstOrDefault() is FunctionModel inherited)
            {
                throw new MetadataException($"{type.Name}: the final class is ScriptExtensible and inherits the ScriptOverridable function {inherited.Owner}::{inherited.Name}",
                    "RMC2711", "Sparks classes override it through a generated C++ subclass; remove `final`, or add NotScriptExtensible.").At(type.Site);
            }
        }

        // 대리가 생기는 클래스 P의 사슬에서 같은 모듈 클래스 L(P부터 선언 클래스 직전까지)이 재정의 가능 F를 리플렉션 없이 다시 선언하면:
        // final은 대리가 재정의할 수 없고(RMC2716), override가 아닌 같은 이름 멤버는 대리의 한정 기반 호출을 가리고(RMC2717), 순수 가상 F의
        // C++ 구현은 ScriptAbstract 약속(구현 없음)과 어긋난다(RMC2716). 다른 모듈의 L은 생성 static_assert(시그니처)가 본다.
        foreach (ClassModel proxied in schema.Ordered.Where(type => !type.Imported && HasProxy(schema, type)))
        {
            foreach (FunctionModel function in ChainOverridables(schema, proxied))
            {
                for (ClassModel? link = proxied; link is not null && link.Name != function.Owner; link = Parent(schema, link))
                {
                    if (link.Imported)
                    {
                        continue;
                    }

                    // 생성 접근자(ROCKS_SETTER·ROCKS_GETTER)와 보내는 함수(ROCKS_RPC_SENDER)도 override가 아닌 같은 이름 멤버다(두 앞단이 같은 Accessors로 본다).
                    IEnumerable<UnreflectedFunctionModel> members = link.UnreflectedFunctions
                        .Concat(link.Accessors.Select(accessor => new UnreflectedFunctionModel(accessor.Name, accessor.Site, false, false)))
                        .Concat(link.RpcSenders.Select(sender => new UnreflectedFunctionModel(sender.Name, sender.Site, false, false)));
                    foreach (UnreflectedFunctionModel declared in members.Where(declared => declared.Name == function.Name))
                    {
                        string symbol = $"{link.Name}::{declared.Name}";
                        if (declared.Final || (declared.Override && function.ScriptAbstract))
                        {
                            throw new MetadataException(declared.Final
                                    ? $"{symbol}: re-implements the ScriptOverridable function {function.Owner}::{function.Name} as final"
                                    : $"{symbol}: implements the pure ScriptOverridable function {function.Owner}::{function.Name} in C++",
                                "RMC2716", declared.Final
                                    ? $"Sparks classes derived from {proxied.Name} override the function; remove `final` (or add NotScriptExtensible to {proxied.Name})."
                                    : $"A pure ScriptOverridable function has no C++ implementation; remove the override, give the function a body where it is declared, or add NotScriptExtensible to {proxied.Name}.")
                                .At(declared.Site);
                        }

                        if (!declared.Override)
                        {
                            throw new MetadataException($"{symbol}: redeclares or hides the ScriptOverridable function {function.Owner}::{function.Name} without override",
                                "RMC2717", "A same-signature re-implementation needs `override`; a member with another signature hides the function — rename it.").At(declared.Site);
                        }
                    }
                }
            }
        }
    }

    // 기반 클래스다(Object 뿌리면 null).
    private static ClassModel? Parent(SchemaModel schema, ClassModel type) =>
        type.Base.Length == 0 || type.Base == ObjectRoot ? null : schema.Find(type.Base);

    // type과 기반 사슬의 재정의 가능 함수다(뿌리 쪽부터, 각자 선언 순서).
    private static IEnumerable<FunctionModel> ChainOverridables(SchemaModel schema, ClassModel type)
    {
        List<ClassModel> chain = [];
        for (ClassModel? link = type; link is not null; link = Parent(schema, link))
        {
            chain.Insert(0, link);
        }

        return chain.SelectMany(link => link.Functions.Where(function => function.Spec.ScriptOverridable));
    }

    // type에 대리 클래스 ScriptProxy<type>을 만드는가다: 실효 ScriptExtensible이고 final이 아닌 클래스이며 사슬에 재정의 가능 함수가 있다.
    internal static bool HasProxy(SchemaModel schema, ClassModel type) =>
        type.IsClass && type.ScriptExtensible && !type.Final && ChainOverridables(schema, type).Any();

    // 대리가 재정의할 함수 목록이다(사슬 순서). 순수 가상 함수는 기반 호출이 없다.
    internal static List<ProxyFunction> ProxyFunctions(SchemaModel schema, ClassModel type) =>
        [.. ChainOverridables(schema, type).Select(function => new ProxyFunction(function, !function.ScriptAbstract))];
}
