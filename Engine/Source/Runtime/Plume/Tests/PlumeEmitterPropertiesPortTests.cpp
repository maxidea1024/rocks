#include "../Private/PlumeEmitterPropertiesInstance.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Plume/EmitterPropertiesPort.generated.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEmitterBindingResolve.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/Test.h>

// PU8f1 이미터 속성 포트 단위 시험이다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md
// 9.12.7절): 결합 거절·같음·복사(Functions), 결합된 SetFixedBounds·GetFixedBounds·GetLocalSpace를
// 행 여럿 문맥으로 직접 부름(Rows), 결합 풀이 함수(Resolve), 서술(Description), GPU word와 VM
// 출력 맞댐(GpuWords — 08.31-Pu9g4EmitterPropertiesGpu.ko.md 8.31.7절).
namespace plume_emitter_properties_port_tests_file {

using namespace rocks;

namespace {

constexpr uint64 PortPackageId = 0x91F2;
constexpr uint32 Axes = 3;
constexpr int32 VmTrue = -1;
// 서술 기본값의 bool 참이다(저장 값 표현 — VM 참은 컴파일러가 만든다, 9.7.2절).
constexpr int32 StoredTrue = 1;
constexpr int32 VmFalse = 0;
constexpr uint32 LocalSpaceOutputs = 1;
constexpr uint32 BoundsOutputs = 7;
constexpr uint32 SetInputs = 8;
constexpr usize FunctionCount = 4;
constexpr usize SetArguments = 4;
constexpr StringView BoundsOutputNames[] = {"Valid", "Local Min", "Local Max"};
constexpr StringView OtherFunction = "GetSomethingElse";
constexpr uint32 OtherFunctionVersion = 1;
constexpr StringView EmitterNames[] = {"Sparks", "Smoke"};

// SetFixedBounds 행 셋: Execute 참·상자 1, Execute 거짓·상자 2, Execute 참·상자 3 → 상자 3이
// 남는다(행 차례 — UE 루프).
constexpr int32 RowExecute[] = {VmTrue, VmFalse, VmTrue};
constexpr int32 RowValid[] = {VmTrue, VmTrue, VmTrue};
constexpr float RowLow[] = {-1.0f, -2.0f, -3.0f};
constexpr float RowHigh[] = {1.0f, 2.0f, 3.0f};
constexpr int32 RowCount = 3;
// GPU word(08.31.2절): 0 IsLocalSpace, 1–7 경계, 8–14 고정 경계.
constexpr uint32 GpuWords = 15;
constexpr uint32 GpuBoundsWord = 1;
constexpr uint32 GpuFixedBoundsWord = 8;
constexpr uint32 QuietNaNBits = 0x7FC00001u;

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

struct PortScene {
    PortScene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk() &&
                RegisterPlumeTestFixturesTypes(env.modules).IsOk() && MakePackage();
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    bool MakePackage() noexcept {
        ObjectRegistry& registry = Registry();
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(PortPackageId),
                               PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        return true;
    }

    EmitterPropertiesPort* New(StringView name, ObjectHandle& handle) noexcept {
        handle =
            asset_test::Make<Object>(Registry(), TypeIdOf<EmitterPropertiesPort>(), package, name);
        return asset_test::Pointer<EmitterPropertiesPort>(Registry(), handle);
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    RootRef<Package> packageRoot;
    bool ready = false;
};

PlumePortBindInfo Info(StringView function, uint32 inputs, uint32 outputs) noexcept {
    PlumePortBindInfo info;
    info.function = function;
    info.functionVersion = 0;
    info.inputCount = inputs;
    info.outputCount = outputs;
    return info;
}

// SetFixedBounds(Execute·Valid int 열, Local Min·Max float 열)를 RowCount행으로 부른다.
bool RunSet(const PlumeVmBoundExternal& bound, Span<const int32> execute, Span<const int32> valid,
            Span<const float> low, Span<const float> high) noexcept {
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{2 * Axes, 2, 0}, {0, 0, 0}});
    const uint16 external = builder.AddExternal(0, "SetFixedBounds", SetInputs, 0, 0);
    const uint16 first = builder.AddRegisters(SetInputs);
    builder.Emit(PlumeVmOp::InputDataInt32, {dataSet, 0, first});
    builder.Emit(PlumeVmOp::InputDataInt32, {dataSet, 1, static_cast<uint16>(first + 1)});
    for (uint16 axis = 0; axis < 2 * Axes; ++axis) {
        builder.Emit(PlumeVmOp::InputDataFloat,
                     {dataSet, axis, static_cast<uint16>(first + 2 + axis)});
    }

