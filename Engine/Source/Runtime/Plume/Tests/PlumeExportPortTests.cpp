#include "../Private/PlumeExportInstanceData.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Base/PlacementNew.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Platform/Memory.h>
#include <Plume/ExportPort.generated.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeParameterArchive.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeStoredParameter.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortDeferredCalls.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PlumeUserObjectBinding.h>
#include <Plume/PlumeUserObjectReader.h>
#include <Plume/PlumeUserObjectValue.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// PU8f4 Export 포트 단위 시험이다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md
// 9.15.11절): 서술(Description), 결합 거절·행 모음(Functions), 실행 객체 만들기 검사(Runtime),
// 같음·복사(Copy), 미룬 호출 보관함(DeferredCalls), User 객체 리더의 저장소 Build(Reader).
namespace plume_export_port_tests_file {

using namespace rocks;

namespace {

constexpr uint64 ExportPackageId = 0x91F4;
constexpr int32 ExportVmTrue = -1;
constexpr int32 ExportVmFalse = 0;
constexpr uint32 ExportInputs = 8;
constexpr uint32 ExportOutputs = 1;
constexpr uint32 ExportFloatInputs = 7;
constexpr usize ExportArguments = 4;
constexpr usize ExportFunctionCount = 2;
constexpr int32 ExportDefaultFixedSize = 64;
constexpr float ExportDefaultPerParticle = 1.0f;
constexpr StringView ExportOtherFunction = "ExportSomethingElse";
constexpr uint32 ExportOtherVersion = 1;
constexpr StringView ExportHandlerName = "User.Handler";
constexpr StringView ExportDescriptionKey = "Plume.ExportPort.ExportData";
// 행 넷: Store Data 참·거짓·참·참. 모음은 0·2·3행 차례다(RequiresSerial — PUD309).
constexpr int32 ExportRowCount = 4;
constexpr int32 ExportStore[] = {ExportVmTrue, ExportVmFalse, ExportVmTrue, ExportVmTrue};
constexpr float ExportPositionX[] = {1.0f, 2.0f, 3.0f, 4.0f};
constexpr float ExportSize[] = {10.0f, 20.0f, 30.0f, 40.0f};
constexpr float ExportVelocityZ[] = {-1.0f, -2.0f, -3.0f, -4.0f};
constexpr int32 ExportStoredRows[] = {0, 2, 3};
constexpr usize ExportStoredCount = 3;
constexpr float ExportConstantY = 0.5f;
constexpr float ExportConstantVelocityX = 7.0f;
constexpr usize ExportManyKeys = PlumeDeferredWarnOnceLimit + 1;
// 표를 채우는 가짜 key의 generation이다(실제 객체 handle과 겹치지 않을 큰 값).
constexpr uint32 ExportFakeGeneration = 0x7FFFFFF0u;
constexpr uint32 ExportQuietNaNBits = 0x7FC00000u;
constexpr uint32 ExportInfinityBits = 0x7F800000u;

Allocator& ExportTestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

struct ExportScene {
    ExportScene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk() &&
                RegisterPlumeTestFixturesTypes(env.modules).IsOk() && MakePackage();
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    bool MakePackage() noexcept {
        ObjectRegistry& registry = Registry();
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(ExportPackageId), PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        return true;
    }

    ExportPort* New(StringView name, ObjectHandle& handle) noexcept {
        handle = asset_test::Make<Object>(Registry(), TypeIdOf<ExportPort>(), package, name);
        return asset_test::Pointer<ExportPort>(Registry(), handle);
    }

