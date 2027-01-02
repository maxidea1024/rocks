#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortLimits.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixtureClashPort.generated.h>
#include <PlumeTestFixtures/PlumeFixtureLatePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <TestSupport/Test.h>

// PU8a 포트 등록표 시험이다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.3·
// 9.7.7절): 등록·찾기, 검사마다 음성 하나와 Error 로그, 겹침, 게시와 찾기의 gate 엇갈림, roles
// 판정.
namespace plume_port_registry_tests_file {

using namespace rocks;
using plume_compiler_test::PlumeCompilerTestLogs;

namespace {

constexpr StringView RejectTemplate =
    "Plume port {Port} function {Function} argument {Argument}: {Problem}";
constexpr StringView NotPortTemplate = "Plume port class is not a registered PlumeDataPort class";
constexpr StringView AbstractTemplate =
    "Plume port class {Port} is abstract or not a native PlumeDataPort";
constexpr StringView OtherDescriptionTemplate =
    "Plume port class {Port} is already registered with another description";
constexpr StringView NameUsedTemplate =
    "Plume port type name {Port} is already used by another type";

// Plume·fixture 리플렉션 타입을 등록한 타입 등록표다.
struct PortScene {
    PortScene() noexcept {
        registered =
            RegisterPlumeTypes(modules).IsOk() && RegisterPlumeTestFixturesTypes(modules).IsOk();
    }

    ~PortScene() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration modules{types, allocator};
    bool registered = false;
};

// fixture 서술의 고칠 수 있는 사본이다(함수 테이블과 GPU 서술을 복사한다 — 앞 넷 Scale·Emit·
// Tagged·Echo 가운데 GPU 함수는 Scale·Emit·Echo).
struct DescCopy {
    DescCopy() noexcept {
        const PlumePortClassDesc& fixture = PlumeFixturePortDesc();
        for (usize index = 0; index < FunctionCount; ++index) {
            functions[index] = fixture.functions[index];
        }

        gpuFunctions[0] = {"Scale", "PlumeFixturePort_Scale"};
        gpuFunctions[1] = {"Emit", "PlumeFixturePort_Emit"};
        gpuFunctions[2] = {"Echo", "PlumeFixturePort_Echo"};
        gpuFunctions[3] = {"Tagged", "PlumeFixturePort_Tagged"};
        gpu = *fixture.gpu;
        gpu.functions = Span<const PlumePortGpuFunction>(gpuFunctions, GpuFunctionCount);
        desc = fixture;
        desc.functions = Span<const PlumePortFunction>(functions, FunctionCount);
        desc.gpu = &gpu;
    }

