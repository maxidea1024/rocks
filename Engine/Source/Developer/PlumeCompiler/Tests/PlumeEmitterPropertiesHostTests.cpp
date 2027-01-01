#include "PlumePortRuntimeRig.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Plume/EmitterPropertiesPort.h>
#include <Plume/EmitterPropertiesPort.generated.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeBoundsMode.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterBindingMode.h>
#include <Plume/PlumeEmitterBindingResolve.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PlumeUserPortView.h>
#include <PlumeCompiler/PlumeCompileMessageCode.h>
#include <PlumeCompiler/PlumeSystemCompiler.h>
#include <TestSupport/Test.h>

// PU8f1 이미터 속성 포트 호스트 실행
// 시험이다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.7절): 이미터 A(로컬
// 공간)·B(세계 공간)·꺼진 C와 시스템 갱신의 읽기(Other 대소문자 무시·없는 이름), A 이미터 갱신의
// Self SetFixedBounds(User 값), 꺼진 C의 Other 쓰기, 고정 경계 두 칸과 ReInit, 인스턴스 둘의 다른
// 상자, 잘못된 상자 경고, Programmable 이미터, 입자 스크립트 Self, User 근원 Self, 입자 스크립트
// 역할 오류.
namespace plume_emitter_properties_host_tests_file {

using namespace rocks;
using namespace rocks::plume_compiler_test;
using namespace rocks::plume_compiler_test::port_runtime_test;

namespace {

constexpr StringView PortType = "EmitterPropertiesPort";
constexpr StringView MemberPin = "Emitter";
constexpr StringView EmitterC = "C";
constexpr usize SlotA = 0;
constexpr usize SlotB = 1;
constexpr usize SlotC = 2;
constexpr usize EmitterCount = 3;
constexpr uint32 Axes = 3;
constexpr double AssetExtent = 10.0;
constexpr float BoxLow = -4.0f;
constexpr float BoxHigh = 6.0f;
constexpr float OtherLow = -1.0f;
constexpr float OtherHigh = 2.0f;
constexpr double ApiLow = -30.0;
constexpr double ApiHigh = 40.0;
constexpr int32 SettleFrames = 2;
constexpr StringView ResolveTemplate =
    "Plume port {Class} of system {System} could not resolve emitter binding {Mode} {Name}; its "
    "functions return defaults";
constexpr StringView IllFormedTemplate =
    "Plume port SetFixedBounds of system {System} got ill-formed bounds; the call is ignored";
constexpr StringView ProgrammableTemplate =
    "Emitter {Name} in system {System} uses programmable bounds but nothing sets them; set fixed "
    "bounds on the system";
constexpr int32 NoOpenParticleUpdate = -1;
// 근원을 찾지 못했을 때의 번호다.
constexpr int32 NoSource = -1;
// VM bool 값이다(참 −1, 거짓 0).
constexpr int32 VmTrue = -1;
constexpr int32 VmFalse = 0;
// User 값 넷(Execute·Valid·Min·Max)과 User 포트 선언 하나다.
constexpr usize UserValueCount = 4;
constexpr usize UserDeclCountWithPort = UserValueCount + 1;

// 시스템 갱신 읽기 Input 이름과 그 결합(Other)이다.
struct ReadPort {
    StringView input;
    StringView emitter;
};

constexpr ReadPort OtherA{"EPA", "a"};
constexpr ReadPort OtherB{"EPB", "B"};
constexpr ReadPort OtherC{"EPC", "C"};
constexpr ReadPort Missing{"EPM", "Missing"};
constexpr ReadPort ReadPorts[] = {OtherA, OtherB, OtherC, Missing};
constexpr usize ReadCount = sizeof(ReadPorts) / sizeof(ReadPorts[0]);
constexpr StringView SelfInput = "EPS";
constexpr StringView ParticleSelfInput = "EPP";
constexpr StringView UserPort = "User.EP";

PlumeTypeId PortTypeId() noexcept {
    auto found = PlumeTypeRegistry::Find(PortType);
    Need(static_cast<bool>(found), "EmitterPropertiesPort is not registered");
    return found.Value();
}

// 시스템 그래프의 포트 Input 노드 하나다(이름 → 노드).
struct SystemPortNode {
    StringView input;
    Guid node;
};

// 시스템 그래프 포트 Input 이름 수 상한이다(읽기 넷 — ReadPorts).
constexpr usize MaxSystemPorts = ReadCount;

// 이미터 셋과 시스템 그래프다. 시스템 갱신은 EmitterRef 앞에서 A·B·C·없는 이름을 읽고, A 이미터
// 갱신은 Self 포트로 SetFixedBounds(User.Execute·User.Valid·User.Min·User.Max)를 부른다.
struct PropertiesScene {
    // openParticleSlot 이미터의 입자 갱신 사슬은 시험이 잇는다(역할 오류·입자 Self 시험).
    explicit PropertiesScene(PortScriptEnv& environment,
                             int32 openParticleSlot = NoOpenParticleUpdate) noexcept
        : env(environment), a(environment), b(environment), c(environment), doc(environment) {
        b.Pass(b.emitterUpdate);
        c.Pass(c.emitterUpdate);
        SystemEmitterDoc* const emitters[] = {&a, &b, &c};
        for (usize slot = 0; slot < EmitterCount; ++slot) {
            SystemEmitterDoc& emitter = *emitters[slot];
            emitter.Pass(emitter.emitterSpawn);
            emitter.Pass(emitter.particleSpawn);
            if (static_cast<int32>(slot) != openParticleSlot) {
                emitter.Pass(emitter.particleUpdate);
            }
        }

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

    // graph front 사슬에 port → function → set{targets}를 더한다(출력 핀 이름 = 서술 출력 이름).
    void Read(ScriptDoc& graph, RuntimeFront& front, Guid port, StringView function,
              std::initializer_list<ScriptPin> targets,
              std::initializer_list<StringView> outputs) noexcept {
        const Guid call = PortCall(graph, PortTypeId(), function);
        const Guid set = graph.MapSet(targets);
        graph.Connect(port, "Output", call, MemberPin);
        const StringView* output = outputs.begin();
        for (const ScriptPin& target : targets) {
            graph.Connect(call, *output, set, target.name);
            ++output;
        }

        graph.Connect(front.node, front.pin, set, "Source");
        front = RuntimeFront{set, "Dest"};
    }

    // 시스템 갱신의 input 이름 포트 Input 노드다. 이름마다 하나만 만든다: Input 노드마다 근원이
    // 따로라(PUD251 — 둘째부터 이름 끝에 #2) 같은 이름을 다시 만들면 근원이 늘고 이름이 바뀐다.
    Guid SystemPort(StringView input) noexcept {
        for (usize index = 0; index < systemPortCount; ++index) {
            if (systemPorts[index].input == input) {
                return systemPorts[index].node;
            }
        }

        Need(systemPortCount < MaxSystemPorts, "too many system port inputs");
        const Guid node = PortInput(doc, input, PortType);
        systemPorts[systemPortCount++] = SystemPortNode{input, node};
        return node;
    }

    void ReadLocalSpace(StringView input, StringView target) noexcept {
        const Guid port = SystemPort(input);
        Read(doc, updateFront, port, "GetLocalSpace", {{target, "bool"}}, {"IsLocalSpace"});
    }

    void ReadUserLocalSpace(StringView target) noexcept {
        const Guid get = doc.MapGet({{UserPort, PortType}});
        doc.Connect(updateMap, "Output", get, "Source");
        const Guid call = PortCall(doc, PortTypeId(), "GetLocalSpace");
        const Guid set = doc.MapSet({{target, "bool"}});
        doc.Connect(get, UserPort, call, MemberPin);
        doc.Connect(call, "IsLocalSpace", set, target);
        doc.Connect(updateFront.node, updateFront.pin, set, "Source");
        updateFront = RuntimeFront{set, "Dest"};
    }

    // function(GetBounds·GetFixedBounds) → System.{prefix}Valid·Min·Max.
    void ReadBounds(StringView input, StringView function, StringView valid, StringView minimum,
                    StringView maximum) noexcept {
        const Guid port = SystemPort(input);
        Read(doc, updateFront, port, function,
             {{valid, "bool"}, {minimum, "vec3"}, {maximum, "vec3"}},
             {"Valid", "Local Min", "Local Max"});
    }

    // A 이미터 갱신: map → get{User.*} → SetFixedBounds(exec) → 출력.
    void WriteSelfBounds() noexcept {
        Guid node;
        StringView pin;
        a.Front(a.emitterUpdate, node, pin);
        const Guid port = PortInput(a.doc, SelfInput, PortType);
        const Guid get = a.doc.MapGet({{"User.Execute", "bool"},
                                       {"User.Valid", "bool"},
                                       {"User.Min", "vec3"},
                                       {"User.Max", "vec3"}});
        a.doc.Connect(a.map, "Output", get, "Source");
        const Guid call = PortCall(a.doc, PortTypeId(), "SetFixedBounds");
        a.doc.Connect(port, "Output", call, MemberPin);
        a.doc.Connect(get, "User.Execute", call, "Execute");
        a.doc.Connect(get, "User.Valid", call, "Valid");
        a.doc.Connect(get, "User.Min", call, "Local Min");
        a.doc.Connect(get, "User.Max", call, "Local Max");
        a.doc.Connect(node, pin, call, "Source");
        a.doc.Connect(call, "Dest", a.emitterUpdate, "Source");
        selfWritten = true;
    }

    // 시스템 갱신: get{User.*} → input 포트의 SetFixedBounds(exec)(Other 결합 — 꺼진 C 칸 쓰기).
    void WriteOtherBounds(StringView input) noexcept {
        const Guid port = SystemPort(input);
        const Guid get = doc.MapGet({{"User.Execute", "bool"},
                                     {"User.Valid", "bool"},
                                     {"User.Min", "vec3"},
                                     {"User.Max", "vec3"}});
        doc.Connect(updateMap, "Output", get, "Source");
        const Guid call = PortCall(doc, PortTypeId(), "SetFixedBounds");
        doc.Connect(port, "Output", call, MemberPin);
        doc.Connect(get, "User.Execute", call, "Execute");
        doc.Connect(get, "User.Valid", call, "Valid");
        doc.Connect(get, "User.Min", call, "Local Min");
        doc.Connect(get, "User.Max", call, "Local Max");
        doc.Connect(updateFront.node, updateFront.pin, call, "Source");
        updateFront = RuntimeFront{call, "Dest"};
    }

    // A 입자 갱신: map → Self 포트 GetLocalSpace → set{Particles.Local} → 출력.
    void ReadParticleSelf() noexcept {
        Guid node;
        StringView pin;
        a.Front(a.particleUpdate, node, pin);
        const Guid port = PortInput(a.doc, ParticleSelfInput, PortType);
        const Guid call = PortCall(a.doc, PortTypeId(), "GetLocalSpace");
        const Guid set = a.doc.MapSet({{"Particles.Local", "bool"}});
        a.doc.Connect(port, "Output", call, MemberPin);
        a.doc.Connect(call, "IsLocalSpace", set, "Particles.Local");
        a.doc.Connect(node, pin, set, "Source");
        a.doc.Connect(set, "Dest", a.particleUpdate, "Source");
    }

    PlumeSystemCompileRequest Request(PlumeSystemCompileEmitter (&emitters)[EmitterCount],
                                      Span<const PlumeUserParameterDecl> users) noexcept {
        if (!selfWritten) {
            a.Pass(a.emitterUpdate);
        }

        StageChain(doc, spawnFront.node, spawnFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(SlotA), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(SlotB), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(SlotC), PlumeScriptRole::EmitterSpawn)},
                   spawn);
        StageChain(doc, updateFront.node, updateFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(SlotA), PlumeScriptRole::EmitterUpdate),
                    StageEmitterRef(doc, StageEmitterId(SlotB), PlumeScriptRole::EmitterUpdate),
                    StageEmitterRef(doc, StageEmitterId(SlotC), PlumeScriptRole::EmitterUpdate)},
                   update);
        doc.Canonicalize();
        emitters[SlotA] = a.Entry(SlotA, SystemEmitterA);
        emitters[SlotA].localSpace = true;
        emitters[SlotB] = b.Entry(SlotB, SystemEmitterB);
        emitters[SlotC] = c.Entry(SlotC, EmitterC);
        emitters[SlotC].enabled = false;
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = Span<const PlumeSystemCompileEmitter>(emitters, EmitterCount);
        request.userParameters = users;
        return request;
    }

    PortScriptEnv& env;
    SystemEmitterDoc a;
    SystemEmitterDoc b;
    SystemEmitterDoc c;
    ScriptDoc doc;
    Guid spawn;
    Guid updateMap;
    Guid update;
    RuntimeFront spawnFront;
    RuntimeFront updateFront;
    bool selfWritten = false;
    SystemPortNode systemPorts[MaxSystemPorts];
    usize systemPortCount = 0;
};

