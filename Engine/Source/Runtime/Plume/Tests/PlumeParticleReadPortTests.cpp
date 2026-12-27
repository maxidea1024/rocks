#include "../Private/PlumeParticleReadInstance.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Platform/Fatal.h>
#include <Plume/ParticleReadPort.generated.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortAttributeReads.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/Test.h>

// PU8f5 ParticleRead 포트 단위 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.16-Pu8f5ParticleRead.ko.md 9.16.11절): 서술(멤버 핀·함수 26개 차례·이름·판·specifier·성분
// 수·설명 key), 결합 거절, 같음·복사, EmitterDependencies·ReadsEmitterAttributes, 읽는 이미터가
// 없는 항목의 기본값(Defaults). 실제 읽기는 호스트 시험(PlumeCompiler)이 본다.
namespace plume_particle_read_port_tests_file {

using namespace rocks;

namespace {

constexpr uint64 PortPackageId = 0x91F5;
constexpr StringView ReadType = "ParticleReadPort";
constexpr StringView ReadMemberPin = "Particle Reader";
constexpr StringView AttributeKey = "Attribute";
constexpr StringView AttributeValue = "Color";
constexpr StringView OtherFunction = "Get Something Else";
constexpr StringView KeyPrefix = "Plume.ParticleReadPort.";
constexpr uint32 FunctionVersion = 1;
constexpr int32 VmTrue = -1;
constexpr int32 VmFalse = 0;
constexpr int32 NoIndex = -1;
// 속성 없는 함수 수다(서술 앞 여섯).
constexpr usize PlainFunctions = 6;
constexpr StringView EmitterName = "Sparks";

// 9.16.2절 표다: 이름, 펼친 입력·출력 성분 수, 출력 성분마다 int인가(bit — 0번이 첫 출력).
struct ExpectedFunction {
    StringView name;
    uint32 inputs;
    uint32 outputs;
    uint32 intOutputs;
};

constexpr uint32 AllInt = 0xFFu;
constexpr uint32 ValidOnly = 0x1u;

constexpr ExpectedFunction Expected[] = {
    {"GetLocalSpace", 0, 1, AllInt},
    {"Get Num Spawned Particles", 0, 1, AllInt},
    {"Get ID At Spawn Index", 1, 3, AllInt},
    {"Get Num Particles", 0, 1, AllInt},
    {"Get Particle Index", 2, 1, AllInt},
    {"Get Particle Index From ID Table", 1, 2, AllInt},
    {"Get Int By ID", 2, 2, AllInt},
    {"Get Bool By ID", 2, 2, AllInt},
    {"Get Float By ID", 2, 2, ValidOnly},
    {"Get Vector 2D By ID", 2, 3, ValidOnly},
    {"Get Vector By ID", 2, 4, ValidOnly},
    {"Get Position By ID", 2, 4, ValidOnly},
    {"Get Vector 4 By ID", 2, 5, ValidOnly},
    {"Get Color By ID", 2, 5, ValidOnly},
    {"Get Quaternion By ID", 2, 5, ValidOnly},
    {"Get ID By ID", 2, 3, AllInt},
    {"Get Int By Index", 1, 2, AllInt},
    {"Get Bool By Index", 1, 2, AllInt},
    {"Get Float By Index", 1, 2, ValidOnly},
    {"Get Vector 2D By Index", 1, 3, ValidOnly},
    {"Get Vector By Index", 1, 4, ValidOnly},
    {"Get Vector 4 By Index", 1, 5, ValidOnly},
    {"Get Position By Index", 1, 4, ValidOnly},
    {"Get Color By Index", 1, 5, ValidOnly},
    {"Get Quaternion By Index", 1, 5, ValidOnly},
    {"Get ID By Index", 1, 3, AllInt},
};

constexpr usize ExpectedCount = sizeof(Expected) / sizeof(Expected[0]);
constexpr uint32 MaxComponents = 5;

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

