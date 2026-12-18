#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Object/FunctionCall.h>
#include <Object/Interface.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/ReclaimObserver.h>
#include <Object/ScriptProxy.h>
#include <Object/TypeRegistry.h>
#include <Platform/Thread.h>
#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.generated.h>
#include <TestSupport/Test.h>

// Sparks 재정의 대리 클래스(ScriptProxy<T> — Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md 33.6절
// a-D5·a-D6·a-D8) 시험이다. 메타 컴파일러가 fixture(ScriptOverrideFixture.h)마다 만든 대리
// construct·destroy와 가짜 host(재정의 표·호출 기록 —
// RuntimeExternalInstanceOps::overrides·invoke)로 스크립트 클래스를 흉내 내 등록하고, C++ 가상
// 호출이 재정의 판정(33.4절 표)을 따르는지, frame 인자·결과 왕복, 인자 복사 실패, 다른
// 스레드·Registry 없음·준비되지 않은 객체, 기반 호출 (FunctionCall::InvokeBase), 등록 거부, native
// 파생이 대리를 물려받지 않음을 본다. Sparks 구현 interface(ScriptRuntime 45장 e-D2·e-D3)의 등록
// 규칙과 생성 interface thunk의 host 분기도 같은 가짜 host로 본다.
using namespace rocks;
using reflection_fixture::IFixtureScored;
using reflection_fixture::IFixtureSignaled;
using reflection_fixture::IScriptOverrideProbe;
using reflection_fixture::ScriptOverrideAbstract;
using reflection_fixture::ScriptOverrideBase;
using reflection_fixture::ScriptOverrideDerived;

namespace script_proxy_tests_file {

// native 파생(RegisterNativeClass)이다 — 대리를 물려받지 않는다.
class NativeOverrideChild : public ScriptOverrideBase {
    ROCKS_NATIVE_TYPE(NativeOverrideChild, ScriptOverrideBase, 0x2b7e5c1d9a4f4e31ull,
                      0x8c6d0f3a5b2e4d17ull)

public:
    using ScriptOverrideBase::ScriptOverrideBase;
};

namespace {

constexpr usize MaxOverrides = 8;

// 가짜 스크립트 클래스의 TypeId다(기반마다 하나, 등록 거부 시험용 하나).
constexpr TypeId FakeBaseType{0x5350524f58590000ull, 1};
constexpr TypeId FakeAbstractType{0x5350524f58590000ull, 2};
constexpr TypeId FakeDerivedType{0x5350524f58590000ull, 3};
constexpr TypeId RejectedType{0x5350524f58590000ull, 4};
// Sparks 구현 interface 시험의 가짜 스크립트 타입이다(ScriptOverrideAbstract 기반 — 구현 표, 거부
// 경우, 외부 호출 없는 기준).
constexpr TypeId FakeScoredType{0x5350524f58590000ull, 5};
constexpr TypeId OffsetScoredType{0x5350524f58590000ull, 6};
constexpr TypeId FlaggedScoredType{0x5350524f58590000ull, 7};
constexpr TypeId SilentType{0x5350524f58590000ull, 8};
constexpr TypeId SilentScoredType{0x5350524f58590000ull, 9};

// fixture X의 기반 호출 항목 수다: 본문 있는 재정의 가능 함수 15와 IR-D14 override Probe의 둘째
// 항목(클래스 함수 자신의 ID).
constexpr usize BaseOverridableCount = 17;

// 가짜 host가 첫 매개변수 칸에서 읽는 값의 종류다.
enum class ArgumentKind : uint8 {
    None,
    Int32,
    String,
    Array
};

// 가짜 host다: 재정의한 함수 ID 목록, 호출 기록, 결과 주입.
struct FakeHost {
    Guid overridden[MaxOverrides] = {};
    usize overriddenCount = 0;
    uint32 invokes = 0;
    Guid lastFunction{};
    // invoke가 돌려줄 called 거짓의 원인이다(None이면 called 참).
    ErrorCode refuse = ErrorCode::None;
    // invoke가 쓸 결과 칸(int32 또는 bool)과 실패 코드 칸이다.
    bool writeInt = false;
    bool writeBool = false;
    bool writeError = false;
    uint32 resultOffset = 0;
    int32 resultInt = 0;
    bool resultBool = false;
    uint32 errorOffset = 0;
    ErrorCode error = ErrorCode::None;
    // 첫 매개변수 칸에서 읽을 값의 종류(int32·String 길이·Array 합)와 읽은 값이다.
    ArgumentKind argumentKind = ArgumentKind::None;
    uint32 argumentOffset = 0;
    int64 argument = 0;

    void Override(const Guid& id) noexcept {
        overridden[overriddenCount++] = id;
    }

