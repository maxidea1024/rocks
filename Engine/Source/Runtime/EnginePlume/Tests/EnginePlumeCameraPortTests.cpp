#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <EnginePlume/CameraPort.generated.h>
#include <EnginePlume/CameraPort.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <EnginePlume/PlumeEditorView.h>
#include <EnginePlume/PlumeSplitScreenType.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Camera/CameraComponent.h>

#include "EnginePlumeCameraHarness.h"
#include "EnginePlumeEffectFixture.h"

#include <string.h>

// PU8g1 CameraPort 시험이다(Docs/Design/Plume/09-DataPorts/09.18-Pu8g1CameraPort.ko.md 9.18.10절):
// 등록(서술·enum·판 올리기), 포트 객체(같음·복사·실행 객체), 결합 거절, VM 함수 golden(UE 회전 행렬
// 축·FOV·분할 화면), 가까운 입자 고르기(안정 정렬·n 규칙·같은 ID·NaN), 할당 실패, World 없음·카메라
// 없음·편집기 시점. local player 카메라는 EnginePlumeCameraPlayerTests.cpp가 본다.
namespace engine_plume_camera_port_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;
using namespace rocks::engine_plume_camera_test;

constexpr usize CameraFunctionCount = 5;
constexpr uint32 OldFunctionVersion = 5;
constexpr uint32 NextFunctionVersion = 7;
constexpr StringView UnknownFunction = "GetCameraPositionGPU";
constexpr int32 SecondPlayer = 1;
constexpr int32 FourPlayerGridValue = 8;
constexpr float TestFov = 73.5f;
constexpr float TestNear = 12.5f;
constexpr Vec2 TestViewport = Vec2(1280.0f, 720.0f);
constexpr Vec3 TestLocation = Vec3(150.0f, -40.0f, 75.0f);
// 가까운 입자 시험의 값이다. 다른 acquireTag의 입자 번호·tag, 첫 행만 보는지 확인할 뒤 행의 큰 n,
// 카메라 기준 거리 시험의 두 위치(원점에서는 먼 쪽 B가 카메라에서는 가깝다 — 축마다 다른 차이로
// 축이 바뀌면 거리가 달라진다)와 B의 거리 제곱(5² + 2² + 3² = 38).
constexpr usize QueriedParticles = 6;
constexpr usize PairCount = 2;
constexpr int32 RetaggedIndex = 1;
constexpr int32 RetaggedTag = 7;
constexpr int32 IgnoredLaterRowCount = 100;
constexpr Vec3 NearOriginPosition = Vec3(10.0f, -40.0f, 75.0f);
constexpr Vec3 NearCameraPosition = Vec3(145.0f, -38.0f, 78.0f);
constexpr double NearCameraDistanceSquared = 38.0;

constexpr const char* NoCameraWarning =
    "Plume port CameraPort of system {System} found no camera; camera values are zero";
constexpr const char* NoWorldWarning =
    "Plume port CameraPort of system {System} has no World; its functions return defaults";
constexpr const char* DroppedWarning =
    "Plume port CameraPort of system {System} dropped particle distances: out of memory";

// 함수 표다: 이름, 입력·출력 성분 수, flag.
struct ExpectedFunction {
    StringView name;
    uint32 inputs;
    uint32 outputs;
    PlumePortFunctionFlags flags;
};

constexpr ExpectedFunction ExpectedFunctions[CameraFunctionCount] = {
    {"GetFieldOfView", 0, 1, PlumePortFunctionFlags::Member},
    {"GetCameraPropertiesCPU/GPU", 0, 15, PlumePortFunctionFlags::Member},
    {"QueryClosestParticlesCPU", 3, 1, PlumePortFunctionFlags::Member},
    {"CalculateParticleDistancesCPU", 5, 0,
     PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresExecPin |
         PlumePortFunctionFlags::RequiresSerial},
    {"GetSplitscreenInfo", 0, 1, PlumePortFunctionFlags::Member},
};

constexpr StringView PropertyOutputNames[] = {"Camera Position World", "Forward Vector World",
                                              "Up Vector World",       "Right Vector World",
                                              "Viewport Size",         "Near Clip Plane"};