// 시험 Registry의 포트 객체 하나와 그 실행 객체다(객체는 Registry가 가진다 — 끝에 지운다).
struct PortObject {
    RootRef<EmitterPropertiesPort> root;
    UniquePtr<PlumePortRuntime> runtime;
};

// mode·emitterName 결합의 포트 객체를 만들고 실행 객체를 만든다.
PortObject MakePortObject(PortScriptEnv& env, PlumeEmitterBindingMode mode,
                          StringView emitterName) noexcept {
    ObjectRegistry& registry = env.objects;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto made =
        registry.NewObject<EmitterPropertiesPort>(access, TypeIdOf<EmitterPropertiesPort>());
    Need(static_cast<bool>(made), "emitter properties port object failed");
    PortObject object;
    object.root = Move(made.Value());
    auto writable = registry.ResolveForWrite<EmitterPropertiesPort>(access, object.root.Handle());
    Need(static_cast<bool>(writable), "emitter properties port write failed");
    auto pointer = writable.Value().Get();
    Need(static_cast<bool>(pointer), "emitter properties port pointer failed");
    EmitterPropertiesPort& port = *pointer.Value();
    port.emitterBinding.mode = mode;
    Need(port.emitterBinding.emitterName.TryAssign(emitterName).IsOk(), "emitter name failed");
    auto runtime = port.MakeRuntime(PlumePortRuntimeSource{});
    Need(static_cast<bool>(runtime), "emitter properties port runtime failed");
    object.runtime = Move(runtime.Value());
    return object;
}