    void Clear() noexcept {
        refuse = ErrorCode::None;
        writeInt = false;
        writeBool = false;
        writeError = false;
        argumentKind = ArgumentKind::None;
        argument = 0;
    }
};

FakeHost& HostOf(const RuntimeExternalInstanceOps& self) noexcept {
    return *static_cast<FakeHost*>(const_cast<void*>(self.context));
}

// attach 안의 가상 호출 결과다(공개 전 객체 — 33.4절 NotReady 행).
struct AttachProbe {
    bool base = false;
    bool abstract = false;
    int32 score = 0;
    ErrorCode evaluate = ErrorCode::None;
};

AttachProbe* attachProbe = nullptr;

Result<void> FakeAttach(const RuntimeExternalInstanceOps&, ObjectHandle, Object& object) noexcept {
    if (attachProbe != nullptr && attachProbe->base) {
        attachProbe->score = static_cast<ScriptOverrideBase&>(object).Score(1);
    }

    if (attachProbe != nullptr && attachProbe->abstract) {
        auto evaluated = static_cast<ScriptOverrideAbstract&>(object).Evaluate(1);
        attachProbe->evaluate = evaluated ? ErrorCode::None : evaluated.Error();
    }

    return Result<void>::Success();
}

void FakeRelease(const RuntimeExternalInstanceOps&, ObjectHandle) noexcept {
}

bool FakeOverrides(const RuntimeExternalInstanceOps& self, const Guid& functionId) noexcept {
    const FakeHost& host = HostOf(self);
    for (usize index = 0; index < host.overriddenCount; ++index) {
        if (host.overridden[index] == functionId) {
            return true;
        }
    }

    return false;
}

ExternalInvokeOutcome FakeInvoke(const RuntimeExternalInstanceOps& self, ObjectHandle,
                                 const Guid& functionId, void* frame) noexcept {
    FakeHost& host = HostOf(self);
    ++host.invokes;
    host.lastFunction = functionId;
    if (host.refuse != ErrorCode::None) {
        return {false, host.refuse};
    }

    uint8* bytes = static_cast<uint8*>(frame);
    if (host.argumentKind == ArgumentKind::Int32) {
        host.argument = *reinterpret_cast<const int32*>(bytes + host.argumentOffset);
    } else if (host.argumentKind == ArgumentKind::String) {
        host.argument = static_cast<int64>(
            reinterpret_cast<const String*>(bytes + host.argumentOffset)->View().ByteCount());
    } else if (host.argumentKind == ArgumentKind::Array) {
        int64 total = 0;
        for (const int32 value :
             *reinterpret_cast<const Array<int32>*>(bytes + host.argumentOffset)) {
            total += value;
        }

        host.argument = total;
    }

    if (host.writeInt) {
        *reinterpret_cast<int32*>(bytes + host.resultOffset) = host.resultInt;
    }

    if (host.writeBool) {
        *reinterpret_cast<bool*>(bytes + host.resultOffset) = host.resultBool;
    }

    if (host.writeError) {
        *reinterpret_cast<ErrorCode*>(bytes + host.errorOffset) = host.error;
    }

    return {true, ErrorCode::None};
}

// 기반 ops에서 스크립트 클래스 ops를 만든다(ScriptRuntime SR-D8 합성과 같다 — 객체는 대리로
// 만들고 부수며, 대리 연산은 물려받는다).
RuntimeTypeOps FakeOps(const RuntimeTypeOps& base, FakeHost& host) noexcept {
    RuntimeTypeOps ops;
    ops.size = base.size;
    ops.alignment = base.alignment;
    ops.nativeType = base.nativeType;
    ops.construct = base.scriptProxy.construct;
    ops.destroy = base.scriptProxy.destroy;
    ops.trace = base.trace;
    ops.fields = base.fields;
    ops.nativeBaseType = base.nativeType;
    ops.parallelTraceSafe = base.parallelTraceSafe;
    ops.hasStrongReferences = base.hasStrongReferences;
    ops.completeFieldLayout = base.completeFieldLayout;
    ops.generatedFieldCodecs = base.generatedFieldCodecs;
    ops.referenceLayout = base.referenceLayout;
    ops.scriptProxy = base.scriptProxy;
    ops.externalInstance.context = &host;
    ops.externalInstance.attach = &FakeAttach;
    ops.externalInstance.release = &FakeRelease;
    ops.externalInstance.overrides = &FakeOverrides;
    ops.externalInstance.invoke = &FakeInvoke;
    return ops;
}

TypeSchema FakeSchema(TypeId id, const TypeSchema& base) noexcept {
    TypeSchema schema;
    schema.id = id;
    schema.version = 1;
    schema.name = {"FakeScript", 10};
    schema.baseType = base.id;
    // 파생 schema는 기반 필드를 같은 ID로 싣는다(스크립트 클래스는 자기 필드를 뒤에 더한다).
    schema.fields = base.fields;
    schema.editorOnlyFieldIds = base.editorOnlyFieldIds;
    schema.flags = base.flags & ~static_cast<uint32>(TypeFlags::Abstract);
    schema.interfaces = base.interfaces;
    return schema;
}

// 시험 하나의 문맥이다: fixture 타입과 가짜 스크립트 타입 셋(X·A·Y 기반) 등록.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registry(allocator, types, {0x53505859, 1}) {
    }

    bool Register() noexcept {
        return GeneratedType<IScriptOverrideProbe>::Register(types) &&
               GeneratedType<ScriptOverrideBase>::Register(types) &&
               GeneratedType<ScriptOverrideAbstract>::Register(types) &&
               GeneratedType<ScriptOverrideDerived>::Register(types) &&
               types.Register(FakeSchema(FakeBaseType, GeneratedType<ScriptOverrideBase>::Schema()),
                              FakeOps(GeneratedType<ScriptOverrideBase>::Ops(), host)) &&
               types.Register(
                   FakeSchema(FakeAbstractType, GeneratedType<ScriptOverrideAbstract>::Schema()),
                   FakeOps(GeneratedType<ScriptOverrideAbstract>::Ops(), host)) &&
               types.Register(
                   FakeSchema(FakeDerivedType, GeneratedType<ScriptOverrideDerived>::Schema()),
                   FakeOps(GeneratedType<ScriptOverrideDerived>::Ops(), host));
    }

    template <class T>
    T* Make(TypeId type, RootRef<T>& root) noexcept {
        auto created = registry.NewObject<T>(access, type);
        if (!created) {
            return nullptr;
        }

        root = Move(created.Value());
        auto borrow = registry.ResolveForWrite<T>(access, root.Handle());
        if (!borrow) {
            return nullptr;
        }

        auto target = borrow.Value().Get();
        return target ? target.Value() : nullptr;
    }

    // 선언 클래스 T의 함수 name의 실행 schema다.
    template <class T>
    const FunctionSchema* Function(const char* name) noexcept {
        auto function = types.FindFunctionByName(TypeIdOf<T>(), name);
        return function ? &function.Value().Schema() : nullptr;
    }

