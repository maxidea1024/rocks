#include "PlumePortRuntimeRig.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Plume/FloatArrayPort.h>
#include <Plume/FloatArrayPort.generated.h>
#include <Plume/PlumeArrayPortTraits.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeGpuSyncMode.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PlumeUserPortChange.h>
#include <Plume/PlumeUserPortView.h>
#include <TestSupport/Test.h>

// PU8f2 배열 포트 호스트 실행 시험이다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md
// 9.13.9절): User 근원 배열 하나를 시스템 갱신·이미터 갱신이 쓰고 같은 프레임 입자 스크립트가
// 읽는다. 인스턴스마다 수정 사본, 재설정(ResetSystem은 사본 유지·ReInit은 실행 객체 배열), 음수
// 크기 Warning, SetUserPorts(ValuesOnly)의 제자리 다시 만들기를 본다.
namespace plume_array_port_host_tests_file {

using namespace rocks;
using namespace rocks::plume_compiler_test;
using namespace rocks::plume_compiler_test::port_runtime_test;

namespace {

constexpr StringView ArrayType = "FloatArrayPort";
constexpr StringView ArrayMember = "Array interface";
constexpr StringView UserArray = "User.FA";
constexpr StringView UserOther = "User.FB";
constexpr StringView UserTick = "User.T";
constexpr StringView UserRefresh = "User.R";
constexpr StringView RefreshType = "PlumeFixtureRefreshPort";
constexpr StringView UserValue = "User.V";
constexpr StringView UserCount = "User.N";
constexpr StringView SystemLength = "System.N";
constexpr StringView SystemInit = "System.I";
constexpr StringView ParticleValue = "Particles.X0";
constexpr StringView ParticleLength = "Particles.N0";
constexpr float InitialValue = 1.0f;
constexpr float FirstBase = 10.0f;
constexpr float SecondBase = 20.0f;
constexpr float ReplacementValues[] = {5.0f, 6.0f};
constexpr usize ReplacementCount = sizeof(ReplacementValues) / sizeof(ReplacementValues[0]);
constexpr int32 FrameCount = 3;
constexpr int32 ResizeCount = 3;
constexpr int32 NegativeCount = -2;
constexpr int32 SetIndex = 1;
constexpr float SetValue = 7.5f;
constexpr int32 ResetRounds = 2;
constexpr StringView NegativeTemplate =
    "Plume port {Class} {Function} of system {System} got a negative size {Num}; the call is "
    "ignored";
// User 근원 차례(SetUserPorts 표 차례 — 선언 차례)다.
constexpr uint32 ArraySlot = 0;
constexpr uint32 OtherSlot = 1;
constexpr usize UserPortCount = 3;

PlumeTypeId ArrayTypeId() noexcept {
    auto found = PlumeTypeRegistry::Find(ArrayType);
    Need(static_cast<bool>(found), "FloatArrayPort is not registered");
    return found.Value();
}

// 시험 Registry의 배열 포트 객체 하나와 그 실행 객체다(객체는 Registry가 가진다 — 끝에 지운다).
struct ArrayObject {
    RootRef<FloatArrayPort> root;
    UniquePtr<PlumePortRuntime> runtime;
};

ArrayObject MakeArray(PortScriptEnv& env, std::initializer_list<float> values,
                      PlumeGpuSyncMode sync = PlumeGpuSyncMode::SyncCpuToGpu) noexcept {
    ObjectRegistry& registry = env.objects;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto made = registry.NewObject<FloatArrayPort>(access, TypeIdOf<FloatArrayPort>());
    Need(static_cast<bool>(made), "float array port object failed");
    ArrayObject object;
    object.root = Move(made.Value());
    auto writable = registry.ResolveForWrite<FloatArrayPort>(access, object.root.Handle());
    Need(static_cast<bool>(writable), "float array port write failed");
    auto pointer = writable.Value().Get();
    Need(static_cast<bool>(pointer), "float array port pointer failed");
    for (const float value : values) {
        Need(pointer.Value()->values.TryPushBack(value).IsOk(), "float array value failed");
    }

    pointer.Value()->gpuSyncMode = sync;

    auto runtime = pointer.Value()->MakeRuntime(PlumePortRuntimeSource{});
    Need(static_cast<bool>(runtime), "float array port runtime failed");
    object.runtime = Move(runtime.Value());
    return object;
}

void DiscardArray(PortScriptEnv& env, ArrayObject& object) noexcept {
    const ObjectHandle handle = object.root.Handle();
    object.root.Reset();
    ObjectRegistry& registry = env.objects;
    CHECK(static_cast<bool>(registry.Discard(registry.OwnerAccess(), handle)));
}

// 이미터 A 하나(프레임마다 RuntimeSpawnCount개 생성)와 시스템 그래프다. 시험이 시스템 갱신·이미터
// 갱신·입자 생성·갱신 사슬에 배열 함수를 더하고 Compile이 사슬을 닫는다(이미터 갱신 끝에 생성
// 정보).
struct ArrayScene {
    explicit ArrayScene(PortScriptEnv& environment) noexcept
        : env(environment), emitter(environment), doc(environment) {
        emitter.Pass(emitter.emitterSpawn);
        emitterUpdate = RuntimeFront{emitter.map, "Output"};
        particleSpawn = RuntimeFront{emitter.map, "Output"};
        particleUpdate = RuntimeFront{emitter.map, "Output"};
        const Guid spawnMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({RuntimeStateActive}));
        doc.Connect(spawnMap, "Output", state, "Source");
        spawnFront = RuntimeFront{state, "Dest"};
        updateMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        update = doc.Output(PlumeScriptRole::SystemUpdate);
        updateFront = RuntimeFront{updateMap, "Output"};
    }

