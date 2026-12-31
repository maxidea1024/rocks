#include "../Private/PlumeArrayPortNames.h"
#include "../Private/PlumeArrayPortRuntime.h"
#include "../Private/PlumeArrayPortSignatures.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Plume/BoolArrayPort.generated.h>
#include <Plume/ColorArrayPort.generated.h>
#include <Plume/FloatArrayPort.generated.h>
#include <Plume/IdArrayPort.generated.h>
#include <Plume/Int32ArrayPort.generated.h>
#include <Plume/MatrixArrayPort.generated.h>
#include <Plume/PlumeArrayIssueKind.h>
#include <Plume/PlumeArrayPortTraits.h>
#include <Plume/PlumeCollectPortIssues.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeGpuKernelPort.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>
#include <Plume/PlumePortIssueKindDesc.h>
#include <Plume/PlumePortLimits.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PositionArrayPort.generated.h>
#include <Plume/QuatArrayPort.generated.h>
#include <Plume/UInt8ArrayPort.generated.h>
#include <Plume/Vector2ArrayPort.generated.h>
#include <Plume/Vector4ArrayPort.generated.h>
#include <Plume/VectorArrayPort.generated.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// PU8f2 배열 포트 단위 시험이다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md
// 9.13.9절): class 열둘의 서술·이름 예약(Description), 결합 거절·같음·복사·실행 객체 만들기
// (Functions), 결합된 함수를 행 여럿 문맥으로 직접 부름 — 읽기·쓰기·변환·copy-on-write·할당
// 실패(Rows).
namespace plume_array_port_tests_file {

using namespace rocks;
namespace names = rocks::plume_array_port;

namespace {

constexpr uint64 ArrayPackageId = 0x91F3;
constexpr int32 VmTrue = -1;
constexpr int32 VmFalse = 0;
constexpr usize BaseFunctionCount = 10;
constexpr usize Int32FunctionCount = 13;
constexpr uint32 OldVersion = 0;
constexpr StringView TestTypeName = "TestArrayPort";
constexpr int32 OneRow = 1;
// 행 셋을 넘는 시험 열 크기다.
constexpr int32 MaxRows = 4;
// 행렬 성분 수다.
constexpr uint32 MatrixComponents = 16;
// UInt8 쓰기 변환(아래 8 bit)이다.
constexpr int32 UInt8Wide = 300;
constexpr int32 UInt8WideLow = 44;
constexpr int32 UInt8Negative = -1;
constexpr int32 UInt8NegativeLow = 255;
// Bool 쓰기 변환(0이 아니면 참)이다.
constexpr int32 BoolWide = 2;
// Get clamp 시험 index다.
constexpr int32 BelowIndex = -5;
constexpr int32 AboveOffset = 3;
constexpr int32 AddLimit = 2;
constexpr int32 NegativeLimit = -1;
// float +0과 −0의 비트다(같음은 비트 비교 — PUD292).
constexpr uint32 NegativeZeroBits = 0x80000000u;
constexpr uint32 QuietNanBits = 0x7FC00001u;

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

struct ArrayScene {
    ArrayScene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk() &&
                RegisterPlumeTestFixturesTypes(env.modules).IsOk() && MakePackage();
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    bool MakePackage() noexcept {
        ObjectRegistry& registry = Registry();
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(ArrayPackageId), PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        return true;
    }

    template <class Port>
    Port* New(StringView name, ObjectHandle& handle) noexcept {
        handle = asset_test::Make<Object>(Registry(), TypeIdOf<Port>(), package, name);
        return asset_test::Pointer<Port>(Registry(), handle);
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    RootRef<Package> packageRoot;
    bool ready = false;
};

PlumePortBindInfo Info(StringView function, uint32 inputs, uint32 outputs) noexcept {
    PlumePortBindInfo info;
    info.function = function;
    info.functionVersion = names::FunctionVersion;
    info.inputCount = inputs;
    info.outputCount = outputs;
    return info;
}

// 입력 성분 하나다(int 열이면 ints, float 열이면 floats — 행마다 값).
struct InLane {
    const int32* ints = nullptr;
    const float* floats = nullptr;
};

// 출력 성분 하나다.
struct OutLane {
    int32* ints = nullptr;
    float* floats = nullptr;
};

// 시험 틀이 VM 프로그램을 만들지 못했다(VM 오류와 구별한다).
constexpr ErrorCode HarnessFailure = ErrorCode::DependencyFailed;

// 외부 함수 하나를 rows행으로 부른다(입력은 데이터 세트 열에서 읽고 출력은 행마다 남긴다). 결과는
// VM 실행 결과다(함수가 낸 OutOfMemory 등). 시험 틀 자체가 프로그램을 만들지 못하면
// HarnessFailure다.
Result<void> RunCallResult(const PlumeVmBoundExternal& bound, StringView function, int32 rows,
                           Span<const InLane> inputs, Span<const OutLane> outputs) noexcept {
    uint16 floatIns = 0;
    uint16 intIns = 0;
    for (const InLane& lane : inputs) {
        if (lane.ints != nullptr) {
            ++intIns;
        } else {
            ++floatIns;
        }
    }

    uint16 floatOuts = 0;
    uint16 intOuts = 0;
    for (const OutLane& lane : outputs) {
        if (lane.ints != nullptr) {
            ++intOuts;
        } else {
            ++floatOuts;
        }
    }

    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{floatIns, intIns, 0}, {floatOuts, intOuts, 0}});
    const uint16 inputCount = static_cast<uint16>(inputs.Size());
    const uint16 outputCount = static_cast<uint16>(outputs.Size());
    const uint16 external =
        builder.AddExternal(0, function, static_cast<uint8>(inputCount),
                            static_cast<uint8>(outputCount), PlumeVmExternalRequiresSerial);
    const uint16 first = builder.AddRegisters(static_cast<uint16>(inputCount + outputCount));
    uint16 floatColumn = 0;
    uint16 intColumn = 0;
    for (uint16 input = 0; input < inputCount; ++input) {
        const bool isInt = inputs[input].ints != nullptr;
        builder.Emit(
            isInt ? PlumeVmOp::InputDataInt32 : PlumeVmOp::InputDataFloat,
            {dataSet, isInt ? intColumn++ : floatColumn++, static_cast<uint16>(first + input)});
    }

    Array<uint16> words(TestAllocator());
    if (!words.TryPushBack(external)) {
        return Result<void>::Failure(HarnessFailure);
    }

    for (uint16 slot = 0; slot < inputCount + outputCount; ++slot) {
        if (!words.TryPushBack(static_cast<uint16>(first + slot))) {
            return Result<void>::Failure(HarnessFailure);
        }
    }