    template <class T>
    uint32 ErrorOffset(const char* name) noexcept {
        auto function = types.FindFunctionByName(TypeIdOf<T>(), name);
        return function ? function.Value().Ops().errorOffset : 0;
    }

    FakeHost host;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
};

constexpr uint32 Flags(FunctionFlags flag) noexcept {
    return static_cast<uint32>(flag);
}

// 몇 번째 allocation부터 실패하게 할 수 있는 allocator다(인자 복사 실패 주입).
class SwitchAllocator final : public Allocator {
public:
    explicit SwitchAllocator(Allocator& backing) noexcept : backing_(backing) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        if (fail) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return backing_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return backing_.Deallocate(address);
    }

    bool fail = false;

private:
    Allocator& backing_;
};

class OverrideLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors +=
            event.category == StringView("Object.ScriptOverride") && event.level == LogLevel::Error
                ? 1u
                : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 errors = 0;
};

LogSystemConfig ManualLogs() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    return config;
}

// 다른 스레드에서 부른 결과다.
struct WorkerCalls {
    ScriptOverrideBase* base = nullptr;
    ScriptOverrideAbstract* abstract = nullptr;
    int32 first = 0;
    int32 second = 0;
    ErrorCode evaluate = ErrorCode::None;
};

void CallFromWorker(void* raw) noexcept {
    auto& calls = *static_cast<WorkerCalls*>(raw);
    calls.first = calls.base->Score(2);
    calls.second = calls.base->Score(3);
    auto evaluated = calls.abstract->Evaluate(1);
    calls.evaluate = evaluated ? ErrorCode::None : evaluated.Error();
}

struct ReclaimProbe final : ReclaimObserver {
    bool seen = false;
    int32 score = 0;

    void OnObjectReclaimed(ObjectHandle, Object& object) noexcept override {
        seen = true;
        score = static_cast<ScriptOverrideBase&>(object).Score(1);
    }
};

} // namespace

// 생성 연산: 재정의 가능 함수가 있는 확장 클래스마다 대리가 있고(추상 기반 포함), 기반 호출
// 항목은 본문 있는 함수마다 하나다. schema flag에 ScriptOverridable·ScriptAbstract가 실린다.
TEST(ScriptProxy_GeneratedOpsAndFlags) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    const RuntimeTypeOps base = GeneratedType<ScriptOverrideBase>::Ops();
    const RuntimeTypeOps abstract = GeneratedType<ScriptOverrideAbstract>::Ops();
    const RuntimeTypeOps derived = GeneratedType<ScriptOverrideDerived>::Ops();
    CHECK(base.scriptProxy.construct != nullptr && base.scriptProxy.destroy != nullptr);
    CHECK(base.scriptProxy.baseCalls.Size() == BaseOverridableCount);
    CHECK(abstract.scriptProxy.construct != nullptr);
    CHECK(abstract.construct == nullptr);
    CHECK(abstract.scriptProxy.baseCalls.IsEmpty());
    CHECK(derived.scriptProxy.baseCalls.Size() == BaseOverridableCount);

    const FunctionSchema* ping = scene.Function<ScriptOverrideBase>("Ping");
    const FunctionSchema* peek = scene.Function<ScriptOverrideBase>("Peek");
    const FunctionSchema* evaluate = scene.Function<ScriptOverrideAbstract>("Evaluate");
    REQUIRE(ping != nullptr && peek != nullptr && evaluate != nullptr);
    CHECK(ping->flags == Flags(FunctionFlags::ScriptOverridable));
    CHECK(peek->flags == (Flags(FunctionFlags::Const) | Flags(FunctionFlags::ScriptOverridable)));
    CHECK(evaluate->flags ==
          (Flags(FunctionFlags::ReturnsResult) | Flags(FunctionFlags::ScriptOverridable) |
           Flags(FunctionFlags::ScriptAbstract)));
}

// 재정의 없음은 C++ 구현이다(host를 부르지 않는다).
TEST(ScriptProxy_NotOverriddenRunsNative) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* object = scene.Make<ScriptOverrideBase>(FakeBaseType, root);
    REQUIRE(object != nullptr);
    object->Ping(3);
    CHECK(object->calls == 1 && object->lastValue == 3);
    CHECK(object->Score(4) == 5);
    object->CallReset();
    CHECK(object->lastValue == 0);
    CHECK(scene.host.invokes == 0);
}

