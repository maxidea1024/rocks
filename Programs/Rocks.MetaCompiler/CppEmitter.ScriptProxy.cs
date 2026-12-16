using System.Globalization;

namespace Rocks.MetaCompiler;

// Sparks 재정의 가능 함수(ROCKS_FUNCTION(ScriptOverridable) — Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md 33.6절 a-D3·a-D4·a-D5)의 생성 코드다.
// 선언 클래스는 함수마다 스크립트 호출 helper(RocksScriptCall_F — frame을 만들어 인자를 복사하고 host를 부른다)와 기반 호출 thunk 몸통
// (RocksScriptBase_F — frame을 읽어 받은 호출을 한다)을 GeneratedType<X>에 둔다. 대리가 생기는 클래스 X(실효 ScriptExtensible·final 아님·사슬에 재정의
// 가능 함수)는 생성 소스에 `template <> class ScriptProxy<X> final : public X`를 두고 Ops()가 RuntimeScriptProxyOps를 싣는다.
internal static partial class CppEmitter
{
    private static string ScriptCallName(FunctionModel function) => "RocksScriptCall_" + function.Name;

    private static string ScriptBaseName(FunctionModel function) => "RocksScriptBase_" + function.Name;

    // 선언 클래스의 멤버 함수 포인터 형식이다(형질 인자 — a-D4).
    private static string MemberPointer(FunctionModel function) => $"decltype(&::{function.Owner}::{function.Name})";

    private static string ScriptResultType(FunctionModel function) => $"detail::MemberResultT<{MemberPointer(function)}>";

    private static string ScriptParameterType(FunctionModel function, int index) =>
        $"detail::MemberParamT<{MemberPointer(function)}, {index.ToString(CultureInfo.InvariantCulture)}>";

    // 매개변수 선언 목록이다(`detail::MemberParamT<…, 0> p0, …`). prefix가 있으면 앞에 붙인다.
    private static string ScriptParameters(FunctionModel function, string prefix = "")
    {
        IEnumerable<string> parameters = function.Parameters.Select((_, index) => $"{ScriptParameterType(function, index)} p{index}");
        return string.Join(", ", prefix.Length == 0 ? parameters : parameters.Prepend(prefix));
    }

    private static string ScriptArguments(FunctionModel function) => string.Join(", ", function.Parameters.Select((_, index) => $"p{index}"));

    // 기반 호출 thunk가 받는 실제 호출 형식이다(대리가 직접 기반으로 한정한 호출을 준다).
    private static string ScriptBaseCallType(FunctionModel function) =>
        $"{ScriptResultType(function)} (*call)({ScriptParameters(function, (function.IsConst ? "const " : "") + "::" + function.Owner + "&")}) noexcept";

    // 헤더의 GeneratedType<T> 안 helper 선언이다(재정의 가능 함수마다 — 순수 가상은 기반 호출이 없다).
    private static void EmitScriptCallDeclarations(ClassModel type, Action<string> Line)
    {
        foreach (FunctionModel function in type.Functions.Where(function => function.Spec.ScriptOverridable))
        {
            string self = function.IsConst ? "const Object& self" : "Object& self";
            Line($"static ScriptCallOutcome<{ScriptResultType(function)}> {ScriptCallName(function)}({ScriptParameters(function, self)}) noexcept;");
            if (!function.ScriptAbstract)
            {
                Line($"static Result<void> {ScriptBaseName(function)}(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle self, void* frame, " +
                    $"{ScriptBaseCallType(function)}) noexcept;");
            }
        }
    }