    static constexpr usize FunctionCount = 4;
    static constexpr usize GpuFunctionCount = 3;
    PlumePortFunction functions[FunctionCount];
    // 넷째 칸은 함수 수가 어긋나는 시험이 쓴다.
    PlumePortGpuFunction gpuFunctions[GpuFunctionCount + 1];
    PlumePortGpuDesc gpu;
    PlumePortClassDesc desc;
};

// 등록이 InvalidArgument이고 problem을 적은 Error 한 줄을 냈는지 본다.
bool Rejected(PortScene& scene, PlumeCompilerTestLogs& logs, const PlumePortClassDesc& desc,
              StringView properties) noexcept {
    const uint32 before = logs.CountWith(LogLevel::Error, RejectTemplate, properties);
    auto registered = PlumePortRegistry::Register(scene.types, desc);
    return !registered && registered.Error() == ErrorCode::InvalidArgument &&
           logs.CountWith(LogLevel::Error, RejectTemplate, properties) == before + 1;
}

constexpr float TwoFloats[] = {1.0f, 2.0f};
constexpr int32 BoolTwo[] = {2};
// VM 참 표현(모든 비트)은 저장 값이 아니다 — 서술 기본값은 0·1이다(9.7.2절, PU8f1 회귀).
constexpr int32 BoolVmTrue[] = {-1};
constexpr int32 EnumUnknown[] = {99};
constexpr float OneFloat[] = {1.0f};

} // namespace

TEST(Plume_PortRegistryRegister) {
    const PlumeFixturePortTypes ports = PlumeEnsureFixturePorts();
    PortScene scene;
    REQUIRE(scene.registered);

    // 같은 서술 다시 등록은 같은 타입이다(다른 타입 등록표여도 class id가 같다).
    auto again = PlumePortRegistry::Register(scene.types, PlumeFixturePortDesc());
    REQUIRE(again);
    CHECK(again.Value() == ports.port);
    CHECK(PlumeEnsureFixturePorts().port == ports.port);
    CHECK(ports.other != ports.port);

    // 찾기 셋(함수 이름은 대소문자 구별).
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(ports.port);
    REQUIRE(desc != nullptr);
    CHECK(desc->memberPinName == "Fixture");
    CHECK(desc->functions.Data() == PlumeFixturePortDesc().functions.Data());
    CHECK(desc->objectType == TypeIdOf<PlumeFixturePort>());
    auto byObject = PlumePortRegistry::FindByObjectType(TypeIdOf<PlumeFixturePort>());
    REQUIRE(byObject);
    CHECK(byObject.Value() == ports.port);
    const PlumePortFunction* scale = PlumePortRegistry::FindFunction(ports.port, "Scale");
    REQUIRE(scale != nullptr);
    CHECK(scale->version == 1);
    CHECK(PlumePortRegistry::FindFunction(ports.port, "scale") == nullptr);
    CHECK(PlumePortRegistry::FindFunction(ports.port, "Missing") == nullptr);
    CHECK(PlumePortRegistry::FindFunction(PlumeTypes::Float, "Scale") == nullptr);
    CHECK(PlumePortRegistry::Find(PlumeTypes::Float) == nullptr);
    CHECK(PlumePortRegistry::Find(PlumeTypes::DataPort) == nullptr);
    auto missing = PlumePortRegistry::FindByObjectType(TypeIdOf<PlumeScript>());
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);

    // 타입: 이름은 namespace를 뺀 클래스 이름, layout은 DataPort·값 byte 0.
    CHECK(PlumeTypeRegistry::Name(ports.port) == "PlumeFixturePort");
    CHECK(PlumeTypeRegistry::Name(ports.other) == "PlumeFixtureOtherPort");
    auto byName = PlumeTypeRegistry::Find("plumefixtureport");
    REQUIRE(byName);
    CHECK(byName.Value() == ports.port);
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(ports.port);
    REQUIRE(layout != nullptr);
    CHECK(layout->typeClass == PlumeTypeClass::DataPort);
    CHECK(layout->valueBytes == 0);
    CHECK(!layout->IsDataSetType());
}

TEST(Plume_PortRegistryEnumerate) {
    // 게시 차례 훑기(9.23.5절 PU8h3): 차례마다 유효한 포트 타입이고 겹치지 않으며, 시험 포트 둘이
    // 그 안에 있다. 수 이상의 차례는 무효 타입이다.
    const PlumeFixturePortTypes ports = PlumeEnsureFixturePorts();
    const uint32 count = PlumePortRegistry::PublishedCount();
    REQUIRE(count >= 2);
    bool port = false;
    bool other = false;
    for (uint32 index = 0; index < count; ++index) {
        const PlumeTypeId type = PlumePortRegistry::PublishedTypeAt(index);
        REQUIRE(type.IsValid());
        CHECK(PlumePortRegistry::Find(type) != nullptr);
        for (uint32 earlier = 0; earlier < index; ++earlier) {
            CHECK(PlumePortRegistry::PublishedTypeAt(earlier) != type);
        }

        port = port || type == ports.port;
        other = other || type == ports.other;
    }

    CHECK(port && other);
    CHECK(!PlumePortRegistry::PublishedTypeAt(count).IsValid());
    CHECK(!PlumePortRegistry::PublishedTypeAt(PlumeMaxPortClasses).IsValid());
    CHECK(PlumePortRegistry::PublishedCount() >= count);
}