// 재정의 있음: host가 함수 ID와 frame(인자·결과·실패 코드)으로 불리고 C++ 구현은 돌지 않는다.
TEST(ScriptProxy_OverriddenRoundTrip) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    const char* names[] = {"Ping", "Score", "Check", "Peek", "Measure", "Sum", "Reset"};
    for (const char* name : names) {
        const FunctionSchema* function = scene.Function<ScriptOverrideBase>(name);
        REQUIRE(function != nullptr);
        scene.host.Override(function->id);
    }

    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* object = scene.Make<ScriptOverrideBase>(FakeBaseType, root);
    REQUIRE(object != nullptr);
    FakeHost& host = scene.host;

    // void: 인자가 frame에 있다.
    const FunctionSchema* ping = scene.Function<ScriptOverrideBase>("Ping");
    host.argumentKind = ArgumentKind::Int32;
    host.argumentOffset = ping->parameters[0].offset;
    object->Ping(7);
    CHECK(host.argument == 7 && host.lastFunction == ping->id);
    CHECK(object->calls == 0);

    // 값 반환.
    const FunctionSchema* score = scene.Function<ScriptOverrideBase>("Score");
    host.Clear();
    host.argumentKind = ArgumentKind::Int32;
    host.argumentOffset = score->parameters[0].offset;
    host.writeInt = true;
    host.resultOffset = score->result.offset;
    host.resultInt = 40;
    CHECK(object->Score(4) == 40);
    CHECK(host.argument == 4);

    // Result<bool>: 값과 스크립트의 정상 실패(Error case).
    const FunctionSchema* check = scene.Function<ScriptOverrideBase>("Check");
    host.Clear();
    host.writeBool = true;
    host.resultOffset = check->result.offset;
    host.resultBool = true;
    host.writeError = true;
    host.errorOffset = scene.ErrorOffset<ScriptOverrideBase>("Check");
    host.error = ErrorCode::None;
    auto checked = object->Check(1);
    REQUIRE(checked);
    CHECK(checked.Value());
    host.error = ErrorCode::InvalidArgument;
    auto failed = object->Check(1);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);

    // const 함수.
    const FunctionSchema* peek = scene.Function<ScriptOverrideBase>("Peek");
    host.Clear();
    host.writeInt = true;
    host.resultOffset = peek->result.offset;
    host.resultInt = 9;
    const ScriptOverrideBase& view = *object;
    CHECK(view.Peek() == 9);

    // 문자열 view 인자는 frame의 String으로 복사된다.
    const FunctionSchema* measure = scene.Function<ScriptOverrideBase>("Measure");
    host.Clear();
    host.argumentKind = ArgumentKind::String;
    host.argumentOffset = measure->parameters[0].offset;
    host.writeInt = true;
    host.resultOffset = measure->result.offset;
    host.resultInt = 11;
    CHECK(object->Measure(StringView("hello")) == 11);
    CHECK(host.argument == 5);

    // Array 인자는 깊게 복사된다.
    const FunctionSchema* sum = scene.Function<ScriptOverrideBase>("Sum");
    host.Clear();
    host.argumentKind = ArgumentKind::Array;
    host.argumentOffset = sum->parameters[0].offset;
    host.writeInt = true;
    host.resultOffset = sum->result.offset;
    host.resultInt = -1;
    Array<int32> values(allocator);
    REQUIRE(values.TryPushBack(1) && values.TryPushBack(2) && values.TryPushBack(3));
    CHECK(object->Sum(values) == -1);
    CHECK(host.argument == 6);

    // private 가상 함수.
    host.Clear();
    object->CallReset();
    CHECK(host.lastFunction == scene.Function<ScriptOverrideBase>("Reset")->id);
    CHECK(object->calls == 0);
}

// host가 called 거짓을 돌려주면 본문 있는 함수는 C++ 구현이다.
TEST(ScriptProxy_RefusedCallRunsNative) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    scene.host.Override(scene.Function<ScriptOverrideBase>("Score")->id);
    scene.host.refuse = ErrorCode::DependencyFailed;
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* object = scene.Make<ScriptOverrideBase>(FakeBaseType, root);
    REQUIRE(object != nullptr);
    CHECK(object->Score(4) == 5);
    CHECK(scene.host.invokes == 1 && object->calls == 1);
}

// 순수 가상(33.4절 순수 열): 재정의 없음 — void는 아무것도 안 하고 Result는 WrongContext,
// called 거짓 — 그 원인, 재정의 결과는 그대로.
TEST(ScriptProxy_AbstractFunctionRules) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    RootRef<ScriptOverrideAbstract> root;
    ScriptOverrideAbstract* object = scene.Make<ScriptOverrideAbstract>(FakeAbstractType, root);
    REQUIRE(object != nullptr);
    object->Signal(1);
    auto unbound = object->Evaluate(1);
    CHECK(!unbound && unbound.Error() == ErrorCode::WrongContext);
    CHECK(scene.host.invokes == 0);

    const FunctionSchema* signal = scene.Function<ScriptOverrideAbstract>("Signal");
    const FunctionSchema* evaluate = scene.Function<ScriptOverrideAbstract>("Evaluate");
    scene.host.Override(signal->id);
    scene.host.Override(evaluate->id);
    scene.host.refuse = ErrorCode::DependencyFailed;
    object->Signal(1);
    auto refused = object->Evaluate(1);
    CHECK(!refused && refused.Error() == ErrorCode::DependencyFailed);
    CHECK(scene.host.invokes == 2);

    scene.host.Clear();
    scene.host.writeInt = true;
    scene.host.resultOffset = evaluate->result.offset;
    scene.host.resultInt = 42;
    scene.host.writeError = true;
    scene.host.errorOffset = scene.ErrorOffset<ScriptOverrideAbstract>("Evaluate");
    auto evaluated = object->Evaluate(1);
    REQUIRE(evaluated);
    CHECK(evaluated.Value() == 42);
}

// 인자 복사 실패는 called 거짓·OutOfMemory이고(host를 부르지 않는다) 대리는 C++ 구현으로 간다.
TEST(ScriptProxy_ArgumentCopyFailure) {
    SystemAllocator backing;
    SwitchAllocator allocator(backing);
    {
        Scene scene(allocator);
        REQUIRE(scene.Register());
        scene.host.Override(scene.Function<ScriptOverrideBase>("Sum")->id);
        RootRef<ScriptOverrideBase> root;
        ScriptOverrideBase* object = scene.Make<ScriptOverrideBase>(FakeBaseType, root);
        REQUIRE(object != nullptr);
        Array<int32> values(backing);
        REQUIRE(values.TryPushBack(1) && values.TryPushBack(2) && values.TryPushBack(3));
        allocator.fail = true;
        auto outcome = GeneratedType<ScriptOverrideBase>::RocksScriptCall_Sum(*object, values);
        const int32 total = object->Sum(values);
        allocator.fail = false;
        CHECK(!outcome.called && outcome.reason == ErrorCode::OutOfMemory);
        CHECK(total == 6 && object->calls == 1);
        CHECK(scene.host.invokes == 0);
    }
}