    // graph의 map에서 pins를 읽는 get 노드다.
    static Guid Read(ScriptDoc& graph, Guid map, std::initializer_list<ScriptPin> pins) noexcept {
        const Guid get = graph.MapGet(pins);
        graph.Connect(map, "Output", get, "Source");
        return get;
    }

    // front 사슬에 배열 exec 함수(member의 UserArray 핀)를 더한다. 호출 노드 id다.
    static Guid Exec(ScriptDoc& graph, RuntimeFront& front, Guid member, StringView memberPin,
                     StringView function) noexcept {
        const Guid call = PortCall(graph, ArrayTypeId(), function);
        graph.Connect(member, memberPin, call, ArrayMember);
        graph.Connect(front.node, front.pin, call, "Source");
        front = RuntimeFront{call, "Dest"};
        return call;
    }

    // 배열 순수 함수 호출 노드다(member의 memberPin이 배열).
    static Guid Pure(ScriptDoc& graph, Guid member, StringView memberPin,
                     StringView function) noexcept {
        const Guid call = PortCall(graph, ArrayTypeId(), function);
        graph.Connect(member, memberPin, call, ArrayMember);
        return call;
    }

    // front 사슬에 set{target}(from의 pin 값)을 더한다.
    static void Store(ScriptDoc& graph, RuntimeFront& front, Guid from, StringView pin,
                      StringView target, StringView type) noexcept {
        const Guid set = graph.MapSet({{target, type}});
        graph.Connect(from, pin, set, target);
        graph.Connect(front.node, front.pin, set, "Source");
        front = RuntimeFront{set, "Dest"};
    }

    // 시스템 갱신: get{User.V, array} → Add(array, User.V) → Length → set{target}.
    void SystemAdd(StringView array, StringView target) noexcept {
        const Guid get = Read(doc, updateMap, {{UserValue, "float"}, {array, ArrayType}});
        const Guid add = Exec(doc, updateFront, get, array, "Add");
        doc.Connect(get, UserValue, add, "Value");
        const Guid length = Pure(doc, get, array, "Length");
        Store(doc, updateFront, length, "Num", target, "int");
    }

    // 시스템 갱신: get{User.T} → Tick 포트 InitCount → set{System.I}.
    void SystemTickInit() noexcept {
        const Guid get = Read(doc, updateMap, {{UserTick, RuntimeTickType}});
        const Guid call = PortCall(doc, env.ports.tick, "InitCount");
        doc.Connect(get, UserTick, call, "Tick");
        Store(doc, updateFront, call, "result", SystemInit, "float");
    }

    // 입자 사슬 front: get{User.FA} → LastIndex → Get → set{Particles.X0}.
    void ParticleLast(RuntimeFront& front) noexcept {
        const Guid get = Read(emitter.doc, emitter.map, {{UserArray, ArrayType}});
        const Guid last = Pure(emitter.doc, get, UserArray, "LastIndex");
        const Guid value = Pure(emitter.doc, get, UserArray, "Get");
        emitter.doc.Connect(last, "Index", value, "Index");
        Store(emitter.doc, front, value, "Value", ParticleValue, "float");
    }

    // 입자 생성·갱신 둘 다 마지막 원소를 읽는다(새 입자는 그 프레임 갱신을 건너뛴다 — 생성이
    // 읽는다).
    void ParticleLastBoth() noexcept {
        ParticleLast(particleSpawn);
        ParticleLast(particleUpdate);
    }

    // 입자 생성: get{User.V} → set{Particles.X0}. 입자 갱신: get{Particles.X0, User.FA} →
    // Add(Particles.X0)(직렬 — 행 차례로 쌓인다).
    void ParticleAdd() noexcept {
        const Guid user = Read(emitter.doc, emitter.map, {{UserValue, "float"}});
        Store(emitter.doc, particleSpawn, user, UserValue, ParticleValue, "float");
        const Guid get =
            Read(emitter.doc, emitter.map, {{ParticleValue, "float"}, {UserArray, ArrayType}});
        const Guid add = Exec(emitter.doc, particleUpdate, get, UserArray, "Add");
        emitter.doc.Connect(get, ParticleValue, add, "Value");
    }

    // 입자 갱신: get{User.FA} → Resize(역할 오류 — 이미터·시스템 단계만).
    void ParticleResize() noexcept {
        const Guid get = Read(emitter.doc, emitter.map, {{UserArray, ArrayType}});
        (void)Exec(emitter.doc, particleUpdate, get, UserArray, "Resize");
    }

    // 시스템 갱신: get{User.FA} → Resize(기본 Num 0)(실패 전파 시험 — 실행 객체가 실패를 준다).
    void SystemResize() noexcept {
        const Guid get = Read(doc, updateMap, {{UserArray, ArrayType}});
        (void)Exec(doc, updateFront, get, UserArray, "Resize");
    }