    uint16 words[1 + SetInputs] = {external};
    for (uint16 input = 0; input < SetInputs; ++input) {
        words[1 + input] = static_cast<uint16>(first + input);
    }

    builder.Emit(PlumeVmOp::ExternalFuncCall, Span<const uint16>(words, 1 + SetInputs));
    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(TestAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return false;
    }

    const float* floats[2 * Axes] = {low.Data(),  low.Data(),  low.Data(),
                                     high.Data(), high.Data(), high.Data()};
    const int32* ints[] = {execute.Data(), valid.Data()};
    PlumeVmDataSetBinding binding;
    binding.inputFloat = floats;
    binding.inputInt32 = ints;
    binding.inputRowCount = RowCount;
    PlumeVmExecuteArgs args;
    args.rowCount = RowCount;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    return static_cast<bool>(ExecutePlumeVm(program, args));
}

// 출력만 있는 함수(GetLocalSpace 1 int, GetFixedBounds 1 int + 6 float)를 한 행으로 부른다.
bool RunGet(const PlumeVmBoundExternal& bound, StringView function, uint32 outputs, int32& valid,
            float (&values)[2 * Axes]) noexcept {
    const uint16 floatOutputs = static_cast<uint16>(outputs - 1);
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{0, 0, 0}, {floatOutputs, 1, 0}});
    const uint16 external = builder.AddExternal(0, function, 0, static_cast<uint8>(outputs), 0);
    const uint16 first = builder.AddRegisters(static_cast<uint16>(outputs));
    uint16 words[1 + BoundsOutputs] = {external};
    for (uint16 output = 0; output < outputs; ++output) {
        words[1 + output] = static_cast<uint16>(first + output);
    }

    builder.Emit(PlumeVmOp::ExternalFuncCall, Span<const uint16>(words, 1 + outputs));
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 0, first});
    for (uint16 component = 0; component < floatOutputs; ++component) {
        builder.Emit(PlumeVmOp::OutputDataFloat,
                     {dataSet, component, static_cast<uint16>(first + 1 + component)});
    }

    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(TestAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return false;
    }

    constexpr int32 OneRow = 1;
    float* floatColumns[2 * Axes] = {};
    for (uint16 component = 0; component < floatOutputs; ++component) {
        floatColumns[component] = &values[component];
    }

    int32* intColumns[] = {&valid};
    PlumeVmDataSetBinding binding;
    binding.outputFloat = Span<float* const>(floatColumns, floatOutputs);
    binding.outputInt32 = Span<int32* const>(intColumns, 1);
    binding.outputCapacity = OneRow;
    PlumeVmExecuteArgs args;
    args.rowCount = OneRow;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    auto ran = ExecutePlumeVm(program, args);
    return ran && ran.Value().outputCount[0] == OneRow;
}

// state를 결합한 VM 읽기 셋의 출력 bit가 같은 state의 GPU word와 같은가(08.31.2절).
void CheckGpuWordsMatchVm(const PlumePortRuntime& runtime,
                          PlumeEmitterPropertiesInstance& state) noexcept {
    uint32 words[GpuWords] = {};
    Array<uint32> data(TestAllocator());
    REQUIRE(runtime.WriteGpuWords(&state, Span<uint32>(words), data).IsOk());
    CHECK(data.IsEmpty());
    auto local = runtime.Bind(Info("GetLocalSpace", 0, LocalSpaceOutputs), &state);
    REQUIRE(local.IsOk());
    int32 valid = 1;
    float unused[2 * Axes] = {};
    REQUIRE(RunGet(local.Value(), "GetLocalSpace", LocalSpaceOutputs, valid, unused));
    CHECK(static_cast<uint32>(valid) == words[0]);
    const struct {
        StringView name;
        uint32 first;
    } boxes[] = {{"GetBounds", GpuBoundsWord}, {"GetFixedBounds", GpuFixedBoundsWord}};
    for (const auto& box : boxes) {
        auto bound = runtime.Bind(Info(box.name, 0, BoundsOutputs), &state);
        REQUIRE(bound.IsOk());
        float values[2 * Axes] = {};
        valid = 1;
        REQUIRE(RunGet(bound.Value(), box.name, BoundsOutputs, valid, values));
        CHECK(static_cast<uint32>(valid) == words[box.first]);
        for (uint32 component = 0; component < 2 * Axes; ++component) {
            CHECK(platform::BitCast<uint32>(values[component]) == words[box.first + 1 + component]);
        }
    }
}

} // namespace