// 다른 스레드: 재정의를 보지 않고 C++ 구현(순수 Result는 WrongThread), 대리 함수마다 Error 한 번.
TEST(ScriptProxy_OffThreadCall) {
    SystemAllocator allocator;
    SystemAllocator logAllocator;
    OverrideLogSink sink;
    LogSystem logs(logAllocator, ManualLogs());
    REQUIRE(logs.AddSink(sink) && logs.Start());
    LogInstallScope installed(logs);
    Scene scene(allocator);
    REQUIRE(scene.Register());
    scene.host.Override(scene.Function<ScriptOverrideBase>("Score")->id);
    scene.host.Override(scene.Function<ScriptOverrideAbstract>("Evaluate")->id);
    RootRef<ScriptOverrideBase> baseRoot;
    RootRef<ScriptOverrideAbstract> abstractRoot;
    WorkerCalls calls;
    calls.base = scene.Make<ScriptOverrideBase>(FakeBaseType, baseRoot);
    calls.abstract = scene.Make<ScriptOverrideAbstract>(FakeAbstractType, abstractRoot);
    REQUIRE(calls.base != nullptr && calls.abstract != nullptr);
    platform::Thread thread;
    if (thread.Start(CallFromWorker, &calls) != platform::ThreadStatus::Success ||
        thread.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("Script proxy test worker did not finish");
    }

    CHECK(calls.first == 3 && calls.second == 4);
    CHECK(calls.evaluate == ErrorCode::WrongThread);
    CHECK(scene.host.invokes == 0);
    logs.Pump();
    CHECK(sink.errors == 2);
}

// Registry 없는 객체(대리 construct를 직접 부름 — 생성자 안·물리 소멸 중과 같다): C++ 구현,
// 순수 Result는 WrongContext. 추상 기반의 대리도 만들고 부순다.
TEST(ScriptProxy_WithoutRegistry) {
    SystemAllocator allocator;
    const RuntimeTypeOps base = GeneratedType<ScriptOverrideBase>::Ops();
    const RuntimeTypeOps abstract = GeneratedType<ScriptOverrideAbstract>::Ops();
    auto baseMemory = allocator.Allocate(base.size, base.alignment, 0);
    auto abstractMemory = allocator.Allocate(abstract.size, abstract.alignment, 0);
    REQUIRE(baseMemory && abstractMemory);
    Object* baseObject = base.scriptProxy.construct(baseMemory.Value(), allocator);
    Object* abstractObject = abstract.scriptProxy.construct(abstractMemory.Value(), allocator);
    REQUIRE(baseObject != nullptr && abstractObject != nullptr);
    CHECK(static_cast<ScriptOverrideBase*>(baseObject)->Score(1) == 2);
    auto evaluated = static_cast<ScriptOverrideAbstract*>(abstractObject)->Evaluate(1);
    CHECK(!evaluated && evaluated.Error() == ErrorCode::WrongContext);
    static_cast<ScriptOverrideAbstract*>(abstractObject)->Signal(1);
    base.scriptProxy.destroy(baseObject);
    abstract.scriptProxy.destroy(abstractObject);
    REQUIRE(allocator.Deallocate(baseMemory.Value()));
    REQUIRE(allocator.Deallocate(abstractMemory.Value()));
}

// 공개 전 객체(attach 안 — 슬롯에 객체가 아직 없다)는 NotReady: C++ 구현, 순수 Result는 NotReady.
TEST(ScriptProxy_NotReadyBeforePublish) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    scene.host.Override(scene.Function<ScriptOverrideBase>("Score")->id);
    scene.host.Override(scene.Function<ScriptOverrideAbstract>("Evaluate")->id);
    AttachProbe probe;
    attachProbe = &probe;
    probe.base = true;
    RootRef<ScriptOverrideBase> baseRoot;
    REQUIRE(scene.Make<ScriptOverrideBase>(FakeBaseType, baseRoot) != nullptr);
    probe.base = false;
    probe.abstract = true;
    RootRef<ScriptOverrideAbstract> abstractRoot;
    REQUIRE(scene.Make<ScriptOverrideAbstract>(FakeAbstractType, abstractRoot) != nullptr);
    attachProbe = nullptr;
    CHECK(probe.score == 2);
    CHECK(probe.evaluate == ErrorCode::NotReady);
    CHECK(scene.host.invokes == 0);
}

// 회수 중인 객체(회수 관찰자 안 — 슬롯 타입이 비었다)는 NotReady: C++ 구현.
TEST(ScriptProxy_NotReadyWhileReclaiming) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    scene.host.Override(scene.Function<ScriptOverrideBase>("Score")->id);
    ReclaimProbe probe;
    REQUIRE(scene.registry.SetReclaimObserver(scene.access, &probe));
    {
        RootRef<ScriptOverrideBase> root;
        REQUIRE(scene.Make<ScriptOverrideBase>(FakeBaseType, root) != nullptr);
        REQUIRE(scene.registry.WatchReclaim(scene.access, root.Handle()));
    }

    REQUIRE(scene.registry.Collect(scene.access));
    CHECK(probe.seen && probe.score == 2);
    CHECK(scene.host.invokes == 0);
    REQUIRE(scene.registry.SetReclaimObserver(scene.access, nullptr));
}