    builder.Emit(PlumeVmOp::ExternalFuncCall, words.View());
    if (outputCount > 0) {
        builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(VmTrue)});
        floatColumn = 0;
        intColumn = 0;
        for (uint16 output = 0; output < outputCount; ++output) {
            const bool isInt = outputs[output].ints != nullptr;
            builder.Emit(isInt ? PlumeVmOp::OutputDataInt32 : PlumeVmOp::OutputDataFloat,
                         {dataSet, isInt ? intColumn++ : floatColumn++,
                          static_cast<uint16>(first + inputCount + output)});
        }
    }

    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(TestAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return Result<void>::Failure(HarnessFailure);
    }

    Array<const float*> inFloat(TestAllocator());
    Array<const int32*> inInt(TestAllocator());
    Array<float*> outFloat(TestAllocator());
    Array<int32*> outInt(TestAllocator());
    for (const InLane& lane : inputs) {
        if (!(lane.ints != nullptr ? inInt.TryPushBack(lane.ints)
                                   : inFloat.TryPushBack(lane.floats))) {
            return Result<void>::Failure(HarnessFailure);
        }
    }

    for (const OutLane& lane : outputs) {
        if (!(lane.ints != nullptr ? outInt.TryPushBack(lane.ints)
                                   : outFloat.TryPushBack(lane.floats))) {
            return Result<void>::Failure(HarnessFailure);
        }
    }

    PlumeVmDataSetBinding binding;
    binding.inputFloat = inFloat.View();
    binding.inputInt32 = inInt.View();
    binding.inputRowCount = rows;
    binding.outputFloat = Span<float* const>(outFloat.Data(), outFloat.Size());
    binding.outputInt32 = Span<int32* const>(outInt.Data(), outInt.Size());
    binding.outputCapacity = rows;
    PlumeVmExecuteArgs args;
    args.rowCount = rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    if (auto ran = ExecutePlumeVm(program, args); !ran) {
        return Result<void>::Failure(ran.Error());
    }

    return Result<void>::Success();
}

bool RunCall(const PlumeVmBoundExternal& bound, StringView function, int32 rows,
             Span<const InLane> inputs, Span<const OutLane> outputs) noexcept {
    return RunCallResult(bound, function, rows, inputs, outputs).IsOk();
}

// 원소 타입이 int 성분인가(int32·uint8·bool·id).
template <typename T>
constexpr bool IntElement =
    IsSameV<T, int32> || IsSameV<T, uint8> || IsSameV<T, bool> || IsSameV<T, PlumeParticleId>;

// 원소 하나의 VM 성분 값이다(float 원소는 비트 그대로, int 원소는 VM 표현 — bool 참 −1).
template <typename T>
struct Components {
    float floats[MatrixComponents] = {};
    int32 ints[2] = {};
};

template <typename T>
Components<T> ComponentsOf(const T& value) noexcept {
    Components<T> out;
    if constexpr (IsSameV<T, int32>) {
        out.ints[0] = value;
    } else if constexpr (IsSameV<T, uint8>) {
        out.ints[0] = static_cast<int32>(value);
    } else if constexpr (IsSameV<T, bool>) {
        out.ints[0] = value ? VmTrue : VmFalse;
    } else if constexpr (IsSameV<T, PlumeParticleId>) {
        out.ints[0] = value.index;
        out.ints[1] = value.acquireTag;
    } else {
        platform::MemoryCopy(out.floats, &value, sizeof(T));
    }

    return out;
}

// 배열 실행 객체와 인스턴스 데이터 하나다(실행 객체를 직접 만든다 — 시험 할당자로).
template <typename T>
struct ArrayRig {
    using Runtime = detail::PlumeArrayPortRuntime<T>;
    using Instance = detail::PlumeArrayPortInstance<T>;
    static constexpr uint32 C = detail::PlumeArrayElement<T>::Components;

    ArrayRig(Allocator& allocator, Span<const T> initial, int32 maxElements = 0,
             bool atomics = false, bool syncCpuToGpu = true) noexcept
        : runtime(allocator, Copy(initial), maxElements, TestTypeName, atomics, syncCpuToGpu) {
        ready = runtime.InitInstance(data, PlumePortInstanceContext{}).IsOk();
    }

    ~ArrayRig() noexcept {
        if (ready) {
            runtime.DestroyInstance(data, PlumePortInstanceContext{});
        }
    }

    static Array<T> Copy(Span<const T> initial) noexcept {
        Array<T> values(TestAllocator());
        (void)values.TryAppend(initial);
        return values;
    }

    Span<const T> Values() const noexcept {
        const PlumeArrayPortValues values = runtime.Values(data);
        return Span<const T>(static_cast<const T*>(values.data), values.count);
    }

    Instance& State() noexcept {
        return *reinterpret_cast<Instance*>(data);
    }

    Result<PlumeVmBoundExternal> Bind(StringView function, uint32 inputs, uint32 outputs) noexcept {
        return runtime.Bind(Info(function, inputs, outputs), data);
    }

    // 원소 값 입력 성분을 lanes 뒤에 더한다(rows행 모두 같은 값).
    void PushValueLanes(const Components<T>& value, Array<InLane>& lanes,
                        float (&floats)[MatrixComponents][MaxRows],
                        int32 (&ints)[2][MaxRows]) noexcept {
        for (uint32 component = 0; component < C; ++component) {
            InLane lane;
            if constexpr (IntElement<T>) {
                for (int32 row = 0; row < MaxRows; ++row) {
                    ints[component][row] = value.ints[component];
                }

                lane.ints = ints[component];
            } else {
                for (int32 row = 0; row < MaxRows; ++row) {
                    floats[component][row] = value.floats[component];
                }

                lane.floats = floats[component];
            }

            (void)lanes.TryPushBack(lane);
        }
    }

    // Get 한 행(index)의 출력 성분이다.
    bool Get(int32 index, Components<T>& out) noexcept {
        auto bound = Bind(names::Get, 1, C);
        if (!bound) {
            return false;
        }

        const InLane inputs[] = {{&index, nullptr}};
        OutLane outputs[MatrixComponents];
        for (uint32 component = 0; component < C; ++component) {
            if constexpr (IntElement<T>) {
                outputs[component].ints = &out.ints[component];
            } else {
                outputs[component].floats = &out.floats[component];
            }
        }

        return RunCall(bound.Value(), names::Get, OneRow, inputs, Span<const OutLane>(outputs, C));
    }

    // 출력 int 하나인 함수(Length·LastIndex) 또는 index 입력 하나·bool 출력(IsValidIndex)이다.
    bool IntOut(StringView function, const int32* index, int32& out) noexcept {
        const uint32 inputs = index != nullptr ? 1 : 0;
        auto bound = Bind(function, inputs, 1);
        if (!bound) {
            return false;
        }

        const InLane in[] = {{index, nullptr}};
        const OutLane outputs[] = {{&out, nullptr}};
        return RunCall(bound.Value(), function, OneRow, Span<const InLane>(in, inputs), outputs);
    }

    int32 Length() noexcept {
        int32 out = NegativeLimit;
        return IntOut(names::Length, nullptr, out) ? out : NumericLimits<int32>::Min();
    }

    bool Clear() noexcept {
        auto bound = Bind(names::Clear, 0, 0);
        return bound && RunCall(bound.Value(), names::Clear, OneRow, {}, {});
    }

    bool Resize(int32 count) noexcept {
        return ResizeResult(count).IsOk();
    }

    Result<void> ResizeResult(int32 count) noexcept {
        auto bound = Bind(names::Resize, 1, 0);
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        const InLane inputs[] = {{&count, nullptr}};
        return RunCallResult(bound.Value(), names::Resize, OneRow, inputs, {});
    }

    bool ResizeAndFill(int32 count, bool newOnly, const T& fill) noexcept {
        auto bound = Bind(names::ResizeAndFill, 2 + C, 0);
        if (!bound) {
            return false;
        }

        const int32 mode = newOnly ? VmTrue : VmFalse;
        Array<InLane> lanes(TestAllocator());
        (void)lanes.TryPushBack(InLane{&count, nullptr});
        (void)lanes.TryPushBack(InLane{&mode, nullptr});
        float floats[MatrixComponents][MaxRows] = {};
        int32 ints[2][MaxRows] = {};
        PushValueLanes(ComponentsOf(fill), lanes, floats, ints);
        return RunCall(bound.Value(), names::ResizeAndFill, OneRow, lanes.View(), {});
    }