TEST(PlumeEmitterPropertiesPort_GpuWords) {
    // GPU word(08.31.2절)가 같은 인스턴스 데이터를 결합한 VM 읽기 셋 출력 bit와 같다. 유효 경계는
    // 이미터가 있는 호스트 시험(PlumeEmitterPropertiesPort_HostGpuWords)이 본다.
    PortScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    EmitterPropertiesPort* port = scene.New("GpuProperties", handle);
    REQUIRE(port != nullptr);
    auto made = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(made.IsOk());
    const PlumePortRuntime& runtime = *made.Value();

    // 못 푼 결합: 로컬 공간 거짓, 두 상자 (거짓, 0, 0).
    PlumeEmitterPropertiesInstance unresolved{};
    unresolved.slot = -1;
    CheckGpuWordsMatchVm(runtime, unresolved);
    uint32 words[GpuWords] = {};
    Array<uint32> data(TestAllocator());
    REQUIRE(runtime.WriteGpuWords(&unresolved, Span<uint32>(words), data).IsOk());
    for (const uint32 word : words) {
        CHECK(word == 0u);
    }

    // 로컬 공간 참, 고정 경계 칸 무효 → 참 −1, 고정 상자 (거짓, 0, 0).
    PlumeBounds slot;
    PlumeEmitterPropertiesInstance state{};
    state.fixedBounds = &slot;
    state.slot = 0;
    state.localSpace = true;
    CheckGpuWordsMatchVm(runtime, state);
    REQUIRE(runtime.WriteGpuWords(&state, Span<uint32>(words), data).IsOk());
    CHECK(words[0] == static_cast<uint32>(VmTrue));

    // 유효 고정 경계: −0·비정규 수·NaN 성분도 bit가 같다(double → float 변환이 한곳).
    constexpr double Denormal = 1.0e-40;
    slot.valid = true;
    slot.min = Vec3d(-0.0, -1.25, Denormal);
    slot.max = Vec3d(static_cast<double>(platform::BitCast<float>(QuietNaNBits)), 3.5, 1.0e30);
    CheckGpuWordsMatchVm(runtime, state);
    REQUIRE(runtime.WriteGpuWords(&state, Span<uint32>(words), data).IsOk());
    CHECK(words[GpuFixedBoundsWord] == static_cast<uint32>(VmTrue));
    CHECK(words[GpuFixedBoundsWord + 1] == 0x80000000u);
    CHECK(words[GpuFixedBoundsWord + 5] == platform::BitCast<uint32>(3.5f));
    // 이미터가 없으면 경계는 무효다(고정 칸과 따로).
    CHECK(words[GpuBoundsWord] == 0u);

    // null 인스턴스·길이 다름은 InvalidArgument와 Error다. 포트 데이터는 쓰지 않는다.
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    uint32 longer[GpuWords + 1] = {};
    auto noInstance = runtime.WriteGpuWords(nullptr, Span<uint32>(words), data);
    CHECK((!noInstance && noInstance.Error() == ErrorCode::InvalidArgument));
    auto wrongSize = runtime.WriteGpuWords(&state, Span<uint32>(longer), data);
    CHECK((!wrongSize && wrongSize.Error() == ErrorCode::InvalidArgument));
    CHECK(data.IsEmpty());
    CHECK(logs.Count(LogLevel::Error,
                     "Plume emitter properties port has no instance data for GPU words") == 1);
    CHECK(logs.CountWith(LogLevel::Error,
                         "Plume emitter properties port got {Count} GPU words instead of {Words}",
                         "Count=16;Words=15;") == 1);
}