    // 시스템 갱신: get{User.R} → 제자리 갱신 시험 포트 InitCount → set{System.I}.
    void SystemRefreshInit() noexcept {
        const Guid get = Read(doc, updateMap, {{UserRefresh, RefreshType}});
        const Guid call = PortCall(doc, env.ports.refresh, "InitCount");
        doc.Connect(get, UserRefresh, call, "Refresh");
        Store(doc, updateFront, call, "result", SystemInit, "float");
    }

    // 이미터 갱신: get{User.N, User.V, User.FA} → Resize(User.N) → SetArrayElem(SetIndex, User.V).
    void EmitterWrite() noexcept {
        const Guid get = Read(emitter.doc, emitter.map,
                              {{UserCount, "int"}, {UserValue, "float"}, {UserArray, ArrayType}});
        const Guid resize = Exec(emitter.doc, emitterUpdate, get, UserArray, "Resize");
        emitter.doc.Connect(get, UserCount, resize, "Num");
        const Guid set = Exec(emitter.doc, emitterUpdate, get, UserArray, "SetArrayElem");
        emitter.doc.SetValue(set, "Index", IntBytes({SetIndex}));
        emitter.doc.Connect(get, UserValue, set, "Value");
    }

    // 입자 생성: get{User.FA} → Length → set{Particles.N0}, Get(SetIndex) → set{Particles.X0}.
    void ParticleSpawnRead() noexcept {
        const Guid get = Read(emitter.doc, emitter.map, {{UserArray, ArrayType}});
        const Guid length = Pure(emitter.doc, get, UserArray, "Length");
        Store(emitter.doc, particleSpawn, length, "Num", ParticleLength, "int");
        const Guid value = Pure(emitter.doc, get, UserArray, "Get");
        emitter.doc.SetValue(value, "Index", IntBytes({SetIndex}));
        Store(emitter.doc, particleSpawn, value, "Value", ParticleValue, "float");
    }

    Result<PlumeCompiledSystem> TryCompile(Span<const PlumeUserParameterDecl> users) noexcept {
        const Guid info = emitter.doc.MapSet({{"Emitter.Info", PlumeSpawnInfoTypeName}});
        emitter.doc.SetValue(info, "Emitter.Info", SpawnInfoBytes(RuntimeSpawnCount));
        emitter.doc.Connect(emitterUpdate.node, emitterUpdate.pin, info, "Source");
        emitter.doc.Connect(info, "Dest", emitter.emitterUpdate, "Source");
        emitter.doc.Connect(particleSpawn.node, particleSpawn.pin, emitter.particleSpawn, "Source");
        emitter.doc.Connect(particleUpdate.node, particleUpdate.pin, emitter.particleUpdate,
                            "Source");
        StageChain(doc, spawnFront.node, spawnFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn)}, spawn);
        StageChain(doc, updateFront.node, updateFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate)},
                   update);
        doc.Canonicalize();
        const PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = Span<const PlumeSystemCompileEmitter>(emitters, 1);
        request.userParameters = users;
        return CompilePlumeSystem(request);
    }

    PlumeCompiledSystem Compile(Span<const PlumeUserParameterDecl> users) noexcept {
        auto compiled = TryCompile(users);
        Need(static_cast<bool>(compiled) && compiled.Value().succeeded,
             "array port host compile failed");
        return Move(compiled.Value());
    }

    PortScriptEnv& env;
    SystemEmitterDoc emitter;
    ScriptDoc doc;
    Guid spawn;
    Guid updateMap;
    Guid update;
    RuntimeFront spawnFront;
    RuntimeFront updateFront;
    RuntimeFront emitterUpdate;
    RuntimeFront particleSpawn;
    RuntimeFront particleUpdate;
};