// 포트 객체를 Registry에서 지운다(실행 객체는 그대로 — 묶음보다 오래 살아야 한다).
void DiscardPortObject(PortScriptEnv& env, PortObject& object) noexcept {
    if (!object.root.IsValid()) {
        return;
    }

    const ObjectHandle handle = object.root.Handle();
    object.root.Reset();
    ObjectRegistry& registry = env.objects;
    CHECK(static_cast<bool>(registry.Discard(registry.OwnerAccess(), handle)));
}

// 장면 하나의 컴파일 결과·실행 객체·호스트다.
struct PropertiesRun {
    PropertiesRun(PortScriptEnv& environment, PropertiesScene& scene, bool withUserPort) noexcept
        : env(environment), bytes(environment.allocator), host(RuntimeRun::HostSettings({})) {
        Need(RegisterPlumeTypes(env.modules).IsOk(), "Plume object types did not register");
        for (usize index = 0; index < ReadCount; ++index) {
            reads[index] =
                MakePortObject(env, PlumeEmitterBindingMode::Other, ReadPorts[index].emitter);
        }

        self = MakePortObject(env, PlumeEmitterBindingMode::Self, StringView());
        particleSelf = MakePortObject(env, PlumeEmitterBindingMode::Self, StringView());
        userSelf = MakePortObject(env, PlumeEmitterBindingMode::Self, StringView());
        const PlumeUserParameterDecl decls[] = {{env.Intern("User.Execute"), PlumeTypes::Bool},
                                                {env.Intern("User.Valid"), PlumeTypes::Bool},
                                                {env.Intern("User.Min"), PlumeTypes::Vec3},
                                                {env.Intern("User.Max"), PlumeTypes::Vec3},
                                                {env.Intern(UserPort), PortTypeId()}};
        PlumeSystemCompileEmitter emitters[EmitterCount];
        const usize declCount = withUserPort ? UserDeclCountWithPort : UserValueCount;
        auto compiled = CompilePlumeSystem(
            scene.Request(emitters, Span<const PlumeUserParameterDecl>(decls, declCount)));
        Need(static_cast<bool>(compiled) && compiled.Value().succeeded,
             "emitter properties compile failed");
        Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled.Value(), bytes)),
             "emitter properties write failed");
        Need(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)),
             "emitter properties read failed");
        PickRuntimes();
        for (usize index = 0; index < EmitterCount; ++index) {
            emitterSettings[index].boundsMode = PlumeBoundsMode::Fixed;
            emitterSettings[index].fixedBounds =
                PlumeBounds::FromMinMax(Vec3d::Splat(-AssetExtent), Vec3d::Splat(AssetExtent));
        }

        emitterSettings[SlotA].localSpace = true;
    }

    ~PropertiesRun() {
        // Registry 객체만 여기서 지운다. 실행 객체는 멤버 차례상 호스트(묶음)보다 오래 산다.
        for (PortObject& read : reads) {
            DiscardPortObject(env, read);
        }

        DiscardPortObject(env, self);
        DiscardPortObject(env, particleSelf);
        DiscardPortObject(env, userSelf);
    }

    // 원소 이름(Input 노드 이름)이 input으로 끝나는 근원의 실행 객체를 고른다.
    void PickRuntimes() noexcept {
        table.count = data.portSources.Size();
        Need(table.count <= RuntimeMaxSources, "too many port sources");
        for (usize index = 0; index < table.count; ++index) {
            const PlumeCompiledPortSourceData& source = data.portSources[index];
            if (source.kind == PlumePortSourceKind::User) {
                continue;
            }

            const PlumeCompiledScriptData* script = PlumeCompiledScriptAt(data, source.script);
            Need(script != nullptr, "port source script is missing");
            const StringView name = script->ports[static_cast<usize>(source.element)].name.View();
            if (name.EndsWith(SelfInput)) {
                table.entries[index] = self.runtime.Get();
                continue;
            }

            if (name.EndsWith(ParticleSelfInput)) {
                table.entries[index] = particleSelf.runtime.Get();
                continue;
            }

            for (usize read = 0; read < ReadCount; ++read) {
                if (name.EndsWith(ReadPorts[read].input)) {
                    table.entries[index] = reads[read].runtime.Get();
                }
            }

            Need(table.entries[index] != nullptr, "port source has no runtime");
        }
    }

    PlumeSystemBatch& Batch() noexcept {
        if (batch == nullptr) {
            PlumeSystemSimSettings settings;
            settings.compiled = &data;
            settings.randomSeed = RuntimeSystemSeed;
            settings.emitters = Span<const PlumeEmitterSimSettings>(emitterSettings, EmitterCount);
            settings.ports = table.View();
            settings.userParameters = DefaultUsers();
            auto added = host.AddSystem(settings);
            Need(static_cast<bool>(added), "emitter properties batch failed");
            batch = added.Value();
        }

        return *batch;
    }

    Span<const PlumeSimUserParameter> DefaultUsers() noexcept {
        users[0] = {"User.Execute", PlumeTypes::Bool, Bytes(&trueValue), {}};
        users[1] = {"User.Valid", PlumeTypes::Bool, Bytes(&trueValue), {}};
        users[2] = {"User.Min", PlumeTypes::Vec3, BytesOf(boxLow), {}};
        users[3] = {"User.Max", PlumeTypes::Vec3, BytesOf(boxHigh), {}};
        return Span<const PlumeSimUserParameter>(users, UserValueCount);
    }

    static Span<const uint8> Bytes(const int32* value) noexcept {
        return Span<const uint8>(reinterpret_cast<const uint8*>(value), sizeof(*value));
    }

    static Span<const uint8> BytesOf(const float (&value)[Axes]) noexcept {
        return Span<const uint8>(reinterpret_cast<const uint8*>(value), sizeof(value));
    }

    PlumeSystemInstance* Add(bool withUserPort = false) noexcept {
        PlumeInstanceSimSettings settings;
        const PlumePortRuntime* userPorts[] = {userSelf.runtime.Get()};
        if (withUserPort) {
            settings.userPorts = Span<const PlumePortRuntime* const>(userPorts, 1);
        }

        auto added = Batch().AddInstance(settings);
        Need(static_cast<bool>(added), "emitter properties AddInstance failed");
        return added.Value();
    }

    void Tick() noexcept {
        Need(static_cast<bool>(host.Tick(RuntimeDelta)), "emitter properties tick failed");
    }

    // 원소 이름이 input으로 끝나는 첫 근원 번호다(없으면 −1).
    int32 SourceOf(StringView input) const noexcept {
        for (usize index = 0; index < data.portSources.Size(); ++index) {
            const PlumeCompiledPortSourceData& source = data.portSources[index];
            const PlumeCompiledScriptData* script = PlumeCompiledScriptAt(data, source.script);
            if (source.kind != PlumePortSourceKind::User && script != nullptr &&
                script->ports[static_cast<usize>(source.element)].name.View().EndsWith(input)) {
                return static_cast<int32>(index);
            }
        }

        return NoSource;
    }

    // 인스턴스 System 값 성분이다(bool·int는 int 열, float·vec3는 float 열).
    int32 SystemInt(const PlumeSystemInstance& instance, StringView name) const noexcept {
        const PlumeDataSetVariable variable = Variable(name);
        const PlumeInstanceDataRow at = instance.InstanceDataRow();
        Need(at.buffer != nullptr, "instance has no data row");
        return at.buffer->Int32Component(variable.int32Start)[at.row];
    }

    float SystemFloat(const PlumeSystemInstance& instance, StringView name,
                      uint32 axis) const noexcept {
        const PlumeDataSetVariable variable = Variable(name);
        const PlumeInstanceDataRow at = instance.InstanceDataRow();
        Need(at.buffer != nullptr, "instance has no data row");
        return at.buffer->FloatComponent(variable.floatStart + axis)[at.row];
    }

    PlumeDataSetVariable Variable(StringView name) const noexcept {
        auto found = data.instanceLayout.FindVariable(name);
        Need(static_cast<bool>(found), "instance variable is missing");
        return data.instanceLayout.Variable(found.Value());
    }

    PortScriptEnv& env;
    Array<uint8> bytes;
    PlumeCompiledSystemData data;
    PlumeEmitterSimSettings emitterSettings[EmitterCount];
    PortObject reads[ReadCount];
    PortObject self;
    PortObject particleSelf;
    PortObject userSelf;
    RuntimeTable table;
    PlumeSimUserParameter users[UserValueCount];
    int32 trueValue = VmTrue;
    float boxLow[Axes] = {BoxLow, BoxLow, BoxLow};
    float boxHigh[Axes] = {BoxHigh, BoxHigh, BoxHigh};
    PlumeSimulationHost host;
    PlumeSystemBatch* batch = nullptr;
};