TEST(Plume_PortRegistryRejects) {
    (void)PlumeEnsureFixturePorts();
    REQUIRE(RegisterPlumeEngineTypes());
    PortScene scene;
    REQUIRE(scene.registered);
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);

    // class 검사: Abstract·PlumeDataPort 하위 아님·types에 없음.
    {
        DescCopy copy;
        copy.desc.objectType = TypeIdOf<PlumeDataPort>();
        auto registered = PlumePortRegistry::Register(scene.types, copy.desc);
        CHECK((!registered && registered.Error() == ErrorCode::InvalidArgument));
        CHECK(logs.CountWith(LogLevel::Error, AbstractTemplate, "Port=PlumeDataPort;") == 1);
    }

    for (const TypeId type : {TypeIdOf<PlumeScript>(), TypeId{0x504c554d45505254ull, 77}}) {
        DescCopy copy;
        copy.desc.objectType = type;
        auto registered = PlumePortRegistry::Register(scene.types, copy.desc);
        CHECK((!registered && registered.Error() == ErrorCode::InvalidArgument));
    }

    CHECK(logs.Count(LogLevel::Error, NotPortTemplate) == 2);

    // 서술 검사(포트·함수·인자·문제를 적은 한 줄).
    {
        DescCopy copy;
        copy.desc.memberPinName = "";
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=;Argument=;Problem=the member pin name is "
                       "empty;"));
    }

    for (const StringView reserved : {StringView("source"), StringView("Dest")}) {
        DescCopy copy;
        copy.desc.memberPinName = reserved;
        auto registered = PlumePortRegistry::Register(scene.types, copy.desc);
        CHECK((!registered && registered.Error() == ErrorCode::InvalidArgument));
    }

    CHECK(logs.CountWith(LogLevel::Error, RejectTemplate,
                         "Port=PlumeFixturePort;Function=;Argument=source;Problem=the member pin "
                         "name is reserved for the exec pins;") == 1);

    {
        DescCopy copy;
        copy.desc.targets = PlumePortTargets::None;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=;Argument=;Problem=the port targets are "
                       "empty or unknown;"));
    }

    // 인스턴스 칸(PU8d1 — 09.10.2절): 상한을 넘는 데이터 크기·모르는 실행 bit.
    {
        DescCopy copy;
        copy.desc.instanceDataSize = PlumePortMaxInstanceDataSize + 1;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=;Argument=;Problem=the instance data size "
                       "is too large;"));
        copy.desc.instanceDataSize = PlumePortMaxInstanceDataSize;
        copy.desc.runtime = static_cast<PlumePortRuntimeFlags>(PlumePortKnownRuntimeFlags + 1);
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=;Argument=;Problem=the runtime flags are "
                       "unknown;"));
    }

    {
        DescCopy copy;
        copy.desc.targets = PlumePortTargets::Cpu;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Scale;Argument=;Problem=the function "
                       "targets are empty or outside the port targets;"));
    }

    {
        DescCopy copy;
        copy.functions[0].targets = PlumePortTargets::None;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Scale;Argument=;Problem=the function "
                       "targets are empty or outside the port targets;"));
    }

    for (const StringView name : {StringView(""), StringView("Sca.le")}) {
        DescCopy copy;
        copy.functions[0].name = name;
        auto registered = PlumePortRegistry::Register(scene.types, copy.desc);
        CHECK((!registered && registered.Error() == ErrorCode::InvalidArgument));
    }

    CHECK(logs.Count(LogLevel::Error, RejectTemplate) >= 6);

    {
        DescCopy copy;
        copy.functions[1].name = "scale";
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=scale;Argument=;Problem=the function name "
                       "is used twice;"));
    }

    {
        const PlumePortArgument twice[] = {{"value", "float", {}, {}, {}},
                                           {"Value", "float", {}, {}, {}}};
        DescCopy copy;
        copy.functions[3].inputs = twice;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Echo;Argument=Value;Problem=the argument "
                       "name is used twice;"));
    }

    for (const StringView reserved :
         {StringView("Source"), StringView("dest"), StringView("FIXTURE")}) {
        const PlumePortArgument inputs[] = {{reserved, "float", {}, {}, {}}};
        DescCopy copy;
        copy.functions[3].inputs = inputs;
        auto registered = PlumePortRegistry::Register(scene.types, copy.desc);
        CHECK((!registered && registered.Error() == ErrorCode::InvalidArgument));
    }

    for (const StringView type :
         {StringView("object"), StringView("double"), StringView("dataPort"),
          StringView("PlumeFixtureOtherPort"), StringView("NoSuchType")}) {
        const PlumePortArgument inputs[] = {{"value", type, {}, {}, {}}};
        DescCopy copy;
        copy.functions[3].inputs = inputs;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Echo;Argument=value;Problem=the argument "
                       "type is not a registered data set type;"));
    }

    {
        // matrix 16개 = 성분 256.
        const PlumePortArgument inputs[] = {
            {"m0", "matrix", {}, {}, {}},  {"m1", "matrix", {}, {}, {}},
            {"m2", "matrix", {}, {}, {}},  {"m3", "matrix", {}, {}, {}},
            {"m4", "matrix", {}, {}, {}},  {"m5", "matrix", {}, {}, {}},
            {"m6", "matrix", {}, {}, {}},  {"m7", "matrix", {}, {}, {}},
            {"m8", "matrix", {}, {}, {}},  {"m9", "matrix", {}, {}, {}},
            {"m10", "matrix", {}, {}, {}}, {"m11", "matrix", {}, {}, {}},
            {"m12", "matrix", {}, {}, {}}, {"m13", "matrix", {}, {}, {}},
            {"m14", "matrix", {}, {}, {}}, {"m15", "matrix", {}, {}, {}},
        };
        DescCopy copy;
        copy.functions[3].inputs = inputs;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Echo;Argument=;Problem=the inputs have more "
                       "than 255 components;"));
        // 255 성분은 받는다(마지막 matrix를 vec4 셋 + vec3으로).
        const PlumePortArgument fits[] = {
            {"m0", "matrix", {}, {}, {}},  {"m1", "matrix", {}, {}, {}},
            {"m2", "matrix", {}, {}, {}},  {"m3", "matrix", {}, {}, {}},
            {"m4", "matrix", {}, {}, {}},  {"m5", "matrix", {}, {}, {}},
            {"m6", "matrix", {}, {}, {}},  {"m7", "matrix", {}, {}, {}},
            {"m8", "matrix", {}, {}, {}},  {"m9", "matrix", {}, {}, {}},
            {"m10", "matrix", {}, {}, {}}, {"m11", "matrix", {}, {}, {}},
            {"m12", "matrix", {}, {}, {}}, {"m13", "matrix", {}, {}, {}},
            {"m14", "matrix", {}, {}, {}}, {"v0", "vec4", {}, {}, {}},
            {"v1", "vec4", {}, {}, {}},    {"v2", "vec4", {}, {}, {}},
            {"v3", "vec3", {}, {}, {}},
        };
        copy.functions[3].inputs = fits;
        auto registered = PlumePortRegistry::Register(scene.types, copy.desc);
        // 검사는 지나고 다른 서술이라 겹침이다.
        CHECK((!registered && registered.Error() == ErrorCode::AlreadyExists));
    }

    {
        const PlumePortArgument inputs[] = {{"value", "float", {}, TwoFloats, {}}};
        DescCopy copy;
        copy.functions[3].inputs = inputs;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Echo;Argument=value;Problem=the default "
                       "value does not match the argument type;"));
    }

    for (const Span<const int32> badBool :
         {Span<const int32>(BoolTwo), Span<const int32>(BoolVmTrue)}) {
        const PlumePortArgument inputs[] = {{"flag", "bool", {}, {}, badBool}};
        DescCopy copy;
        copy.functions[3].inputs = inputs;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Echo;Argument=flag;Problem=the default "
                       "value does not match the argument type;"));
    }

    {
        const PlumePortArgument inputs[] = {
            {"target", PlumeSimTargetTypeName, {}, {}, EnumUnknown}};
        DescCopy copy;
        copy.functions[3].inputs = inputs;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Echo;Argument=target;Problem=the default "
                       "value does not match the argument type;"));
    }

    {
        const PlumePortArgument outputs[] = {{"result", "float", {}, OneFloat, {}}};
        DescCopy copy;
        copy.functions[3].outputs = outputs;
        CHECK(
            Rejected(scene, logs, copy.desc,
                     "Port=PlumeFixturePort;Function=Echo;Argument=result;Problem=an output has a "
                     "default value;"));
    }

    {
        const PlumePortSpecifier empty[] = {{"", "Linear"}};
        DescCopy copy;
        copy.functions[2].specifiers = empty;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Tagged;Argument=;Problem=a specifier key is "
                       "empty;"));
        const PlumePortSpecifier twice[] = {{"Mode", "Linear"}, {"mode", "Step"}};
        copy.functions[2].specifiers = twice;
        CHECK(
            Rejected(scene, logs, copy.desc,
                     "Port=PlumeFixturePort;Function=Tagged;Argument=mode;Problem=a specifier key "
                     "is used twice;"));
    }

    for (const PlumeScriptRole role :
         {PlumeScriptRole::ParticleSpawnInterpolated, PlumeScriptRole::ParticleGpuCompute,
          PlumeScriptRole::Module, PlumeScriptRole::Function}) {
        DescCopy copy;
        copy.functions[1].roles = PlumePortRoleBit(role);
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Emit;Argument=;Problem=the function roles "
                       "have a bit that is not a visible stage;"));
    }

    for (const PlumePortFunctionFlags flags :
         {PlumePortFunctionFlags::Member | static_cast<PlumePortFunctionFlags>(1u << 12),
          PlumePortFunctionFlags::RequiresSerial}) {
        DescCopy copy;
        copy.functions[0].flags = flags;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Scale;Argument=;Problem=the function flags "
                       "have unknown bits or no Member bit;"));
    }

    // 가변 타입(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.3절):
    // 가변 flag 없는 함수의 목록, 모르는 타입, 포트 타입은 서술 오류다.
    {
        constexpr StringView floats[] = {"float"};
        DescCopy copy;
        copy.functions[0].variadicTypes = floats;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Scale;Argument=;Problem=a function without "
                       "variadic pins lists variadic types;"));
    }

    const struct {
        StringView type;
        StringView expected;
    } badTypes[] = {
        {"NoSuchType", "Port=PlumeFixturePort;Function=Scale;Argument=NoSuchType;Problem=a "
                       "variadic type is not a value type;"},
        {"PlumeFixtureOtherPort", "Port=PlumeFixturePort;Function=Scale;Argument="
                                  "PlumeFixtureOtherPort;Problem=a variadic type is not a value "
                                  "type;"},
    };
    for (const auto& bad : badTypes) {
        const StringView types[] = {bad.type};
        DescCopy copy;
        copy.functions[0].flags =
            PlumePortFunctionFlags::Member | PlumePortFunctionFlags::VariadicInputs;
        copy.functions[0].variadicTypes = types;
        CHECK(Rejected(scene, logs, copy.desc, bad.expected));
    }

    // 다른 서술로 같은 class: AlreadyExists.
    {
        DescCopy copy;
        auto registered = PlumePortRegistry::Register(scene.types, copy.desc);
        CHECK((!registered && registered.Error() == ErrorCode::AlreadyExists));
        CHECK(logs.CountWith(LogLevel::Error, OtherDescriptionTemplate, "Port=PlumeFixturePort;") >=
              1);
    }

    // 모르는 class flag bit는 서술 오류다(PU8f3 9.14.4절 — 아는 bit는 둘).
    {
        constexpr uint8 UnknownClassFlag = 1u << 3;
        DescCopy copy;
        copy.desc.classFlags = static_cast<PlumePortClassFlags>(UnknownClassFlag);
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=;Argument=;Problem=the class flags are "
                       "unknown;"));
    }

    // class flag만 다른 서술도 다른 서술이다(PU8f3).
    {
        PlumePortClassDesc flagged = PlumeFixturePortDesc();
        flagged.classFlags = PlumePortClassFlags::NoUserParameter;
        auto registered = PlumePortRegistry::Register(scene.types, flagged);
        CHECK((!registered && registered.Error() == ErrorCode::AlreadyExists));
    }

    // 인스턴스 칸만 다른 서술도 다른 서술이다(PU8d1).
    {
        constexpr uint32 OtherDataSize = 16;
        PlumePortClassDesc sized = PlumeFixturePortDesc();
        sized.instanceDataSize = OtherDataSize;
        auto registered = PlumePortRegistry::Register(scene.types, sized);
        CHECK((!registered && registered.Error() == ErrorCode::AlreadyExists));
        PlumePortClassDesc ticked = PlumeFixturePortDesc();
        ticked.runtime = PlumePortRuntimeFlags::PreTick;
        auto tickedRegistered = PlumePortRegistry::Register(scene.types, ticked);
        CHECK((!tickedRegistered && tickedRegistered.Error() == ErrorCode::AlreadyExists));
    }

    // 타입 이름이 이미 다른 타입: AlreadyExists(포트는 등록되지 않는다).
    {
        const PlumeEnumValue values[] = {{"First", 0}};
        auto clash = PlumeTypeRegistry::RegisterEnum("PlumeFixtureClashPort", values);
        REQUIRE(clash);
        const PlumePortClassDesc desc{.objectType = TypeIdOf<PlumeFixtureClashPort>(),
                                      .memberPinName = "Clash",
                                      .functions = {},
                                      .targets = PlumePortTargets::Cpu,
                                      .upgrade = nullptr,
                                      .instanceDataSize = 0,
                                      .runtime = PlumePortRuntimeFlags::None,
                                      .classFlags = PlumePortClassFlags::None,
                                      .issueKinds = {},
                                      .collectIssues = nullptr};
        auto registered = PlumePortRegistry::Register(scene.types, desc);
        CHECK((!registered && registered.Error() == ErrorCode::AlreadyExists));
        CHECK(logs.CountWith(LogLevel::Error, NameUsedTemplate, "Port=PlumeFixtureClashPort;") >=
              1);
        CHECK(!PlumePortRegistry::FindByObjectType(TypeIdOf<PlumeFixtureClashPort>()));
        CHECK(PlumePortRegistry::Find(clash.Value()) == nullptr);
    }
}

