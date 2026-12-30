using System.Globalization;
using System.Text;

namespace Rocks.MetaCompiler;

// 리플렉션 함수(ROCKS_FUNCTION — Docs/Design/FunctionReflection.ko.md FD7·FD10)의 생성 코드다. 함수마다 호출 frame struct(매개변수 → 결과 →
// 실패 코드), invoke thunk(GeneratedType<T>의 static 멤버 — friend라 접근 수준과 무관하다), 실행 schema(FunctionSchema·ParameterSchema)와
// 연산 테이블(RuntimeFunctionOps·RuntimeParameterOps)을 낸다. EditorOnly 함수는 #if ROCKS_WITH_EDITOR로 감싸고, 배열은 끝 마커를 두어 모든 항목이
// 빠진 조합에서도 크기가 0이 아니다(span 크기는 마커를 뺀다).
internal static partial class CppEmitter
{
    private const string EditorCondition = "ROCKS_WITH_EDITOR";

    // 호출 frame struct 이름이다. 클래스 정규 이름의 마디와 함수 이름을 길이 접두로 잇는다(`game::Door::Open_Fast` →
    // RocksFrame_4game4Door9Open_Fast) — `_`로 잇기만 하면 `game::Door_Open::Fast`와 겹쳐 다른 생성 소스의 frame과 같은 외부 이름이 된다.
    private static string FrameName(ClassModel type, FunctionModel function) =>
        "RocksFrame_" + string.Concat(type.Name.Split("::").Append(function.Name).Select(part => part.Length.ToString(CultureInfo.InvariantCulture) + part));

    private static string InvokeName(FunctionModel function) => "RocksInvoke_" + function.Name;

    // 공개 전 객체의 주소로 부르는 thunk다(RuntimeFunctionOps::invokeUnpublished — 선언 subobject의 생성 인자가 setter를 지난다).
    // Sparks 계산 속성의 setter에만 낸다.
    private static bool HasUnpublishedInvoke(FunctionModel function) => function.Spec.ScriptSetter.Length != 0;

    // 받은 RPC를 실행하기 전에 묻는 thunk의 이름이다(RuntimeFunctionOps::validate).
    private static string ValidateName(FunctionModel function) => "RocksValidate_" + function.Name;

    private static string UnpublishedInvokeName(FunctionModel function) => "RocksInvokeUnpublished_" + function.Name;

    // 칸의 frame 멤버 C++ 형식이다(문자열 view는 String으로 잡는다). 정규 철자는 전역에서 찾도록 한정 이름이면 ::를 붙인다.
    private static string SlotType(FieldModel slot) =>
        slot.NativeSpelling == FunctionRules.StringViewSpelling ? "::" + FunctionRules.StringSpelling
        : slot.NativeSpelling.Contains("::", StringComparison.Ordinal) && !slot.NativeSpelling.StartsWith("::", StringComparison.Ordinal) ? "::" + slot.NativeSpelling
        : slot.NativeSpelling;

    // 함수 칸을 담은 함수 줄을 EditorOnly면 #if ROCKS_WITH_EDITOR로 감싼다.
    private static void FunctionGuarded(FunctionModel function, Action<string> sink, Action emit)
    {
        if (function.Spec.EditorOnly)
        {
            sink($"#if {EditorCondition}");
        }

        emit();
        if (function.Spec.EditorOnly)
        {
            sink("#endif");
        }
    }

    // 헤더의 GeneratedType<T> 안 thunk 선언이다.
    private static void EmitFunctionDeclarations(ClassModel type, Action<string> Line)
    {
        foreach (FunctionModel function in type.Functions)
        {
            FunctionGuarded(function, Line, () =>
            {
                Line($"static Result<void> {InvokeName(function)}(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle self, void* frame) noexcept;");
                if (HasUnpublishedInvoke(function))
                {
                    Line($"static Result<void> {UnpublishedInvokeName(function)}(::rocks::Object& self, void* frame) noexcept;");
                }

                if (function.Spec.Rpc.Validate.Length != 0)
                {
                    Line($"static Result<bool> {ValidateName(function)}(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle self, const void* frame) noexcept;");
                }
            });
        }
    }