bool SameBox(const PlumeBounds& bounds, double low, double high) noexcept {
    return bounds.valid && bounds.min == Vec3d::Splat(low) && bounds.max == Vec3d::Splat(high);
}

Result<void> SetBox(PlumeSystemInstance& instance, float low, float high) noexcept {
    if (auto set = instance.Users().SetVec3("User.Min", Vec3::Splat(low)); !set) {
        return set;
    }

    return instance.Users().SetVec3("User.Max", Vec3::Splat(high));
}

void FullScene(PropertiesScene& scene) noexcept {
    scene.ReadLocalSpace(OtherA.input, "System.ALocal");
    scene.ReadLocalSpace(OtherB.input, "System.BLocal");
    scene.ReadLocalSpace(Missing.input, "System.MLocal");
    scene.ReadBounds(OtherA.input, "GetBounds", "System.AValid", "System.AMin", "System.AMax");
    scene.ReadBounds(OtherA.input, "GetFixedBounds", "System.FValid", "System.FMin", "System.FMax");
    scene.ReadBounds(OtherC.input, "GetBounds", "System.CValid", "System.CMin", "System.CMax");
    scene.WriteOtherBounds(OtherC.input);
    scene.ReadBounds(OtherC.input, "GetFixedBounds", "System.CFValid", "System.CFMin",
                     "System.CFMax");
    scene.WriteSelfBounds();
}

} // namespace