// UE ESplitScreenType 항목 차례(SplitTypeCount 뺌 — ViewportSplitScreen.h 21)와 Rocks 이름이다.
constexpr StringView SplitScreenNames[] = {"None",
                                           "TwoPlayerHorizontal",
                                           "TwoPlayerVertical",
                                           "ThreePlayerFavorTop",
                                           "ThreePlayerFavorBottom",
                                           "ThreePlayerVertical",
                                           "ThreePlayerHorizontal",
                                           "ThreePlayerGrid",
                                           "FourPlayerGrid",
                                           "FourPlayerVertical",
                                           "FourPlayerHorizontal"};

// UE FRotationMatrix 축 golden이다(pitch·yaw·roll 도 → Forward·Up·Right xyz의 float 비트). float
// DEG_TO_RAD를 넓힌 double 식을 Python으로 펼쳐 float로 반올림했다(9.18.2절 식).
struct AxesGolden {
    double pitch;
    double yaw;
    double roll;
    uint32 forward[3];
    uint32 up[3];
    uint32 right[3];
};

constexpr AxesGolden AxesGoldens[] = {
    {30.0,
     45.0,
     10.0,
     {0x3F1CC471u, 0x3F1CC471u, 0x3F000000u},
     {0xBEF122F8u, 0xBE66CDC4u, 0x3F5A5598u},
     {0xBF228D6Au, 0x3F41FC70u, 0xBE19FE31u}},
    {0.0,
     0.0,
     0.0,
     {0x3F800000u, 0x00000000u, 0x00000000u},
     {0x80000000u, 0x00000000u, 0x3F800000u},
     {0x00000000u, 0x3F800000u, 0x80000000u}},
    {0.0,
     90.0,
     0.0,
     {0x32510B46u, 0x3F800000u, 0x00000000u},
     {0x80000000u, 0x00000000u, 0x3F800000u},
     {0xBF800000u, 0x32510B46u, 0x80000000u}},
    {90.0,
     0.0,
     0.0,
     {0x32510B46u, 0x00000000u, 0x3F800000u},
     {0xBF800000u, 0x00000000u, 0x32510B46u},
     {0x00000000u, 0x3F800000u, 0x80000000u}},
    {0.0,
     0.0,
     90.0,
     {0x3F800000u, 0x00000000u, 0x00000000u},
     {0x80000000u, 0x3F800000u, 0x32510B46u},
     {0x00000000u, 0x32510B46u, 0xBF800000u}},
};