    // 생성 소스의 frame struct·thunk 정의와 형식 static_assert다(Schema 앞).
    private static void EmitFunctionDefinitions(SchemaModel schema, ClassModel type, string native, string self, Action<string> Body)
    {
        foreach (FunctionModel function in type.Functions)
        {
            FunctionGuarded(function, Body, () =>
            {
                string frame = FrameName(type, function);
                List<(string Name, FieldModel Slot)> members = function.Parameters.Select((slot, index) => ($"p{index}", slot)).ToList();
                if (function.Result is FieldModel result)
                {
                    members.Add(("result", result));
                }

                // 강한 참조를 담는 struct는 호출 frame(Registry 밖 버퍼)에 둘 수 없다(RMC2704 — struct 형질은 생성 코드가 안다).
                foreach ((string _, FieldModel slot) in members.Where(member => member.Slot.StructTarget && member.Slot.Reference is not null))
                {
                    string structure = "::" + schema.Find(slot.Reference!).NativeName;
                    Body($"static_assert(!GeneratedType<{structure}>::ContainsStrongReference, \"{function.Owner}::{function.Name}: a struct holding object references cannot be a reflected function parameter or result (RMC2704)\");");
                }

                // 값 매개변수는 frame의 인자를 복사해 넘긴다(Invoke는 같은 frame으로 여러 번 부른다 — 인자가 남는다).
                foreach (int index in function.ByValueParameters.Order())
                {
                    Body($"static_assert(IsCopyConstructibleV<{SlotType(function.Parameters[index])}>, \"{function.Owner}::{function.Name}: parameter " +
                        $"'{function.Parameters[index].Name}' cannot be copied; take it as const& (RMC2704)\");");
                }

                // 칸은 detail::FrameSlot(정렬된 byte 저장소)이라 값 형식이 표준 배치가 아니어도 frame은 표준 배치다(offsetof — 실행 schema의 칸
                // 위치). 생성자가 선언 순서로 값을 만들고 소멸자가 거꾸로 부순다.
                Body("namespace detail::generated_frames {");
                Body($"struct {frame} {{");
                if (members.Count == 0)
                {
                    Body($"explicit {frame}(Allocator&) noexcept {{}}");
                }
                else
                {
                    Body($"explicit {frame}(Allocator& allocator) noexcept {{");
                    foreach ((string name, FieldModel _) in members)
                    {
                        Body($"{name}.Construct(allocator);");
                    }

                    Body("}");
                    Body($"~{frame}() noexcept {{");
                    foreach ((string name, FieldModel _) in Enumerable.Reverse(members))
                    {
                        Body($"{name}.Destroy();");
                    }

                    Body("}");
                }

                Body($"{frame}(const {frame}&) = delete;");
                Body($"{frame}& operator=(const {frame}&) = delete;");
                foreach ((string name, FieldModel slot) in members)
                {
                    Body($"detail::FrameSlot<{SlotType(slot)}> {name};");
                }

                Body("ErrorCode error = ErrorCode::None;");
                Body("};");
                Body("} // namespace detail::generated_frames");
                Body($"Result<void> {self}::{InvokeName(function)}(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle self, void* frame) noexcept {{");
                // 인자·결과·실패 코드가 없는 함수는 frame을 쓰지 않는다.
                Body(members.Count != 0 || function.ReturnsResult
                    ? $"auto& f = *static_cast<detail::generated_frames::{frame}*>(frame);"
                    : "static_cast<void>(frame);");
                string arguments = FrameArguments(function);
                string call;
                if (function.IsStatic)
                {
                    Body("static_cast<void>(self);");
                    Body("if (auto owned = registry.VerifyAccess(access); !owned) {");
                    Body("return owned;");
                    Body("}");
                    call = $"{native}::{function.Name}({arguments})";
                }
                else if (type.IsInterface)
                {
                    // interface 함수는 대상을 Object로 열고 실제 타입의 구현 테이블에서 interface 포인터를 찾아 가상 호출한다(Docs/Design/
                    // InterfaceReflection.ko.md IR-D7 — C++ 구현·리플렉션 override 모두 닿는다). C++ 포인터가 없으면 Sparks 구현인지 보고 host에
                    // 넘긴다(ScriptRuntime 45장 e-D3). 둘 다 아니면 TypeMismatch다.
                    // 쓰기 함수는 읽기 Borrow로 구현 여부를 먼저 본다(미구현 객체의 쓰기 Borrow가 변경 마커를 올리지 않게).
                    string interfaceId = $"GeneratedType<{native}>::Id()";
                    if (!function.IsConst)
                    {
                        Body("{");
                        Body("auto probe = registry.Resolve<::rocks::Object>(access, self);");
                        Body("if (!probe) {");
                        Body("return Result<void>::Failure(probe.Error());");
                        Body("}");
                        Body($"auto implemented = ObjectCast<{native}>(probe.Value());");
                        Body("if (!implemented) {");
                        Body("return Result<void>::Failure(implemented.Error());");
                        Body("}");
                        Body("if (implemented.Value() == nullptr) {");
                        Body("auto object = probe.Value().Get();");
                        Body("if (!object) {");
                        Body("return Result<void>::Failure(object.Error());");
                        Body("}");
                        Body($"if (!detail::ScriptImplementsInterface(*object.Value(), {interfaceId})) {{");
                        Body("return Result<void>::Failure(ErrorCode::TypeMismatch);");
                        Body("}");
                        Body("}");
                        Body("}");
                    }

                    Body($"auto borrow = registry.{(function.IsConst ? "Resolve" : "ResolveForWrite")}<::rocks::Object>(access, self);");
                    Body("if (!borrow) {");
                    Body("return Result<void>::Failure(borrow.Error());");
                    Body("}");
                    Body($"auto target = ObjectCast<{native}>(borrow.Value());");
                    Body("if (!target) {");
                    Body("return Result<void>::Failure(target.Error());");
                    Body("}");
                    Body("if (target.Value() == nullptr) {");
                    EmitScriptInterfaceCall(function, interfaceId, Body);
                    Body("}");
                    call = $"target.Value()->{function.Name}({arguments})";
                }
                else
                {
                    // const 함수는 대상을 읽기로, 그 밖은 쓰기로 해석한다(FD8 — encode 고정 중이면 Busy, MutationStamp가 오른다).
                    Body($"auto borrow = registry.{(function.IsConst ? "Resolve" : "ResolveForWrite")}<{native}>(access, self);");
                    Body("if (!borrow) {");
                    Body("return Result<void>::Failure(borrow.Error());");
                    Body("}");
                    Body("auto target = borrow.Value().Get();");
                    Body("if (!target) {");
                    Body("return Result<void>::Failure(target.Error());");
                    Body("}");
                    call = $"target.Value()->{function.Name}({arguments})";
                }

                EmitFrameCall(function, call, Body);
                Body("}");
                if (HasUnpublishedInvoke(function))
                {
                    // 호출자(FunctionCall::InvokeUnpublished)가 self의 타입을 이미 확인했다.
                    Body($"Result<void> {self}::{UnpublishedInvokeName(function)}(::rocks::Object& self, void* frame) noexcept {{");
                    Body($"auto& f = *static_cast<detail::generated_frames::{frame}*>(frame);");
                    EmitFrameCall(function, $"static_cast<{native}&>(self).{function.Name}({arguments})", Body);
                    Body("}");
                }

                EmitValidateThunk(function, frame, native, self, Body);
            });
        }
    }