TEST(PlumeEmitterPropertiesPort_HostReads) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortScriptEnv env;
    PropertiesScene scene(env);
    FullScene(scene);
    PropertiesRun run(env, scene, false);
    PlumeSystemInstance* instance = run.Add();
    // 첫 프레임: 이미터 경계는 아직 계산 전(무효), Other "a"는 대소문자 무시로 A, 없는 이름은
    // 기본값.
    run.Tick();
    CHECK(run.SystemInt(*instance, "System.ALocal") == VmTrue);
    CHECK(run.SystemInt(*instance, "System.BLocal") == VmFalse);
    CHECK(run.SystemInt(*instance, "System.MLocal") == VmFalse);
    CHECK(run.SystemInt(*instance, "System.AValid") == VmFalse);
    // 꺼진 C도 Other로 풀려 시스템 갱신의 SetFixedBounds가 C 칸에 쓰고, 뒤 GetFixedBounds가 같은
    // 프레임에 읽는다.
    CHECK(run.SystemInt(*instance, "System.CFValid") == VmTrue);
    for (uint32 axis = 0; axis < Axes; ++axis) {
        CHECK(run.SystemFloat(*instance, "System.CFMin", axis) == BoxLow);
        CHECK(run.SystemFloat(*instance, "System.CFMax", axis) == BoxHigh);
    }

    CHECK(logs.Count(LogLevel::Warning, ResolveTemplate) == 1);

    // 다음 프레임: A의 경계는 지난 프레임 Self SetFixedBounds 상자(우선순위 1), 실행 고정 경계도
    // 그 상자다. 꺼진 C는 풀리지만 경계가 무효다.
    run.Tick();
    CHECK(SameBox(instance->Emitter(SlotA).Bounds(), BoxLow, BoxHigh));
    CHECK(run.SystemInt(*instance, "System.AValid") == VmTrue);
    CHECK(run.SystemInt(*instance, "System.FValid") == VmTrue);
    for (uint32 axis = 0; axis < Axes; ++axis) {
        CHECK(run.SystemFloat(*instance, "System.AMin", axis) == BoxLow);
        CHECK(run.SystemFloat(*instance, "System.AMax", axis) == BoxHigh);
        CHECK(run.SystemFloat(*instance, "System.FMin", axis) == BoxLow);
        CHECK(run.SystemFloat(*instance, "System.FMax", axis) == BoxHigh);
        CHECK(run.SystemFloat(*instance, "System.CMin", axis) == 0.0f);
    }

    CHECK(run.SystemInt(*instance, "System.CValid") == VmFalse);
    // B는 쓰지 않았으므로 자산 고정 경계다.
    CHECK(SameBox(instance->Emitter(SlotB).Bounds(), -AssetExtent, AssetExtent));
    CHECK(logs.Count(LogLevel::Warning, ResolveTemplate) == 1);
}