namespace {

constexpr StringView GpuClashTemplate =
    "Plume port class {Port} uses a GPU HLSL function name of another port include";

constexpr PlumePortArgument ClashGpuOutputs[] = {{"result", "float", {}, {}, {}}};
const PlumePortFunction ClashGpuFunctions[] = {
    {.name = "Read",
     .inputs = {},
     .outputs = ClashGpuOutputs,
     .specifiers = {},
     .description = {},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}}};

// 다른 include인데 fixture의 HLSL 이름을 쓴다.
constexpr PlumePortGpuFunction ClashGpuHlsl[] = {{"Read", "PlumeFixturePort_Scale"}};
constexpr PlumePortGpuDesc ClashGpu{"/Engine/Private/Plume/Ports/Tests/PlumeClashPort.rsh", 1,
                                    ClashGpuHlsl};

} // namespace

TEST(Plume_PortRegistryGpuDesc) {
    // GPU 서술 등록 규칙(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.1절, 8.28.7절 등록 줄).
    (void)PlumeEnsureFixturePorts();
    PortScene scene;
    REQUIRE(scene.registered);
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);

    // 기본 대상은 Cpu다(PUD489 — GPU는 적어서만 연다).
    CHECK(PlumePortFunction{}.targets == PlumePortTargets::Cpu);
    REQUIRE(PlumeFixturePortDesc().gpu != nullptr);

    {
        DescCopy copy;
        copy.desc.gpu = nullptr;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Scale;Argument=;Problem=a GPU function "
                       "needs the port GPU description;"));
    }

    {
        DescCopy copy;
        copy.functions[2].targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Tagged;Argument=;Problem=a GPU function "
                       "cannot have specifiers yet;"));
    }

    {
        DescCopy copy;
        copy.gpu.functions = Span<const PlumePortGpuFunction>(copy.gpuFunctions, 2);
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Echo;Argument=;Problem=a GPU function must "
                       "appear once in the port GPU description;"));
    }

    {
        DescCopy copy;
        copy.gpuFunctions[1].name = "Scale";
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Scale;Argument=;Problem=a GPU function must "
                       "appear once in the port GPU description;"));
    }

    {
        DescCopy copy;
        copy.gpu.functions =
            Span<const PlumePortGpuFunction>(copy.gpuFunctions, DescCopy::GpuFunctionCount + 1);
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=;Argument=/Engine/Private/Plume/Ports/"
                       "Tests/PlumeFixturePort.rsh;Problem=the port GPU description include, "
                       "word count or function list is not valid;"));
    }

    {
        // GPU 함수가 없는데 class에 Gpu bit.
        DescCopy copy;
        for (PlumePortFunction& function : copy.functions) {
            function.targets = PlumePortTargets::Cpu;
        }

        copy.desc.gpu = nullptr;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=;Argument=;Problem=the port GPU target must "
                       "match its GPU functions;"));
    }

    for (const StringView include : {StringView(""), StringView("Engine/Private/Ports.rsh")}) {
        DescCopy copy;
        copy.gpu.include = include;
        const uint32 before = logs.Count(LogLevel::Error, RejectTemplate);
        auto registered = PlumePortRegistry::Register(scene.types, copy.desc);
        CHECK((!registered && registered.Error() == ErrorCode::InvalidArgument));
        CHECK(logs.Count(LogLevel::Error, RejectTemplate) == before + 1);
    }

    for (const uint16 words : {uint16(0), uint16(PlumePortGpuMaxWords + 1)}) {
        DescCopy copy;
        copy.gpu.words = words;
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=;Argument=/Engine/Private/Plume/Ports/"
                       "Tests/PlumeFixturePort.rsh;Problem=the port GPU description include, "
                       "word count or function list is not valid;"));
    }

    {
        DescCopy copy;
        copy.gpuFunctions[0].hlsl = StringView();
        CHECK(Rejected(scene, logs, copy.desc,
                       "Port=PlumeFixturePort;Function=Scale;Argument=;Problem=a GPU function HLSL "
                       "name is empty;"));
    }

    // 상한 words는 받는다(같은 class에 다른 서술 — 검사를 지나 AlreadyExists).
    {
        DescCopy copy;
        copy.gpu.words = PlumePortGpuMaxWords;
        auto registered = PlumePortRegistry::Register(scene.types, copy.desc);
        CHECK((!registered && registered.Error() == ErrorCode::AlreadyExists));
    }

    // 다른 include 서술과 HLSL 이름이 겹침: InvalidArgument, 등록되지 않는다.
    {
        const PlumePortClassDesc desc{.objectType = TypeIdOf<PlumeFixtureClashPort>(),
                                      .memberPinName = "Clash",
                                      .functions = ClashGpuFunctions,
                                      .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
                                      .upgrade = nullptr,
                                      .instanceDataSize = 0,
                                      .runtime = PlumePortRuntimeFlags::None,
                                      .classFlags = PlumePortClassFlags::None,
                                      .issueKinds = {},
                                      .collectIssues = nullptr,
                                      .gpu = &ClashGpu};
        const uint32 before =
            logs.CountWith(LogLevel::Error, GpuClashTemplate, "Port=PlumeFixtureClashPort;");
        auto registered = PlumePortRegistry::Register(scene.types, desc);
        CHECK((!registered && registered.Error() == ErrorCode::InvalidArgument));
        CHECK(logs.CountWith(LogLevel::Error, GpuClashTemplate, "Port=PlumeFixtureClashPort;") ==
              before + 1);
        CHECK(!PlumePortRegistry::FindByObjectType(TypeIdOf<PlumeFixtureClashPort>()));
    }
}