// 컴파일 → 쓰기 → 읽기 결과와 호스트다(실행 객체는 이 값보다 먼저 만든다 — 묶음보다 오래 산다).
struct ArrayRun {
    ArrayRun(PortScriptEnv& env, ArrayScene& scene,
             Span<const PlumeUserParameterDecl> users) noexcept
        : bytes(env.allocator), host(RuntimeRun::HostSettings({})) {
        const PlumeCompiledSystem compiled = scene.Compile(users);
        Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)),
             "array port host write failed");
        Need(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)),
             "array port host read failed");
        Need(data.portSources.Size() <= RuntimeMaxSources, "array port host has too many sources");
        // User 근원만 있다(실행 객체는 인스턴스 표가 준다).
        table.count = data.portSources.Size();
        PlumeSystemSimSettings settings;
        settings.compiled = &data;
        settings.randomSeed = RuntimeSystemSeed;
        settings.emitters = Span<const PlumeEmitterSimSettings>(&emitterSettings, 1);
        settings.ports = table.View();
        // 값 User 선언(내장 타입)은 묶음 User 선언이어야 인스턴스 Users()가 안다(포트 선언은 User
        // 근원이 맡는다).
        for (const PlumeUserParameterDecl& user : users) {
            if (user.type.value > PlumeTypes::BuiltinCount) {
                continue;
            }

            Need(userValueCount < RuntimeMaxSources, "array port host has too many user values");
            userValues[userValueCount++] = {env.Text(user.name), user.type, {}, {}};
        }

        settings.userParameters = Span<const PlumeSimUserParameter>(userValues, userValueCount);
        auto added = host.AddSystem(settings);
        Need(static_cast<bool>(added), "array port host batch failed");
        batch = added.Value();
    }

    PlumeSystemInstance* Add(Span<const PlumePortRuntime* const> userPorts) noexcept {
        return RuntimeRun::Instance(*batch, userPorts);
    }

    void Tick() noexcept {
        Need(static_cast<bool>(host.Tick(RuntimeDelta)), "array port host tick failed");
    }

    PlumeDataSetVariable Variable(StringView name) const noexcept {
        auto found = data.instanceLayout.FindVariable(name);
        Need(static_cast<bool>(found), "array port host instance variable is missing");
        return data.instanceLayout.Variable(found.Value());
    }

    int32 SystemInt(const PlumeSystemInstance& instance, StringView name) const noexcept {
        const PlumeInstanceDataRow at = instance.InstanceDataRow();
        Need(at.buffer != nullptr, "array port host instance has no data row");
        return at.buffer->Int32Component(Variable(name).int32Start)[at.row];
    }

    float SystemFloat(const PlumeSystemInstance& instance, StringView name) const noexcept {
        const PlumeInstanceDataRow at = instance.InstanceDataRow();
        Need(at.buffer != nullptr, "array port host instance has no data row");
        return at.buffer->FloatComponent(Variable(name).floatStart)[at.row];
    }

    // 입자가 있고 모든 입자의 float 값 name이 value인가.
    bool AllFloats(const PlumeSystemInstance& instance, StringView name,
                   float value) const noexcept {
        const PlumeEmitterInstance& emitter = instance.Emitter(0);
        const PlumeDataSetLayout& layout = data.emitters[0].particleLayout;
        auto found = layout.FindVariable(name);
        const ParticleBuffer* buffer = emitter.Particles().CurrentData();
        if (!found || buffer == nullptr || emitter.NumParticles() == 0) {
            return false;
        }

        const float* column = buffer->FloatComponent(layout.Variable(found.Value()).floatStart);
        for (int32 row = 0; row < emitter.NumParticles(); ++row) {
            if (column[row] != value) {
                return false;
            }
        }

        return true;
    }

    // 입자가 있고 모든 입자의 int 값 name이 value인가.
    bool AllInts(const PlumeSystemInstance& instance, StringView name, int32 value) const noexcept {
        const PlumeEmitterInstance& emitter = instance.Emitter(0);
        const PlumeDataSetLayout& layout = data.emitters[0].particleLayout;
        auto found = layout.FindVariable(name);
        const ParticleBuffer* buffer = emitter.Particles().CurrentData();
        if (!found || buffer == nullptr || emitter.NumParticles() == 0) {
            return false;
        }

        const int32* column = buffer->Int32Component(layout.Variable(found.Value()).int32Start);
        for (int32 row = 0; row < emitter.NumParticles(); ++row) {
            if (column[row] != value) {
                return false;
            }
        }

        return true;
    }

    Array<uint8> bytes;
    PlumeCompiledSystemData data;
    PlumeEmitterSimSettings emitterSettings;
    RuntimeTable table;
    PlumeSimUserParameter userValues[RuntimeMaxSources];
    usize userValueCount = 0;
    PlumeSimulationHost host;
    PlumeSystemBatch* batch = nullptr;
};

// 인스턴스의 User 근원 slot이 읽는 배열이다(수정 사본 또는 실행 객체 배열).
Span<const float> UserValues(const PlumeSystemInstance& instance, uint32 slot) noexcept {
    auto view = instance.UserPortData(slot);
    Need(static_cast<bool>(view), "array port host user port data failed");
    auto values = PlumeReadArrayPort<FloatArrayPort>(view.Value());
    Need(static_cast<bool>(values), "array port host array read failed");
    return values.Value();
}

// 실행 객체 자신의 배열이다(포트 데이터 없음 — 수정 사본을 보지 않는다).
Span<const float> RuntimeValues(const PlumePortRuntime& runtime) noexcept {
    const PlumeUserPortView view{
        .runtime = &runtime, .data = nullptr, .objectType = TypeIdOf<FloatArrayPort>()};
    auto values = PlumeReadArrayPort<FloatArrayPort>(view);
    Need(static_cast<bool>(values), "array port host runtime read failed");
    return values.Value();
}

bool SameValues(Span<const float> values, std::initializer_list<float> expected) noexcept {
    if (values.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const float value : expected) {
        if (values[index] != value) {
            return false;
        }

        ++index;
    }

    return true;
}

// 시스템 갱신 Add·입자 갱신 Get 장면의 User 선언이다(User.V, User.FA).
struct FrameDecls {
    explicit FrameDecls(PortScriptEnv& env) noexcept
        : decls{{env.Intern(UserValue), PlumeTypes::Float},
                {env.Intern(UserArray), ArrayTypeId()}} {
    }

    Span<const PlumeUserParameterDecl> View() const noexcept {
        return Span<const PlumeUserParameterDecl>(decls, 2);
    }

    PlumeUserParameterDecl decls[2];
};

} // namespace