    // RPC의 검증 함수를 frame의 인자로 부르는 thunk다(Docs/Design/GameNetworking 8.10절). 대상은 읽기로 연다.
    private static void EmitValidateThunk(FunctionModel function, string frame, string native, string self, Action<string> Body)
    {
        string name = function.Spec.Rpc.Validate;
        if (name.Length == 0)
        {
            return;
        }

        Body($"Result<bool> {self}::{ValidateName(function)}(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle self, const void* frame) noexcept {{");
        Body($"static_assert(IsSameV<decltype(&{native}::{name}), detail::RpcValidatorType<decltype(&{native}::{function.Name})>>, \"RMC3515: {native[2..]}::{name} must be " +
            $"bool {name}(<the parameters of {function.Name}>) const noexcept\");");
        Body(function.Parameters.Count != 0
            ? $"const auto& f = *static_cast<const detail::generated_frames::{frame}*>(frame);"
            : "static_cast<void>(frame);");
        Body($"auto borrow = registry.Resolve<{native}>(access, self);");
        Body("if (!borrow) {");
        Body("return Result<bool>::Failure(borrow.Error());");
        Body("}");
        Body("auto target = borrow.Value().Get();");
        Body("if (!target) {");
        Body("return Result<bool>::Failure(target.Error());");
        Body("}");
        Body($"return Result<bool>::Success(target.Value()->{name}({FrameArguments(function)}));");
        Body("}");
    }