TEST(PlumeEmitterPropertiesPort_Functions) {
    PortScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    EmitterPropertiesPort* port = scene.New("Properties", handle);
    REQUIRE(port != nullptr);
    CHECK(port->emitterBinding.mode == PlumeEmitterBindingMode::Other);
    CHECK(port->emitterBinding.emitterName.IsEmpty());
    auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(runtime.IsOk());

    // 결합: 넷의 성분 수가 맞으면 성공, 이름·판·specifier·성분 수가 다르거나 data가 없으면
    // NotFound.
    PlumeEmitterPropertiesInstance state{};
    const PlumePortBindInfo good[] = {
        Info("GetLocalSpace", 0, LocalSpaceOutputs), Info("GetBounds", 0, BoundsOutputs),
        Info("GetFixedBounds", 0, BoundsOutputs), Info("SetFixedBounds", SetInputs, 0)};
    for (const PlumePortBindInfo& info : good) {
        CHECK(runtime.Value()->Bind(info, &state).IsOk());
        auto withoutData = runtime.Value()->Bind(info, nullptr);
        CHECK((!withoutData && withoutData.Error() == ErrorCode::NotFound));
        PlumePortBindInfo wrongVersion = info;
        wrongVersion.functionVersion = OtherFunctionVersion;
        PlumeCompiledSpecifierData specifier(TestAllocator());
        PlumePortBindInfo withSpecifier = info;
        withSpecifier.specifiers = Span<const PlumeCompiledSpecifierData>(&specifier, 1);
        PlumePortBindInfo extraInput = info;
        extraInput.inputCount = info.inputCount + 1;
        PlumePortBindInfo extraOutput = info;
        extraOutput.outputCount = info.outputCount + 1;
        for (const PlumePortBindInfo* wrong :
             {&wrongVersion, &withSpecifier, &extraInput, &extraOutput}) {
            auto bound = runtime.Value()->Bind(*wrong, &state);
            CHECK((!bound && bound.Error() == ErrorCode::NotFound));
        }
    }

    auto wrongName = runtime.Value()->Bind(Info(OtherFunction, 0, LocalSpaceOutputs), &state);
    CHECK((!wrongName && wrongName.Error() == ErrorCode::NotFound));

    // 같음: mode가 같고 이름은 ASCII 대소문자 무시(UE operator==). 복사는 글자 그대로.
    ObjectHandle otherHandle;
    EmitterPropertiesPort* other = scene.New("Other", otherHandle);
    REQUIRE(other != nullptr);
    REQUIRE(port->emitterBinding.emitterName.TryAssign("Sparks").IsOk());
    REQUIRE(other->emitterBinding.emitterName.TryAssign("SPARKS").IsOk());
    CHECK(port->Equals(*other));
    other->emitterBinding.mode = PlumeEmitterBindingMode::Self;
    CHECK(!port->Equals(*other));
    ObjectRegistry& registry = scene.Registry();
    REQUIRE(PlumeCopyPort(registry, registry.OwnerAccess(), handle, otherHandle).IsOk());
    other = asset_test::Pointer<EmitterPropertiesPort>(registry, otherHandle);
    REQUIRE(other != nullptr);
    CHECK(other->emitterBinding.mode == PlumeEmitterBindingMode::Other);
    CHECK(other->emitterBinding.emitterName.View() == "Sparks");
}