    // 행마다 (skip, index, value)다.
    bool SetElem(Span<const int32> skip, Span<const int32> index,
                 const Components<T>& value) noexcept {
        auto bound = Bind(names::SetArrayElem, 2 + C, 0);
        if (!bound) {
            return false;
        }

        Array<InLane> lanes(TestAllocator());
        (void)lanes.TryPushBack(InLane{skip.Data(), nullptr});
        (void)lanes.TryPushBack(InLane{index.Data(), nullptr});
        float floats[MatrixComponents][MaxRows] = {};
        int32 ints[2][MaxRows] = {};
        PushValueLanes(value, lanes, floats, ints);
        return RunCall(bound.Value(), names::SetArrayElem, static_cast<int32>(skip.Size()),
                       lanes.View(), {});
    }

    // 행마다 (skip, value)다. 값은 행마다 같다.
    Result<void> AddRows(Span<const int32> skip, const Components<T>& value) noexcept {
        auto bound = Bind(names::Add, 1 + C, 0);
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        Array<InLane> lanes(TestAllocator());
        (void)lanes.TryPushBack(InLane{skip.Data(), nullptr});
        float floats[MatrixComponents][MaxRows] = {};
        int32 ints[2][MaxRows] = {};
        PushValueLanes(value, lanes, floats, ints);
        return RunCallResult(bound.Value(), names::Add, static_cast<int32>(skip.Size()),
                             lanes.View(), {});
    }

    // 한 행 RemoveLastElem(skip)의 값 성분과 IsValid다.
    bool RemoveLast(int32 skip, Components<T>& value, int32& valid) noexcept {
        auto bound = Bind(names::RemoveLastElem, 1, C + 1);
        if (!bound) {
            return false;
        }

        const InLane inputs[] = {{&skip, nullptr}};
        OutLane outputs[MatrixComponents + 1];
        for (uint32 component = 0; component < C; ++component) {
            if constexpr (IntElement<T>) {
                outputs[component].ints = &value.ints[component];
            } else {
                outputs[component].floats = &value.floats[component];
            }
        }

        outputs[C].ints = &valid;
        return RunCall(bound.Value(), names::RemoveLastElem, OneRow, inputs,
                       Span<const OutLane>(outputs, C + 1));
    }

    alignas(PlumePortInstanceDataAlignment) uint8 data[sizeof(Instance)] = {};
    Runtime runtime;
    bool ready = false;
};

template <typename T>
bool SameComponents(const Components<T>& left, const Components<T>& right) noexcept {
    constexpr uint32 C = detail::PlumeArrayElement<T>::Components;
    for (uint32 component = 0; component < C; ++component) {
        if constexpr (IntElement<T>) {
            if (left.ints[component] != right.ints[component]) {
                return false;
            }
        } else if (platform::BitCast<uint32>(left.floats[component]) !=
                   platform::BitCast<uint32>(right.floats[component])) {
            return false;
        }
    }

    return true;
}

// 빈 배열의 Get은 원소 기본값이다(9.13.1절).
template <class Port>
bool EmptyGetIsDefault(const typename PlumeArrayPortTraits<Port>::Element& expected) noexcept {
    using T = typename PlumeArrayPortTraits<Port>::Element;
    ArrayRig<T> rig(TestAllocator(), {});
    Components<T> out;
    for (float& value : out.floats) {
        value = 7.0f;
    }

    out.ints[0] = 7;
    out.ints[1] = 7;
    return rig.ready && rig.Get(0, out) && SameComponents(out, ComponentsOf(expected));
}

// 서술 golden 하나를 본다(9.13.2절 테이블).
struct FunctionGolden {
    StringView name;
    StringView inputs[3];
    StringView inputTypes[3];
    usize inputCount;
    StringView outputs[2];
    StringView outputTypes[2];
    usize outputCount;
    bool mutating;
    bool emitterAndSystem;
};

constexpr StringView ValueMark = "$";

constexpr FunctionGolden FunctionGoldens[] = {
    {names::Length, {}, {}, 0, {"Num"}, {"int"}, 1, false, false},
    {names::IsValidIndex, {"Index"}, {"int"}, 1, {"Valid"}, {"bool"}, 1, false, false},
    {names::LastIndex, {}, {}, 0, {"Index"}, {"int"}, 1, false, false},
    {names::Get, {"Index"}, {"int"}, 1, {"Value"}, {ValueMark}, 1, false, false},
    {names::Clear, {}, {}, 0, {}, {}, 0, true, true},
    {names::Resize, {"Num"}, {"int"}, 1, {}, {}, 0, true, true},
    {names::ResizeAndFill,
     {"Num", "FillNewOnly", "Value"},
     {"int", "bool", ValueMark},
     3,
     {},
     {},
     0,
     true,
     true},
    {names::SetArrayElem,
     {"SkipSet", "Index", "Value"},
     {"bool", "int", ValueMark},
     3,
     {},
     {},
     0,
     true,
     false},
    {names::Add, {"SkipAdd", "Value"}, {"bool", ValueMark}, 2, {}, {}, 0, true, false},
    {names::RemoveLastElem,
     {"SkipRemove"},
     {"bool"},
     1,
     {"Value", "IsValid"},
     {ValueMark, "bool"},
     2,
     true,
     false},
    {names::AtomicAdd,
     {"SkipAdd", "Index", "Value"},
     {"bool", "int", "int"},
     3,
     {"PreviousValue", "CurrentValue"},
     {"int", "int"},
     2,
     true,
     false},
    {names::AtomicMin,
     {"SkipMin", "Index", "Value"},
     {"bool", "int", "int"},
     3,
     {"PreviousValue", "CurrentValue"},
     {"int", "int"},
     2,
     true,
     false},
    {names::AtomicMax,
     {"SkipMax", "Index", "Value"},
     {"bool", "int", "int"},
     3,
     {"PreviousValue", "CurrentValue"},
     {"int", "int"},
     2,
     true,
     false},
};

constexpr uint32 EmitterAndSystemRoles = PlumePortRoleBit(PlumeScriptRole::EmitterSpawn) |
                                         PlumePortRoleBit(PlumeScriptRole::EmitterUpdate) |
                                         PlumePortRoleBit(PlumeScriptRole::SystemSpawn) |
                                         PlumePortRoleBit(PlumeScriptRole::SystemUpdate);

constexpr PlumePortFunctionFlags MutatingFlags = PlumePortFunctionFlags::Member |
                                                 PlumePortFunctionFlags::RequiresExecPin |
                                                 PlumePortFunctionFlags::RequiresSerial;

StringView Resolved(StringView type, StringView value) noexcept {
    return type == ValueMark ? value : type;
}