namespace {

// gate로 엇갈리는 찾기 worker다.
struct LateFindShared {
    platform::ManualResetEvent start;
    platform::ManualResetEvent firstDone;
    platform::ManualResetEvent registered;
    bool firstConsistent = false;
    bool secondFound = false;
};

// 찾기 결과가 없거나 완전한 서술인지 본다(찾으면 found).
bool LateConsistent(bool& found) noexcept {
    auto type = PlumePortRegistry::FindByObjectType(TypeIdOf<PlumeFixtureLatePort>());
    if (!type) {
        found = false;
        return type.Error() == ErrorCode::NotFound;
    }

    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type.Value());
    found = desc != nullptr && desc->memberPinName == "Late" &&
            desc->objectType == TypeIdOf<PlumeFixtureLatePort>() &&
            PlumePortRegistry::FindFunction(type.Value(), "Read") != nullptr &&
            PlumeTypeRegistry::Name(type.Value()) == "PlumeFixtureLatePort";
    return found;
}

void LateFindWorker(void* context) noexcept {
    auto& shared = *static_cast<LateFindShared*>(context);
    (void)shared.start.Wait();
    bool found = false;
    shared.firstConsistent = LateConsistent(found);
    shared.firstDone.Signal();
    (void)shared.registered.Wait();
    shared.secondFound = LateConsistent(found) && found;
}