    // 생성 소스의 helper 정의다(frame struct 뒤 — EmitFunctionDefinitions 다음).
    private static void EmitScriptCallDefinitions(ClassModel type, string self, Action<string> Body)
    {
        foreach (FunctionModel function in type.Functions.Where(function => function.Spec.ScriptOverridable))
        {
            string frame = $"detail::generated_frames::{FrameName(type, function)}";
            string outcome = $"ScriptCallOutcome<{ScriptResultType(function)}>";
            string selfParameter = function.IsConst ? "const Object& self" : "Object& self";
            // 호출 helper(a-D3): frame을 객체 값 allocator로 만들고 인자를 복사한 뒤 host를 부른다. 복사 실패는 called 거짓과 그 오류다.
            Body($"{outcome} {self}::{ScriptCallName(function)}({ScriptParameters(function, selfParameter)}) noexcept {{");
            Body($"using Outcome = {outcome};");
            Body("Allocator* allocator = detail::ObjectValueAllocator(self);");
            Body("if (allocator == nullptr) {");
            Body(Failed("ErrorCode::WrongContext"));
            Body("}");
            Body($"{frame} f(*allocator);");
            for (int index = 0; index < function.Parameters.Count; ++index)
            {
                string copy = function.Parameters[index].NativeSpelling == FunctionRules.StringViewSpelling
                    ? $"f.p{index}.Get().TryAssign(p{index})"
                    : $"detail::TryCopyValue(f.p{index}.Get(), p{index}, *allocator)";
                Body($"if (auto copied = {copy}; !copied) {{");
                Body(Failed("copied.Error()"));
                Body("}");
            }

            Body($"const ExternalInvokeOutcome invoked = detail::InvokeScript(self, {GuidValue(function.DispatchId)}, &f);");
            Body("if (!invoked.called) {");
            Body(Failed("invoked.reason"));
            Body("}");
            if (function.Result is null && !function.ReturnsResult)
            {
                Body("return Outcome{true, ErrorCode::None};");
            }
            else
            {
                Body("Outcome outcome{true, ErrorCode::None, {}};");
                string result = ScriptResultType(function);
                if (!function.ReturnsResult)
                {
                    Body("outcome.value.Emplace(Move(f.result.Get()));");
                }
                else if (function.Result is null)
                {
                    Body($"outcome.value.Emplace(f.error != ErrorCode::None ? {result}::Failure(f.error) : {result}::Success());");
                }
                else
                {
                    Body($"outcome.value.Emplace(f.error != ErrorCode::None ? {result}::Failure(f.error) : {result}::Success(Move(f.result.Get())));");
                }

                Body("return outcome;");
            }

            Body("}");
            if (function.ScriptAbstract)
            {
                continue;
            }

            // 기반 호출 thunk 몸통(a-D5): FD8 대상 해석 뒤 frame 인자로 대리가 준 한정 호출을 한다(InvokeBase).
            Body($"Result<void> {self}::{ScriptBaseName(function)}(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle self, void* frame, " +
                $"{ScriptBaseCallType(function)}) noexcept {{");
            Body(function.Parameters.Count != 0 || function.Result is not null || function.ReturnsResult
                ? $"auto& f = *static_cast<{frame}*>(frame);"
                : "static_cast<void>(frame);");
            Body($"auto borrow = registry.{(function.IsConst ? "Resolve" : "ResolveForWrite")}<::{function.Owner}>(access, self);");
            Body("if (!borrow) {");
            Body("return Result<void>::Failure(borrow.Error());");
            Body("}");
            Body("auto target = borrow.Value().Get();");
            Body("if (!target) {");
            Body("return Result<void>::Failure(target.Error());");
            Body("}");
            string arguments = FrameArguments(function);
            EmitFrameCall(function, $"call(*target.Value(){(arguments.Length == 0 ? "" : ", " + arguments)})", Body);
            Body("}");

            string Failed(string reason) => function.Result is null && !function.ReturnsResult
                ? $"return Outcome{{false, {reason}}};"
                : $"return Outcome{{false, {reason}, {{}}}};";
        }
    }