    Name Intern(StringView text) noexcept {
        auto interned = Registry().Names()->TryIntern(text);
        return interned ? interned.Value() : Name();
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    RootRef<Package> packageRoot;
    bool ready = false;
};

PlumePortBindInfo ExportInfo(StringView function, uint32 inputs = ExportInputs,
                             uint32 outputs = ExportOutputs) noexcept {
    PlumePortBindInfo info;
    info.function = function;
    info.functionVersion = 0;
    info.inputCount = inputs;
    info.outputCount = outputs;
    return info;
}

// 16 byte 정렬 인스턴스 데이터 칸이다(묶음이 잡는 블록과 같은 정렬).
struct alignas(16) ExportStateBlock {
    uint8 bytes[sizeof(PlumeExportInstanceData)];
};

// 묶음 없이 만든 인스턴스 데이터다(handler만 정한다 — VM 함수는 handle이 비었는지만 본다).
struct ExportState {
    explicit ExportState(Allocator& allocator) noexcept {
        state = ConstructAt<PlumeExportInstanceData>(block.bytes, allocator);
    }

    ~ExportState() noexcept {
        DestroyAt(state);
    }

    ExportStateBlock block;
    PlumeExportInstanceData* state = nullptr;
};

// 행 열이다(VM 입력 — Store Data int, Position·Size·Velocity float 7).
struct ExportColumns {
    float positionX[ExportRowCount] = {};
    float positionY[ExportRowCount] = {};
    float positionZ[ExportRowCount] = {};
    float size[ExportRowCount] = {};
    float velocityX[ExportRowCount] = {};
    float velocityY[ExportRowCount] = {};
    float velocityZ[ExportRowCount] = {};
    int32 store[ExportRowCount] = {};
};

ExportColumns ExportRows() noexcept {
    ExportColumns columns;
    for (int32 row = 0; row < ExportRowCount; ++row) {
        columns.store[row] = ExportStore[row];
        columns.positionX[row] = ExportPositionX[row];
        columns.size[row] = ExportSize[row];
        columns.velocityZ[row] = ExportVelocityZ[row];
    }

    return columns;
}

// Export 함수를 ExportRowCount행으로 부른다. constants면 Position Y·Velocity X를 상수 레지스터로
// 준다(열 값은 읽지 않는다). outputs에 행마다 출력을 쓴다. VM 실행 오류를 돌려준다.
ErrorCode RunExport(const PlumeVmBoundExternal& bound, StringView function,
                    const ExportColumns& columns, bool constants,
                    int32 (&outputs)[ExportRowCount]) noexcept {
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{ExportFloatInputs, 1, 0}, {0, 1, 0}});
    const uint16 external = builder.AddExternal(0, function, ExportInputs, ExportOutputs, 0);
    const uint16 first = builder.AddRegisters(ExportInputs + ExportOutputs);
    builder.Emit(PlumeVmOp::InputDataInt32, {dataSet, 0, first});
    for (uint16 component = 0; component < ExportFloatInputs; ++component) {
        builder.Emit(PlumeVmOp::InputDataFloat,
                     {dataSet, component, static_cast<uint16>(first + 1 + component)});
    }

    uint16 words[1 + ExportInputs + ExportOutputs] = {external};
    for (uint16 input = 0; input < ExportInputs; ++input) {
        words[1 + input] = static_cast<uint16>(first + input);
    }

    // 입력 차례: Store Data 0, Position 1–3, Size 4, Velocity 5–7.
    constexpr uint16 PositionYWord = 1 + 2;
    constexpr uint16 VelocityXWord = 1 + 5;
    if (constants) {
        words[PositionYWord] = builder.LiteralFloat(ExportConstantY);
        words[VelocityXWord] = builder.LiteralFloat(ExportConstantVelocityX);
    }

    const uint16 output = static_cast<uint16>(first + ExportInputs);
    words[1 + ExportInputs] = output;
    builder.Emit(PlumeVmOp::ExternalFuncCall,
                 Span<const uint16>(words, 1 + ExportInputs + ExportOutputs));
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 0, output});
    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(ExportTestAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return ErrorCode::InvalidArgument;
    }

    const float* floats[ExportFloatInputs] = {
        columns.positionX, columns.positionY, columns.positionZ, columns.size,
        columns.velocityX, columns.velocityY, columns.velocityZ};
    const int32* ints[] = {columns.store};
    int32* outputColumns[] = {outputs};
    PlumeVmDataSetBinding binding;
    binding.inputFloat = floats;
    binding.inputInt32 = ints;
    binding.inputRowCount = ExportRowCount;
    binding.outputInt32 = Span<int32* const>(outputColumns, 1);
    binding.outputCapacity = ExportRowCount;
    PlumeVmExecuteArgs args;
    args.rowCount = ExportRowCount;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    auto ran = ExecutePlumeVm(program, args);
    return ran ? ErrorCode::None : ran.Error();
}