// IR-D14: 구현한 interface 함수의 재정의 가능 override는 interface 함수 ID로 dispatch한다(host 키·
// 기반 호출 표 키). 클래스 타입과 interface 타입의 가상 호출 둘 다 재정의로 가고, 기반 호출은
// interface 함수 handle과 클래스 함수 handle 둘 다 C++ 구현이다(frame 배치가 같다).
TEST(ScriptProxy_InterfaceFunctionDispatch) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    const FunctionSchema* own = scene.Function<ScriptOverrideBase>("Probe");
    const FunctionSchema* declared = scene.Function<IScriptOverrideProbe>("Probe");
    REQUIRE(own != nullptr && declared != nullptr);
    CHECK(own->id != declared->id);
    bool interfaceKey = false;
    bool ownKey = false;
    for (const RuntimeScriptBaseCall& call :
         GeneratedType<ScriptOverrideBase>::Ops().scriptProxy.baseCalls) {
        interfaceKey = interfaceKey || call.functionId == declared->id;
        ownKey = ownKey || call.functionId == own->id;
    }

    CHECK(interfaceKey && ownKey);

    // 클래스 함수 ID로 재정의했다고 답하는 host는 불리지 않는다(dispatch 키가 아니다).
    FakeHost& host = scene.host;
    host.Override(own->id);
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* object = scene.Make<ScriptOverrideBase>(FakeBaseType, root);
    REQUIRE(object != nullptr);
    CHECK(object->Probe(2) == 6);
    CHECK(host.invokes == 0 && object->calls == 1);

    host.Override(declared->id);
    host.argumentKind = ArgumentKind::Int32;
    host.argumentOffset = own->parameters[0].offset;
    host.writeInt = true;
    host.resultOffset = own->result.offset;
    host.resultInt = 70;
    CHECK(object->Probe(4) == 70);
    CHECK(host.lastFunction == declared->id && host.argument == 4);
    IScriptOverrideProbe& probe = *object;
    CHECK(probe.Probe(6) == 70 && host.argument == 6);
    CHECK(object->calls == 1);

    const uint32 invokes = host.invokes;
    const TypeId owners[] = {TypeIdOf<IScriptOverrideProbe>(), TypeIdOf<ScriptOverrideBase>()};
    for (const TypeId owner : owners) {
        auto found = scene.types.FindFunctionByName(owner, "Probe");
        REQUIRE(found);
        FunctionCall call(allocator, Move(found.Value()));
        REQUIRE(call.Prepare());
        FieldValue argument(allocator);
        argument.kind = ValueKind::Int32;
        argument.signedInteger = 5;
        REQUIRE(call.SetArgument(scene.registry, scene.access, 0, argument));
        REQUIRE(call.InvokeBase(scene.registry, scene.access, root.Handle()));
        FieldValue result(allocator);
        REQUIRE(call.ReadResult(result));
        CHECK(result.signedInteger == 15);
    }

    CHECK(object->calls == 3 && object->lastValue == 5);
    CHECK(host.invokes == invokes);
}

// 기반 호출은 대상 실제 타입의 대리 표로 가장 가까운 C++ 구현을 비가상으로 부른다(재정의가
// 있어도 host를 부르지 않는다). Y는 리플렉션 없이 다시 구현했다. 순수 가상은 Unsupported다.
TEST(ScriptProxy_InvokeBase) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    const FunctionSchema* ping = scene.Function<ScriptOverrideBase>("Ping");
    scene.host.Override(ping->id);
    RootRef<ScriptOverrideBase> baseRoot;
    RootRef<ScriptOverrideDerived> derivedRoot;
    RootRef<ScriptOverrideAbstract> abstractRoot;
    ScriptOverrideBase* base = scene.Make<ScriptOverrideBase>(FakeBaseType, baseRoot);
    ScriptOverrideDerived* derived =
        scene.Make<ScriptOverrideDerived>(FakeDerivedType, derivedRoot);
    REQUIRE(base != nullptr && derived != nullptr);
    REQUIRE(scene.Make<ScriptOverrideAbstract>(FakeAbstractType, abstractRoot) != nullptr);

    auto found = scene.types.FindFunctionByName(TypeIdOf<ScriptOverrideBase>(), "Ping");
    REQUIRE(found);
    FunctionCall call(allocator, Move(found.Value()));
    REQUIRE(call.Prepare());
    FieldValue argument(allocator);
    argument.kind = ValueKind::Int32;
    argument.signedInteger = 5;
    REQUIRE(call.SetArgument(scene.registry, scene.access, 0, argument));
    REQUIRE(call.InvokeBase(scene.registry, scene.access, baseRoot.Handle()));
    CHECK(base->calls == 1 && base->lastValue == 5);
    REQUIRE(call.InvokeBase(scene.registry, scene.access, derivedRoot.Handle()));
    CHECK(derived->calls == 10 && derived->lastValue == 10);
    CHECK(scene.host.invokes == 0);
    // 일반 호출은 가상 호출이라 재정의로 간다.
    REQUIRE(call.Invoke(scene.registry, scene.access, baseRoot.Handle()));
    CHECK(scene.host.invokes == 1);

    auto evaluate = scene.types.FindFunctionByName(TypeIdOf<ScriptOverrideAbstract>(), "Evaluate");
    REQUIRE(evaluate);
    FunctionCall pure(allocator, Move(evaluate.Value()));
    REQUIRE(pure.Prepare());
    REQUIRE(pure.SetArgument(scene.registry, scene.access, 0, argument));
    auto unsupported = pure.InvokeBase(scene.registry, scene.access, abstractRoot.Handle());
    CHECK(!unsupported && unsupported.Error() == ErrorCode::Unsupported);
}