// class 하나의 서술을 golden과 대조한다.
template <class Port>
void CheckDescription(StringView typeName, StringView value, bool atomics) noexcept {
    using T = typename PlumeArrayPortTraits<Port>::Element;
    auto type = PlumeTypeRegistry::Find(typeName);
    REQUIRE(type.IsOk());
    CHECK(PlumeTypeRegistry::Name(type.Value()) == typeName);
    auto byObject = PlumePortRegistry::FindByObjectType(TypeIdOf<Port>());
    REQUIRE(byObject.IsOk());
    CHECK(byObject.Value() == type.Value());
    CHECK(PlumeArrayPortType(PlumeArrayPortTraits<Port>::Kind) == TypeIdOf<Port>());
    CHECK(PlumeArrayPortElementSize(PlumeArrayPortTraits<Port>::Kind) == sizeof(T));
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type.Value());
    REQUIRE(desc != nullptr);
    CHECK(desc->objectType == TypeIdOf<Port>());
    CHECK(desc->memberPinName == names::MemberPin);
    CHECK(desc->targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
    // GPU 서술(08.30.1절): include 하나, word 2, 읽기 넷 — Get은 원소 성분 수의 HLSL 함수.
    REQUIRE(desc->gpu != nullptr);
    CHECK(desc->gpu->include == "/Engine/Private/Plume/Ports/PlumeArrayPort.rsh");
    CHECK(desc->gpu->words == 2);
    REQUIRE(desc->gpu->functions.Size() == 4);
    CHECK(desc->gpu->functions[0].hlsl == "PlumeArrayPort_Length");
    CHECK(desc->gpu->functions[1].hlsl == "PlumeArrayPort_IsValidIndex");
    CHECK(desc->gpu->functions[2].hlsl == "PlumeArrayPort_LastIndex");
    CHECK(desc->gpu->functions[3].name == names::Get);
    const StringView getNames[] = {"", "PlumeArrayPort_Get1", "PlumeArrayPort_Get2",
                                   "PlumeArrayPort_Get3", "PlumeArrayPort_Get4"};
    const uint32 components = detail::PlumeArrayElement<T>::Components;
    CHECK(desc->gpu->functions[3].hlsl == (components == MatrixComponents
                                               ? StringView("PlumeArrayPort_Get16")
                                               : getNames[components]));
    CHECK(desc->upgrade != nullptr);
    CHECK(desc->instanceDataSize == sizeof(detail::PlumeArrayPortInstance<T>));
    CHECK(desc->runtime == PlumePortRuntimeFlags::RefreshInPlace);
    const usize count = atomics ? Int32FunctionCount : BaseFunctionCount;
    REQUIRE(desc->functions.Size() == count);
    for (usize index = 0; index < count; ++index) {
        const FunctionGolden& golden = FunctionGoldens[index];
        const PlumePortFunction& function = desc->functions[index];
        CHECK(function.name == golden.name);
        CHECK(function.version == names::FunctionVersion);
        CHECK(function.specifiers.IsEmpty());
        // 읽기 넷은 CPU·GPU, 쓰기는 CPU만이다(GPU 쓰기는 PU9g3b — 08.30절).
        CHECK(function.targets == (golden.mutating
                                       ? PlumePortTargets::Cpu
                                       : (PlumePortTargets::Cpu | PlumePortTargets::Gpu)));
        CHECK(function.flags == (golden.mutating ? MutatingFlags : PlumePortFunctionFlags::Member));
        CHECK(function.roles == (golden.emitterAndSystem ? EmitterAndSystemRoles : 0u));
        REQUIRE(function.inputs.Size() == golden.inputCount);
        for (usize input = 0; input < golden.inputCount; ++input) {
            CHECK(function.inputs[input].name == golden.inputs[input]);
            CHECK(function.inputs[input].type == Resolved(golden.inputTypes[input], value));
        }

        REQUIRE(function.outputs.Size() == golden.outputCount);
        for (usize output = 0; output < golden.outputCount; ++output) {
            CHECK(function.outputs[output].name == golden.outputs[output]);
            CHECK(function.outputs[output].type == Resolved(golden.outputTypes[output], value));
        }

        // 인자 타입은 모두 내장이다.
        for (const Span<const PlumePortArgument> arguments : {function.inputs, function.outputs}) {
            for (const PlumePortArgument& argument : arguments) {
                auto argumentType = PlumeTypeRegistry::Find(argument.type);
                REQUIRE(argumentType.IsOk());
                CHECK(argumentType.Value().value <= PlumeTypes::BuiltinCount);
            }
        }

        CHECK(PlumePortRegistry::FindFunction(type.Value(), golden.name) == &function);
    }
}

// class 하나의 결합 거절을 본다(성분 수는 class layout대로).
template <class Port>
void CheckBind(ArrayScene& scene, StringView name, bool atomics) noexcept {
    using T = typename PlumeArrayPortTraits<Port>::Element;
    constexpr uint32 C = detail::PlumeArrayElement<T>::Components;
    ObjectHandle handle;
    Port* port = scene.New<Port>(name, handle);
    REQUIRE(port != nullptr);
    auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(runtime.IsOk());
    alignas(PlumePortInstanceDataAlignment)
        uint8 data[sizeof(detail::PlumeArrayPortInstance<T>)] = {};
    REQUIRE(runtime.Value()->InitInstance(data, PlumePortInstanceContext{}).IsOk());
    const PlumePortBindInfo good = Info(names::Get, 1, C);
    CHECK(runtime.Value()->Bind(good, data).IsOk());
    auto withoutData = runtime.Value()->Bind(good, nullptr);
    CHECK((!withoutData && withoutData.Error() == ErrorCode::NotFound));
    PlumePortBindInfo oldVersion = good;
    oldVersion.functionVersion = OldVersion;
    PlumeCompiledSpecifierData specifier(TestAllocator());
    PlumePortBindInfo withSpecifier = good;
    withSpecifier.specifiers = Span<const PlumeCompiledSpecifierData>(&specifier, 1);
    PlumePortBindInfo extraOutput = good;
    extraOutput.outputCount = C + 1;
    PlumePortBindInfo wrongName = good;
    wrongName.function = "GetValue";
    for (const PlumePortBindInfo* wrong : {&oldVersion, &withSpecifier, &extraOutput, &wrongName}) {
        auto bound = runtime.Value()->Bind(*wrong, data);
        CHECK((!bound && bound.Error() == ErrorCode::NotFound));
    }

    // 쓰기 함수 성분 수도 class layout대로다.
    CHECK(runtime.Value()->Bind(Info(names::Add, 1 + C, 0), data).IsOk());
    CHECK(runtime.Value()->Bind(Info(names::SetArrayElem, 2 + C, 0), data).IsOk());
    CHECK(runtime.Value()->Bind(Info(names::ResizeAndFill, 2 + C, 0), data).IsOk());
    CHECK(runtime.Value()->Bind(Info(names::RemoveLastElem, 1, C + 1), data).IsOk());
    CHECK(!runtime.Value()->Bind(Info(names::Add, C, 0), data));
    // 원자 셋은 Int32만 결합한다.
    CHECK(runtime.Value()->Bind(Info(names::AtomicAdd, 3, 2), data).IsOk() == atomics);
    runtime.Value()->DestroyInstance(data, PlumePortInstanceContext{});
}

} // namespace