// 빈 미룬 호출(부르면 counter를 올린다)이다.
Function<void(const PlumePortCallContext&)> CountingCall(int32& counter) noexcept {
    auto made = Function<void(const PlumePortCallContext&)>::TryCreate(
        ExportTestAllocator(), [&counter](const PlumePortCallContext&) noexcept { ++counter; });
    return made ? Move(made.Value()) : Function<void(const PlumePortCallContext&)>();
}

} // namespace

TEST(PlumeExportPort_Description) {
    // 서술: 멤버 핀, 인스턴스 데이터 크기, 실행 flag 셋, class flag, 함수 둘(9.15.1·9.15.2절).
    auto type = PlumeTypeRegistry::Find("ExportPort");
    REQUIRE(type.IsOk());
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type.Value());
    REQUIRE(desc != nullptr);
    CHECK(desc->objectType == TypeIdOf<ExportPort>());
    CHECK(desc->memberPinName == "Export interface");
    CHECK(desc->instanceDataSize == sizeof(PlumeExportInstanceData));
    CHECK(desc->targets == PlumePortTargets::Cpu);
    CHECK(desc->runtime == (PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::PostTick |
                            PlumePortRuntimeFlags::RefreshInPlace));
    CHECK(desc->classFlags == PlumePortClassFlags::ReadsOwnerEmitterAttributes);
    REQUIRE(desc->functions.Size() == ExportFunctionCount);
    const PlumePortFunction* store =
        PlumePortRegistry::FindFunction(type.Value(), "StoreParticleData");
    const PlumePortFunction* exported =
        PlumePortRegistry::FindFunction(type.Value(), "ExportParticleData");
    REQUIRE((store != nullptr && exported != nullptr));
    CHECK(store->flags == (PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresSerial |
                           PlumePortFunctionFlags::SoftDeprecated));
    CHECK(exported->flags ==
          (PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresSerial |
           PlumePortFunctionFlags::RequiresExecPin));
    constexpr StringView InputNames[] = {"Store Data", "Position", "Size", "Velocity"};
    constexpr StringView InputTypes[] = {"bool", "vec3", "float", "vec3"};
    for (const PlumePortFunction* function : {store, exported}) {
        CHECK(function->version == 0);
        CHECK(function->roles == 0);
        CHECK(function->targets == PlumePortTargets::Cpu);
        CHECK(function->specifiers.IsEmpty());
        CHECK(function->description.key == ExportDescriptionKey);
        REQUIRE(function->inputs.Size() == ExportArguments);
        for (usize index = 0; index < ExportArguments; ++index) {
            CHECK(function->inputs[index].name == InputNames[index]);
            CHECK(function->inputs[index].type == InputTypes[index]);
            CHECK(function->inputs[index].defaultInts.IsEmpty());
            CHECK(function->inputs[index].defaultFloats.IsEmpty());
        }

        REQUIRE(function->outputs.Size() == 1);
        CHECK(function->outputs[0].type == "bool");
    }

    CHECK(store->outputs[0].name == "Success");
    CHECK(exported->outputs[0].name == "WasExported");
    CHECK(PlumePortKnownClassFlags == 0x07);
}