TEST(PlumeArrayPort_HostFrame) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    ArrayObject shared = MakeArray(env, {InitialValue});
    {
        ArrayScene scene(env);
        scene.SystemAdd(UserArray, SystemLength);
        scene.ParticleLastBoth();
        const FrameDecls decls(env);
        ArrayRun run(env, scene, decls.View());
        // 두 인스턴스가 한 실행 객체를 쓴다(수정은 인스턴스마다 사본 — copy-on-write).
        const PlumePortRuntime* ports[] = {shared.runtime.Get()};
        PlumeSystemInstance* first = run.Add(ports);
        PlumeSystemInstance* second = run.Add(ports);
        for (int32 frame = 1; frame <= FrameCount; ++frame) {
            const float offset = static_cast<float>(frame);
            REQUIRE(first->Users().SetFloat(UserValue, FirstBase + offset).IsOk());
            REQUIRE(second->Users().SetFloat(UserValue, SecondBase + offset).IsOk());
            run.Tick();
            // 시스템 갱신의 Add가 같은 프레임 입자 갱신 Get(LastIndex)에 보인다.
            CHECK(run.SystemInt(*first, SystemLength) == 1 + frame);
            CHECK(run.SystemInt(*second, SystemLength) == 1 + frame);
            CHECK(run.AllFloats(*first, ParticleValue, FirstBase + offset));
            CHECK(run.AllFloats(*second, ParticleValue, SecondBase + offset));
        }

        CHECK(SameValues(UserValues(*first, ArraySlot),
                         {InitialValue, FirstBase + 1, FirstBase + 2, FirstBase + 3}));
        CHECK(SameValues(UserValues(*second, ArraySlot),
                         {InitialValue, SecondBase + 1, SecondBase + 2, SecondBase + 3}));
        // 실행 객체 배열은 그대로다.
        CHECK(SameValues(RuntimeValues(*shared.runtime), {InitialValue}));
    }

    DiscardArray(env, shared);
}

TEST(PlumeArrayPort_HostGpuWords) {
    // GPU 읽기 word(08.30-Pu9g3ArrayPortsGpuRead.ko.md 8.30.2·8.30.5절): CPU 시스템 갱신의 Add 뒤
    // 인스턴스 데이터로 부른 WriteGpuWords가 SyncCpuToGpu·SyncBoth면 수정 사본을, None·
    // SyncGpuToCpu면 실행 객체 배열을 낸다. 데이터는 원소 뒤 기본값(0) 하나다.
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    const PlumeGpuSyncMode modes[] = {PlumeGpuSyncMode::SyncCpuToGpu, PlumeGpuSyncMode::SyncBoth,
                                      PlumeGpuSyncMode::None, PlumeGpuSyncMode::SyncGpuToCpu};
    for (const PlumeGpuSyncMode mode : modes) {
        const bool sync =
            mode == PlumeGpuSyncMode::SyncCpuToGpu || mode == PlumeGpuSyncMode::SyncBoth;
        ArrayObject array = MakeArray(env, {InitialValue}, mode);
        {
            ArrayScene scene(env);
            scene.SystemAdd(UserArray, SystemLength);
            scene.ParticleLastBoth();
            const FrameDecls decls(env);
            ArrayRun run(env, scene, decls.View());
            const PlumePortRuntime* ports[] = {array.runtime.Get()};
            PlumeSystemInstance* instance = run.Add(ports);
            REQUIRE(instance->Users().SetFloat(UserValue, FirstBase).IsOk());
            run.Tick();
            REQUIRE(run.SystemInt(*instance, SystemLength) == 2);
            auto view = instance->UserPortData(ArraySlot);
            REQUIRE(static_cast<bool>(view));
            uint32 words[2] = {};
            Array<uint32> data(env.allocator);
            REQUIRE(
                array.runtime->WriteGpuWords(view.Value().data, Span<uint32>(words), data).IsOk());
            const Span<const float> expected =
                sync ? UserValues(*instance, ArraySlot) : RuntimeValues(*array.runtime);
            CHECK(words[0] == (sync ? 2u : 1u));
            CHECK(words[1] == 0u);
            REQUIRE(data.Size() == expected.Size() + 1);
            for (usize index = 0; index < expected.Size(); ++index) {
                uint32 bits = 0;
                platform::MemoryCopy(&bits, &expected[index], sizeof(bits));
                CHECK(data[index] == bits);
            }

            CHECK(data[expected.Size()] == 0u);
        }

        DiscardArray(env, array);
    }
}