    // 보내는 함수(ROCKS_RPC_SENDER)의 정의다(8.10절). 전역 범위에 낸다. 갈래가 로컬이면 본문을 바로 부르고, 원격이면 인자의 주소를 넘긴다. 문자열
    // view는 직렬화기가 읽는 String으로 옮긴다. 객체는 로컬 본문이 없앨 수 있으므로 그 뒤에 만지지 않는다.
    private static void EmitRpcSenders(ClassModel type, Action<string> Body)
    {
        string native = "::" + type.NativeName;
        foreach (RpcSenderModel sender in type.RpcSenders)
        {
            FunctionModel function = type.Functions.First(own => own.Name == sender.Function);
            int count = function.Parameters.Count;
            bool IsText(int index) => function.Parameters[index].NativeSpelling == FunctionRules.StringViewSpelling;
            string Declared(FieldModel slot, int index)
            {
                string value = IsText(index) ? "::" + FunctionRules.StringViewSpelling : SlotType(slot);
                return function.ReferenceParameters.Contains(index) ? $"const {value}& p{index}" : $"{value} p{index}";
            }

            Body(SiteComment(type.Header, sender.Site.Line, $"{type.Name}::{sender.Name}"));
            Body($"auto {native}::{sender.Name}({string.Join(", ", function.Parameters.Select(Declared))}) noexcept -> void {{");
            string label = $"{type.Name}::{sender.Name}";
            Body($"::rocks::detail::RpcSend send(*this, ::rocks::{GuidValue(function.Id)}, ::rocks::StringView({Label(label)}, {Encoding.UTF8.GetByteCount(label)}));");
            Body("if (send.Route() == ::rocks::RpcRoute::Local) {");
            // RPC의 이름이 이 함수의 지역 이름(send, p0)과 같을 수 있다.
            Body($"this->{function.Name}({string.Join(", ", Enumerable.Range(0, count).Select(index => $"p{index}"))});");
            Body("} else if (send.Route() == ::rocks::RpcRoute::Remote) {");
            foreach (int index in Enumerable.Range(0, count).Where(IsText))
            {
                Body($"::rocks::String text{index}(send.TextAllocator());");
                Body($"if (!send.CopyText(text{index}, p{index})) {{");
                Body("return;");
                Body("}");
            }

            if (count == 0)
            {
                Body("send.Submit({});");
            }
            else
            {
                string addresses = string.Join(", ", Enumerable.Range(0, count).Select(index => $"::rocks::platform::AddressOf({(IsText(index) ? "text" : "p")}{index})"));
                Body($"const void* const arguments[] = {{{addresses}}};");
                Body("send.Submit(arguments);");
            }

            Body("}");
            Body("}");
        }
    }

    // C++ interface 포인터가 없는 대상의 Sparks 구현 호출이다(ScriptRuntime 45장 e-D3). host가 frame의 결과·실패 칸을 쓴다. host가 부르지
    // 못하면 33.4절 순수 가상 열이다: void는 아무것도 하지 않고, Result<T>는 실패 칸에 이유를 쓰고, 값 반환은 쓸 결과가 없어 호출 실패다.
    private static void EmitScriptInterfaceCall(FunctionModel function, string interfaceId, Action<string> Body)
    {
        Body("auto object = borrow.Value().Get();");
        Body("if (!object) {");
        Body("return Result<void>::Failure(object.Error());");
        Body("}");
        Body($"if (!detail::ScriptImplementsInterface(*object.Value(), {interfaceId})) {{");
        Body("return Result<void>::Failure(ErrorCode::TypeMismatch);");
        Body("}");
        Body($"const ExternalInvokeOutcome invoked = detail::InvokeScript(*object.Value(), {GuidValue(function.Id)}, frame);");
        if (function.ReturnsResult)
        {
            Body("if (!invoked.called) {");
            Body("f.error = invoked.reason;");
            Body("}");
        }
        else if (function.Result is not null)
        {
            Body("if (!invoked.called) {");
            Body("return Result<void>::Failure(invoked.reason);");
            Body("}");
        }
        else
        {
            Body("static_cast<void>(invoked);");
        }

        Body("return Result<void>::Success();");
    }