    ParticleReadPort* New(StringView name, ObjectHandle& handle) noexcept {
        handle = asset_test::Make<Object>(Registry(), TypeIdOf<ParticleReadPort>(), package, name);
        return asset_test::Pointer<ParticleReadPort>(Registry(), handle);
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    RootRef<Package> packageRoot;
    bool ready = false;
};

bool Attributed(usize function) noexcept {
    return function >= PlainFunctions;
}

// 9.16.2절 서술 key다(함수 이름에서 공백을 뺀 것).
bool KeyMatches(StringView key, StringView name) noexcept {
    if (!key.StartsWith(KeyPrefix, StringComparison::CaseSensitive)) {
        return false;
    }

    usize at = KeyPrefix.ByteCount();
    for (usize index = 0; index < name.ByteCount(); ++index) {
        if (name.Data()[index] == ' ') {
            continue;
        }

        if (at >= key.ByteCount() || key.Data()[at] != name.Data()[index]) {
            return false;
        }

        ++at;
    }

    return at == key.ByteCount();
}

// 함수 번호마다 항목 하나(속성 함수는 AttributeValue)를 가진 인스턴스 데이터를 만든다.
void FillEntries(PlumeParticleReadInstance& state, bool localSpace) noexcept {
    for (usize function = 0; function < ExpectedCount; ++function) {
        PlumeParticleReadEntry entry(TestAllocator());
        entry.function = static_cast<uint32>(function);
        entry.localSpace = localSpace;
        if (Attributed(function) && !entry.attribute.TryAssign(AttributeValue)) {
            platform::Fatal("Plume particle read test attribute was not copied");
        }

        if (!state.entries.TryPushBack(Move(entry))) {
            platform::Fatal("Plume particle read test entry was not added");
        }
    }
}

struct BindCase {
    PlumePortBindInfo info;
    PlumeCompiledSpecifierData specifier;

    explicit BindCase(usize function) noexcept : specifier(TestAllocator()) {
        info.function = Expected[function].name;
        info.functionVersion = FunctionVersion;
        info.inputCount = Expected[function].inputs;
        info.outputCount = Expected[function].outputs;
        if (Attributed(function)) {
            if (!specifier.key.TryAssign(AttributeKey) ||
                !specifier.value.TryAssign(AttributeValue)) {
                platform::Fatal("Plume particle read test specifier was not built");
            }

            info.specifiers = Span<const PlumeCompiledSpecifierData>(&specifier, 1);
        }
    }
};

struct ReadResult {
    int32 ints[MaxComponents] = {};
    float floats[MaxComponents] = {};
};

// 결합된 함수를 한 행으로 부른다: 입력은 모두 int 열이고 값은 input이다. 출력 성분 c는
// intOutputs의 bit c가 서면 int 열, 아니면 float 열이다(차례대로 result에 담긴다).
bool RunRead(const PlumeVmBoundExternal& bound, const ExpectedFunction& shape, int32 input,
             ReadResult& result) noexcept {
    uint16 intCount = 0;
    for (uint32 output = 0; output < shape.outputs; ++output) {
        intCount = static_cast<uint16>(intCount + ((shape.intOutputs >> output) & 1u));
    }

    const uint16 floatCount = static_cast<uint16>(shape.outputs - intCount);
    const uint16 inputs = static_cast<uint16>(shape.inputs);
    const uint16 outputs = static_cast<uint16>(shape.outputs);
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{0, inputs, 0}, {floatCount, intCount, 0}});
    const uint16 external =
        builder.AddExternal(0, "Read", static_cast<uint8>(inputs), static_cast<uint8>(outputs), 0);
    const uint16 first = builder.AddRegisters(static_cast<uint16>(inputs + outputs));
    for (uint16 index = 0; index < inputs; ++index) {
        builder.Emit(PlumeVmOp::InputDataInt32,
                     {dataSet, index, static_cast<uint16>(first + index)});
    }

    uint16 words[1 + 2 + MaxComponents] = {external};
    for (uint16 index = 0; index < inputs + outputs; ++index) {
        words[1 + index] = static_cast<uint16>(first + index);
    }

    builder.Emit(PlumeVmOp::ExternalFuncCall, Span<const uint16>(words, 1u + inputs + outputs));
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    uint16 intAt = 0;
    uint16 floatAt = 0;
    for (uint16 output = 0; output < outputs; ++output) {
        const uint16 source = static_cast<uint16>(first + inputs + output);
        if ((shape.intOutputs >> output) & 1u) {
            builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, intAt++, source});
        } else {
            builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, floatAt++, source});
        }
    }

    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(TestAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return false;
    }

    constexpr int32 OneRow = 1;
    const int32* inputColumns[2] = {&input, &input};
    int32* intColumns[MaxComponents] = {};
    float* floatColumns[MaxComponents] = {};
    for (uint16 index = 0; index < intCount; ++index) {
        intColumns[index] = &result.ints[index];
    }

    for (uint16 index = 0; index < floatCount; ++index) {
        floatColumns[index] = &result.floats[index];
    }

    PlumeVmDataSetBinding binding;
    binding.inputInt32 = Span<const int32* const>(inputColumns, inputs);
    binding.inputRowCount = OneRow;
    binding.outputInt32 = Span<int32* const>(intColumns, intCount);
    binding.outputFloat = Span<float* const>(floatColumns, floatCount);
    binding.outputCapacity = OneRow;
    PlumeVmExecuteArgs args;
    args.rowCount = OneRow;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    auto ran = ExecutePlumeVm(program, args);
    return ran && ran.Value().outputCount[0] == OneRow;
}