TEST(PlumeExportPort_Functions) {
    ExportScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    ExportPort* port = scene.New("Export", handle);
    REQUIRE(port != nullptr);
    CHECK(port->callbackHandlerParameter.name.IsNone());
    CHECK(port->gpuAllocationMode == PlumeExportGpuAllocationMode::FixedSize);
    CHECK(port->gpuAllocationFixedSize == ExportDefaultFixedSize);
    CHECK(port->gpuAllocationPerParticleSize == ExportDefaultPerParticle);
    auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(runtime.IsOk());

    // 결합: 이름 둘(판 0·specifier 없음·성분 수 8/1)만 된다(9.11.5절 규칙).
    ExportState block(ExportTestAllocator());
    for (StringView function :
         {StringView("ExportParticleData"), StringView("StoreParticleData")}) {
        CHECK(runtime.Value()->Bind(ExportInfo(function), block.state).IsOk());
        auto withoutData = runtime.Value()->Bind(ExportInfo(function), nullptr);
        CHECK((!withoutData && withoutData.Error() == ErrorCode::NotFound));
        PlumePortBindInfo wrongVersion = ExportInfo(function);
        wrongVersion.functionVersion = ExportOtherVersion;
        PlumeCompiledSpecifierData specifier(ExportTestAllocator());
        PlumePortBindInfo withSpecifier = ExportInfo(function);
        withSpecifier.specifiers = Span<const PlumeCompiledSpecifierData>(&specifier, 1);
        const PlumePortBindInfo extraInput = ExportInfo(function, ExportInputs + 1);
        const PlumePortBindInfo extraOutput = ExportInfo(function, ExportInputs, ExportOutputs + 1);
        const PlumePortBindInfo* const wrongs[] = {&wrongVersion, &withSpecifier, &extraInput,
                                                   &extraOutput};
        for (const PlumePortBindInfo* wrong : wrongs) {
            auto bound = runtime.Value()->Bind(*wrong, block.state);
            CHECK((!bound && bound.Error() == ErrorCode::NotFound));
        }
    }

    auto wrongName = runtime.Value()->Bind(ExportInfo(ExportOtherFunction), block.state);
    CHECK((!wrongName && wrongName.Error() == ErrorCode::NotFound));

    const ExportColumns columns = ExportRows();
    // handler가 없으면 모으지 않고 출력은 모두 거짓이다.
    {
        auto bound = runtime.Value()->Bind(ExportInfo("ExportParticleData"), block.state);
        REQUIRE(bound.IsOk());
        int32 outputs[ExportRowCount] = {ExportVmTrue, ExportVmTrue, ExportVmTrue, ExportVmTrue};
        CHECK(RunExport(bound.Value(), "ExportParticleData", columns, false, outputs) ==
              ErrorCode::None);
        for (const int32 output : outputs) {
            CHECK(output == ExportVmFalse);
        }

        CHECK(block.state->gathered.IsEmpty());
    }

    // handler가 있으면 Store Data 행을 행 차례로 모은다(출력 VM 참 = 모든 bit). 두 함수가 같다.
    block.state->handler = handle;
    for (StringView function :
         {StringView("ExportParticleData"), StringView("StoreParticleData")}) {
        block.state->gathered.Clear();
        auto bound = runtime.Value()->Bind(ExportInfo(function), block.state);
        REQUIRE(bound.IsOk());
        int32 outputs[ExportRowCount] = {};
        CHECK(RunExport(bound.Value(), function, columns, false, outputs) == ErrorCode::None);
        for (int32 row = 0; row < ExportRowCount; ++row) {
            CHECK(outputs[row] == ExportStore[row]);
        }

        REQUIRE(block.state->gathered.Size() == ExportStoredCount);
        for (usize index = 0; index < ExportStoredCount; ++index) {
            const int32 row = ExportStoredRows[index];
            const PlumeBasicParticleData& particle = block.state->gathered[index];
            CHECK(particle.position.x == static_cast<double>(ExportPositionX[row]));
            CHECK(particle.position.y == 0.0);
            CHECK(particle.size == ExportSize[row]);
            CHECK(particle.velocity.z == static_cast<double>(ExportVelocityZ[row]));
        }
    }

    // 상수 레지스터 입력은 모든 행이 같은 값이다.
    {
        block.state->gathered.Clear();
        auto bound = runtime.Value()->Bind(ExportInfo("ExportParticleData"), block.state);
        REQUIRE(bound.IsOk());
        int32 outputs[ExportRowCount] = {};
        CHECK(RunExport(bound.Value(), "ExportParticleData", columns, true, outputs) ==
              ErrorCode::None);
        REQUIRE(block.state->gathered.Size() == ExportStoredCount);
        for (const PlumeBasicParticleData& particle : block.state->gathered) {
            CHECK(particle.position.y == static_cast<double>(ExportConstantY));
            CHECK(particle.velocity.x == static_cast<double>(ExportConstantVelocityX));
        }
    }

    // 모음 할당 실패는 VM OutOfMemory다(조용히 건너뛰지 않는다 — PUD288).
    {
        test::NFailAllocator failing(ExportTestAllocator());
        ExportState failingBlock(failing);
        failingBlock.state->handler = handle;
        auto bound = runtime.Value()->Bind(ExportInfo("ExportParticleData"), failingBlock.state);
        REQUIRE(bound.IsOk());
        int32 outputs[ExportRowCount] = {};
        failing.FailFromAttempt(1);
        CHECK(RunExport(bound.Value(), "ExportParticleData", columns, false, outputs) ==
              ErrorCode::OutOfMemory);
        failing.DisableFailure();
    }
}