constexpr PlumePortArgument LateOutputs[] = {{"result", "int", {}, {}, {}}};
const PlumePortFunction LateFunctions[] = {{.name = "Read",
                                            .inputs = {},
                                            .outputs = LateOutputs,
                                            .specifiers = {},
                                            .description = {},
                                            .experimentalMessage = {},
                                            .version = 0,
                                            .targets = PlumePortTargets::Cpu,
                                            .roles = 0,
                                            .flags = PlumePortFunctionFlags::Member,
                                            .variadicTypes = {}}};

} // namespace

TEST(Plume_PortRegistryConcurrentFind) {
    PortScene scene;
    REQUIRE(scene.registered);
    LateFindShared shared;
    platform::Thread worker;
    REQUIRE(worker.Start(&LateFindWorker, &shared) == platform::ThreadStatus::Success);
    shared.start.Signal();
    (void)shared.firstDone.Wait();
    static const PlumePortClassDesc desc{.objectType = TypeIdOf<PlumeFixtureLatePort>(),
                                         .memberPinName = "Late",
                                         .functions = LateFunctions,
                                         .targets = PlumePortTargets::Cpu,
                                         .upgrade = nullptr,
                                         .instanceDataSize = 0,
                                         .runtime = PlumePortRuntimeFlags::None,
                                         .classFlags = PlumePortClassFlags::None,
                                         .issueKinds = {},
                                         .collectIssues = nullptr};
    auto registered = PlumePortRegistry::Register(scene.types, desc);
    shared.registered.Signal();
    CHECK(worker.Join() == platform::ThreadStatus::Success);
    REQUIRE(registered);
    CHECK(shared.firstConsistent);
    CHECK(shared.secondFound);
}