TEST(PlumeArrayPort_HostEmitterWrite) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ArrayObject array = MakeArray(env, {InitialValue});
    {
        ArrayScene scene(env);
        scene.EmitterWrite();
        scene.ParticleSpawnRead();
        const PlumeUserParameterDecl decls[] = {{env.Intern(UserCount), PlumeTypes::Int},
                                                {env.Intern(UserValue), PlumeTypes::Float},
                                                {env.Intern(UserArray), ArrayTypeId()}};
        ArrayRun run(env, scene, decls);
        const PlumePortRuntime* ports[] = {array.runtime.Get()};
        PlumeSystemInstance* instance = run.Add(ports);
        REQUIRE(instance->Users().SetInt(UserCount, ResizeCount).IsOk());
        REQUIRE(instance->Users().SetFloat(UserValue, SetValue).IsOk());
        run.Tick();
        // 이미터 갱신 Resize(기본값 0으로 늘림)·SetArrayElem이 같은 프레임 입자 생성에 보인다.
        CHECK(run.AllInts(*instance, ParticleLength, ResizeCount));
        CHECK(run.AllFloats(*instance, ParticleValue, SetValue));
        CHECK(SameValues(UserValues(*instance, ArraySlot), {InitialValue, SetValue, 0.0f}));

        // 음수 크기는 바꾸지 않고, 두 프레임 불러도 Warning은 한 번이다(class·시스템 이름).
        REQUIRE(instance->Users().SetInt(UserCount, NegativeCount).IsOk());
        run.Tick();
        run.Tick();
        CHECK(SameValues(UserValues(*instance, ArraySlot), {InitialValue, SetValue, 0.0f}));
        String expected(env.allocator);
        Need(expected.TryAppend("Class=FloatArrayPort;Function=Resize;System=") &&
                 expected.TryAppend(instance->SystemName()) && expected.TryAppend(";Num=-2;"),
             "array port host log text failed");
        CHECK(logs.Count(LogLevel::Warning, NegativeTemplate) == 1);
        CHECK(logs.CountWith(LogLevel::Warning, NegativeTemplate, expected.View()) == 1);
    }

    DiscardArray(env, array);
}

TEST(PlumeArrayPort_HostReset) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    ArrayObject array = MakeArray(env, {InitialValue});
    {
        ArrayScene scene(env);
        scene.SystemAdd(UserArray, SystemLength);
        scene.ParticleLast(scene.particleUpdate);
        const FrameDecls decls(env);
        ArrayRun run(env, scene, decls.View());
        const PlumePortRuntime* ports[] = {array.runtime.Get()};
        PlumeSystemInstance* instance = run.Add(ports);
        REQUIRE(instance->Users().SetFloat(UserValue, FirstBase).IsOk());
        run.Tick();
        run.Tick();
        usize expected = 3;
        CHECK(UserValues(*instance, ArraySlot).Size() == expected);
        // 실행 중 ResetSystem은 포트 데이터를 다시 만들지 않는다(수정 사본이 남는다 — 두 번).
        for (int32 round = 0; round < ResetRounds; ++round) {
            REQUIRE(instance->Activate(PlumeResetMode::ResetSystem).IsOk());
            CHECK(UserValues(*instance, ArraySlot).Size() == expected);
            run.Tick();
            ++expected;
            CHECK(UserValues(*instance, ArraySlot).Size() == expected);
        }

        // ReInit은 실행 객체 배열로 돌아간다(다음 프레임 Add 하나).
        REQUIRE(instance->Activate(PlumeResetMode::ReInit).IsOk());
        run.Tick();
        CHECK(SameValues(UserValues(*instance, ArraySlot), {InitialValue, FirstBase}));
        CHECK(run.SystemInt(*instance, SystemLength) == 2);
    }

    DiscardArray(env, array);
}