TEST(PlumeExportPort_Runtime) {
    ExportScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    ExportPort* port = scene.New("Export", handle);
    REQUIRE(port != nullptr);

    // gpuAllocationPerParticleSize는 0 이상 유한이어야 한다(UE ClampMin 0 — 조용히 고치지 않는다).
    const float infinity = platform::BitCast<float>(ExportInfinityBits);
    const float nan = platform::BitCast<float>(ExportQuietNaNBits);
    for (const float bad : {-1.0f, infinity, -infinity, nan}) {
        port->gpuAllocationPerParticleSize = bad;
        auto made = port->MakeRuntime(PlumePortRuntimeSource{});
        CHECK((!made && made.Error() == ErrorCode::InvalidArgument));
    }

    constexpr float LargePerParticle = 1.0e6f;
    for (const float good : {0.0f, LargePerParticle}) {
        port->gpuAllocationPerParticleSize = good;
        CHECK(port->MakeRuntime(PlumePortRuntimeSource{}).IsOk());
    }

    // GPU 칸은 CPU가 읽지 않는다(음수 고정 크기도 된다 — UE에 범위가 없다).
    port->gpuAllocationFixedSize = -1;
    CHECK(port->MakeRuntime(PlumePortRuntimeSource{}).IsOk());

    // 이름이 있으면 registry의 NamePool로 읽는다(없으면 InvalidArgument).
    port->callbackHandlerParameter.name = scene.Intern(ExportHandlerName);
    auto withoutRegistry = port->MakeRuntime(PlumePortRuntimeSource{});
    CHECK((!withoutRegistry && withoutRegistry.Error() == ErrorCode::InvalidArgument));
    PlumePortRuntimeSource source;
    source.registry = &scene.Registry();
    CHECK(port->MakeRuntime(source).IsOk());
}

