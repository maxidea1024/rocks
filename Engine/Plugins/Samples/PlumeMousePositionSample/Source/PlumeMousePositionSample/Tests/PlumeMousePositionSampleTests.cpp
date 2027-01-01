#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameScreenState.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeMakePortRuntime.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeMousePositionSample/MousePositionPort.generated.h>
#include <PlumeMousePositionSample/MousePositionPortRegistration.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeVm/PlumeVmDataSetBinding.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/Test.h>

#include "../../../../../../Source/Runtime/EnginePlume/Tests/EnginePlumeTestSupport.h"
#include "../Private/MousePositionInstance.h"
#include "../Private/MousePositionPortDesc.h"
#include "../Private/MousePositionPortNames.h"
#include "../Private/MousePositionPortRuntime.h"

#include <string.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// PU8h2 외부 포트 예제
// 시험이다(Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md 9.23.4·9.23.7절):
// 서술, 플러그인 모듈 시작을 거친 등록, GetMousePosition을 부르는 파티클 스크립트 컴파일, 게임
// World 효과 인스턴스 위 실행 객체(InitInstance·TickInstance·Bind·VM 호출 — 엔진 포트와 같은
// 함수)와 UE 식 golden. 플러그인이 꺼진 런타임의 패키지 읽기는 에셋 시스템의 미등록 export 타입
// 길이라(새 길 없음 — PUD442) AssetPackage_EditorReadOnlyLoadsEndToEnd가 본다.
namespace plume_mouse_position_sample_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;
namespace pct = rocks::plume_compiler_test;
namespace names = rocks::mouse_position_port;

constexpr StringView SampleModule = "PlumeMousePositionSample";
constexpr double MouseStep = 1.0 / 60.0;
constexpr float MouseDelta = 1.0f / 60.0f;
// 두 행이다: 0은 픽셀(Normalized 거짓), 1은 정규화.
constexpr int32 MouseRows = 2;
constexpr int32 MouseVmTrue = -1;
constexpr int32 MouseVmFalse = 0;
constexpr IntVec2 ScreenSize = IntVec2(800, 600);
constexpr Vec2 InsideCursor = Vec2(200.0f, 150.0f);
constexpr Vec2 OutsideCursor = Vec2(-40.0f, 700.0f);

// 모듈을 시작해 예제 포트를 게시한다(이미 시작했으면 그대로).
bool StartSample() noexcept {
    const ModuleLoadReport report = test::ProcessModules().Load(SampleModule);
    return report.code == ModuleLoadCode::Success && test::ProcessModules().IsStarted(SampleModule);
}

// 결합된 GetMousePosition을 두 행(픽셀·정규화)으로 부른다. pixel·normal은 (x, y)다.
bool CallGetMousePosition(const PlumeVmBoundExternal& bound, Vec2& pixel, Vec2& normal) noexcept {
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{0, 1, 0}, {2, 0, 0}});
    const uint16 external = builder.AddExternal(
        0, names::GetMousePosition, static_cast<uint8>(names::GetMousePositionInputs),
        static_cast<uint8>(names::GetMousePositionOutputs), 0);
    const uint16 first = builder.AddRegisters(3);
    builder.Emit(PlumeVmOp::InputDataInt32, {dataSet, 0, first});
    const uint16 call[] = {external, first, static_cast<uint16>(first + 1),
                           static_cast<uint16>(first + 2)};
    builder.Emit(PlumeVmOp::ExternalFuncCall, Span<const uint16>(call));
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(MouseVmTrue)});
    builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, 0, static_cast<uint16>(first + 1)});
    builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, 1, static_cast<uint16>(first + 2)});
    builder.Emit(PlumeVmOp::Done, {});
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return false;
    }

    const int32 normalized[MouseRows] = {MouseVmFalse, MouseVmTrue};
    float x[MouseRows] = {};
    float y[MouseRows] = {};
    const int32* ints[] = {normalized};
    float* floats[] = {x, y};
    PlumeVmDataSetBinding binding;
    binding.inputInt32 = Span<const int32* const>(ints);
    binding.inputRowCount = MouseRows;
    binding.outputFloat = Span<float* const>(floats);
    binding.outputCapacity = MouseRows;
    PlumeVmExecuteArgs args;
    args.rowCount = MouseRows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    auto ran = ExecutePlumeVm(program, args);
    if (!ran || ran.Value().outputCount[0] != MouseRows) {
        return false;
    }

    pixel = Vec2(x[0], y[0]);
    normal = Vec2(x[1], y[1]);
    return true;
}