// 등록 거부(InvalidArgument): construct·destroy 짝, 대리 없는 기반 호출 표, 빈 ID·호출, 겹친 ID,
// 빠진 항목·모르는 항목(완전성), overrides·invoke 짝, attach 없는 invoke.
TEST(ScriptProxy_RegistrationRejects) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    const TypeSchema& baseSchema = GeneratedType<ScriptOverrideBase>::Schema();
    const RuntimeTypeOps baseOps = GeneratedType<ScriptOverrideBase>::Ops();
    const Span<const RuntimeScriptBaseCall> calls = baseOps.scriptProxy.baseCalls;
    REQUIRE(calls.Size() == BaseOverridableCount);
    RuntimeScriptBaseCall edited[BaseOverridableCount];
    const auto rejected = [&](RuntimeTypeOps ops) noexcept {
        auto registered = scene.types.Register(FakeSchema(RejectedType, baseSchema), Move(ops));
        return !registered && registered.Error() == ErrorCode::InvalidArgument;
    };
    const auto reset = [&]() noexcept {
        for (usize index = 0; index < calls.Size(); ++index) {
            edited[index] = calls[index];
        }
    };

    RuntimeTypeOps ops = FakeOps(baseOps, scene.host);
    ops.scriptProxy.destroy = nullptr;
    CHECK(rejected(Move(ops)));

    ops = FakeOps(baseOps, scene.host);
    ops.scriptProxy.construct = nullptr;
    ops.scriptProxy.destroy = nullptr;
    ops.construct = baseOps.construct;
    ops.destroy = baseOps.destroy;
    CHECK(rejected(Move(ops)));

    reset();
    edited[1].functionId = Guid{};
    ops = FakeOps(baseOps, scene.host);
    ops.scriptProxy.baseCalls = {edited, calls.Size()};
    CHECK(rejected(Move(ops)));

    reset();
    edited[1].invoke = nullptr;
    ops = FakeOps(baseOps, scene.host);
    ops.scriptProxy.baseCalls = {edited, calls.Size()};
    CHECK(rejected(Move(ops)));

    reset();
    edited[1].functionId = edited[0].functionId;
    ops = FakeOps(baseOps, scene.host);
    ops.scriptProxy.baseCalls = {edited, calls.Size()};
    CHECK(rejected(Move(ops)));

    reset();
    ops = FakeOps(baseOps, scene.host);
    ops.scriptProxy.baseCalls = {edited, calls.Size() - 1};
    CHECK(rejected(Move(ops)));

    reset();
    edited[2].functionId = Guid{0x1234, 0x5678};
    ops = FakeOps(baseOps, scene.host);
    ops.scriptProxy.baseCalls = {edited, calls.Size()};
    CHECK(rejected(Move(ops)));

    ops = FakeOps(baseOps, scene.host);
    ops.externalInstance.invoke = nullptr;
    CHECK(rejected(Move(ops)));

    ops = FakeOps(baseOps, scene.host);
    ops.externalInstance.attach = nullptr;
    ops.externalInstance.release = nullptr;
    CHECK(rejected(Move(ops)));

    // 같은 모양의 올바른 등록은 받는다.
    reset();
    ops = FakeOps(baseOps, scene.host);
    ops.scriptProxy.baseCalls = {edited, calls.Size()};
    CHECK(scene.types.Register(FakeSchema(RejectedType, baseSchema), Move(ops)));
}