uint32 BitsOf(float value) noexcept {
    uint32 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

bool AxisIs(const float (&values)[CameraPropertyCount], uint32 first,
            const uint32 (&expected)[3]) noexcept {
    return BitsOf(values[first]) == expected[0] && BitsOf(values[first + 1]) == expected[1] &&
           BitsOf(values[first + 2]) == expected[2];
}

// failing이 참이면 할당을 거절하는 allocator다(놓기는 늘 안쪽으로).
class SwitchAllocator final : public Allocator {
public:
    explicit SwitchAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (failing) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    void TrimMemory() noexcept override {
        inner_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        inner_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        inner_.MarkThreadActive();
    }

    bool failing = false;

private:
    Allocator& inner_;
};

// World 효과 인스턴스 하나다(카메라 찾기가 FromInstance로 subsystem에 닿는다).
PlumeSystemInstance* AddWorldEffect(EffectFixture& fixture) noexcept {
    auto added = fixture.plume->AddEffect(fixture.data, PlumeLateUpdatePhase, {}, {});
    Need(static_cast<bool>(added), "camera effect was not added");
    return fixture.plume->FindInstance(added.Value());
}

PlumeParticleId Particle(int32 index, int32 tag = 0) noexcept {
    PlumeParticleId particle;
    particle.index = index;
    particle.acquireTag = tag;
    return particle;
}

// 모든 행에 n을 두고 질의한다(첫 행 규칙은 따로 본다).
void QueryAll(CameraHarness& harness, Span<const PlumeParticleId> particles, int32 count,
              Span<int32> results) noexcept {
    int32 counts[CameraHarnessMaxRows] = {};
    for (usize row = 0; row < particles.Size(); ++row) {
        counts[row] = count;
    }

    harness.Query(particles, Span<const int32>(counts, particles.Size()), results);
}

// 결과가 앞 closest개만 참인가(나머지 거짓).
bool ClosestAre(Span<const int32> results, std::initializer_list<bool> expected) noexcept {
    if (results.Size() != expected.size()) {
        return false;
    }

    usize row = 0;
    for (const bool closest : expected) {
        if (results[row] != (closest ? CameraVmTrue : CameraVmFalse)) {
            return false;
        }

        ++row;
    }

    return true;
}

ObjectHandle NewPort(EffectFixture& fixture, RootRef<CameraPort>& root) noexcept {
    auto made = fixture.world->Objects().NewObject<CameraPort>(fixture.world->Access(),
                                                               TypeIdOf<CameraPort>());
    Need(static_cast<bool>(made), "camera port object failed");
    root = Move(made.Value());
    return root.Handle();
}

CameraPort* PortOf(EffectFixture& fixture, ObjectHandle handle) noexcept {
    auto writable =
        fixture.world->Objects().ResolveForWrite<CameraPort>(fixture.world->Access(), handle);
    if (!writable) {
        return nullptr;
    }

    auto pointer = writable.Value().Get();
    return pointer ? pointer.Value() : nullptr;
}

// 등록: 두 번 불러도 같은 타입이고, 서술(멤버 핀·실행 bit·함수 다섯의 판 6·대상 CPU·flag·성분
// 수·설명 key)과 enum 항목(UE 값 0–10), 판 올리기(판 6 미만의 다섯 이름만 참)가 맞다.
TEST(EnginePlumeCameraPort_Registration) {
    REQUIRE(RegisterEnginePlumePorts());
    auto type = PlumeTypeRegistry::Find("CameraPort");
    REQUIRE(type);
    REQUIRE(RegisterEnginePlumePorts());
    auto again = PlumeTypeRegistry::Find("CameraPort");
    REQUIRE(again);
    CHECK(again.Value() == type.Value());
    auto byObject = PlumePortRegistry::FindByObjectType(TypeIdOf<CameraPort>());
    REQUIRE(byObject);
    CHECK(byObject.Value() == type.Value());
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type.Value());
    REQUIRE(desc != nullptr);
    CHECK(desc->objectType == TypeIdOf<CameraPort>());
    CHECK(desc->memberPinName == "Camera interface");
    CHECK(desc->instanceDataSize == sizeof(CameraPortInstanceData));
    CHECK(desc->targets == PlumePortTargets::Cpu);
    CHECK(desc->runtime == (PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::TickGroups |
                            PlumePortRuntimeFlags::RefreshInPlace));
    CHECK(desc->classFlags == PlumePortClassFlags::None);
    REQUIRE(desc->upgrade != nullptr);

    auto split = PlumeTypeRegistry::Find("PlumeSplitScreenType");
    REQUIRE(split);
    const Span<const PlumeEnumValue> values = PlumeTypeRegistry::EnumValues(split.Value());
    REQUIRE(values.Size() == sizeof(SplitScreenNames) / sizeof(SplitScreenNames[0]));
    for (usize index = 0; index < values.Size(); ++index) {
        CHECK(values[index].name == SplitScreenNames[index]);
        CHECK(values[index].value == static_cast<int32>(index));
    }

    REQUIRE(desc->functions.Size() == CameraFunctionCount);
    for (usize index = 0; index < CameraFunctionCount; ++index) {
        const PlumePortFunction& function = desc->functions[index];
        const ExpectedFunction& expected = ExpectedFunctions[index];
        CHECK(function.name == expected.name);
        CHECK(function.version == camera_port::FunctionVersion);
        CHECK(function.targets == PlumePortTargets::Cpu);
        CHECK(function.flags == expected.flags);
        CHECK(function.roles == 0);
        CHECK(function.specifiers.IsEmpty());
        CHECK(function.description.key.StartsWith("Plume.CameraPort."));
        CHECK(!function.description.source.IsEmpty());
        uint32 components[2] = {0, 0};
        const Span<const PlumePortArgument> sides[2] = {function.inputs, function.outputs};
        for (uint32 side = 0; side < 2; ++side) {
            for (const PlumePortArgument& argument : sides[side]) {
                auto argumentType = PlumeTypeRegistry::Find(argument.type);
                REQUIRE(argumentType);
                CHECK((argumentType.Value().value <= PlumeTypes::BuiltinCount ||
                       argumentType.Value() == split.Value()));
                const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(argumentType.Value());
                REQUIRE(layout != nullptr);
                components[side] +=
                    static_cast<uint32>(layout->floatOffsets.Size() + layout->int32Offsets.Size());
            }
        }

        CHECK(components[0] == expected.inputs);
        CHECK(components[1] == expected.outputs);

        // 판 올리기: 판 6 미만은 참(이름은 그대로), 판 6 이상은 거짓.
        Array<PlumePortSpecifierValue> specifiers(CameraVmAllocator());
        NamePool names(CameraVmAllocator());
        REQUIRE(names.Initialize());
        PlumePortCallUpgrade edit(CameraVmAllocator(), specifiers, names);
        auto old = desc->upgrade(function.name, OldFunctionVersion, edit);
        REQUIRE(old);
        CHECK(old.Value());
        CHECK(edit.renames.IsEmpty());
        CHECK(edit.renamedTo.IsEmpty());
        CHECK(specifiers.IsEmpty());
        auto latest = desc->upgrade(function.name, camera_port::FunctionVersion, edit);
        REQUIRE(latest);
        CHECK(!latest.Value());
    }

    const PlumePortFunction* properties =
        PlumePortRegistry::FindFunction(type.Value(), camera_port::GetCameraProperties);
    REQUIRE(properties != nullptr);
    REQUIRE(properties->outputs.Size() ==
            sizeof(PropertyOutputNames) / sizeof(PropertyOutputNames[0]));
    for (usize index = 0; index < properties->outputs.Size(); ++index) {
        CHECK(properties->outputs[index].name == PropertyOutputNames[index]);
    }

    const PlumePortFunction* splitInfo =
        PlumePortRegistry::FindFunction(type.Value(), camera_port::GetSplitscreenInfo);
    REQUIRE(splitInfo != nullptr);
    REQUIRE(splitInfo->outputs.Size() == 1);
    CHECK(splitInfo->outputs[0].type == "PlumeSplitScreenType");

    Array<PlumePortSpecifierValue> specifiers(CameraVmAllocator());
    NamePool names(CameraVmAllocator());
    REQUIRE(names.Initialize());
    PlumePortCallUpgrade edit(CameraVmAllocator(), specifiers, names);
    auto unknown = desc->upgrade(UnknownFunction, OldFunctionVersion, edit);
    REQUIRE(unknown);
    CHECK(!unknown.Value());
}