    // thunk의 호출과 결과 기록이다(frame `f`의 result·error 칸 — invoke thunk와 기반 호출 thunk가 같이 쓴다). 함수 본문의 끝 return까지 낸다.
    private static void EmitFrameCall(FunctionModel function, string call, Action<string> Body)
    {
        if (function.ReturnsResult)
        {
            Body($"auto done = {call};");
            Body("if (!done) {");
            Body("f.error = done.Error();");
            Body("return Result<void>::Success();");
            Body("}");
            if (function.Result is not null)
            {
                Body("f.result.Get() = Move(done.Value());");
            }
        }
        else if (function.Result is not null)
        {
            Body($"f.result.Get() = {call};");
        }
        else
        {
            Body($"{call};");
        }

        Body("return Result<void>::Success();");
    }

    // frame에서 인자를 읽는 호출 인자 목록이다(문자열 view는 frame의 String에서 view를 꺼낸다).
    private static string FrameArguments(FunctionModel function) => string.Join(", ", function.Parameters.Select((slot, index) =>
        slot.NativeSpelling == FunctionRules.StringViewSpelling ? $"f.p{index}.Get().View()" : $"f.p{index}.Get()"));

    // 칸 하나의 ParameterSchema 초기화다({이름, 값, 원소, 키, flags, maxElements, offset, net}). net은 지정자 블록의 이름이다(없으면 "").
    private static string SlotSchema(FieldModel slot, string frame, string member, string net = "") =>
        SlotSchemaAt(slot, $"static_cast<uint32>(offsetof(detail::generated_frames::{frame}, {member})){(net.Length == 0 ? "" : ", &" + net)}");

    private static string ParameterNetName(FunctionModel function, int index) => $"rocksParameterNet_{index}_{function.Name}";

    // 칸 하나의 ParameterSchema 초기화이고 offset 식을 받는다(함수 frame은 offsetof, 이벤트 frame은 EventFrameShape — EventReflection ED17).
    private static string SlotSchemaAt(FieldModel slot, string offset)
    {
        string value = slot.HasElement
            ? $"{{ValueKind::{slot.Kind}, Guid{{}}}}"
            : $"{{ValueKind::{slot.Kind}, {(slot.HasTargetType ? GuidValue(slot.ReferenceId) : "Guid{}")}}}";
        string element = slot.HasElement ? $"{{ValueKind::{slot.ElementKind}, {(slot.HasTargetType ? GuidValue(slot.ReferenceId) : "Guid{}")}}}" : "{}";
        string key = slot.IsMap ? $"{{ValueKind::{slot.KeyKind}, {(slot.KeyHasTargetType ? GuidValue(slot.KeyReferenceId) : "Guid{}")}}}" : "{}";
        // ObjectHandle 칸은 ParameterFlags::ObjectHandle(값 형식이 WeakObjectRef<Object>와 같아 바인딩 서명 비교가 이 flag로 가른다 — EventReflection ED5).
        string flags = slot.NativeSpelling == FunctionRules.ObjectHandleSpelling ? "static_cast<uint32>(ParameterFlags::ObjectHandle)" : "0u";
        return $"{{{View(slot.Name)}, {value}, {element}, {key}, {flags}, {(slot.IsCounted ? slot.MaxElements : 0)}u, {offset}}}";
    }