// GPU 함수가 하는 일(08.30.3절)을 따라 해 rig의 GPU word·데이터가 VM 읽기 함수 출력과 같은
// bit인지 본다. 이미 든 data 뒤에 붙고 원소 N개 뒤에 기본값 하나다.
template <typename T>
void CheckGpuWords(Span<const T> initial) noexcept {
    constexpr uint32 C = detail::PlumeArrayElement<T>::Components;
    constexpr uint32 Earlier = 3;
    SystemAllocator allocator;
    ArrayRig<T> rig(allocator, initial);
    REQUIRE(rig.ready);
    uint32 words[2] = {};
    Array<uint32> data(TestAllocator());
    for (uint32 index = 0; index < Earlier; ++index) {
        REQUIRE(data.TryPushBack(index));
    }

    REQUIRE(rig.runtime.WriteGpuWords(rig.data, Span<uint32>(words), data));
    const int32 count = static_cast<int32>(initial.Size());
    CHECK(static_cast<int32>(words[0]) == count);
    CHECK(words[1] == Earlier);
    REQUIRE(data.Size() == Earlier + (initial.Size() + 1) * C);
    CHECK(rig.Length() == static_cast<int32>(words[0]));
    int32 last = 0;
    REQUIRE(rig.IntOut(names::LastIndex, nullptr, last));
    CHECK(last == static_cast<int32>(words[0]) - 1);
    const int32 indices[] = {
        -1, 0, count - 1, count, NumericLimits<int32>::Min(), NumericLimits<int32>::Max()};
    for (const int32 index : indices) {
        int32 valid = 1;
        REQUIRE(rig.IntOut(names::IsValidIndex, &index, valid));
        CHECK(valid == ((index >= 0 && index < count) ? VmTrue : VmFalse));
        Components<T> out;
        REQUIRE(rig.Get(index, out));
        const int32 top = count - 1 > 0 ? count - 1 : 0;
        const int32 at = index < 0 ? 0 : (index > top ? top : index);
        const usize start = words[1] + static_cast<usize>(at) * C;
        for (uint32 component = 0; component < C; ++component) {
            if constexpr (IntElement<T>) {
                CHECK(static_cast<uint32>(out.ints[component]) == data[start + component]);
            } else {
                CHECK(platform::BitCast<uint32>(out.floats[component]) == data[start + component]);
            }
        }
    }
}

TEST(PlumeArrayPort_GpuWords) {
    // GPU 읽기 word(08.30-Pu9g3ArrayPortsGpuRead.ko.md 8.30.5절).
    const float floats[] = {1.5f, -2.0f, 0.25f};
    const Vec3 vectors[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(-4.0f, 5.0f, -6.0f)};
    const LinearColor colors[] = {LinearColor(0.5f, 0.25f, 1.0f, 0.75f)};
    const Quat quats[] = {Quat(0.0f, 0.0f, 0.70710677f, 0.70710677f), Quat::Identity()};
    Mat4 shifted = Mat4::Identity();
    shifted.m[12] = 10.0f;
    shifted.m[1] = -2.5f;
    const Mat4 matrices[] = {shifted, Mat4::Identity()};
    const int32 ints[] = {7, -3, NumericLimits<int32>::Min()};
    const uint8 bytes[] = {0, 200, 255};
    const bool bools[] = {true, false, true};
    const PlumeParticleId ids[] = {{.index = 4, .acquireTag = 9}, {.index = -1, .acquireTag = 2}};
    CheckGpuWords<float>(floats);
    CheckGpuWords<Vec3>(vectors);
    CheckGpuWords<LinearColor>(colors);
    CheckGpuWords<Quat>(quats);
    CheckGpuWords<Mat4>(matrices);
    CheckGpuWords<int32>(ints);
    CheckGpuWords<uint8>(bytes);
    CheckGpuWords<bool>(bools);
    CheckGpuWords<PlumeParticleId>(ids);
    // 빈 배열: N 0, 데이터는 기본값 하나(색 (1, 1, 1, 1)·id (−1, −1)).
    CheckGpuWords<float>(Span<const float>());
    CheckGpuWords<LinearColor>(Span<const LinearColor>());
    CheckGpuWords<PlumeParticleId>(Span<const PlumeParticleId>());

    // SyncCpuToGpu면 수정 사본, 아니면 실행 객체 배열이다(UE bShouldSyncToGpu).
    for (const bool sync : {true, false}) {
        SystemAllocator allocator;
        ArrayRig<float> rig(allocator, Span<const float>(floats), 0, false, sync);
        REQUIRE(rig.ready);
        REQUIRE(rig.Resize(5));
        REQUIRE(rig.State().modified);
        uint32 words[2] = {};
        Array<uint32> data(TestAllocator());
        REQUIRE(rig.runtime.WriteGpuWords(rig.data, Span<uint32>(words), data));
        CHECK(words[0] == (sync ? 5u : 3u));
    }

    // null 인스턴스·길이 다름은 InvalidArgument와 Error다.
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    ArrayRig<float> rig(allocator, Span<const float>(floats));
    REQUIRE(rig.ready);
    uint32 words[3] = {};
    Array<uint32> data(TestAllocator());
    auto noInstance = rig.runtime.WriteGpuWords(nullptr, Span<uint32>(words, 2), data);
    CHECK((!noInstance && noInstance.Error() == ErrorCode::InvalidArgument));
    auto wrongSize = rig.runtime.WriteGpuWords(rig.data, Span<uint32>(words), data);
    CHECK((!wrongSize && wrongSize.Error() == ErrorCode::InvalidArgument));
    CHECK(data.IsEmpty());
    CHECK(logs.CountWith(LogLevel::Error,
                         "Plume array port {Class} has no instance data for GPU words",
                         "Class=TestArrayPort;") == 1);
    CHECK(logs.CountWith(LogLevel::Error,
                         "Plume array port {Class} got {Count} GPU words instead of {Words}",
                         "Class=TestArrayPort;Count=3;Words=2;") == 1);
}

#if ROCKS_WITH_EDITOR_DATA
// 배열 포트 class Port의 객체(원소 count개)가 GPU 칸 근원 0에서 ArrayTooLargeForGpu를 내는가.
template <class Port>
void CheckTooLarge(ArrayScene& scene, StringView typeName, StringView name, usize count,
                   bool expected) noexcept {
    ObjectHandle handle;
    Port* port = scene.New<Port>(name, handle);
    REQUIRE(port != nullptr);
    REQUIRE(port->values.TryResize(count).IsOk());
    auto type = PlumeTypeRegistry::Find(typeName);
    REQUIRE(type.IsOk());
    // 근원 0은 갱신 쪽 slot 0(GPU 칸), 근원 1은 생성 쪽 slot 0(GPU 칸 없음).
    PlumeCompiledSystemData compiled;
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(static_cast<bool>(compiled.portSources.TryEmplaceBack(TestAllocator())));
        compiled.portSources.Last().type = type.Value();
    }

    REQUIRE(static_cast<bool>(compiled.emitters.TryEmplaceBack()));
    PlumeCompiledEmitterData& emitter = compiled.emitters[0];
    REQUIRE(static_cast<bool>(emitter.particleUpdate.ports.TryEmplaceBack(TestAllocator())));
    emitter.particleUpdate.ports[0].type = type.Value();
    emitter.particleUpdate.ports[0].source = 0;
    REQUIRE(static_cast<bool>(emitter.particleSpawn.ports.TryEmplaceBack(TestAllocator())));
    emitter.particleSpawn.ports[0].type = type.Value();
    emitter.particleSpawn.ports[0].source = 1;
    emitter.hasGpuKernel = true;
    REQUIRE(static_cast<bool>(emitter.gpuKernel.ports.TryPushBack(PlumeGpuKernelPort{1, 0, 0, 2})));
    emitter.gpuKernel.portWords = 2;
    ObjectRegistry& registry = scene.Registry();
    const ObjectAccessContext& access = registry.OwnerAccess();
    const auto collect = [&](uint32 source, Array<PlumePortIssue>& out) noexcept {
        const PlumePortIssueContext context{.registry = registry,
                                            .access = access,
                                            .port = handle,
                                            .system = ObjectHandle(),
                                            .compiled = &compiled,
                                            .source = source};
        return PlumeCollectPortIssues(context, out);
    };

    Array<PlumePortIssue> issues(TestAllocator());
    REQUIRE(collect(0, issues).IsOk());
    REQUIRE(issues.Size() == (expected ? 1u : 0u));
    if (expected) {
        CHECK(issues[0].kind == static_cast<uint32>(PlumeArrayIssueKind::ArrayTooLargeForGpu));
        CHECK(issues[0].detail.IsEmpty());
        const PlumePortIssueKindDesc* kind =
            PlumePortRegistry::FindIssueKind(issues[0].portType, issues[0].kind);
        REQUIRE(kind != nullptr);
        CHECK(kind->severity == PlumePortIssueSeverity::Error);
        CHECK(kind->summary.source == "Array too large for GPU");
        CHECK(kind->fix == nullptr);
    }

    // GPU 칸이 아닌 근원·근원 없음·GPU kernel 없음은 크기와 상관없이 문제가 없다.
    for (const uint32 source : {uint32(1), PlumePortIssueNoSource}) {
        Array<PlumePortIssue> none(TestAllocator());
        REQUIRE(collect(source, none).IsOk());
        CHECK(none.IsEmpty());
    }

    {
        Array<PlumePortIssue> none(TestAllocator());
        auto outside = collect(2, none);
        CHECK((!outside && outside.Error() == ErrorCode::InvalidArgument));
    }

    emitter.hasGpuKernel = false;
    Array<PlumePortIssue> cpuOnly(TestAllocator());
    REQUIRE(collect(0, cpuOnly).IsOk());
    CHECK(cpuOnly.IsEmpty());
}