// 포트 객체: 기본값(0, 참), 같음·복사는 두 칸, 실행 객체의 tick 그룹은 requireCurrentFrameData를
// 따른다(참이면 LateUpdate부터, 거짓이면 제한 없음).
TEST(EnginePlumeCameraPort_Object) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    RootRef<CameraPort> firstRoot;
    RootRef<CameraPort> secondRoot;
    const ObjectHandle first = NewPort(fixture, firstRoot);
    const ObjectHandle second = NewPort(fixture, secondRoot);
    CameraPort* port = PortOf(fixture, first);
    CameraPort* other = PortOf(fixture, second);
    REQUIRE((port != nullptr && other != nullptr));
    CHECK(port->playerControllerIndex == 0);
    CHECK(port->requireCurrentFrameData);
    CHECK(port->Equals(*other));
    port->playerControllerIndex = SecondPlayer;
    CHECK(!port->Equals(*other));
    ObjectRegistry& registry = fixture.world->Objects();
    REQUIRE(PlumeCopyPort(registry, fixture.world->Access(), first, second));
    other = PortOf(fixture, second);
    REQUIRE(other != nullptr);
    CHECK(other->playerControllerIndex == SecondPlayer);
    CHECK(port->Equals(*other));
    port->requireCurrentFrameData = false;
    CHECK(!port->Equals(*other));
    REQUIRE(PlumeCopyPort(registry, fixture.world->Access(), first, second));
    other = PortOf(fixture, second);
    REQUIRE(other != nullptr);
    CHECK(!other->requireCurrentFrameData);
    CHECK(port->Equals(*other));

    auto relaxed = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(relaxed);
    CHECK(relaxed.Value()->TickGroups(nullptr).first == 0);
    CHECK(relaxed.Value()->TickGroups(nullptr).last == NumericLimits<uint32>::Max());
    port->requireCurrentFrameData = true;
    auto current = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(current);
    CHECK(current.Value()->TickGroups(nullptr).first == PlumeLateUpdatePhase);
    CHECK(current.Value()->TickGroups(nullptr).last == NumericLimits<uint32>::Max());
    CHECK(PlumePhaseTickPhase(PlumeLateUpdatePhase) == TickPhase::LateUpdate);
}