TEST(PlumeExportPort_Copy) {
    ExportScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    ObjectHandle otherHandle;
    ExportPort* port = scene.New("Export", handle);
    ExportPort* other = scene.New("Other", otherHandle);
    REQUIRE((port != nullptr && other != nullptr));

    // 같음: binding 이름은 Name 비교(ASCII 대소문자 무시), 나머지 칸 셋은 값이 같아야 한다.
    port->callbackHandlerParameter.name = scene.Intern(ExportHandlerName);
    other->callbackHandlerParameter.name = scene.Intern("user.HANDLER");
    CHECK(port->Equals(*other));
    other->gpuAllocationMode = PlumeExportGpuAllocationMode::PerParticle;
    CHECK(!port->Equals(*other));
    other->gpuAllocationMode = PlumeExportGpuAllocationMode::FixedSize;
    other->gpuAllocationFixedSize = ExportDefaultFixedSize + 1;
    CHECK(!port->Equals(*other));
    other->gpuAllocationFixedSize = ExportDefaultFixedSize;
    other->gpuAllocationPerParticleSize = ExportDefaultPerParticle + 1.0f;
    CHECK(!port->Equals(*other));
    other->callbackHandlerParameter.name = scene.Intern("User.Other");
    CHECK(!port->Equals(*other));

    // 복사: 칸 넷.
    constexpr int32 CopiedFixedSize = 12;
    constexpr float CopiedPerParticle = 2.5f;
    port->gpuAllocationMode = PlumeExportGpuAllocationMode::PerParticle;
    port->gpuAllocationFixedSize = CopiedFixedSize;
    port->gpuAllocationPerParticleSize = CopiedPerParticle;
    ObjectRegistry& registry = scene.Registry();
    REQUIRE(PlumeCopyPort(registry, registry.OwnerAccess(), handle, otherHandle).IsOk());
    other = asset_test::Pointer<ExportPort>(registry, otherHandle);
    REQUIRE(other != nullptr);
    CHECK(other->callbackHandlerParameter.name == scene.Intern(ExportHandlerName));
    CHECK(other->gpuAllocationMode == PlumeExportGpuAllocationMode::PerParticle);
    CHECK(other->gpuAllocationFixedSize == CopiedFixedSize);
    CHECK(other->gpuAllocationPerParticleSize == CopiedPerParticle);
    CHECK(port->Equals(*other));
}

TEST(PlumeExportPort_DeferredCalls) {
    // 넣은 차례로 꺼내고, Take가 비운다(배열 이동).
    PlumePortDeferredCalls calls(ExportTestAllocator());
    int32 first = 0;
    int32 second = 0;
    REQUIRE(calls.Push(CountingCall(first)).IsOk());
    REQUIRE(calls.Push(CountingCall(second)).IsOk());
    CHECK(calls.Count() == 2);
    Array<PlumePortDeferredCall> taken = calls.Take();
    CHECK(calls.Count() == 0);
    REQUIRE(taken.Size() == 2);
    const PlumePortCallContext context{};
    taken[0].call(context);
    CHECK((first == 1 && second == 0));
    taken[1].call(context);
    CHECK(second == 1);

    // 꺼낸 뒤 보관함은 다시 쓸 수 있다. Discard는 부르지 않고 버린 수를 돌려준다.
    REQUIRE(calls.Push(CountingCall(first)).IsOk());
    CHECK(calls.Discard() == 1);
    CHECK(calls.Count() == 0);
    CHECK(first == 1);

    // 경고 한 번 표: 처음 참, 다시 거짓, 상한에서 비우고 다시 시작한다.
    ExportScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    REQUIRE(scene.New("Export", handle) != nullptr);
    CHECK(calls.WarnOnce(handle));
    CHECK(!calls.WarnOnce(handle));
    for (usize index = 0; index < ExportManyKeys; ++index) {
        ObjectHandle key;
        key.slot = static_cast<uint32>(index + 1);
        key.generation = ExportFakeGeneration;
        (void)calls.WarnOnce(key);
    }

    CHECK(calls.WarnOnce(handle));

    // 넣기 할당 실패: 목록은 그대로, OutOfMemory.
    test::NFailAllocator failing(ExportTestAllocator());
    PlumePortDeferredCalls failingCalls(failing);
    failing.FailFromAttempt(1);
    int32 dropped = 0;
    auto pushed = failingCalls.Push(CountingCall(dropped));
    CHECK((!pushed && pushed.Error() == ErrorCode::OutOfMemory));
    CHECK(failingCalls.Count() == 0);
    failing.DisableFailure();
}