    // 대리 클래스 ScriptProxy<X>(a-D5)다. 대리가 없으면 false다.
    private static bool EmitScriptProxy(SchemaModel schema, ClassModel type, string native, Action<string> Body)
    {
        if (!SparksBinding.HasProxy(schema, type))
        {
            return false;
        }

        List<SparksBinding.ProxyFunction> functions = SparksBinding.ProxyFunctions(schema, type);
        string proxy = $"ScriptProxy<{native}>";
        Body($"template <> class {proxy} final : public {native} {{");
        Body("public:");
        // 생성자는 X의 것을 그대로 물려받는다(접근 수준 그대로 — protected 생성자도 아래 RocksConstruct가 부른다).
        Body($"using {native}::{type.NativeName.Split("::")[^1]};");
        foreach (SparksBinding.ProxyFunction entry in functions)
        {
            FunctionModel function = entry.Function;
            string owner = "::" + function.Owner;
            string result = ScriptResultType(function);
            string name = function.Name;
            Body($"static constexpr Guid rocksId_{name} = {GuidValue(function.DispatchId)};");
            Body($"static inline uint32 rocksOffThread_{name} = 0;");
            if (function.Owner != type.Name)
            {
                Body($"static_assert(detail::SameMemberSignatureV<&{owner}::{name}, &{native}::{name}>, \"RMC2717: {type.Name}::{name} hides or changes the ScriptOverridable " +
                    $"function {function.Owner}::{name}; re-implement it with the same signature and override (a final re-implementation is RMC2716)\");");
                // 순수 F를 중간 클래스(다른 모듈 포함)가 C++로 구현하면 &X::F의 클래스 부분이 선언 클래스가 아니다(대리가 그 구현을
                // 조용히 덮지 않게 — RMC2716, 같은 모듈은 메타가 먼저 거부한다).
                if (function.ScriptAbstract)
                {
                    Body($"static_assert(IsSameV<decltype(&{owner}::{name}), decltype(&{native}::{name})>, \"RMC2716: a class between {function.Owner} and {type.Name} " +
                        $"implements the pure ScriptOverridable function {function.Owner}::{name} in C++; remove that implementation, or add NotScriptExtensible to {type.Name}\");");
                }
            }

            Body($"{result} {name}({ScriptParameters(function)}){(function.IsConst ? " const" : "")} noexcept override {{");
            Body($"const ScriptOverrideCheck check = detail::ScriptOverrides(*this, rocksId_{name});");
            Body("if (check == ScriptOverrideCheck::OffThread) {");
            Body($"detail::ReportOffThreadOverride(\"{type.Name}\", \"{name}\", rocksOffThread_{name});");
            if (!entry.HasBody && function.ReturnsResult)
            {
                Body($"return {result}::Failure(ErrorCode::WrongThread);");
            }

            Body("}");
            string call = $"GeneratedType<{owner}>::{ScriptCallName(function)}({ScriptArguments(function).Insert(0, function.Parameters.Count == 0 ? "*this" : "*this, ")})";
            bool voidResult = function.Result is null && !function.ReturnsResult;
            if (entry.HasBody)
            {
                // 본문 있는 F(33.4절): 재정의가 돌면 그 결과, 아니면 직접 기반의 C++ 구현이다.
                Body("if (check == ScriptOverrideCheck::Overridden) {");
                Body($"auto called = {call};");
                Body("if (called.called) {");
                Body(voidResult ? "return;" : "return Move(*called.value);");
                Body("}");
                Body("}");
                Body($"return {native}::{name}({ScriptArguments(function)});");
            }
            else if (voidResult)
            {
                // 순수 가상 void: 재정의가 없거나 돌지 않으면 아무것도 하지 않는다(UE ImplementableEvent).
                Body("if (check == ScriptOverrideCheck::Overridden) {");
                Body($"static_cast<void>({call});");
                Body("}");
            }
            else
            {
                // 순수 가상 Result<T>: 원인을 결과로 돌려준다(33.4절 — 재정의 없음은 생성자 안이라 WrongContext).
                Body("if (check == ScriptOverrideCheck::NotOverridden) {");
                Body($"return {result}::Failure(ErrorCode::WrongContext);");
                Body("}");
                Body("if (check == ScriptOverrideCheck::NotReady) {");
                Body($"return {result}::Failure(ErrorCode::NotReady);");
                Body("}");
                Body($"auto called = {call};");
                Body("if (!called.called) {");
                Body($"return {result}::Failure(called.reason);");
                Body("}");
                Body("return Move(*called.value);");
            }

            Body("}");
            if (entry.HasBody)
            {
                string target = $"{(function.IsConst ? "const " : "")}{owner}& target";
                Body($"static Result<void> RocksBase_{name}(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle self, void* frame) noexcept {{");
                Body($"return GeneratedType<{owner}>::{ScriptBaseName(function)}(registry, access, self, frame, +[]({ScriptParameters(function, target)}) noexcept -> {result} {{");
                Body($"return static_cast<{(function.IsConst ? "const " : "")}{native}&>(target).{native}::{name}({ScriptArguments(function)});");
                Body("});");
                Body("}");
            }
        }

        // 클래스 construct·destroy와 같은 계약이다(allocator 생성자가 있으면 그것 — MakeRuntimeTypeOps와 같은 선택). 대리는 friend 문맥이라
        // X에 protected X(Allocator&)와 public X()가 함께 있으면 기본값 레코드(public 문맥 — X())와 생성자가 갈린다(드문 경우 — 40장 33.7절).
        Body("template <class Self = ScriptProxy>");
        Body("static Object* RocksConstruct(void* memory, Allocator& allocator) noexcept {");
        Body("if constexpr (requires(void* storage, Allocator& source) { ::new (storage) Self(source); }) {");
        Body("return ::new (memory) Self(allocator);");
        Body("} else {");
        Body("return ::new (memory) Self();");
        Body("}");
        Body("}");
        Body("static void RocksDestroy(Object* object) noexcept {");
        Body("static_cast<ScriptProxy*>(object)->~ScriptProxy();");
        Body("}");
        List<SparksBinding.ProxyFunction> bodies = [.. functions.Where(entry => entry.HasBody)];
        int entries = 0;
        Body("static constexpr RuntimeScriptBaseCall rocksBaseCalls[] = {");
        foreach (SparksBinding.ProxyFunction entry in bodies)
        {
            Body($"RuntimeScriptBaseCall{{rocksId_{entry.Function.Name}, &RocksBase_{entry.Function.Name}}},");
            ++entries;
            // IR-D14 override는 클래스 함수 자신의 ID로도 찾는다(interface 함수 handle과 클래스 함수 handle 둘 다 InvokeBase할 수 있다 —
            // 두 frame은 같은 시그니처라 배치가 같다).
            if (entry.Function.InterfaceFunction.Length != 0)
            {
                Body($"RuntimeScriptBaseCall{{{GuidValue(entry.Function.Id)}, &RocksBase_{entry.Function.Name}}},");
                ++entries;
            }
        }

        // 끝 표지(기반 호출이 없는 대리 — 순수 가상만 — 에서도 배열 크기가 0이 아니다).
        Body("RuntimeScriptBaseCall{},");
        Body("};");
        Body($"static constexpr usize rocksBaseCallCount = {entries.ToString(CultureInfo.InvariantCulture)};");
        Body("};");
        Body($"static_assert(sizeof({proxy}) == sizeof({native}) && alignof({proxy}) == alignof({native}), \"ScriptProxy<{type.Name}> must have the layout of {type.Name}\");");
        Body($"static_assert(!::rocks::IsAbstractV<{proxy}>, \"{type.Name} has a pure virtual function that is not ScriptOverridable; mark it ScriptOverridable or implement it, " +
            "so Sparks classes can derive from the class\");");
        return true;
    }

    // Ops() 안의 대리 연산표다.
    private static void EmitScriptProxyOps(string native, Action<string> Body)
    {
        string proxy = $"ScriptProxy<{native}>";
        Body($"ops.scriptProxy.construct = &{proxy}::RocksConstruct<>;");
        Body($"ops.scriptProxy.destroy = &{proxy}::RocksDestroy;");
        Body($"ops.scriptProxy.baseCalls = Span<const RuntimeScriptBaseCall>({proxy}::rocksBaseCalls, {proxy}::rocksBaseCallCount);");
    }
}