// 결합: 다섯 모양은 성공, 데이터 없음·판·specifier·성분 수·이름이 다르면 NotFound.
TEST(EnginePlumeCameraPort_Bind) {
    SystemAllocator allocator;
    const CameraPortRuntime runtime(allocator, 0, true);
    CameraHarness harness(runtime, nullptr);
    REQUIRE(harness.initialized);
    for (const ExpectedFunction& expected : ExpectedFunctions) {
        PlumePortBindInfo info;
        info.function = expected.name;
        info.functionVersion = camera_port::FunctionVersion;
        info.inputCount = expected.inputs;
        info.outputCount = expected.outputs;
        CHECK(runtime.Bind(info, harness.storage));
        auto withoutData = runtime.Bind(info, nullptr);
        CHECK((!withoutData && withoutData.Error() == ErrorCode::NotFound));
        PlumeCompiledSpecifierData specifier(allocator);
        PlumePortBindInfo withSpecifier = info;
        withSpecifier.specifiers = Span<const PlumeCompiledSpecifierData>(&specifier, 1);
        PlumePortBindInfo oldVersion = info;
        oldVersion.functionVersion = OldFunctionVersion;
        PlumePortBindInfo newVersion = info;
        newVersion.functionVersion = NextFunctionVersion;
        PlumePortBindInfo extraInput = info;
        extraInput.inputCount = info.inputCount + 1;
        PlumePortBindInfo extraOutput = info;
        extraOutput.outputCount = info.outputCount + 1;
        for (const PlumePortBindInfo* wrong :
             {&withSpecifier, &oldVersion, &newVersion, &extraInput, &extraOutput}) {
            auto bound = runtime.Bind(*wrong, harness.storage);
            CHECK((!bound && bound.Error() == ErrorCode::NotFound));
        }
    }

    PlumePortBindInfo unknown;
    unknown.function = UnknownFunction;
    unknown.functionVersion = camera_port::FunctionVersion;
    auto bound = runtime.Bind(unknown, harness.storage);
    CHECK((!bound && bound.Error() == ErrorCode::NotFound));
}

// 함수 golden: 회전의 Forward·Up·Right가 UE FRotationMatrix 축과 float 비트로 같고, 위치·viewport·
// near·FOV·분할 화면 값은 인스턴스 데이터 그대로다.
TEST(EnginePlumeCameraPort_FunctionGoldens) {
    SystemAllocator allocator;
    const CameraPortRuntime runtime(allocator, 0, true);
    CameraHarness harness(runtime, nullptr);
    REQUIRE(harness.initialized);
    CameraPortInstanceData& state = harness.State();
    state.cameraLocation = TestLocation;
    state.viewportSize = TestViewport;
    state.nearClipPlane = TestNear;
    for (const AxesGolden& golden : AxesGoldens) {
        state.cameraRotation = Rotator<double>(golden.pitch, golden.yaw, golden.roll);
        float values[CameraPropertyCount];
        harness.Properties(values);
        CHECK(AxisIs(values, PropertyForward, golden.forward));
        CHECK(AxisIs(values, PropertyUp, golden.up));
        CHECK(AxisIs(values, PropertyRight, golden.right));
        CHECK(values[PropertyPosition] == TestLocation.x);
        CHECK(values[PropertyPosition + 1] == TestLocation.y);
        CHECK(values[PropertyPosition + 2] == TestLocation.z);
        CHECK(values[PropertyViewport] == TestViewport.x);
        CHECK(values[PropertyViewport + 1] == TestViewport.y);
        CHECK(values[PropertyNear] == TestNear);
    }

    state.cameraFov = TestFov;
    CHECK(harness.FieldOfView() == TestFov);
    CHECK(harness.SplitScreen() == static_cast<int32>(PlumeSplitScreenType::None));
    state.splitScreen = PlumeSplitScreenType::FourPlayerGrid;
    CHECK(harness.SplitScreen() == FourPlayerGridValue);
}