// 이름이 name인 함수 번호다.
usize ExpectedIndex(StringView name) noexcept {
    for (usize index = 0; index < ExpectedCount; ++index) {
        if (Expected[index].name == name) {
            return index;
        }
    }

    platform::Fatal("Plume particle read test function is not in the table");
}

} // namespace

TEST(PlumeParticleRead_Functions) {
    PortScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    ParticleReadPort* port = scene.New("Reader", handle);
    REQUIRE(port != nullptr);
    CHECK(port->emitterBinding.mode == PlumeEmitterBindingMode::Other);
    CHECK(port->emitterBinding.emitterName.IsEmpty());
    auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(runtime.IsOk());

    // 결합: 26개 모두 그 항목 주소로 결합한다. 이름·판 0·specifier 있음/없음·key·성분 수가
    // 다르거나 data가 없거나 맞는 항목이 없으면 NotFound다.
    PlumeParticleReadInstance state(TestAllocator());
    FillEntries(state, false);
    for (usize function = 0; function < ExpectedCount; ++function) {
        const BindCase good(function);
        auto bound = runtime.Value()->Bind(good.info, &state);
        REQUIRE(bound.IsOk());
        CHECK(bound.Value().userData == &state.entries[function]);
        CHECK(bound.Value().function != nullptr);
        auto withoutData = runtime.Value()->Bind(good.info, nullptr);
        CHECK((!withoutData && withoutData.Error() == ErrorCode::NotFound));

        PlumePortBindInfo oldVersion = good.info;
        oldVersion.functionVersion = 0;
        PlumePortBindInfo extraInput = good.info;
        extraInput.inputCount = good.info.inputCount + 1;
        PlumePortBindInfo extraOutput = good.info;
        extraOutput.outputCount = good.info.outputCount + 1;
        PlumeCompiledSpecifierData stray(TestAllocator());
        REQUIRE(stray.key.TryAssign(AttributeKey).IsOk());
        PlumePortBindInfo specifiers = good.info;
        specifiers.specifiers = Attributed(function)
                                    ? Span<const PlumeCompiledSpecifierData>()
                                    : Span<const PlumeCompiledSpecifierData>(&stray, 1);
        for (const PlumePortBindInfo* wrong :
             {&oldVersion, &extraInput, &extraOutput, &specifiers}) {
            auto rejected = runtime.Value()->Bind(*wrong, &state);
            CHECK((!rejected && rejected.Error() == ErrorCode::NotFound));
        }

        if (Attributed(function)) {
            // key가 Attribute가 아니거나, 값이 같은 항목이 없으면(초기화와 다른 선언) NotFound다.
            BindCase wrongKey(function);
            REQUIRE(wrongKey.specifier.key.TryAssign("Attr").IsOk());
            auto badKey = runtime.Value()->Bind(wrongKey.info, &state);
            CHECK((!badKey && badKey.Error() == ErrorCode::NotFound));
            BindCase otherValue(function);
            REQUIRE(otherValue.specifier.value.TryAssign("color").IsOk());
            auto badValue = runtime.Value()->Bind(otherValue.info, &state);
            CHECK((!badValue && badValue.Error() == ErrorCode::NotFound));
        }
    }

    PlumePortBindInfo unknown = BindCase(0).info;
    unknown.function = OtherFunction;
    auto wrongName = runtime.Value()->Bind(unknown, &state);
    CHECK((!wrongName && wrongName.Error() == ErrorCode::NotFound));
    // 옛 이름은 결합하지 않는다(판 올림이 새 이름으로 바꾼다).
    PlumePortBindInfo legacy = BindCase(ExpectedIndex("Get ID At Spawn Index")).info;
    legacy.function = "Get Spawned ID At Index";
    auto legacyBound = runtime.Value()->Bind(legacy, &state);
    CHECK((!legacyBound && legacyBound.Error() == ErrorCode::NotFound));

    // 같음: mode가 같고 이름은 ASCII 대소문자 무시(UE operator==). 복사는 글자 그대로.
    ObjectHandle otherHandle;
    ParticleReadPort* other = scene.New("Other", otherHandle);
    REQUIRE(other != nullptr);
    REQUIRE(port->emitterBinding.emitterName.TryAssign(EmitterName).IsOk());
    REQUIRE(other->emitterBinding.emitterName.TryAssign("SPARKS").IsOk());
    CHECK(port->Equals(*other));
    other->emitterBinding.mode = PlumeEmitterBindingMode::Self;
    CHECK(!port->Equals(*other));
    ObjectRegistry& registry = scene.Registry();
    REQUIRE(PlumeCopyPort(registry, registry.OwnerAccess(), handle, otherHandle).IsOk());
    other = asset_test::Pointer<ParticleReadPort>(registry, otherHandle);
    REQUIRE(other != nullptr);
    CHECK(other->emitterBinding.mode == PlumeEmitterBindingMode::Other);
    CHECK(other->emitterBinding.emitterName.View() == EmitterName);

    // EmitterDependencies: Other 이름 하나(뒤에 더함), 빈 이름·Self는 없음.
    Array<String> dependencies(TestAllocator());
    String before(TestAllocator());
    REQUIRE(before.TryAssign("Before").IsOk());
    REQUIRE(dependencies.TryPushBack(Move(before)).IsOk());
    REQUIRE(port->EmitterDependencies(dependencies).IsOk());
    REQUIRE(dependencies.Size() == 2);
    CHECK(dependencies[0].View() == "Before");
    CHECK(dependencies[1].View() == EmitterName);
    port->emitterBinding.mode = PlumeEmitterBindingMode::Self;
    REQUIRE(port->EmitterDependencies(dependencies).IsOk());
    CHECK(dependencies.Size() == 2);
    port->emitterBinding.mode = PlumeEmitterBindingMode::Other;
    port->emitterBinding.emitterName.Clear();
    REQUIRE(port->EmitterDependencies(dependencies).IsOk());
    CHECK(dependencies.Size() == 2);

    // ReadsEmitterAttributes: Other는 이름(비지 않으면), Self는 owner.
    PlumePortAttributeReads emptyReads(TestAllocator());
    REQUIRE(port->ReadsEmitterAttributes(emptyReads).IsOk());
    CHECK(!emptyReads.owner);
    CHECK(emptyReads.emitters.IsEmpty());
    REQUIRE(port->emitterBinding.emitterName.TryAssign(EmitterName).IsOk());
    PlumePortAttributeReads otherReads(TestAllocator());
    REQUIRE(port->ReadsEmitterAttributes(otherReads).IsOk());
    CHECK(!otherReads.owner);
    REQUIRE(otherReads.emitters.Size() == 1);
    CHECK(otherReads.emitters[0].View() == EmitterName);
    port->emitterBinding.mode = PlumeEmitterBindingMode::Self;
    PlumePortAttributeReads selfReads(TestAllocator());
    REQUIRE(port->ReadsEmitterAttributes(selfReads).IsOk());
    CHECK(selfReads.owner);
    CHECK(selfReads.emitters.IsEmpty());
}