TEST(PlumeEmitterPropertiesPort_HostWrites) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortScriptEnv env;
    PropertiesScene scene(env);
    FullScene(scene);
    PropertiesRun run(env, scene, false);
    PlumeSystemInstance* first = run.Add();
    PlumeSystemInstance* second = run.Add();
    REQUIRE(SetBox(*second, OtherLow, OtherHigh).IsOk());
    run.Tick();

    // 인스턴스 둘이 같은 묶음에서 다른 상자를 쓰면 각자 자기 칸에만 반영된다.
    CHECK(SameBox(first->Emitter(SlotA).Bounds(), BoxLow, BoxHigh));
    CHECK(SameBox(second->Emitter(SlotA).Bounds(), OtherLow, OtherHigh));

    // Execute 거짓: 쓰지 않는다(지난 값이 남는다).
    REQUIRE(first->Users().SetBool("User.Execute", false).IsOk());
    REQUIRE(SetBox(*first, OtherLow, OtherHigh).IsOk());
    run.Tick();
    CHECK(SameBox(first->Emitter(SlotA).Bounds(), BoxLow, BoxHigh));

    // Valid 거짓: 실행 칸을 지운다(자산 고정 경계로 돌아간다).
    REQUIRE(first->Users().SetBool("User.Execute", true).IsOk());
    REQUIRE(first->Users().SetBool("User.Valid", false).IsOk());
    run.Tick();
    CHECK(SameBox(first->Emitter(SlotA).Bounds(), -AssetExtent, AssetExtent));

    // min > max: 쓰지 않고 경고는 두 프레임에 한 번이다.
    REQUIRE(first->Users().SetBool("User.Valid", true).IsOk());
    REQUIRE(SetBox(*first, BoxHigh, BoxLow).IsOk());
    for (int32 frame = 0; frame < SettleFrames; ++frame) {
        run.Tick();
    }

    CHECK(SameBox(first->Emitter(SlotA).Bounds(), -AssetExtent, AssetExtent));
    // 경고는 근원(포트 원소)마다·초기화마다 한 번이다: 같은 User.Min·Max를 읽는 SetFixedBounds
    // 근원이 둘(A 이미터 갱신의 Self, 시스템 갱신의 Other C)이라 first 인스턴스에서 두 번이다.
    constexpr usize IllFormedSources = 2;
    CHECK(logs.Count(LogLevel::Warning, IllFormedTemplate) == IllFormedSources);
}