// 가까운 입자: 넣은 거리는 다음 tick에 가까운 차례로 안정 정렬된다(같은 거리는 넣은 차례). 질의
// n은 첫 행 값이고 0·음수는 모두 거짓, 정렬 수를 넘으면 모두 참이다. 같은 입자를 두 번 재면 가까운
// 쪽 순위이고, NaN 거리는 모든 수 뒤다. 다음 tick 전에는 앞 프레임 결과다.
TEST(EnginePlumeCameraPort_ClosestParticles) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const CameraPortRuntime runtime(allocator, 0, true);
    CameraHarness harness(runtime, AddWorldEffect(fixture));
    REQUIRE(harness.initialized);
    const PlumeParticleId particles[QueriedParticles] = {
        Particle(0), Particle(1), Particle(2),
        Particle(3), Particle(4), Particle(RetaggedIndex, RetaggedTag)};
    constexpr usize Measured = 5;
    const Span<const PlumeParticleId> measured(particles, Measured);
    const Span<const PlumeParticleId> all(particles);
    // x 거리 30·10·20·10·50(입자 3은 1과 같은 거리, 뒤에 넣음).
    const float x[Measured] = {30.0f, 10.0f, 20.0f, 10.0f, 50.0f};
    const float zero[Measured] = {};
    int32 results[QueriedParticles] = {};
    const Span<int32> out(results);

    // 처음 tick 전에는 순위 표가 비어 모두 거짓이다.
    harness.Distances(measured, x, zero, zero);
    QueryAll(harness, all, Measured, out);
    CHECK(ClosestAre(out, {false, false, false, false, false, false}));
    CHECK(!harness.Tick());
    QueryAll(harness, all, 1, out);
    CHECK(ClosestAre(out, {false, true, false, false, false, false}));
    QueryAll(harness, all, 2, out);
    CHECK(ClosestAre(out, {false, true, false, true, false, false}));
    QueryAll(harness, all, 3, out);
    CHECK(ClosestAre(out, {false, true, true, true, false, false}));
    QueryAll(harness, all, 0, out);
    CHECK(ClosestAre(out, {false, false, false, false, false, false}));
    QueryAll(harness, all, -1, out);
    CHECK(ClosestAre(out, {false, false, false, false, false, false}));
    QueryAll(harness, all, NumericLimits<int32>::Max(), out);
    // acquireTag가 다른 같은 번호(1, 7)는 다른 입자다.
    CHECK(ClosestAre(out, {true, true, true, true, true, false}));
    // n은 첫 행 값이다(뒤 행의 큰 값은 보지 않는다).
    const int32 firstRow[QueriedParticles] = {1,
                                              IgnoredLaterRowCount,
                                              IgnoredLaterRowCount,
                                              IgnoredLaterRowCount,
                                              IgnoredLaterRowCount,
                                              IgnoredLaterRowCount};
    harness.Query(all, firstRow, out);
    CHECK(ClosestAre(out, {false, true, false, false, false, false}));

    // 이번 tick에 넣지 않으면 다음 tick은 빈 결과다.
    CHECK(!harness.Tick());
    QueryAll(harness, all, Measured, out);
    CHECK(ClosestAre(out, {false, false, false, false, false, false}));

    // 같은 거리를 반대 차례로 넣으면 먼저 넣은 쪽(입자 3)이 앞이다.
    const PlumeParticleId reversed[] = {Particle(3), Particle(1)};
    const float tied[] = {10.0f, 10.0f};
    harness.Distances(reversed, tied, Span<const float>(zero, PairCount),
                      Span<const float>(zero, PairCount));
    CHECK(!harness.Tick());
    QueryAll(harness, reversed, 1, Span<int32>(results, PairCount));
    CHECK(ClosestAre(Span<const int32>(results, PairCount), {true, false}));

    // 같은 입자를 두 번(50, 5): 가까운 순위 0이다. 입자 1은 순위 1(10)이다.
    const PlumeParticleId twice[] = {Particle(0), Particle(1), Particle(0)};
    const float twiceX[] = {50.0f, 10.0f, 5.0f};
    harness.Distances(twice, twiceX, Span<const float>(zero, 3), Span<const float>(zero, 3));
    CHECK(!harness.Tick());
    const PlumeParticleId pair[] = {Particle(0), Particle(1)};
    QueryAll(harness, pair, 1, Span<int32>(results, PairCount));
    CHECK(ClosestAre(Span<const int32>(results, PairCount), {true, false}));
    QueryAll(harness, pair, 2, Span<int32>(results, PairCount));
    CHECK(ClosestAre(Span<const int32>(results, PairCount), {true, true}));

    // NaN 위치는 모든 수 뒤다(입자 0이 NaN, 입자 1은 10).
    const float nanX[] = {platform::PlatformMath::QuietNaN<float>(), 10.0f};
    harness.Distances(pair, nanX, Span<const float>(zero, PairCount),
                      Span<const float>(zero, PairCount));
    CHECK(!harness.Tick());
    QueryAll(harness, pair, 1, Span<int32>(results, PairCount));
    CHECK(ClosestAre(Span<const int32>(results, PairCount), {false, true}));
    QueryAll(harness, pair, 2, Span<int32>(results, PairCount));
    CHECK(ClosestAre(Span<const int32>(results, PairCount), {true, true}));

    // 거리는 카메라 위치 기준이다(위치 − 카메라 위치의 축마다 차이). 원점에서 가까운 A보다
    // 카메라에서 가까운 B가 앞이고, B의 거리 제곱은 손으로 센 값이다.
    harness.State().cameraLocation = TestLocation;
    const float cameraX[] = {NearOriginPosition.x, NearCameraPosition.x};
    const float cameraY[] = {NearOriginPosition.y, NearCameraPosition.y};
    const float cameraZ[] = {NearOriginPosition.z, NearCameraPosition.z};
    harness.Distances(pair, cameraX, cameraY, cameraZ);
    REQUIRE(harness.State().pendingDistances.Size() == PairCount);
    CHECK(harness.State().pendingDistances[1].distanceSquared == NearCameraDistanceSquared);
    CHECK(!harness.Tick());
    QueryAll(harness, pair, 1, Span<int32>(results, PairCount));
    CHECK(ClosestAre(Span<const int32>(results, PairCount), {false, true}));
    CHECK(logs.Count(DroppedWarning) == 0);
}