TEST(PlumeParticleRead_Defaults) {
    // 읽는 이미터가 없는 항목(결합 못 풂·꺼짐 — 9.16.5절 "자료 없음")은 모든 함수가 기본값이다:
    // int 0, bool 거짓, float류 0, color 흰색, quat 항등, id (−1, −1), 색인 −1, 수 0.
    // GetLocalSpace는 항목 값이다.
    PortScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    ParticleReadPort* port = scene.New("Reader", handle);
    REQUIRE(port != nullptr);
    auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(runtime.IsOk());
    PlumeParticleReadInstance state(TestAllocator());
    FillEntries(state, true);
    constexpr int32 RowInput = 0;
    for (usize function = 0; function < ExpectedCount; ++function) {
        const BindCase good(function);
        auto bound = runtime.Value()->Bind(good.info, &state);
        REQUIRE(bound.IsOk());
        ReadResult result;
        for (uint32 index = 0; index < MaxComponents; ++index) {
            result.ints[index] = VmTrue;
            result.floats[index] = -1.0f;
        }

        REQUIRE(RunRead(bound.Value(), Expected[function], RowInput, result));
        const StringView name = Expected[function].name;
        if (name == "GetLocalSpace") {
            CHECK(result.ints[0] == VmTrue);
        } else if (name == "Get Num Spawned Particles" || name == "Get Num Particles") {
            CHECK(result.ints[0] == 0);
        } else if (name == "Get ID At Spawn Index") {
            CHECK(result.ints[0] == VmFalse);
            CHECK(result.ints[1] == 0);
            CHECK(result.ints[2] == 0);
        } else if (name == "Get Particle Index") {
            CHECK(result.ints[0] == NoIndex);
        } else if (name == "Get Particle Index From ID Table") {
            CHECK(result.ints[0] == VmFalse);
            CHECK(result.ints[1] == NoIndex);
        } else {
            CHECK(result.ints[0] == VmFalse); // Valid
            const bool color = name.StartsWith("Get Color", StringComparison::CaseSensitive);
            const bool quat = name.StartsWith("Get Quaternion", StringComparison::CaseSensitive);
            const bool id = name.StartsWith("Get ID", StringComparison::CaseSensitive);
            const uint32 values = Expected[function].outputs - 1;
            for (uint32 component = 0; component < values; ++component) {
                if (Expected[function].intOutputs == AllInt) {
                    CHECK(result.ints[1 + component] == (id ? NoIndex : 0));
                } else {
                    const float expected =
                        color ? 1.0f : (quat && component == values - 1 ? 1.0f : 0.0f);
                    CHECK(result.floats[component] == expected);
                }
            }
        }
    }
}