// 실행 객체 하나와 인스턴스 데이터 블록이다(묶음처럼 0으로 채운 16 byte 정렬 블록).
struct MouseHarness {
    explicit MouseHarness(const PlumeSystemInstance* systemInstance) noexcept {
        context.instance = systemInstance;
        memset(storage, 0, sizeof(storage));
        initialized = static_cast<bool>(runtime.InitInstance(storage, context));
    }

    ~MouseHarness() {
        if (initialized) {
            runtime.DestroyInstance(storage, context);
        }
    }

    MouseHarness(const MouseHarness&) = delete;
    MouseHarness& operator=(const MouseHarness&) = delete;

    MousePositionInstance& State() noexcept {
        return *reinterpret_cast<MousePositionInstance*>(storage);
    }

    bool Tick() noexcept {
        return runtime.TickInstance(storage, context, MouseDelta);
    }

    Result<PlumeVmBoundExternal> Bind(StringView function, uint32 version, uint32 inputs,
                                      uint32 outputs) noexcept {
        PlumePortBindInfo info;
        info.function = function;
        info.functionVersion = version;
        info.inputCount = inputs;
        info.outputCount = outputs;
        return runtime.Bind(info, storage);
    }

    // tick 뒤 GetMousePosition 두 행(픽셀·정규화)이다.
    bool Read(Vec2& pixel, Vec2& normal) noexcept {
        auto bound = Bind(names::GetMousePosition, names::FunctionVersion,
                          names::GetMousePositionInputs, names::GetMousePositionOutputs);
        return bound && CallGetMousePosition(bound.Value(), pixel, normal);
    }

    MousePositionPortRuntime runtime;
    PlumePortInstanceContext context;
    alignas(16) uint8 storage[sizeof(MousePositionInstance)];
    bool initialized = false;
};

// CameraPort local player 시험과 같은 수명 순서다(Engine + GameInstanceClient). 게임 World의
// subsystem 목록에 PlumeWorldSubsystem을 직접 넣는다.
struct MouseFixture {
    MouseFixture() noexcept {
        game.defaultDirectorType = ObjectTypeIdOf<GameDirector>();
        game.timeStep = {MouseStep, 0.25, 8};
        game.defaultMap.name = "PlumeMouse";
        subsystems[0] = PlumeWorldSubsystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 1);
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = MouseStep;
    }

    ~MouseFixture() {
        data = SharedPtr<const PlumeSystemRuntimeData>();
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        if (auto started = engine->Initialize(config); !started) {
            return started;
        }

        data = source.Make();
        return Result<void>::Success();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    PlumeSystemInstance* AddEffect() noexcept {
        PlumeWorldSubsystem* plume = Current().GetSubsystem<PlumeWorldSubsystem>();
        Need(plume != nullptr, "mouse world has no PlumeWorldSubsystem");
        auto added = plume->AddEffect(data, PlumeLateUpdatePhase, {}, PlumeInstanceSimSettings{});
        Need(static_cast<bool>(added), "mouse effect was not added");
        return plume->FindInstance(added.Value());
    }

    // 게임 화면을 넣는다(호스트가 프레임 시작에 하는 일).
    bool Screen(IntVec2 size, const Optional<Vec2>& cursor) noexcept {
        GameScreenState screen;
        screen.size = size;
        screen.mousePosition = cursor;
        auto set = client->WithInstance(
            [&](GameInstance& instance) noexcept { return instance.SetGameScreen(screen); });
        return set.IsOk();
    }

    SystemAllocator allocator;
    WorldSubsystemType subsystems[1];
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    RuntimeSource source;
    SharedPtr<const PlumeSystemRuntimeData> data;
};