// 할당 실패: 거리 넣기가 실패하면 행을 버리고, 순위 표 잡기가 실패하면 그 프레임 질의가 모두
// 거짓이다. 경고는 초기화마다 한 번이다.
TEST(EnginePlumeCameraPort_AllocationFailure) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SwitchAllocator allocator(CameraVmAllocator());
    const CameraPortRuntime runtime(allocator, 0, true);
    PlumeSystemInstance* instance = AddWorldEffect(fixture);
    const PlumeParticleId particles[PairCount] = {Particle(0), Particle(1)};
    const float x[PairCount] = {20.0f, 10.0f};
    const float zero[PairCount] = {};
    int32 results[PairCount] = {};
    {
        CameraHarness harness(runtime, instance);
        REQUIRE(harness.initialized);
        allocator.failing = true;
        harness.Distances(particles, x, zero, zero);
        harness.Distances(particles, x, zero, zero);
        CHECK(harness.State().pendingDistances.IsEmpty());
        CHECK(logs.Count(DroppedWarning) == 1);
        allocator.failing = false;
        CHECK(!harness.Tick());
        QueryAll(harness, particles, static_cast<int32>(PairCount), results);
        CHECK(ClosestAre(results, {false, false}));
    }

    CameraHarness harness(runtime, instance);
    REQUIRE(harness.initialized);
    harness.Distances(particles, x, zero, zero);
    CHECK(harness.State().pendingDistances.Size() == PairCount);
    allocator.failing = true;
    CHECK(!harness.Tick());
    CHECK(harness.State().sortedDistances.IsEmpty());
    QueryAll(harness, particles, static_cast<int32>(PairCount), results);
    CHECK(ClosestAre(results, {false, false}));
    CHECK(logs.Count(DroppedWarning) == 2);
    harness.Distances(particles, x, zero, zero);
    CHECK(!harness.Tick());
    CHECK(logs.Count(DroppedWarning) == 2);
    allocator.failing = false;
}