TEST(PlumeExportPort_Reader) {
    // 저장소 선언으로 만드는 Build: 이름 대소문자 무시·타입 같음, 빈 이름은 없음(9.15.4절).
    PlumeParameterStore users;
    REQUIRE(users.AddParameter(ExportHandlerName, PlumeTypes::Object).IsOk());
    REQUIRE(users.AddParameter("User.Rate", PlumeTypes::Float).IsOk());
    PlumeUserObjectReader reader(ExportTestAllocator());
    const PlumeUserObjectBinding bindings[] = {
        {"user.handler", PlumeTypes::Object},
        {"User.Rate", PlumeTypes::Object},
        {"User.Missing", PlumeTypes::Object},
        {"", PlumeTypes::Object},
    };
    REQUIRE(reader.Build(bindings, users, "Sky.Sparks export port").IsOk());
    REQUIRE(reader.Count() == 4);
    CHECK(reader.NameAt(0) == ExportHandlerName);
    CHECK(reader.NameAt(1).IsEmpty());
    CHECK(reader.NameAt(2).IsEmpty());
    CHECK(reader.NameAt(3).IsEmpty());
    int32 indices[4] = {};
    reader.ResolveUsers(users, Span<int32>(indices, 4));
    CHECK(indices[0] == 0);
    CHECK((indices[1] == -1 && indices[2] == -1 && indices[3] == -1));
}

TEST(PlumeExportPort_ObjectSpace) {
    // 저장소 객체 값의 공간(개정 166 — PUD314): 기본 Asset, SetObject 공간 인자, 결합 복사가 공간을
    // 옮김, 빈 World 값, 리더는 binding 공간과 같은 값만 읽고 어긋남은 wrongSpace로 알린다.
    ExportScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    REQUIRE(scene.New("Export", handle) != nullptr);
    PlumeParameterStore users;
    PlumeParameterStore system;
    REQUIRE(users.AddParameter(ExportHandlerName, PlumeTypes::Object).IsOk());
    REQUIRE(users.AddParameter("User.Rate", PlumeTypes::Float).IsOk());
    REQUIRE(system.AddParameter(ExportHandlerName, PlumeTypes::Object).IsOk());
    constexpr int32 HandlerIndex = 0;
    constexpr int32 RateIndex = 1;
    CHECK(users.ObjectSpaceAt(HandlerIndex) == PlumeObjectSpace::Asset);
    CHECK(users.ObjectSpaceAt(RateIndex) == PlumeObjectSpace::Asset);
    REQUIRE(users.SetObject(ExportHandlerName, handle, PlumeObjectSpace::World).IsOk());
    CHECK(users.ObjectAt(HandlerIndex) == handle);
    CHECK(users.ObjectSpaceAt(HandlerIndex) == PlumeObjectSpace::World);
    auto space = users.GetObjectSpace(ExportHandlerName);
    REQUIRE(space.IsOk());
    CHECK(space.Value() == PlumeObjectSpace::World);
    auto notObject = users.GetObjectSpace("User.Rate");
    CHECK((!notObject && notObject.Error() == ErrorCode::TypeMismatch));
    // 결합은 만들 때와 바뀐 tick에 공간도 옮긴다.
    REQUIRE(users.Bind(system).IsOk());
    CHECK(system.ObjectSpaceAt(HandlerIndex) == PlumeObjectSpace::World);
    REQUIRE(users.SetObject(ExportHandlerName, handle).IsOk());
    users.Tick();
    CHECK(system.ObjectSpaceAt(HandlerIndex) == PlumeObjectSpace::Asset);
    CHECK(system.ObjectAt(HandlerIndex) == handle);

    PlumeUserObjectReader reader(ExportTestAllocator());
    const PlumeUserObjectBinding bindings[] = {
        {ExportHandlerName, PlumeTypes::Object, PlumeObjectSpace::World},
        {ExportHandlerName, PlumeTypes::Object, PlumeObjectSpace::Asset},
    };
    REQUIRE(reader.Build(bindings, users, "Sky.Sparks export port").IsOk());
    int32 indices[2] = {};
    reader.ResolveUsers(users, Span<int32>(indices, 2));
    const Span<const int32> resolved(indices, 2);
    // 에셋 값: World binding은 빈 handle + wrongSpace, Asset binding은 값.
    const PlumeUserObjectValue worldRead = reader.ReadValue(&users, resolved, 0);
    CHECK((worldRead.handle.IsNull() && worldRead.wrongSpace && worldRead.stored == handle));
    CHECK(reader.Read(&users, resolved, 0).IsNull());
    const PlumeUserObjectValue assetRead = reader.ReadValue(&users, resolved, 1);
    CHECK((assetRead.handle == handle && !assetRead.wrongSpace));
    // World 값: 반대.
    REQUIRE(users.SetObject(ExportHandlerName, handle, PlumeObjectSpace::World).IsOk());
    CHECK(reader.ReadValue(&users, resolved, 0).handle == handle);
    CHECK(reader.ReadValue(&users, resolved, 1).wrongSpace);
    // 빈 World 값은 어긋남이 아니다(객체 없음).
    REQUIRE(users.SetObject(ExportHandlerName, ObjectHandle{}, PlumeObjectSpace::World).IsOk());
    const PlumeUserObjectValue empty = reader.ReadValue(&users, resolved, 1);
    CHECK((empty.handle.IsNull() && !empty.wrongSpace));
}