bool Near(float value, float expected) noexcept {
    const float difference = value - expected;
    return difference < 1.0e-5f && difference > -1.0e-5f;
}

bool NearVec(const Vec2& value, const Vec2& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y);
}

// 서술: 이름·멤버 핀·함수 하나(판 0, 멤버, Normalized bool → PosX·PosY float)·CPU·인스턴스 크기·
// 시뮬레이션 앞 tick·class flag 없음·문제 없음(UE GetFunctionsInternal).
TEST(PlumeMousePositionSample_Descriptor) {
    const PlumePortClassDesc& desc = MousePositionPortDesc();
    CHECK(desc.objectType == TypeIdOf<MousePositionPort>());
    CHECK(desc.memberPinName == "MousePosition interface");
    CHECK(desc.targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
    CHECK(desc.upgrade == nullptr);
    CHECK(desc.instanceDataSize == sizeof(MousePositionInstance));
    CHECK(desc.instanceDataSize == 16);
    CHECK(desc.runtime == PlumePortRuntimeFlags::PreTick);
    CHECK(desc.classFlags == PlumePortClassFlags::None);
    CHECK(desc.issueKinds.IsEmpty());
    CHECK(desc.collectIssues == nullptr);
    // GPU 서술(08.29.3절): 플러그인 include, word 넷, 함수 하나.
    REQUIRE(desc.gpu != nullptr);
    CHECK(desc.gpu->include ==
          "/Plugin/PlumeMousePositionSample/Private/PlumeMousePositionPort.rsh");
    CHECK(desc.gpu->words == 4);
    REQUIRE(desc.gpu->functions.Size() == 1);
    CHECK(desc.gpu->functions[0].name == "GetMousePosition");
    CHECK(desc.gpu->functions[0].hlsl == "PlumeMousePositionPort_GetMousePosition");
    REQUIRE(desc.functions.Size() == 1);
    const PlumePortFunction& function = desc.functions[0];
    CHECK(function.name == "GetMousePosition");
    CHECK(function.version == 0);
    CHECK(function.flags == PlumePortFunctionFlags::Member);
    CHECK(function.targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
    CHECK(function.description.source == "Returns the mouse position in screen space.");
    REQUIRE(function.inputs.Size() == 1);
    CHECK(function.inputs[0].name == "Normalized");
    CHECK(function.inputs[0].type == "bool");
    REQUIRE(function.outputs.Size() == 2);
    CHECK(function.outputs[0].name == "PosX");
    CHECK(function.outputs[1].name == "PosY");
    CHECK(function.outputs[0].type == "float");
    CHECK(function.outputs[1].type == "float");
}

// 플러그인 모듈 시작이 등록한다: 찾으면 같은 타입이고, 다시 등록해도 같은 타입이다(멱등). 모듈은
// 풀 수 없다(등록을 풀지 않는다).
TEST(PlumeMousePositionSample_ModuleRegisters) {
    REQUIRE(StartSample());
    auto found = PlumePortRegistry::FindByObjectType(TypeIdOf<MousePositionPort>());
    REQUIRE(found);
    CHECK(PlumeTypeRegistry::Name(found.Value()) == "MousePositionPort");
    auto again = RegisterPlumeMousePositionPort();
    REQUIRE(again);
    CHECK(again.Value() == found.Value());
    const PlumePortFunction* function =
        PlumePortRegistry::FindFunction(found.Value(), "GetMousePosition");
    REQUIRE(function != nullptr);
    CHECK(function->outputs.Size() == 2);
    CHECK(!test::ProcessModules().Find(SampleModule)->SupportsUnload());
}

// GetMousePosition을 부르는 파티클 갱신 스크립트가 엔진 포트와 같은 컴파일 길로 컴파일된다: 포트
// 원소 하나(MousePositionPort)와 외부 함수 하나(GetMousePosition 판 0).
TEST(PlumeMousePositionSample_Compiles) {
    REQUIRE(StartSample());
    auto type = PlumePortRegistry::FindByObjectType(TypeIdOf<MousePositionPort>());
    REQUIRE(type);
    pct::PortScriptEnv env;
    pct::ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid port = pct::PortInput(doc, "Mouse", "MousePositionPort");
    const Guid call = pct::PortCall(doc, type.Value(), "GetMousePosition");
    doc.Connect(port, "Output", call, "MousePosition interface");
    doc.SetValue(call, "Normalized", pct::IntBytes({1}));
    const Guid set = doc.MapSet({{"Particles.MouseX", "float"}, {"Particles.MouseY", "float"}});
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(call, "PosX", set, "Particles.MouseX");
    doc.Connect(call, "PosY", set, "Particles.MouseY");
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.MouseX"), PlumeTypes::Float},
                                               {env.Intern("Particles.MouseY"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate,
                                                     Span<const PlumeScriptAttribute>(attributes));
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        pct::PrintCompileMessages(compiled.messages);
    }

    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    REQUIRE(compiled.ports.Size() == 1);
    CHECK(compiled.ports[0].type == type.Value());
    REQUIRE(compiled.externals.Size() == 1);
    CHECK(env.Text(compiled.externals[0].function) == "GetMousePosition");
    CHECK(compiled.externals[0].functionVersion == names::FunctionVersion);
    CHECK(compiled.externals[0].port == 0);
}

// 결합: GetMousePosition(판 0·입력 1·출력 2)만 묶고, 이름·판·성분 수·specifier가 다르거나 데이터가
// 없으면 NotFound다.
TEST(PlumeMousePositionSample_Bind) {
    MouseHarness harness(nullptr);
    REQUIRE(harness.initialized);
    CHECK(harness.Bind(names::GetMousePosition, 0, 1, 2));
    CHECK(harness.Bind("GetMousePositionGPU", 0, 1, 2).Error() == ErrorCode::NotFound);
    CHECK(harness.Bind(names::GetMousePosition, 1, 1, 2).Error() == ErrorCode::NotFound);
    CHECK(harness.Bind(names::GetMousePosition, 0, 0, 2).Error() == ErrorCode::NotFound);
    CHECK(harness.Bind(names::GetMousePosition, 0, 1, 3).Error() == ErrorCode::NotFound);
    PlumePortBindInfo info;
    info.function = names::GetMousePosition;
    info.inputCount = 1;
    info.outputCount = 2;
    CHECK(harness.runtime.Bind(info, nullptr).Error() == ErrorCode::NotFound);
    // specifier가 있는 호출도 NotFound다(함수에 specifier가 없다).
    SystemAllocator specifierAllocator;
    PlumeCompiledSpecifierData specifier(specifierAllocator);
    REQUIRE(specifier.key.TryAppend("Sampler").IsOk());
    REQUIRE(specifier.value.TryAppend("Linear").IsOk());
    info.specifiers = Span<const PlumeCompiledSpecifierData>(&specifier, 1);
    CHECK(harness.runtime.Bind(info, harness.storage).Error() == ErrorCode::NotFound);
    // 시스템 인스턴스가 없으면 tick은 0이다(재초기화 요청 없음).
    harness.State().mouse = Vec2(5.0f, 6.0f);
    harness.State().viewportSize = IntVec2(7, 8);
    CHECK(!harness.Tick());
    CHECK(harness.State().mouse == Vec2());
    CHECK(harness.State().viewportSize == IntVec2());
}

// UE 식 golden(GetMousePositionVM: Normalized면 MousePos / ScreenSize, 아니면 MousePos). UE에서 0
// 크기 나눔만 0이다(PUD415).
TEST(PlumeMousePositionSample_Golden) {
    struct GoldenCase {
        Vec2 mouse;
        IntVec2 size;
        Vec2 normal;
    };

    const GoldenCase cases[] = {
        {Vec2(200.0f, 150.0f), IntVec2(800, 600), Vec2(200.0f / 800.0f, 150.0f / 600.0f)},
        {Vec2(-40.0f, 700.0f), IntVec2(800, 600), Vec2(-40.0f / 800.0f, 700.0f / 600.0f)},
        {Vec2(1919.5f, 0.25f), IntVec2(1920, 1080), Vec2(1919.5f / 1920.0f, 0.25f / 1080.0f)},
        {Vec2(3.0f, 4.0f), IntVec2(0, 600), Vec2(0.0f, 4.0f / 600.0f)},
        {Vec2(3.0f, 4.0f), IntVec2(0, 0), Vec2(0.0f, 0.0f)},
    };
    for (const GoldenCase& golden : cases) {
        MouseHarness harness(nullptr);
        REQUIRE(harness.initialized);
        harness.State().mouse = golden.mouse;
        harness.State().viewportSize = golden.size;
        Vec2 pixel;
        Vec2 normal;
        REQUIRE(harness.Read(pixel, normal));
        CHECK(pixel == golden.mouse);
        CHECK(normal == golden.normal);
    }
}

// 게임 World 흐름: 효과 인스턴스의 World에서 첫 로컬 PlayerController의 화면 값을 읽는다.
// SetGameScreen 직후 tick이 새 값을 읽는다(스냅숏 차례에 기대지 않음). 커서가 화면 밖이면 범위를
// 넘는 값, 커서가 없으면 0, 화면이 없으면 픽셀은 커서·정규화는 0이다. AI·Player 없는
// PlayerController는 건너뛰고, 로컬 플레이어가 없으면 0이다(경고 없음).
TEST(PlumeMousePositionSample_WorldFlow) {
    MouseFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    PlumeSystemInstance* instance = fixture.AddEffect();
    REQUIRE(instance != nullptr);
    REQUIRE(fixture.engine->RunFrame());
    MouseHarness harness(instance);
    REQUIRE(harness.initialized);
    Vec2 pixel;
    Vec2 normal;

    REQUIRE(fixture.Screen(ScreenSize, Optional<Vec2>(InsideCursor)));
    CHECK(!harness.Tick());
    REQUIRE(harness.Read(pixel, normal));
    CHECK(pixel == InsideCursor);
    CHECK(NearVec(normal, Vec2(0.25f, 0.25f)));

    REQUIRE(fixture.Screen(ScreenSize, Optional<Vec2>(OutsideCursor)));
    CHECK(!harness.Tick());
    REQUIRE(harness.Read(pixel, normal));
    CHECK(pixel == OutsideCursor);
    CHECK(NearVec(normal, Vec2(-0.05f, 700.0f / 600.0f)));

    // 커서를 모른다: 앞 값이 남지 않고 0이다.
    REQUIRE(fixture.Screen(ScreenSize, Optional<Vec2>()));
    CHECK(!harness.Tick());
    REQUIRE(harness.Read(pixel, normal));
    CHECK(pixel == Vec2());
    CHECK(normal == Vec2());
    CHECK(harness.State().viewportSize == ScreenSize);

    // 화면이 없다: 픽셀은 커서, 정규화는 0(UE는 0으로 나눔 — PUD415).
    REQUIRE(fixture.Screen(IntVec2(0, 0), Optional<Vec2>(InsideCursor)));
    CHECK(!harness.Tick());
    REQUIRE(harness.Read(pixel, normal));
    CHECK(pixel == InsideCursor);
    CHECK(normal == Vec2());

    // 유한하지 않은 커서는 원천(SetGameScreen)이 받지 않아 앞 값이 남는다 — VM 함수는 늘 유한한
    // 픽셀만 본다(9.23.4절).
    const float nan = platform::PlatformMath::QuietNaN<float>();
    CHECK(!fixture.Screen(ScreenSize, Optional<Vec2>(Vec2(nan, 0.0f))));
    CHECK(!harness.Tick());
    REQUIRE(harness.Read(pixel, normal));
    CHECK(pixel == InsideCursor);
    CHECK(normal == Vec2());

    // AI Controller와 Player 없는 PlayerController가 있어도 로컬 플레이어 값이다. 엔진 프레임을
    // 지나도 같다(값은 프레임 시작에 넣은 것).
    REQUIRE(world.SpawnActor<AiController>());
    auto stray = world.SpawnActor<PlayerController>();
    REQUIRE(stray);
    REQUIRE(fixture.Screen(ScreenSize, Optional<Vec2>(InsideCursor)));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(!harness.Tick());
    REQUIRE(harness.Read(pixel, normal));
    CHECK(pixel == InsideCursor);
    CHECK(NearVec(normal, Vec2(0.25f, 0.25f)));

    // 로컬 플레이어를 빼면 남은 컨트롤러(AI·Player 없음)는 번호를 받지 않아 0이다.
    auto player = fixture.client->WithInstance(
        [](GameInstance& game) noexcept { return game.LocalPlayerAt(0); });
    REQUIRE(player);
    REQUIRE(!player.Value().IsNull());
    auto removed = fixture.client->WithInstance(
        [&](GameInstance& game) noexcept { return game.RemoveLocalPlayer(player.Value()); });
    REQUIRE(removed.IsOk());
    CHECK(!harness.Tick());
    REQUIRE(harness.Read(pixel, normal));
    CHECK(pixel == Vec2());
    CHECK(normal == Vec2());
    CHECK(harness.State().viewportSize == IntVec2());

    // Player 없는 PlayerController가 목록 앞에서 화면 값을 가져도 건너뛰고, 그 뒤에 등록된 새 로컬
    // 플레이어의 값을 읽는다(AI Controller도 앞에 있다).
    GameScreenState strayScreen;
    strayScreen.size = ScreenSize;
    strayScreen.mousePosition = Optional<Vec2>(OutsideCursor);
    REQUIRE(static_cast<bool>(
        world.With<PlayerController>(stray.Value(), [&](PlayerController& controller) noexcept {
            controller.SetGameScreen(strayScreen);
        })));
    auto created = fixture.client->WithInstance(
        [](GameInstance& game) noexcept { return game.CreateLocalPlayer(0); });
    REQUIRE(created);
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.Screen(ScreenSize, Optional<Vec2>(InsideCursor)));
    CHECK(!harness.Tick());
    REQUIRE(harness.Read(pixel, normal));
    CHECK(pixel == InsideCursor);
    CHECK(NearVec(normal, Vec2(0.25f, 0.25f)));
}

// 플러그인 포트 객체에서 공용 길(PlumeMakePortRuntime → MakeRuntime, 모듈 할당자)로 만든 실행
// 객체도 엔진 포트와 같은 함수로 돈다(9.23.5절 "외부 등록").
TEST(PlumeMousePositionSample_MakeRuntime) {
    REQUIRE(StartSample());
    auto type = RegisterPlumeMousePositionPort();
    REQUIRE(type);
    MouseFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    PlumeSystemInstance* instance = fixture.AddEffect();
    REQUIRE(instance != nullptr);
    REQUIRE(fixture.engine->RunFrame());
    ObjectRegistry& registry = world.Objects();
    auto port =
        registry.NewObject<MousePositionPort>(world.Access(), TypeIdOf<MousePositionPort>());
    REQUIRE(port);
    auto made = PlumeMakePortRuntime(registry, world.Access(), port.Value().Handle(), type.Value());
    REQUIRE(made);
    REQUIRE(made.Value() != nullptr);
    const PlumePortRuntime& runtime = *made.Value();

    PlumePortInstanceContext context;
    context.instance = instance;
    alignas(16) uint8 storage[sizeof(MousePositionInstance)];
    memset(storage, 0xCD, sizeof(storage));
    REQUIRE(runtime.InitInstance(storage, context));
    CHECK(reinterpret_cast<MousePositionInstance*>(storage)->mouse == Vec2());
    REQUIRE(fixture.Screen(ScreenSize, Optional<Vec2>(InsideCursor)));
    CHECK(!runtime.TickInstance(storage, context, MouseDelta));
    PlumePortBindInfo info;
    info.function = names::GetMousePosition;
    info.functionVersion = names::FunctionVersion;
    info.inputCount = names::GetMousePositionInputs;
    info.outputCount = names::GetMousePositionOutputs;
    auto bound = runtime.Bind(info, storage);
    REQUIRE(bound);
    Vec2 pixel;
    Vec2 normal;
    REQUIRE(CallGetMousePosition(bound.Value(), pixel, normal));
    CHECK(pixel == InsideCursor);
    CHECK(NearVec(normal, Vec2(0.25f, 0.25f)));
    runtime.DestroyInstance(storage, context);
}

TEST(PlumeMousePositionSample_GpuWords) {
    // GPU word(08.29.3절 — PUD490): 커서 픽셀과 CPU가 계산한 정규화 값이 VM 함수 출력과 bit가
    // 같다. 화면 크기 0이면 정규화 0이다. null 인스턴스·길이 다름은 InvalidArgument와 Error다.
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const MousePositionPortRuntime runtime;
    PlumePortBindInfo info;
    info.function = names::GetMousePosition;
    info.functionVersion = names::FunctionVersion;
    info.inputCount = names::GetMousePositionInputs;
    info.outputCount = names::GetMousePositionOutputs;
    const MousePositionInstance states[] = {{InsideCursor, ScreenSize},
                                            {OutsideCursor, IntVec2(0, 0)}};
    for (const MousePositionInstance& state : states) {
        MousePositionInstance storage = state;
        auto bound = runtime.Bind(info, &storage);
        REQUIRE(bound);
        Vec2 pixel;
        Vec2 normal;
        REQUIRE(CallGetMousePosition(bound.Value(), pixel, normal));
        uint32 words[4] = {};
        Array<uint32> data(allocator);
        REQUIRE(runtime.WriteGpuWords(&storage, Span<uint32>(words), data));
        CHECK(data.IsEmpty());
        CHECK(words[0] == platform::BitCast<uint32>(pixel.x));
        CHECK(words[1] == platform::BitCast<uint32>(pixel.y));
        CHECK(words[2] == platform::BitCast<uint32>(normal.x));
        CHECK(words[3] == platform::BitCast<uint32>(normal.y));
    }

    MousePositionInstance zero{OutsideCursor, IntVec2(0, 0)};
    uint32 zeroWords[4] = {};
    Array<uint32> zeroData(allocator);
    REQUIRE(runtime.WriteGpuWords(&zero, Span<uint32>(zeroWords), zeroData));
    CHECK((zeroWords[2] == 0u && zeroWords[3] == 0u));

    uint32 shortWords[3] = {};
    Array<uint32> data(allocator);
    auto noInstance = runtime.WriteGpuWords(nullptr, Span<uint32>(zeroWords), data);
    CHECK((!noInstance && noInstance.Error() == ErrorCode::InvalidArgument));
    auto wrongSize = runtime.WriteGpuWords(&zero, Span<uint32>(shortWords), data);
    CHECK((!wrongSize && wrongSize.Error() == ErrorCode::InvalidArgument));
    CHECK(logs.Count(LogLevel::Error,
                     "Plume mouse position port has no instance data for GPU words") == 1);
    CHECK(logs.CountWith(LogLevel::Error,
                         "Plume mouse position port got {Count} GPU words instead of {Words}",
                         "Count=3;Words=4;") == 1);
}

} // namespace plume_mouse_position_sample_tests_file