TEST(PlumeEmitterPropertiesPort_Rows) {
    PortScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    EmitterPropertiesPort* port = scene.New("Properties", handle);
    REQUIRE(port != nullptr);
    auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(runtime.IsOk());
    PlumeBounds slot;
    PlumeEmitterPropertiesInstance state{};
    state.fixedBounds = &slot;
    state.slot = 0;
    state.localSpace = true;
    auto set = runtime.Value()->Bind(Info("SetFixedBounds", SetInputs, 0), &state);
    auto fixed = runtime.Value()->Bind(Info("GetFixedBounds", 0, BoundsOutputs), &state);
    auto local = runtime.Value()->Bind(Info("GetLocalSpace", 0, LocalSpaceOutputs), &state);
    REQUIRE((set.IsOk() && fixed.IsOk() && local.IsOk()));

    // 처음: 실행 칸 무효 → (거짓, 0, 0). 로컬 공간은 초기화 때 값.
    int32 valid = VmTrue;
    float values[2 * Axes] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    REQUIRE(RunGet(fixed.Value(), "GetFixedBounds", BoundsOutputs, valid, values));
    CHECK(valid == VmFalse);
    for (const float value : values) {
        CHECK(value == 0.0f);
    }

    float unused[2 * Axes] = {};
    REQUIRE(RunGet(local.Value(), "GetLocalSpace", LocalSpaceOutputs, valid, unused));
    CHECK(valid == VmTrue);

    // 행 셋: Execute 거짓 행은 건너뛰고 마지막 Execute 행이 남는다.
    REQUIRE(RunSet(set.Value(), RowExecute, RowValid, RowLow, RowHigh));
    CHECK(slot.valid);
    CHECK(slot.min == Vec3d::Splat(RowLow[2]));
    CHECK(slot.max == Vec3d::Splat(RowHigh[2]));
    REQUIRE(RunGet(fixed.Value(), "GetFixedBounds", BoundsOutputs, valid, values));
    CHECK(valid == VmTrue);
    CHECK(values[0] == RowLow[2]);
    CHECK(values[Axes] == RowHigh[2]);

    // Valid 거짓 행은 PlumeBounds()(무효 — min·max 0)로 지운다. 마지막 행이 Valid 거짓이면 무효다.
    constexpr int32 ClearValid[] = {VmTrue, VmTrue, VmFalse};
    constexpr int32 AllExecute[] = {VmTrue, VmTrue, VmTrue};
    REQUIRE(RunSet(set.Value(), AllExecute, ClearValid, RowLow, RowHigh));
    CHECK(!slot.valid);
    CHECK(slot.min == Vec3d::Zero());
    CHECK(slot.max == Vec3d::Zero());

    // 실행 칸이 없으면(못 푼 결합) 쓰지 않는다: 호출은 성공하고(null 역참조 없음) 다른 결합의 칸은
    // 미리 넣은 상자 그대로다.
    const PlumeBounds sentinel =
        PlumeBounds::FromMinMax(Vec3d::Splat(RowLow[0]), Vec3d::Splat(RowHigh[0]));
    slot = sentinel;
    PlumeEmitterPropertiesInstance unresolved{};
    unresolved.slot = -1;
    auto loose = runtime.Value()->Bind(Info("SetFixedBounds", SetInputs, 0), &unresolved);
    REQUIRE(loose.IsOk());
    REQUIRE(RunSet(loose.Value(), AllExecute, RowValid, RowLow, RowHigh));
    CHECK(unresolved.fixedBounds == nullptr);
    CHECK(slot.valid);
    CHECK(slot.min == sentinel.min);
    CHECK(slot.max == sentinel.max);
    // 못 푼 결합의 GetLocalSpace는 기본값(거짓)이다.
    auto looseLocal =
        runtime.Value()->Bind(Info("GetLocalSpace", 0, LocalSpaceOutputs), &unresolved);
    REQUIRE(looseLocal.IsOk());
    REQUIRE(RunGet(looseLocal.Value(), "GetLocalSpace", LocalSpaceOutputs, valid, unused));
    CHECK(valid == VmFalse);
}

TEST(PlumeEmitterPropertiesPort_Resolve) {
    PlumeCompiledSystemData compiled;
    for (const StringView name : EmitterNames) {
        PlumeCompiledEmitterData emitter;
        REQUIRE(emitter.name.TryAssign(name).IsOk());
        REQUIRE(compiled.emitters.TryPushBack(Move(emitter)).IsOk());
    }

    PlumeCompiledPortSourceData user(TestAllocator());
    user.kind = PlumePortSourceKind::User;
    REQUIRE(compiled.portSources.TryPushBack(Move(user)).IsOk());
    using Mode = PlumeEmitterBindingMode;
    // Other: 대소문자 무시로 첫 slot, 빈 이름·없는 이름은 −1.
    CHECK(PlumeResolveEmitterBinding(Mode::Other, "smoke", compiled, 0) == 1);
    CHECK(PlumeResolveEmitterBinding(Mode::Other, "SPARKS", compiled, 0) == 0);
    CHECK(PlumeResolveEmitterBinding(Mode::Other, "", compiled, 0) == -1);
    CHECK(PlumeResolveEmitterBinding(Mode::Other, "Fire", compiled, 0) == -1);
    // Self: User 근원(origin 원소 없음)은 풀지 못한다.
    CHECK(PlumeResolveEmitterBinding(Mode::Self, "Sparks", compiled, 0) == -1);
}