TEST(PlumeExportPort_ObjectSpaceRules) {
    // World는 object 타입만 받고(PUD315), slot 다시 놓기가 공간도 옮기며, 저장은 World slot을
    // 거절하고 읽기는 Asset이다(개정 166).
    ExportScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    REQUIRE(scene.New("Export", handle) != nullptr);
    constexpr StringView MeshName = "User.Mesh";
    constexpr StringView FrontName = "User.Front";
    PlumeParameterStore users;
    REQUIRE(users.AddParameter(FrontName, PlumeTypes::Object).IsOk());
    REQUIRE(users.AddParameter(MeshName, PlumeTypes::StaticMesh).IsOk());
    REQUIRE(users.AddParameter(ExportHandlerName, PlumeTypes::Object).IsOk());
    REQUIRE(users.SetObject(MeshName, handle).IsOk());
    auto meshWorld = users.SetObject(MeshName, ObjectHandle{}, PlumeObjectSpace::World);
    CHECK((!meshWorld && meshWorld.Error() == ErrorCode::TypeMismatch));
    CHECK(users.GetObject(MeshName).Value() == handle);
    CHECK(users.GetObjectSpace(MeshName).Value() == PlumeObjectSpace::Asset);
    // 앞 매개변수를 지워도(slot 당기기) World 공간은 값과 함께 간다.
    REQUIRE(users.SetObject(ExportHandlerName, handle, PlumeObjectSpace::World).IsOk());
    REQUIRE(users.RemoveParameter(FrontName).IsOk());
    CHECK(users.GetObject(ExportHandlerName).Value() == handle);
    CHECK(users.GetObjectSpace(ExportHandlerName).Value() == PlumeObjectSpace::World);
    REQUIRE(users.AddParameter(FrontName, PlumeTypes::Object).IsOk());
    CHECK(users.GetObjectSpace(ExportHandlerName).Value() == PlumeObjectSpace::World);
    CHECK(users.GetObjectSpace(FrontName).Value() == PlumeObjectSpace::Asset);
    // 저장: World slot은 InvalidArgument(출력 비움), 에셋 값으로 바꾸면 저장되고 읽으면 Asset.
    Array<PlumeStoredParameter> stored(ExportTestAllocator());
    Array<ObjectHandle> objects(ExportTestAllocator());
    auto rejected = SavePlumeParameters(users, scene.env.names, stored, objects);
    CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));
    CHECK((stored.IsEmpty() && objects.IsEmpty()));
    REQUIRE(users.SetObject(ExportHandlerName, handle).IsOk());
    REQUIRE(SavePlumeParameters(users, scene.env.names, stored, objects).IsOk());
    PlumeParameterStore loaded;
    REQUIRE(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, loaded).IsOk());
    CHECK(loaded.GetObject(ExportHandlerName).Value() == handle);
    CHECK(loaded.GetObjectSpace(ExportHandlerName).Value() == PlumeObjectSpace::Asset);
}

} // namespace plume_export_port_tests_file