TEST(PlumeArrayPort_HostValuesOnly) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    ArrayObject first = MakeArray(env, {InitialValue});
    ArrayObject other = MakeArray(env, {InitialValue});
    ArrayObject replacement = MakeArray(env, {ReplacementValues[0], ReplacementValues[1]});
    RuntimeLog log;
    RuntimeLog secondLog;
    const LogRuntime tick(log, LogSettings{});
    LogSettings secondSettings;
    secondSettings.initBase = RuntimeSecondBase;
    const LogRuntime secondTick(secondLog, secondSettings);
    {
        // 시스템 갱신: FA·FB에 Add, Tick 포트(RefreshInPlace 없음) InitCount → System.I.
        ArrayScene scene(env);
        scene.SystemAdd(UserArray, SystemLength);
        scene.SystemAdd(UserOther, "System.M");
        scene.SystemTickInit();
        scene.ParticleLast(scene.particleUpdate);
        const PlumeUserParameterDecl decls[] = {{env.Intern(UserValue), PlumeTypes::Float},
                                                {env.Intern(UserArray), ArrayTypeId()},
                                                {env.Intern(UserOther), ArrayTypeId()},
                                                {env.Intern(UserTick), env.ports.tick}};
        ArrayRun run(env, scene, decls);
        const PlumePortRuntime* start[UserPortCount] = {first.runtime.Get(), other.runtime.Get(),
                                                        &tick};
        PlumeSystemInstance* instance = run.Add(start);
        REQUIRE(instance->Users().SetFloat(UserValue, FirstBase).IsOk());
        run.Tick();
        run.Tick();
        const int32 particles = instance->Emitter(0).NumParticles();
        REQUIRE(particles > 0);
        REQUIRE(log.inits == 1);
        CHECK(UserValues(*instance, OtherSlot).Size() == 3);

        // 배열 실행 객체만 바꾸면 ReInit하지 않는다: 그 근원만 다시 만든다(수정 사본 버려짐).
        const PlumePortRuntime* swapped[UserPortCount] = {replacement.runtime.Get(),
                                                          other.runtime.Get(), &tick};
        REQUIRE(instance->SetUserPorts(swapped, PlumeUserPortChange::ValuesOnly).IsOk());
        CHECK(instance->Emitter(0).NumParticles() == particles);
        CHECK(log.inits == 1);
        CHECK(SameValues(UserValues(*instance, ArraySlot),
                         {ReplacementValues[0], ReplacementValues[1]}));
        CHECK(UserValues(*instance, OtherSlot).Size() == 3);
        CHECK(instance->UserPortData(ArraySlot).Value().runtime == replacement.runtime.Get());

        // 같은 표를 다시 넘기면 아무것도 하지 않는다(새 수정 사본이 남는다).
        run.Tick();
        CHECK(UserValues(*instance, ArraySlot).Size() == ReplacementCount + 1);
        REQUIRE(instance->SetUserPorts(swapped, PlumeUserPortChange::ValuesOnly).IsOk());
        CHECK(UserValues(*instance, ArraySlot).Size() == ReplacementCount + 1);
        CHECK(log.inits == 1);

        // 배열 근원과 flag 없는 근원(Tick 포트)을 함께 바꾸면 ReInit이다.
        const PlumePortRuntime* mixed[UserPortCount] = {first.runtime.Get(), other.runtime.Get(),
                                                        &secondTick};
        REQUIRE(instance->SetUserPorts(mixed, PlumeUserPortChange::ValuesOnly).IsOk());
        CHECK(secondLog.inits == 1);
        CHECK(log.destroys == 1);
        CHECK(instance->Emitter(0).NumParticles() == 0);
        CHECK(SameValues(UserValues(*instance, OtherSlot), {InitialValue}));
        run.Tick();
        CHECK(run.SystemFloat(*instance, SystemInit) ==
              static_cast<float>(RuntimeSecondBase + secondLog.inits));

        // Replace면 배열만 바꿔도 ReInit이다.
        const PlumePortRuntime* replaced[UserPortCount] = {replacement.runtime.Get(),
                                                           other.runtime.Get(), &secondTick};
        const uint32 initsBefore = secondLog.inits;
        REQUIRE(instance->SetUserPorts(replaced, PlumeUserPortChange::Replace).IsOk());
        CHECK(secondLog.inits == initsBefore + 1);
        CHECK(instance->Emitter(0).NumParticles() == 0);
        CHECK(SameValues(UserValues(*instance, OtherSlot), {InitialValue}));

        // 생성 대기 인스턴스: ValuesOnly면 바뀐 배열 근원만 다시 만든다.
        PlumeSystemInstance* pending = run.Add(start);
        const uint32 pendingInits = log.inits;
        REQUIRE(pending->SetUserPorts(swapped, PlumeUserPortChange::ValuesOnly).IsOk());
        CHECK(log.inits == pendingInits);
        CHECK(SameValues(UserValues(*pending, ArraySlot),
                         {ReplacementValues[0], ReplacementValues[1]}));

        // 일시정지 인스턴스: ValuesOnly면 바뀐 근원만(다른 배열 근원의 수정 사본이 남음),
        // Replace면 전부 다시 만든다.
        REQUIRE(pending->Users().SetFloat(UserValue, SecondBase).IsOk());
        run.Tick();
        CHECK(UserValues(*pending, OtherSlot).Size() == 2);
        REQUIRE(pending->SetPaused(true).IsOk());
        REQUIRE(pending->SetUserPorts(start, PlumeUserPortChange::ValuesOnly).IsOk());
        CHECK(log.inits == pendingInits);
        CHECK(SameValues(UserValues(*pending, ArraySlot), {InitialValue}));
        CHECK(UserValues(*pending, OtherSlot).Size() == 2);
        REQUIRE(pending->SetUserPorts(start, PlumeUserPortChange::Replace).IsOk());
        CHECK(log.inits == pendingInits + 1);
        CHECK(SameValues(UserValues(*pending, OtherSlot), {InitialValue}));
    }

    CHECK(Paired(log));
    CHECK(Paired(secondLog));
    for (ArrayObject* object : {&first, &other, &replacement}) {
        DiscardArray(env, *object);
    }
}

TEST(PlumeArrayPort_HostRefreshFailure) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeLog goodLog;
    RuntimeLog failingLog;
    RuntimeLog handlerLog;
    const LogRuntime good(goodLog, LogSettings{});
    LogSettings failingSettings;
    failingSettings.failInit = true;
    const LogRuntime failing(failingLog, failingSettings);
    const LogRuntime handled(handlerLog, LogSettings{});
    {
        ArrayScene scene(env);
        scene.SystemRefreshInit();
        const PlumeUserParameterDecl decls[] = {{env.Intern(UserRefresh), env.ports.refresh}};
        ArrayRun run(env, scene, decls);
        const PlumePortRuntime* start[] = {&good};
        PlumeSystemInstance* instance = run.Add(start);
        run.Tick();
        REQUIRE(goodLog.inits == 1);

        // 제자리 초기화 실패는 Error 로그·완료이고 결과는 성공이다. 완료 처리기가 다시 User 포트를
        // 바꾼다(재진입 — 처리기가 놓은 실행 객체가 남는다).
        const PlumePortRuntime* fromHandler[] = {&handled};
        uint32 completions = 0;
        instance->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
            [&](PlumeSystemInstance& completed, bool external) noexcept {
                (void)external;
                ++completions;
                CHECK(completed.SetUserPorts(fromHandler, PlumeUserPortChange::ValuesOnly).IsOk());
            }));
        const PlumePortRuntime* broken[] = {&failing};
        CHECK(instance->SetUserPorts(broken, PlumeUserPortChange::ValuesOnly).IsOk());
        CHECK(failingLog.initFailures == 1);
        CHECK(goodLog.destroys == 1);
        CHECK(instance->IsComplete());
        CHECK(completions == 1);
        CHECK(logs.Count(LogLevel::Error, InitTemplate) == 1);
        auto view = instance->UserPortData(0);
        REQUIRE(view.IsOk());
        CHECK(view.Value().runtime == &handled);
        CHECK(view.Value().data == nullptr);

        // 다시 활성하면 처리기가 놓은 실행 객체로 초기화한다.
        REQUIRE(instance->Activate(PlumeResetMode::ReInit).IsOk());
        run.Tick();
        CHECK(handlerLog.inits == 1);
        CHECK(failingLog.inits == 0);
        CHECK(run.SystemFloat(*instance, SystemInit) == 1.0f);
    }

    CHECK(Paired(goodLog));
    CHECK(Paired(handlerLog));
}