// World 밖(PlumeSimulationHost) 인스턴스는 "has no World" 경고 한 줄 뒤 값이 0이다.
TEST(EnginePlumeCameraPort_NoWorld) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    auto batch = PlumeSystemBatch::Create(fixture.data->settings);
    REQUIRE(batch);
    RandomStream stream(SystemSeed, PlumeHostRandomStream);
    auto added = batch.Value()->AddInstance(PlumeInstanceSimSettings{}, stream);
    REQUIRE(added);
    SystemAllocator allocator;
    const CameraPortRuntime runtime(allocator, 0, true);
    {
        CameraHarness harness(runtime, added.Value());
        REQUIRE(harness.initialized);
        harness.State().cameraLocation = TestLocation;
        harness.State().cameraFov = TestFov;
        CHECK(!harness.Tick());
        CHECK(!harness.Tick());
        CHECK(harness.State().cameraLocation == Vec3::Zero());
        CHECK(harness.FieldOfView() == 0.0f);
        CHECK(logs.Count(NoWorldWarning) == 1);
        CHECK(logs.Count(NoCameraWarning) == 0);
    }

    CHECK(batch.Value()->RemoveInstance(added.Value()));
}

// 카메라가 없는 World(Gameplay subsystem 없음): 경고 한 줄 뒤 위치·회전·FOV만 0이고 viewport·
// near·분할 화면은 앞 값이 남는다. 편집기 시점이 있으면 그 값을 쓴다(유한하지 않은 시점은 거절).
TEST(EnginePlumeCameraPort_NoCameraAndEditorView) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const CameraPortRuntime runtime(allocator, 0, true);
    CameraHarness harness(runtime, AddWorldEffect(fixture));
    REQUIRE(harness.initialized);
    CameraPortInstanceData& state = harness.State();
#if ROCKS_WITH_EDITOR_DATA
    constexpr Vec3d EditorLocation = Vec3d(1000.0, -250.0, 400.0);
    constexpr double EditorFov = 75.0;
    PlumeEditorView view;
    view.location = EditorLocation;
    view.rotation = Rotator<double>(-10.0, 30.0, 5.0);
    view.fov = EditorFov;
    view.viewportSize = TestViewport;
    REQUIRE(fixture.plume->SetEditorView(view));
    REQUIRE(fixture.plume->EditorView() != nullptr);
    CHECK(!harness.Tick());
    CHECK(state.cameraLocation == Vec3(1000.0f, -250.0f, 400.0f));
    CHECK(state.cameraRotation == view.rotation);
    CHECK(harness.FieldOfView() == static_cast<float>(EditorFov));
    CHECK(state.viewportSize == TestViewport);
    CHECK(state.nearClipPlane ==
          static_cast<float>(CameraViewInfo::GlobalPerspectiveNearClipPlane));
    CHECK(logs.Count(NoCameraWarning) == 0);

    PlumeEditorView broken = view;
    broken.fov = platform::PlatformMath::QuietNaN<double>();
    auto rejected = fixture.plume->SetEditorView(broken);
    CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));
    REQUIRE(fixture.plume->EditorView() != nullptr);
    CHECK(fixture.plume->EditorView()->fov == EditorFov);
    fixture.plume->ClearEditorView();
    CHECK(fixture.plume->EditorView() == nullptr);
#else
    state.viewportSize = TestViewport;
    state.nearClipPlane = static_cast<float>(CameraViewInfo::GlobalPerspectiveNearClipPlane);
#endif
    state.splitScreen = PlumeSplitScreenType::TwoPlayerVertical;
    CHECK(!harness.Tick());
    CHECK(!harness.Tick());
    CHECK(state.cameraLocation == Vec3::Zero());
    CHECK(state.cameraRotation == Rotator<double>());
    CHECK(harness.FieldOfView() == 0.0f);
    CHECK(state.viewportSize == TestViewport);
    CHECK(state.nearClipPlane ==
          static_cast<float>(CameraViewInfo::GlobalPerspectiveNearClipPlane));
    CHECK(state.splitScreen == PlumeSplitScreenType::TwoPlayerVertical);
    CHECK(logs.Count(NoCameraWarning) == 1);
    CHECK(logs.Count(NoWorldWarning) == 0);
}

} // namespace engine_plume_camera_port_tests_file