TEST(PlumeArrayPort_TooLargeForGpuIssue) {
    // 포트 문제 ArrayTooLargeForGpu(08.30.2절): GPU 칸 근원의 (원소 수 + 1) × 성분 수가
    // PlumeGpuPortDataMaxWords를 넘을 때만 Error 하나(경계 바로 안은 없음).
    ArrayScene scene;
    REQUIRE(scene.ready);
    constexpr usize MaxWords = PlumeGpuPortDataMaxWords;
    CheckTooLarge<FloatArrayPort>(scene, names::FloatType, "FloatFits", MaxWords - 1, false);
    CheckTooLarge<FloatArrayPort>(scene, names::FloatType, "FloatTooLarge", MaxWords, true);
    CheckTooLarge<MatrixArrayPort>(scene, names::MatrixType, "MatrixFits",
                                   MaxWords / MatrixComponents - 1, false);
    CheckTooLarge<MatrixArrayPort>(scene, names::MatrixType, "MatrixTooLarge",
                                   MaxWords / MatrixComponents, true);
    CheckTooLarge<IdArrayPort>(scene, names::IdType, "IdTooLarge", MaxWords / 2, true);
}
#endif

TEST(PlumeArrayPort_Description) {
    ArrayScene scene;
    REQUIRE(scene.ready);
    namespace values = detail::plume_array_signatures;
    CheckDescription<FloatArrayPort>(names::FloatType, values::FloatValue, false);
    CheckDescription<Vector2ArrayPort>(names::Vector2Type, values::Vector2Value, false);
    CheckDescription<VectorArrayPort>(names::VectorType, values::VectorValue, false);
    CheckDescription<PositionArrayPort>(names::PositionType, values::PositionValue, false);
    CheckDescription<Vector4ArrayPort>(names::Vector4Type, values::Vector4Value, false);
    CheckDescription<ColorArrayPort>(names::ColorType, values::ColorValue, false);
    CheckDescription<QuatArrayPort>(names::QuatType, values::QuatValue, false);
    CheckDescription<MatrixArrayPort>(names::MatrixType, values::MatrixValue, false);
    CheckDescription<Int32ArrayPort>(names::Int32Type, values::IntValue, true);
    CheckDescription<UInt8ArrayPort>(names::UInt8Type, values::IntValue, false);
    CheckDescription<BoolArrayPort>(names::BoolType, values::BoolValue, false);
    CheckDescription<IdArrayPort>(names::IdType, values::IdValue, false);

    // 이름 예약: 대소문자를 바꾼 공개 등록은 AlreadyExists다(9.12.5절).
    CHECK(PlumeTypeRegistry::RegisterDataPort("floatarrayport").Error() ==
          ErrorCode::AlreadyExists);
    CHECK(PlumeTypeRegistry::RegisterDataPort("IDARRAYPORT").Error() == ErrorCode::AlreadyExists);

    // 엔진 포트 일곱도 RefreshInPlace다(9.13.5절).
    for (const StringView engine :
         {StringView("CurvePort"), StringView("Vector2CurvePort"), StringView("VectorCurvePort"),
          StringView("Vector4CurvePort"), StringView("ColorCurvePort"), StringView("CurlNoisePort"),
          StringView("EmitterPropertiesPort")}) {
        auto type = PlumeTypeRegistry::Find(engine);
        REQUIRE(type.IsOk());
        const PlumePortClassDesc* desc = PlumePortRegistry::Find(type.Value());
        REQUIRE(desc != nullptr);
        CHECK(HasPlumePortRuntimeFlag(desc->runtime, PlumePortRuntimeFlags::RefreshInPlace));
    }
}

TEST(PlumeArrayPort_Functions) {
    ArrayScene scene;
    REQUIRE(scene.ready);
    CheckBind<FloatArrayPort>(scene, "Float", false);
    CheckBind<Vector2ArrayPort>(scene, "Vector2", false);
    CheckBind<VectorArrayPort>(scene, "Vector", false);
    CheckBind<PositionArrayPort>(scene, "Position", false);
    CheckBind<Vector4ArrayPort>(scene, "Vector4", false);
    CheckBind<ColorArrayPort>(scene, "Color", false);
    CheckBind<QuatArrayPort>(scene, "Quat", false);
    CheckBind<MatrixArrayPort>(scene, "Matrix", false);
    CheckBind<Int32ArrayPort>(scene, "Int32", true);
    CheckBind<UInt8ArrayPort>(scene, "UInt8", false);
    CheckBind<BoolArrayPort>(scene, "Bool", false);
    CheckBind<IdArrayPort>(scene, "Id", false);

    // 같음: 두 칸·원소 수·원소 비트(NaN 비트가 같으면 같고, +0과 −0은 다르다 — PUD292).
    ObjectHandle leftHandle;
    ObjectHandle rightHandle;
    FloatArrayPort* left = scene.New<FloatArrayPort>("Left", leftHandle);
    FloatArrayPort* right = scene.New<FloatArrayPort>("Right", rightHandle);
    REQUIRE((left != nullptr && right != nullptr));
    CHECK(left->maxElements == 0);
    CHECK(left->gpuSyncMode == PlumeGpuSyncMode::SyncCpuToGpu);
    CHECK(left->Equals(*right));
    const float nan = platform::BitCast<float>(QuietNanBits);
    REQUIRE(left->values.TryPushBack(nan).IsOk());
    REQUIRE(right->values.TryPushBack(nan).IsOk());
    CHECK(left->Equals(*right));
    left->values[0] = 0.0f;
    right->values[0] = platform::BitCast<float>(NegativeZeroBits);
    CHECK(!left->Equals(*right));
    right->values[0] = 0.0f;
    CHECK(left->Equals(*right));
    right->maxElements = AddLimit;
    CHECK(!left->Equals(*right));
    right->maxElements = 0;
    right->gpuSyncMode = PlumeGpuSyncMode::SyncBoth;
    CHECK(!left->Equals(*right));
    REQUIRE(right->values.TryPushBack(1.0f).IsOk());

    // 복사는 두 칸과 values다.
    ObjectRegistry& registry = scene.Registry();
    REQUIRE(PlumeCopyPort(registry, registry.OwnerAccess(), rightHandle, leftHandle).IsOk());
    left = asset_test::Pointer<FloatArrayPort>(registry, leftHandle);
    right = asset_test::Pointer<FloatArrayPort>(registry, rightHandle);
    REQUIRE((left != nullptr && right != nullptr));
    CHECK(left->gpuSyncMode == PlumeGpuSyncMode::SyncBoth);
    REQUIRE(left->values.Size() == 2);
    CHECK(left->values[1] == 1.0f);
    CHECK(left->Equals(*right));

    // 행렬 복사는 16 성분 그대로다.
    ObjectHandle matrixHandle;
    ObjectHandle matrixCopyHandle;
    MatrixArrayPort* matrix = scene.New<MatrixArrayPort>("MatrixSource", matrixHandle);
    REQUIRE(scene.New<MatrixArrayPort>("MatrixCopy", matrixCopyHandle) != nullptr);
    REQUIRE(matrix != nullptr);
    Mat4 value;
    for (uint32 component = 0; component < MatrixComponents; ++component) {
        value.m[component] = static_cast<float>(component) + 0.5f;
    }

    REQUIRE(matrix->values.TryPushBack(value).IsOk());
    REQUIRE(PlumeCopyPort(registry, registry.OwnerAccess(), matrixHandle, matrixCopyHandle).IsOk());
    MatrixArrayPort* copied = asset_test::Pointer<MatrixArrayPort>(registry, matrixCopyHandle);
    REQUIRE(copied != nullptr);
    REQUIRE(copied->values.Size() == 1);
    for (uint32 component = 0; component < MatrixComponents; ++component) {
        CHECK(copied->values[0].m[component] == value.m[component]);
    }

    // 음수 maxElements는 실행 객체 만들기 InvalidArgument다.
    left->maxElements = NegativeLimit;
    auto negative = left->MakeRuntime(PlumePortRuntimeSource{});
    CHECK((!negative && negative.Error() == ErrorCode::InvalidArgument));
}