TEST(PlumeEmitterPropertiesPort_Description) {
    // 서술: 멤버 핀 Emitter, 인스턴스 데이터 크기, 함수 넷의 인자 타입·flag·역할(9.12.3절).
    auto type = PlumeTypeRegistry::Find("EmitterPropertiesPort");
    REQUIRE(type.IsOk());
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type.Value());
    REQUIRE(desc != nullptr);
    CHECK(desc->objectType == TypeIdOf<EmitterPropertiesPort>());
    auto byObject = PlumePortRegistry::FindByObjectType(TypeIdOf<EmitterPropertiesPort>());
    REQUIRE(byObject.IsOk());
    CHECK(byObject.Value() == type.Value());
    CHECK(desc->memberPinName == "Emitter");
    CHECK(desc->instanceDataSize == sizeof(PlumeEmitterPropertiesInstance));
    CHECK(desc->targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
    CHECK(desc->runtime == PlumePortRuntimeFlags::RefreshInPlace); // 9.13.5절
    // GPU 서술(08.31.1절): include 하나, word 15, 읽기 셋.
    REQUIRE(desc->gpu != nullptr);
    CHECK(desc->gpu->include == "/Engine/Private/Plume/Ports/PlumeEmitterPropertiesPort.rsh");
    CHECK(desc->gpu->words == GpuWords);
    REQUIRE(desc->gpu->functions.Size() == 3);
    CHECK(desc->gpu->functions[0].name == "GetLocalSpace");
    CHECK(desc->gpu->functions[0].hlsl == "PlumeEmitterPropertiesPort_GetLocalSpace");
    CHECK(desc->gpu->functions[1].hlsl == "PlumeEmitterPropertiesPort_GetBounds");
    CHECK(desc->gpu->functions[2].hlsl == "PlumeEmitterPropertiesPort_GetFixedBounds");
    REQUIRE(desc->functions.Size() == FunctionCount);
    const PlumePortFunction* set = PlumePortRegistry::FindFunction(type.Value(), "SetFixedBounds");
    REQUIRE(set != nullptr);
    CHECK(set->flags == (PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresExecPin |
                         PlumePortFunctionFlags::RequiresSerial));
    const uint32 roles = PlumePortRoleBit(PlumeScriptRole::EmitterSpawn) |
                         PlumePortRoleBit(PlumeScriptRole::EmitterUpdate) |
                         PlumePortRoleBit(PlumeScriptRole::SystemSpawn) |
                         PlumePortRoleBit(PlumeScriptRole::SystemUpdate);
    CHECK(set->roles == roles);
    REQUIRE(set->inputs.Size() == SetArguments);
    CHECK(set->inputs[0].name == "Execute");
    CHECK(set->inputs[1].name == "Valid");
    CHECK(set->inputs[3].name == "Local Max");
    for (const PlumePortArgument& argument : set->inputs) {
        auto argumentType = PlumeTypeRegistry::Find(argument.type);
        REQUIRE(argumentType.IsOk());
        CHECK(argumentType.Value().value <= PlumeTypes::BuiltinCount);
    }

    REQUIRE(set->inputs[0].defaultInts.Size() == 1);
    CHECK(set->inputs[0].defaultInts[0] == StoredTrue);
    REQUIRE(set->inputs[1].defaultInts.Size() == 1);
    CHECK(set->inputs[1].defaultInts[0] == StoredTrue);
    CHECK(set->version == 0);
    CHECK(set->targets == PlumePortTargets::Cpu);
    CHECK(set->inputs[2].name == "Local Min");
    for (const StringView name :
         {StringView("GetLocalSpace"), StringView("GetBounds"), StringView("GetFixedBounds")}) {
        const PlumePortFunction* read = PlumePortRegistry::FindFunction(type.Value(), name);
        REQUIRE(read != nullptr);
        CHECK(read->version == 0);
        CHECK(read->targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
        CHECK(read->flags == PlumePortFunctionFlags::Member);
        CHECK(read->roles == 0);
        CHECK(read->inputs.IsEmpty());
        if (name == "GetLocalSpace") {
            REQUIRE(read->outputs.Size() == LocalSpaceOutputs);
            CHECK(read->outputs[0].name == "IsLocalSpace");
        } else {
            REQUIRE(read->outputs.Size() ==
                    sizeof(BoundsOutputNames) / sizeof(BoundsOutputNames[0]));
            for (usize index = 0; index < read->outputs.Size(); ++index) {
                CHECK(read->outputs[index].name == BoundsOutputNames[index]);
            }
        }

        for (const PlumePortArgument& argument : read->outputs) {
            auto argumentType = PlumeTypeRegistry::Find(argument.type);
            REQUIRE(argumentType.IsOk());
            CHECK(argumentType.Value().value <= PlumeTypes::BuiltinCount);
        }
    }

    // 이름 예약: 대소문자를 바꾼 공개 등록은 AlreadyExists다(9.12.5절 — 엔진 포트 일곱).
    CHECK(PlumeTypeRegistry::RegisterDataPort("EMITTERPROPERTIESPORT").Error() ==
          ErrorCode::AlreadyExists);
}

} // namespace plume_emitter_properties_port_tests_file