TEST(PlumeArrayPort_HostParticleScripts) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    ArrayObject array = MakeArray(env, {InitialValue});
    {
        // 입자 갱신 Add는 직렬 실행이라 행 차례로 쌓인다(새 입자는 그 프레임 갱신을 건너뛴다).
        ArrayScene scene(env);
        scene.ParticleAdd();
        const FrameDecls decls(env);
        ArrayRun run(env, scene, decls.View());
        const PlumePortRuntime* ports[] = {array.runtime.Get()};
        PlumeSystemInstance* instance = run.Add(ports);
        for (int32 frame = 1; frame <= FrameCount; ++frame) {
            REQUIRE(instance->Users()
                        .SetFloat(UserValue, FirstBase + static_cast<float>(frame))
                        .IsOk());
            run.Tick();
        }

        constexpr float First = FirstBase + 1;
        constexpr float Second = FirstBase + 2;
        CHECK(SameValues(UserValues(*instance, ArraySlot),
                         {InitialValue, First, First, First, First, Second, Second}));
    }

    {
        // 입자 스크립트의 Resize는 역할 오류다(이미터·시스템 단계만).
        ArrayScene scene(env);
        scene.ParticleResize();
        const PlumeUserParameterDecl decls[] = {{env.Intern(UserArray), ArrayTypeId()}};
        auto compiled = scene.TryCompile(decls);
        REQUIRE(static_cast<bool>(compiled));
        CHECK(!compiled.Value().succeeded);
        bool roleError = false;
        for (const PlumeCompileMessage& message : compiled.Value().messages) {
            roleError = roleError ||
                        (message.code == PlumeCompileMessageCode::PortFunctionRoleUnsupported &&
                         message.subject.View() == "Resize");
        }

        CHECK(roleError);
    }

    DiscardArray(env, array);
}

namespace {

ErrorCode OutOfMemoryRows(const PlumeVmExternalContext& context) noexcept {
    (void)context;
    return ErrorCode::OutOfMemory;
}

// 배열 함수 결합이 늘 OutOfMemory를 내는 실행 객체다(수정 사본 할당 실패의 실행 전파 — 배열 실행
// 객체 자신의 할당 실패는 PlumeArrayPort_Rows가 본다).
class OutOfMemoryArrayRuntime final : public PlumePortRuntime {
public:
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override {
        (void)info;
        return Result<PlumeVmBoundExternal>::Success(PlumeVmBoundExternal{&OutOfMemoryRows, data});
    }
};

} // namespace

TEST(PlumeArrayPort_HostOutOfMemory) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const OutOfMemoryArrayRuntime failing;
    const PlumePortRuntime* ports[] = {&failing};
    const PlumeUserParameterDecl arrayOnly[] = {{env.Intern(UserArray), ArrayTypeId()}};
    {
        // 시스템 갱신 스크립트의 실패는 묶음 Disable이다(인스턴스가 모두 끝난다).
        ArrayScene scene(env);
        scene.SystemResize();
        ArrayRun run(env, scene, arrayOnly);
        PlumeSystemInstance* first = run.Add(ports);
        PlumeSystemInstance* second = run.Add(ports);
        run.Tick();
        CHECK(logs.CountWith(LogLevel::Warning, "System batch disabled: {Reason} ({Error})",
                             "Reason=the system update script failed;Error=OutOfMemory;") == 1);
        CHECK(first->IsComplete());
        CHECK(second->IsComplete());
    }

    {
        // 입자 갱신 스크립트의 실패는 그 이미터만 Disabled다.
        ArrayScene scene(env);
        scene.ParticleAdd();
        const FrameDecls decls(env);
        ArrayRun run(env, scene, decls.View());
        PlumeSystemInstance* instance = run.Add(ports);
        run.Tick();
        run.Tick();
        CHECK(logs.CountWith(
                  LogLevel::Warning, "Emitter {Name} was disabled: {Reason} ({Error})",
                  "Name=A;Reason=the particle update script failed;Error=OutOfMemory;") == 1);
        CHECK(instance->Emitter(0).NumParticles() == 0);
    }
}

} // namespace plume_array_port_host_tests_file