TEST(PlumeArrayPort_Rows) {
    // 빈 배열 Get은 원소 기본값이다(Color 흰색·Quat·Matrix 단위·Id (−1, −1) — 열두 class).
    CHECK(EmptyGetIsDefault<FloatArrayPort>(0.0f));
    CHECK(EmptyGetIsDefault<Vector2ArrayPort>(Vec2(0.0f, 0.0f)));
    CHECK(EmptyGetIsDefault<VectorArrayPort>(Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(EmptyGetIsDefault<PositionArrayPort>(Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(EmptyGetIsDefault<Vector4ArrayPort>(Vec4(0.0f, 0.0f, 0.0f, 0.0f)));
    CHECK(EmptyGetIsDefault<ColorArrayPort>(LinearColor(1.0f, 1.0f, 1.0f, 1.0f)));
    CHECK(EmptyGetIsDefault<QuatArrayPort>(Quat::Identity()));
    CHECK(EmptyGetIsDefault<MatrixArrayPort>(Mat4::Identity()));
    CHECK(EmptyGetIsDefault<Int32ArrayPort>(0));
    CHECK(EmptyGetIsDefault<UInt8ArrayPort>(uint8{0}));
    CHECK(EmptyGetIsDefault<BoolArrayPort>(false));
    CHECK(EmptyGetIsDefault<IdArrayPort>(PlumeParticleId{}));

    // 읽기: Get clamp(−5 → 0, N + 3 → N − 1), Length·LastIndex·IsValidIndex 경계.
    const float initial[] = {10.0f, 20.0f, 30.0f};
    constexpr int32 InitialCount = 3;
    {
        ArrayRig<float> rig(TestAllocator(), initial);
        REQUIRE(rig.ready);
        Components<float> out;
        REQUIRE(rig.Get(BelowIndex, out));
        CHECK(out.floats[0] == initial[0]);
        REQUIRE(rig.Get(InitialCount + AboveOffset, out));
        CHECK(out.floats[0] == initial[InitialCount - 1]);
        REQUIRE(rig.Get(1, out));
        CHECK(out.floats[0] == initial[1]);
        CHECK(rig.Length() == InitialCount);
        int32 last = 0;
        REQUIRE(rig.IntOut(names::LastIndex, nullptr, last));
        CHECK(last == InitialCount - 1);
        for (const int32 index : {-1, 0, InitialCount - 1, InitialCount}) {
            int32 valid = 1;
            REQUIRE(rig.IntOut(names::IsValidIndex, &index, valid));
            CHECK(valid == (index >= 0 && index < InitialCount ? VmTrue : VmFalse));
        }
    }

    {
        ArrayRig<float> empty(TestAllocator(), {});
        int32 last = 0;
        REQUIRE(empty.IntOut(names::LastIndex, nullptr, last));
        CHECK(last == -1);
        CHECK(empty.Length() == 0);
    }

    // 쓰기: Clear, Resize 늘이기(기본값)·줄이기, ResizeAndFill 두 모드. 실행 객체 배열은 그대로다
    // (copy-on-write).
    {
        ArrayRig<LinearColor> rig(TestAllocator(), {});
        const LinearColor red(1.0f, 0.0f, 0.0f, 1.0f);
        const LinearColor blue(0.0f, 0.0f, 1.0f, 1.0f);
        REQUIRE(rig.ResizeAndFill(2, false, red));
        REQUIRE(rig.Resize(3));
        REQUIRE(rig.Values().Size() == 3);
        CHECK(rig.Values()[0] == red);
        CHECK(rig.Values()[2] == LinearColor(1.0f, 1.0f, 1.0f, 1.0f));
        REQUIRE(rig.ResizeAndFill(4, true, blue));
        CHECK(rig.Values()[0] == red);
        CHECK(rig.Values()[3] == blue);
        REQUIRE(rig.ResizeAndFill(2, false, blue));
        REQUIRE(rig.Values().Size() == 2);
        CHECK(rig.Values()[0] == blue);
        REQUIRE(rig.Resize(1));
        CHECK(rig.Values().Size() == 1);
        REQUIRE(rig.Clear());
        CHECK(rig.Values().IsEmpty());
        CHECK(rig.runtime.RuntimeValues().IsEmpty());
    }

    // SetArrayElem: Skip 행·범위 밖 행은 바꾸지 않는다. 실행 객체 배열은 그대로다.
    {
        ArrayRig<float> rig(TestAllocator(), initial);
        const int32 skip[] = {VmFalse, VmTrue, VmFalse};
        const int32 index[] = {0, 1, InitialCount};
        Components<float> value;
        value.floats[0] = 5.0f;
        REQUIRE(rig.SetElem(skip, index, value));
        REQUIRE(rig.Values().Size() == InitialCount);
        CHECK(rig.Values()[0] == 5.0f);
        CHECK(rig.Values()[1] == initial[1]);
        CHECK(rig.runtime.RuntimeValues()[0] == initial[0]);

        // 인스턴스 데이터 둘은 서로 독립이다(같은 실행 객체).
        alignas(PlumePortInstanceDataAlignment)
            uint8 other[sizeof(detail::PlumeArrayPortInstance<float>)] = {};
        REQUIRE(rig.runtime.InitInstance(other, PlumePortInstanceContext{}).IsOk());
        const PlumeArrayPortValues otherValues = rig.runtime.Values(other);
        CHECK(static_cast<const float*>(otherValues.data)[0] == initial[0]);
        REQUIRE(rig.Clear());
        CHECK(rig.runtime.Values(other).count == static_cast<usize>(InitialCount));
        rig.runtime.DestroyInstance(other, PlumePortInstanceContext{});
    }

    // Add: maxElements 한도(2), 0이면 한도 없음, Skip 행. RemoveLastElem: Skip·빈 배열·값.
    {
        ArrayRig<int32> limited(TestAllocator(), {}, AddLimit);
        const int32 skip[] = {VmFalse, VmTrue, VmFalse, VmFalse};
        Components<int32> value;
        value.ints[0] = 9;
        REQUIRE(limited.AddRows(skip, value).IsOk());
        CHECK(limited.Values().Size() == static_cast<usize>(AddLimit));
        ArrayRig<int32> open(TestAllocator(), {});
        REQUIRE(open.AddRows(skip, value).IsOk());
        CHECK(open.Values().Size() == 3);

        Components<int32> removed;
        int32 valid = VmFalse;
        REQUIRE(open.RemoveLast(VmTrue, removed, valid));
        CHECK(valid == VmFalse);
        CHECK(removed.ints[0] == 0);
        CHECK(open.Values().Size() == 3);
        REQUIRE(open.RemoveLast(VmFalse, removed, valid));
        CHECK(valid == VmTrue);
        CHECK(removed.ints[0] == 9);
        CHECK(open.Values().Size() == 2);
        ArrayRig<int32> empty(TestAllocator(), {});
        REQUIRE(empty.RemoveLast(VmFalse, removed, valid));
        CHECK(valid == VmFalse);
        CHECK(removed.ints[0] == 0);
    }

    // 원자 셋: INT32_MAX + 1은 INT32_MIN으로 감기고, Skip·범위 밖 행은 (0, 0)이다.
    {
        const int32 start[] = {NumericLimits<int32>::Max(), 5};
        ArrayRig<int32> rig(TestAllocator(), start, 0, true);
        auto add = rig.Bind(names::AtomicAdd, 3, 2);
        auto minimum = rig.Bind(names::AtomicMin, 3, 2);
        auto maximum = rig.Bind(names::AtomicMax, 3, 2);
        REQUIRE((add.IsOk() && minimum.IsOk() && maximum.IsOk()));
        const int32 skip[] = {VmFalse, VmTrue, VmFalse};
        const int32 index[] = {0, 0, InitialCount};
        const int32 amount[] = {1, 1, 1};
        int32 previous[MaxRows] = {};
        int32 current[MaxRows] = {};
        const InLane inputs[] = {{skip, nullptr}, {index, nullptr}, {amount, nullptr}};
        const OutLane outputs[] = {{previous, nullptr}, {current, nullptr}};
        REQUIRE(RunCall(add.Value(), names::AtomicAdd, InitialCount, inputs, outputs));
        CHECK(previous[0] == NumericLimits<int32>::Max());
        CHECK(current[0] == NumericLimits<int32>::Min());
        CHECK((previous[1] == 0 && current[1] == 0));
        CHECK((previous[2] == 0 && current[2] == 0));
        CHECK(rig.Values()[0] == NumericLimits<int32>::Min());

        const int32 second[] = {1, 1, 1};
        const int32 low[] = {2, 7, 9};
        const InLane minInputs[] = {{skip, nullptr}, {second, nullptr}, {low, nullptr}};
        REQUIRE(RunCall(minimum.Value(), names::AtomicMin, InitialCount, minInputs, outputs));
        CHECK((previous[0] == 5 && current[0] == 2));
        REQUIRE(RunCall(maximum.Value(), names::AtomicMax, InitialCount, minInputs, outputs));
        // 행 차례다: 0행 max(2, 2), 2행 max(2, 9).
        CHECK((previous[0] == 2 && current[0] == 2));
        CHECK((previous[2] == 2 && current[2] == 9));
        CHECK(rig.Values()[1] == 9);
        CHECK(rig.runtime.RuntimeValues()[1] == 5);
    }

    // 변환: UInt8(300 → 44, −1 → 255, 읽기 0–255), Bool(2 → 참, 읽기 −1).
    {
        ArrayRig<uint8> rig(TestAllocator(), {});
        const int32 skip[] = {VmFalse};
        Components<uint8> value;
        value.ints[0] = UInt8Wide;
        REQUIRE(rig.AddRows(skip, value).IsOk());
        value.ints[0] = UInt8Negative;
        REQUIRE(rig.AddRows(skip, value).IsOk());
        REQUIRE(rig.Values().Size() == 2);
        CHECK(rig.Values()[0] == UInt8WideLow);
        CHECK(rig.Values()[1] == UInt8NegativeLow);
        Components<uint8> out;
        REQUIRE(rig.Get(1, out));
        CHECK(out.ints[0] == UInt8NegativeLow);
    }

    {
        ArrayRig<bool> rig(TestAllocator(), {});
        const int32 skip[] = {VmFalse};
        Components<bool> value;
        value.ints[0] = BoolWide;
        REQUIRE(rig.AddRows(skip, value).IsOk());
        REQUIRE(rig.Values().Size() == 1);
        CHECK(rig.Values()[0]);
        Components<bool> out;
        REQUIRE(rig.Get(0, out));
        CHECK(out.ints[0] == VmTrue);
    }

    // Matrix는 16 성분 차례(행 우선 m[row * 4 + column])다. Id는 (index, acquireTag)다.
    {
        Mat4 value;
        for (uint32 component = 0; component < MatrixComponents; ++component) {
            value.m[component] = static_cast<float>(component) * 2.0f;
        }

        const Mat4 values[] = {value};
        ArrayRig<Mat4> rig(TestAllocator(), values);
        Components<Mat4> out;
        REQUIRE(rig.Get(0, out));
        for (uint32 component = 0; component < MatrixComponents; ++component) {
            CHECK(out.floats[component] == static_cast<float>(component) * 2.0f);
        }

        PlumeParticleId id;
        id.index = 4;
        id.acquireTag = 11;
        const PlumeParticleId ids[] = {id};
        ArrayRig<PlumeParticleId> idRig(TestAllocator(), ids);
        Components<PlumeParticleId> idOut;
        REQUIRE(idRig.Get(0, idOut));
        CHECK((idOut.ints[0] == 4 && idOut.ints[1] == 11));
    }

    // 할당 실패: 첫 쓰기의 사본 복사·Add·Resize가 OutOfMemory로 실행을 끝낸다(배열은 그대로).
    {
        test::NFailAllocator failing(TestAllocator());
        ArrayRig<float> rig(failing, initial);
        REQUIRE(rig.ready);
        const int32 skip[] = {VmFalse};
        Components<float> value;
        value.floats[0] = 1.0f;
        failing.FailFromAttempt(1);
        CHECK(rig.AddRows(skip, value).Error() == ErrorCode::OutOfMemory);
        CHECK(!rig.State().modified);
        CHECK(rig.ResizeResult(InitialCount + 1).Error() == ErrorCode::OutOfMemory);
        failing.DisableFailure();
        REQUIRE(rig.Clear());
        failing.FailFromAttempt(1);
        CHECK(rig.AddRows(skip, value).Error() == ErrorCode::OutOfMemory);
        CHECK(rig.ResizeResult(InitialCount).Error() == ErrorCode::OutOfMemory);
        CHECK(rig.Values().IsEmpty());
        failing.DisableFailure();
    }
}

} // namespace plume_array_port_tests_file