// Sparks 구현 interface(45장 e-D2·e-D3): ScriptImplemented 항목은 offset 0이고 외부 호출(invoke·
// overrides)이 있어야 등록되고 모르는 flag bit는 거부한다. 구현 판정(ScriptImplementsInterface·
// Implements)은 참, ObjectCast는 null이다. 생성 interface thunk는 C++ 포인터가 없으면 host로
// 넘기고(void·값·Result 모두 frame 왕복), host가 부르지 못하면 33.4절 순수 가상 열이다(void는 성공,
// Result는 실패 칸, 값 반환은 호출 실패). 구현하지 않은 객체는 그대로 TypeMismatch다.
TEST(ScriptProxy_ScriptImplementedInterface) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Register());
    REQUIRE(GeneratedType<IFixtureScored>::Register(scene.types));
    REQUIRE(GeneratedType<IFixtureSignaled>::Register(scene.types));
    const TypeSchema& scored = GeneratedType<IFixtureScored>::Schema();
    const TypeSchema& signaled = GeneratedType<IFixtureSignaled>::Schema();
    REQUIRE(scored.functions.Size() == 3 && signaled.functions.Size() == 1);
    const Guid scoredSlots[] = {scored.functions[0].id, scored.functions[1].id,
                                scored.functions[2].id};
    const Guid signalSlots[] = {signaled.functions[0].id};
    constexpr uint32 Scripted = static_cast<uint32>(InterfaceImplFlags::ScriptImplemented);
    constexpr uint32 UnknownFlag = 1u << 1;
    const InterfaceImplSchema table[] = {{scored.id, 0, {scoredSlots, 3}, Scripted},
                                         {signaled.id, 0, {signalSlots, 1}, Scripted}};
    const InterfaceImplSchema offset[] = {{scored.id, 8, {scoredSlots, 3}, Scripted}};
    const InterfaceImplSchema flagged[] = {
        {scored.id, 0, {scoredSlots, 3}, Scripted | UnknownFlag}};
    const TypeSchema& baseSchema = GeneratedType<ScriptOverrideAbstract>::Schema();
    const RuntimeTypeOps& baseOps = GeneratedType<ScriptOverrideAbstract>::Ops();
    const auto attempt = [&](TypeId id, Span<const InterfaceImplSchema> interfaces,
                             RuntimeTypeOps ops) noexcept {
        TypeSchema schema = FakeSchema(id, baseSchema);
        schema.interfaces = interfaces;
        auto registered = scene.types.Register(schema, Move(ops));
        return registered ? ErrorCode::None : registered.Error();
    };
    const auto silent = [&]() noexcept {
        RuntimeTypeOps ops = FakeOps(baseOps, scene.host);
        ops.externalInstance.invoke = nullptr;
        ops.externalInstance.overrides = nullptr;
        return ops;
    };

    CHECK(attempt(OffsetScoredType, offset, FakeOps(baseOps, scene.host)) ==
          ErrorCode::InvalidArgument);
    CHECK(attempt(FlaggedScoredType, flagged, FakeOps(baseOps, scene.host)) ==
          ErrorCode::InvalidArgument);
    // 외부 호출이 없는 ops는 표가 없으면 받고, Sparks 구현 항목이 있으면 거부한다.
    CHECK(attempt(SilentType, {}, silent()) == ErrorCode::None);
    CHECK(attempt(SilentScoredType, table, silent()) == ErrorCode::InvalidArgument);
    REQUIRE(attempt(FakeScoredType, table, FakeOps(baseOps, scene.host)) == ErrorCode::None);

    RootRef<ScriptOverrideAbstract> root;
    ScriptOverrideAbstract* object = scene.Make<ScriptOverrideAbstract>(FakeScoredType, root);
    REQUIRE(object != nullptr);
    CHECK(detail::ScriptImplementsInterface(*object, scored.id));
    CHECK(detail::ScriptImplementsInterface(*object, signaled.id));
    CHECK(!detail::ScriptImplementsInterface(*object, TypeIdOf<IScriptOverrideProbe>()));
    {
        auto lease = scene.registry.AcquireType(scene.access, root.Handle());
        REQUIRE(lease);
        CHECK(lease.Value().Implements(scored.id) && lease.Value().Implements(signaled.id));
        auto borrow = scene.registry.Resolve<Object>(scene.access, root.Handle());
        REQUIRE(borrow);
        auto cast = ObjectCast<IFixtureScored>(borrow.Value());
        CHECK(cast && cast.Value() == nullptr);
    }

    const auto argument = [&](FunctionCall& call, int32 value) noexcept {
        FieldValue given(allocator);
        given.kind = ValueKind::Int32;
        given.signedInteger = value;
        REQUIRE(call.SetArgument(scene.registry, scene.access, 0, given));
    };
    FakeHost& host = scene.host;
    auto signalFound = scene.types.FindFunctionByName(signaled.id, "Signal");
    auto scoreFound = scene.types.FindFunctionByName(scored.id, "Score");
    auto spendFound = scene.types.FindFunctionByName(scored.id, "Spend");
    auto peekFound = scene.types.FindFunctionByName(scored.id, "Peek");
    REQUIRE(signalFound && scoreFound && spendFound && peekFound);
    FunctionCall signal(allocator, Move(signalFound.Value()));
    FunctionCall score(allocator, Move(scoreFound.Value()));
    FunctionCall spend(allocator, Move(spendFound.Value()));
    FunctionCall peek(allocator, Move(peekFound.Value()));
    REQUIRE(signal.Prepare());
    REQUIRE(score.Prepare());
    REQUIRE(spend.Prepare());
    REQUIRE(peek.Prepare());
    argument(signal, 7);
    argument(score, 3);
    argument(spend, 5);
    const FunctionSchema& signalSchema = signal.Function().Schema();
    const FunctionSchema& scoreSchema = score.Function().Schema();
    const FunctionSchema& spendSchema = spend.Function().Schema();

    // void: host가 인자를 읽는다.
    host.Override(signalSchema.id);
    host.argumentKind = ArgumentKind::Int32;
    host.argumentOffset = signalSchema.parameters[0].offset;
    REQUIRE(signal.Invoke(scene.registry, scene.access, root.Handle()));
    CHECK(host.invokes == 1 && host.lastFunction == signalSchema.id && host.argument == 7);

    // 값 반환: host가 결과 칸을 쓴다.
    host.Clear();
    host.Override(scoreSchema.id);
    host.writeInt = true;
    host.resultOffset = scoreSchema.result.offset;
    host.resultInt = 40;
    REQUIRE(score.Invoke(scene.registry, scene.access, root.Handle()));
    FieldValue result(allocator);
    REQUIRE(score.ReadResult(result));
    CHECK(result.signedInteger == 40 && host.lastFunction == scoreSchema.id);

    // Result<T>: host가 실패 칸을 쓴다.
    host.Clear();
    host.Override(spendSchema.id);
    host.writeError = true;
    host.errorOffset = spend.Function().Ops().errorOffset;
    host.error = ErrorCode::Overflow;
    REQUIRE(spend.Invoke(scene.registry, scene.access, root.Handle()));
    CHECK(spend.FunctionError() == ErrorCode::Overflow);

    // host가 부르지 못하면(33.4절 순수 가상 열) void는 성공, Result는 실패 칸, 값 반환은 실패다.
    host.Clear();
    host.refuse = ErrorCode::NotReady;
    const uint32 invokes = host.invokes;
    CHECK(signal.Invoke(scene.registry, scene.access, root.Handle()));
    auto refused = score.Invoke(scene.registry, scene.access, root.Handle());
    CHECK(!refused && refused.Error() == ErrorCode::NotReady);
    REQUIRE(spend.Invoke(scene.registry, scene.access, root.Handle()));
    CHECK(spend.FunctionError() == ErrorCode::NotReady);
    CHECK(host.invokes == invokes + 3);

    // host 표에 없는 함수(Peek)는 InvokeScript가 WrongContext로 막는다(host를 부르지 않는다).
    host.Clear();
    auto missing = peek.Invoke(scene.registry, scene.access, root.Handle());
    CHECK(!missing && missing.Error() == ErrorCode::WrongContext);
    CHECK(host.invokes == invokes + 3);

    // 구현하지 않은 객체는 TypeMismatch다(쓰기 함수는 읽기 probe에서, 읽기 함수는 본 경로에서).
    RootRef<ScriptOverrideBase> plainRoot;
    REQUIRE(scene.Make<ScriptOverrideBase>(FakeBaseType, plainRoot) != nullptr);
    auto mismatch = score.Invoke(scene.registry, scene.access, plainRoot.Handle());
    CHECK(!mismatch && mismatch.Error() == ErrorCode::TypeMismatch);
    auto constMismatch = peek.Invoke(scene.registry, scene.access, plainRoot.Handle());
    CHECK(!constMismatch && constMismatch.Error() == ErrorCode::TypeMismatch);
    CHECK(host.invokes == invokes + 3);
}

// native 파생(RegisterNativeClass)은 기반의 대리를 물려받지 않는다(MakeRuntimeTypeOps가 ops를 새로
// 만든다).
TEST(ScriptProxy_NativeDerivedHasNoProxy) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(GeneratedType<IScriptOverrideProbe>::Register(types));
    REQUIRE(GeneratedType<ScriptOverrideBase>::Register(types));
    REQUIRE(RegisterNativeClass<NativeOverrideChild>(types));
    auto type = types.Acquire(ObjectTypeIdOf<NativeOverrideChild>());
    REQUIRE(type);
    CHECK(type.Value().Ops().scriptProxy.construct == nullptr);
    CHECK(type.Value().Ops().scriptProxy.baseCalls.IsEmpty());
}

} // namespace script_proxy_tests_file