TEST(PlumeEmitterPropertiesPort_HostTwoSlots) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortScriptEnv env;
    PropertiesScene scene(env);
    FullScene(scene);
    PropertiesRun run(env, scene, false);
    PlumeSystemInstance* withApi = run.Add();
    PlumeSystemInstance* vmOnly = run.Add();
    const PlumeBounds api = PlumeBounds::FromMinMax(Vec3d::Splat(ApiLow), Vec3d::Splat(ApiHigh));
    REQUIRE(withApi->SetEmitterFixedBounds(static_cast<int32>(SlotA), api).IsOk());
    // API 값 뒤에 VM이 그 프레임에 덮어쓴다(UE: VM이 컴포넌트 값을 덮음).
    run.Tick();
    CHECK(SameBox(withApi->Emitter(SlotA).Bounds(), BoxLow, BoxHigh));
    CHECK(SameBox(vmOnly->Emitter(SlotA).Bounds(), BoxLow, BoxHigh));
    // 다음 프레임: GetFixedBounds(실행 칸)도 API 값이 아니라 VM 값이다.
    run.Tick();
    CHECK(run.SystemInt(*withApi, "System.FValid") == VmTrue);
    for (uint32 axis = 0; axis < Axes; ++axis) {
        CHECK(run.SystemFloat(*withApi, "System.FMin", axis) == BoxLow);
        CHECK(run.SystemFloat(*withApi, "System.FMax", axis) == BoxHigh);
    }

    // VM이 지운 뒤 ReInit: API 값은 돌아오고 VM 값만 쓴 인스턴스는 자산 경계다.
    for (PlumeSystemInstance* instance : {withApi, vmOnly}) {
        REQUIRE(instance->Users().SetBool("User.Valid", false).IsOk());
    }

    run.Tick();
    for (PlumeSystemInstance* instance : {withApi, vmOnly}) {
        REQUIRE(instance->Users().SetBool("User.Execute", false).IsOk());
        REQUIRE(instance->Activate(PlumeResetMode::ReInit).IsOk());
    }

    run.Tick();
    CHECK(SameBox(withApi->Emitter(SlotA).Bounds(), ApiLow, ApiHigh));
    CHECK(SameBox(vmOnly->Emitter(SlotA).Bounds(), -AssetExtent, AssetExtent));
    // ReInit 뒤 GetBounds는 새 이미터를 읽는다(첫 프레임은 계산 전 무효 — 옛 포인터가 아님).
    CHECK(run.SystemInt(*withApi, "System.AValid") == VmFalse);
    // GetFixedBounds는 실행 칸(API 값)이다.
    CHECK(run.SystemInt(*withApi, "System.FValid") == VmTrue);
    CHECK(run.SystemFloat(*withApi, "System.FMin", 0) == static_cast<float>(ApiLow));
    run.Tick();
    CHECK(run.SystemInt(*withApi, "System.AValid") == VmTrue);
    // 결합을 다시 풀었으므로 풀이 경고가 초기화마다 다시 남는다(두 인스턴스 × 두 초기화).
    CHECK(logs.Count(LogLevel::Warning, ResolveTemplate) == 4);
}

TEST(PlumeEmitterPropertiesPort_HostProgrammable) {
    // Programmable 이미터는 SetFixedBounds 상자를 경고 없이 쓴다(8.19.4절 우선순위 1). 지우면
    // 쓰는 것이 없으므로 경고가 한 번 남는다(같은 경고 글임을 확인).
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortScriptEnv env;
    PropertiesScene scene(env);
    FullScene(scene);
    PropertiesRun run(env, scene, false);
    run.emitterSettings[SlotA].boundsMode = PlumeBoundsMode::Programmable;
    PlumeSystemInstance* instance = run.Add();
    for (int32 frame = 0; frame < SettleFrames; ++frame) {
        run.Tick();
    }

    CHECK(SameBox(instance->Emitter(SlotA).Bounds(), BoxLow, BoxHigh));
    CHECK(logs.Count(LogLevel::Warning, ProgrammableTemplate) == 0);
    REQUIRE(instance->Users().SetBool("User.Valid", false).IsOk());
    for (int32 frame = 0; frame < SettleFrames; ++frame) {
        run.Tick();
    }

    CHECK(!instance->Emitter(SlotA).Bounds().valid);
    CHECK(logs.Count(LogLevel::Warning, ProgrammableTemplate) == 1);
}

TEST(PlumeEmitterPropertiesPort_HostParticleSelf) {
    // A 입자 스크립트의 Self는 그 원소의 sourceEmitter(= A)로 푼다 — 시스템에 합쳐진 이미터
    // 스크립트의 Self, Other "a"와 같은 slot이다. 풀리므로 경고가 없다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortScriptEnv env;
    PropertiesScene scene(env, static_cast<int32>(SlotA));
    scene.ReadParticleSelf();
    scene.ReadLocalSpace(OtherA.input, "System.ALocal");
    scene.WriteSelfBounds();
    PropertiesRun run(env, scene, false);
    const int32 particle = run.SourceOf(ParticleSelfInput);
    const int32 emitter = run.SourceOf(SelfInput);
    const int32 other = run.SourceOf(OtherA.input);
    REQUIRE((particle != NoSource && emitter != NoSource && other != NoSource));
    const PlumeCompiledSystemData& data = run.data;
    CHECK(PlumeResolveEmitterBinding(PlumeEmitterBindingMode::Self, StringView(), data,
                                     static_cast<uint32>(particle)) == static_cast<int32>(SlotA));
    CHECK(PlumeResolveEmitterBinding(PlumeEmitterBindingMode::Self, StringView(), data,
                                     static_cast<uint32>(emitter)) == static_cast<int32>(SlotA));
    CHECK(PlumeResolveEmitterBinding(PlumeEmitterBindingMode::Other, OtherA.emitter, data,
                                     static_cast<uint32>(other)) == static_cast<int32>(SlotA));
    PlumeSystemInstance* instance = run.Add();
    run.Tick();
    CHECK(run.SystemInt(*instance, "System.ALocal") == VmTrue);
    CHECK(logs.Count(LogLevel::Warning, ResolveTemplate) == 0);
}