    // Schema() 안의 함수 서술 배열이다. 함수가 있으면 TypeSchema 초기화의 functions 칸 문자열을, 없으면 ""를 돌려준다.
    private static string EmitFunctionSchemas(ClassModel type, Action<string> Body)
    {
        if (type.Functions.Count == 0)
        {
            return "";
        }

        foreach (FunctionModel function in type.Functions.Where(function => function.Parameters.Count != 0))
        {
            string frame = FrameName(type, function);
            for (int index = 0; index < function.Parameters.Count; ++index)
            {
                if (!function.Parameters[index].Spec.Net.IsEmpty)
                {
                    Body($"static const FieldNetMeta {ParameterNetName(function, index)}{NetSpecifiers.Initializer(function.Parameters[index], View)};");
                }
            }

            FunctionGuarded(function, Body, () => Body(
                $"static const ParameterSchema rocksParameters_{function.Name}[] = {{{string.Join(", ", function.Parameters.Select((slot, index) => SlotSchema(slot, frame, $"p{index}", slot.Spec.Net.IsEmpty ? "" : ParameterNetName(function, index))))}}};"));
        }

        foreach (FunctionModel function in type.Functions.Where(function => function.Spec.Rpc.IsRpc))
        {
            Body($"static const FunctionNetMeta rocksFunctionNet_{function.Name}{RpcSpecifiers.Initializer(function.Spec.Rpc)};");
        }

        Body("static const FunctionSchema functions[] = {");
        foreach (FunctionModel function in type.Functions)
        {
            string frame = FrameName(type, function);
            string parameters = function.Parameters.Count == 0 ? "{}" : $"Span<const ParameterSchema>(rocksParameters_{function.Name}, {function.Parameters.Count})";
            string result = function.Result is FieldModel slot
                ? SlotSchema(slot, frame, "result").Replace(View(slot.Name), "{}", StringComparison.Ordinal)
                : "{}";
            string toolName = function.Spec.ToolName.Length == 0 ? "{}" : View(function.Spec.ToolName);
            string head = $"FunctionSchema{{{GuidValue(function.Id)}, {View(function.Name)}, {toolName}, {function.Flags}u, {parameters}, {result}, " +
                $"static_cast<uint32>(sizeof(detail::generated_frames::{frame})), static_cast<uint32>(alignof(detail::generated_frames::{frame}))";
            FunctionGuarded(function, Body, () =>
            {
                if (!function.Spec.Cheat)
                {
                    // net은 help 뒤 끝 칸이다.
                    Body(head + (function.Spec.Rpc.IsRpc ? $", {{}}, &rocksFunctionNet_{function.Name}}}," : "},"));
                    return;
                }

                // 치트 도움말은 출시 빌드 실행 파일에 남기지 않는다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.6절).
                Body(head + ",");
                Body("#if ROCKS_BUILD_RELEASE");
                Body("{}},");
                Body("#else");
                Body($"{View(function.Spec.Help)}}},");
                Body("#endif");
            });
        }

        // 끝 마커(모든 함수가 EditorOnly인 게임 조합에서도 배열 크기가 0이 아니다 — span이 뺀다).
        Body("FunctionSchema{},");
        Body("};");
        return "Span<const FunctionSchema>(functions, sizeof(functions) / sizeof(functions[0]) - 1)";
    }

    // Ops() 안의 함수 연산 테이블이다.
    private static void EmitFunctionOps(ClassModel type, string self, Action<string> Body)
    {
        if (type.Functions.Count == 0)
        {
            return;
        }

        foreach (FunctionModel function in type.Functions.Where(function => function.Parameters.Count != 0))
        {
            FunctionGuarded(function, Body, () => Body(
                $"static const RuntimeParameterOps rocksParameterOps_{function.Name}[] = {{{string.Join(", ", function.Parameters.Select(slot => $"detail::ParameterOpsOf<{SlotType(slot)}>()"))}}};"));
        }

        Body("static const RuntimeFunctionOps functions[] = {");
        foreach (FunctionModel function in type.Functions)
        {
            string frame = $"detail::generated_frames::{FrameName(type, function)}";
            string parameters = function.Parameters.Count == 0 ? "{}" : $"Span<const RuntimeParameterOps>(rocksParameterOps_{function.Name}, {function.Parameters.Count})";
            string result = function.Result is FieldModel slot ? $"detail::ParameterOpsOf<{SlotType(slot)}>()" : "{}";
            string error = function.ReturnsResult ? $"static_cast<uint32>(offsetof({frame}, error))" : "0u";
            string unpublished = HasUnpublishedInvoke(function) ? $"&{self}::{UnpublishedInvokeName(function)}" : "nullptr";
            string validate = function.Spec.Rpc.Validate.Length != 0 ? $", &{self}::{ValidateName(function)}" : "";
            FunctionGuarded(function, Body, () => Body(
                $"RuntimeFunctionOps{{{GuidValue(function.Id)}, &detail::ConstructFunctionFrame<{frame}>, &detail::DestroyFunctionFrame<{frame}>, " +
                $"&{self}::{InvokeName(function)}, {parameters}, {result}, {error}, {unpublished}{validate}}},"));
        }

        Body("RuntimeFunctionOps{},");
        Body("};");
        Body("ops.functions = Span<const RuntimeFunctionOps>(functions, sizeof(functions) / sizeof(functions[0]) - 1);");
    }
}