TEST(Plume_PortRoleAllowed) {
    const uint32 spawnOnly = PlumePortRoleBit(PlumeScriptRole::ParticleSpawn);
    // 보간 생성은 생성 bit로 본다(UE 동치 자리).
    CHECK(PlumePortRoleAllowed(spawnOnly, PlumeScriptRole::ParticleSpawn));
    CHECK(PlumePortRoleAllowed(spawnOnly, PlumeScriptRole::ParticleSpawnInterpolated));
    CHECK(!PlumePortRoleAllowed(spawnOnly, PlumeScriptRole::ParticleUpdate));
    // 0 = 보이는 단계 모두.
    for (const PlumeScriptRole role :
         {PlumeScriptRole::ParticleSpawn, PlumeScriptRole::ParticleUpdate,
          PlumeScriptRole::ParticleEvent, PlumeScriptRole::ParticleSimulationStage,
          PlumeScriptRole::EmitterSpawn, PlumeScriptRole::EmitterUpdate,
          PlumeScriptRole::SystemSpawn, PlumeScriptRole::SystemUpdate}) {
        CHECK(PlumePortRoleAllowed(0, role));
        CHECK(PlumePortRoleAllowed(PlumePortRoleBit(role), role));
        CHECK((PlumePortRoleBit(role) & PlumePortAllowedRoleBits) != 0);
    }

    // 단계가 아닌 자리·GPU 합본은 이 판정이 받지 않는다(GPU 합본은 단계마다 — PU9).
    CHECK(!PlumePortRoleAllowed(0, PlumeScriptRole::Module));
    CHECK(!PlumePortRoleAllowed(0, PlumeScriptRole::Function));
    CHECK(!PlumePortRoleAllowed(0, PlumeScriptRole::DynamicInput));
    CHECK(!PlumePortRoleAllowed(0, PlumeScriptRole::ParticleGpuCompute));
}

} // namespace plume_port_registry_tests_file