TEST(PlumeEmitterPropertiesPort_HostGpuWords) {
    // GPU word(08.31-Pu9g4EmitterPropertiesGpu.ko.md 8.31.3·8.31.7절): tick 뒤 인스턴스 포트
    // 데이터로 부른 WriteGpuWords는 이번 프레임 경계 계산 뒤 값이다. 같은 tick의 시스템 스크립트 VM
    // GetBounds는 지난 프레임(첫 tick은 무효)을 본다(PUD498). User 근원을 Other A로 둔다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortScriptEnv env;
    PropertiesScene scene(env);
    FullScene(scene);
    scene.ReadUserLocalSpace("System.ULocal");
    PropertiesRun run(env, scene, true);
    DiscardPortObject(env, run.userSelf);
    run.userSelf = MakePortObject(env, PlumeEmitterBindingMode::Other, "A");
    PlumeSystemInstance* instance = run.Add(true);
    run.Tick();
    CHECK(run.SystemInt(*instance, "System.AValid") == VmFalse);
    CHECK(run.SystemInt(*instance, "System.ULocal") == VmTrue);
    REQUIRE(SameBox(instance->Emitter(SlotA).Bounds(), BoxLow, BoxHigh));
    auto view = instance->UserPortData(0);
    REQUIRE(static_cast<bool>(view));
    constexpr uint32 Words = 15;
    constexpr uint32 BoundsWord = 1;
    constexpr uint32 FixedBoundsWord = 8;
    uint32 words[Words] = {};
    Array<uint32> data(env.allocator);
    REQUIRE(
        view.Value().runtime->WriteGpuWords(view.Value().data, Span<uint32>(words), data).IsOk());
    CHECK(data.IsEmpty());
    CHECK(words[0] == static_cast<uint32>(VmTrue));
    for (const uint32 first : {BoundsWord, FixedBoundsWord}) {
        CHECK(words[first] == static_cast<uint32>(VmTrue));
        for (uint32 axis = 0; axis < Axes; ++axis) {
            CHECK(words[first + 1 + axis] == platform::BitCast<uint32>(BoxLow));
            CHECK(words[first + 1 + Axes + axis] == platform::BitCast<uint32>(BoxHigh));
        }
    }
}

TEST(PlumeEmitterPropertiesPort_HostUserSelf) {
    // User 근원의 Self는 풀지 못한다(기본값 + 경고). Other는 같은 근원 종류에서도 풀린다(9.12.3절).
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortScriptEnv env;
    PropertiesScene scene(env);
    scene.ReadUserLocalSpace("System.ULocal");
    scene.ReadLocalSpace(OtherA.input, "System.ALocal");
    PropertiesRun run(env, scene, true);
    PlumeSystemInstance* instance = run.Add(true);
    run.Tick();
    CHECK(run.SystemInt(*instance, "System.ULocal") == VmFalse);
    CHECK(run.SystemInt(*instance, "System.ALocal") == VmTrue);
    CHECK(logs.Count(LogLevel::Warning, ResolveTemplate) == 1);
}

TEST(PlumeEmitterPropertiesPort_ParticleRole) {
    // SetFixedBounds는 이미터·시스템 단계만이다(입자 스크립트에서 부르면 역할 오류).
    PortScriptEnv env;
    PropertiesScene scene(env, static_cast<int32>(SlotB));
    const Guid port = PortInput(scene.b.doc, SelfInput, PortType);
    const Guid call = PortCall(scene.b.doc, PortTypeId(), "SetFixedBounds");
    scene.b.doc.Connect(port, "Output", call, MemberPin);
    scene.b.doc.Connect(scene.b.map, "Output", call, "Source");
    scene.b.doc.Connect(call, "Dest", scene.b.particleUpdate, "Source");
    PlumeSystemCompileEmitter emitters[EmitterCount];
    auto compiled =
        CompilePlumeSystem(scene.Request(emitters, Span<const PlumeUserParameterDecl>()));
    REQUIRE(static_cast<bool>(compiled));
    CHECK(!compiled.Value().succeeded);
    bool roleError = false;
    for (const PlumeCompileMessage& message : compiled.Value().messages) {
        roleError =
            roleError || (message.code == PlumeCompileMessageCode::PortFunctionRoleUnsupported &&
                          message.subject.View() == "SetFixedBounds");
    }

    CHECK(roleError);
}

} // namespace plume_emitter_properties_host_tests_file