TEST(PlumeParticleRead_Description) {
    // 서술(9.16.1·9.16.2절): 멤버 핀, 인스턴스 데이터 크기, tick 없음(runtime flag 없음), User 선언
    // 막음, 판 올림 함수, 함수 26개 차례·이름·판 1·flag·역할·specifier·성분·설명 key.
    auto type = PlumeTypeRegistry::Find(ReadType);
    REQUIRE(type.IsOk());
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type.Value());
    REQUIRE(desc != nullptr);
    CHECK(desc->objectType == TypeIdOf<ParticleReadPort>());
    auto byObject = PlumePortRegistry::FindByObjectType(TypeIdOf<ParticleReadPort>());
    REQUIRE(byObject.IsOk());
    CHECK(byObject.Value() == type.Value());
    CHECK(desc->memberPinName == ReadMemberPin);
    CHECK(desc->instanceDataSize == sizeof(PlumeParticleReadInstance));
    CHECK(desc->targets == PlumePortTargets::Cpu);
    CHECK(desc->runtime == PlumePortRuntimeFlags::None);
    CHECK(desc->classFlags == PlumePortClassFlags::NoUserParameter);
    CHECK(desc->upgrade != nullptr);
    REQUIRE(desc->functions.Size() == ExpectedCount);
    for (usize index = 0; index < ExpectedCount; ++index) {
        const PlumePortFunction& function = desc->functions[index];
        CHECK(function.name == Expected[index].name);
        CHECK(function.version == FunctionVersion);
        CHECK(function.targets == PlumePortTargets::Cpu);
        CHECK(function.flags == PlumePortFunctionFlags::Member);
        CHECK(function.roles == 0);
        CHECK(KeyMatches(function.description.key, function.name));
        CHECK(!function.description.source.IsEmpty());
        if (Attributed(index)) {
            REQUIRE(function.specifiers.Size() == 1);
            CHECK(function.specifiers[0].key == AttributeKey);
            CHECK(function.specifiers[0].defaultValue.IsEmpty());
        } else {
            CHECK(function.specifiers.IsEmpty());
        }

        // 펼친 성분 수가 표와 같다(인자 타입 레이아웃의 float·int32 성분 합).
        uint32 inputs = 0;
        for (const PlumePortArgument& argument : function.inputs) {
            auto argumentType = PlumeTypeRegistry::Find(argument.type);
            REQUIRE(argumentType.IsOk());
            CHECK(argumentType.Value().value <= PlumeTypes::BuiltinCount);
            const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(argumentType.Value());
            REQUIRE(layout != nullptr);
            inputs +=
                static_cast<uint32>(layout->floatOffsets.Size() + layout->int32Offsets.Size());
        }

        uint32 outputs = 0;
        for (const PlumePortArgument& argument : function.outputs) {
            auto argumentType = PlumeTypeRegistry::Find(argument.type);
            REQUIRE(argumentType.IsOk());
            CHECK(argumentType.Value().value <= PlumeTypes::BuiltinCount);
            const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(argumentType.Value());
            REQUIRE(layout != nullptr);
            outputs +=
                static_cast<uint32>(layout->floatOffsets.Size() + layout->int32Offsets.Size());
        }

        CHECK(inputs == Expected[index].inputs);
        CHECK(outputs == Expected[index].outputs);
    }

    // 이름 예약: 대소문자를 바꾼 공개 등록은 AlreadyExists다(9.12.5절).
    CHECK(PlumeTypeRegistry::RegisterDataPort("PARTICLEREADPORT").Error() ==
          ErrorCode::AlreadyExists);
}

} // namespace plume_particle_read_port_tests_file
