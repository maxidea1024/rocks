#include "PlumePortRuntimeRig.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleReadPort.h>
#include <Plume/ParticleReadPort.generated.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeEmitterBindingMode.h>
#include <Plume/PlumeEmitterBindingResolve.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeInterpolatedSpawnMode.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeScriptExecutionMode.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompileMessage.h>
#include <PlumeCompiler/PlumeCompileMessageCode.h>
#include <PlumeCompiler/PlumeSystemCompileEventHandler.h>
#include <PlumeCompiler/PlumeSystemCompiler.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <TestSupport/Test.h>

// PU8f5 ParticleRead 포트 호스트 실행 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.16-Pu8f5ParticleRead.ko.md 9.16.11절): 읽는 이미터 B(slot 0)가 영속 ID 이미터 A(slot 1)를 입자
// 갱신에서 By Index·By ID로 읽는다(의존이 A를 먼저 돌린다). 꺼진 C(slot 2)·없는 이름·Self·시스템
// 갱신 읽기, 수·생성 ID·ID 표, 실패 행, 경고와 다시 초기화, 압축(half) 속성, 죽은 입자 ID, 생성이
// 죽인 행, 보간 생성, 순환 의존을 본다.
namespace plume_particle_read_host_tests_file {

using namespace rocks;
using namespace rocks::plume_compiler_test;
using namespace rocks::plume_compiler_test::port_runtime_test;

namespace {

constexpr StringView ReadType = "ParticleReadPort";
constexpr StringView MemberPin = "Particle Reader";
constexpr StringView AttributeKey = "Attribute";
constexpr StringView EmitterReader = "B";
constexpr StringView EmitterSource = "A";
constexpr StringView EmitterOff = "C";
constexpr usize SlotB = 0;
constexpr usize SlotA = 1;
constexpr usize SlotC = 2;
constexpr usize EmitterCount = 3;
constexpr int32 SpawnA = 2;
constexpr int32 SpawnB = 5;
// 생성이 1행을 죽이는 장면의 A 생성 수다(0·2행이 남는다).
constexpr int32 SpawnKillCount = 3;
constexpr int32 SpawnKillSurvivors = 2;
constexpr int32 VmTrue = -1;
constexpr int32 VmFalse = 0;
constexpr int32 NoIndex = -1;
// 생성이 죽이는 장면의 Select 값(DataInstance.Alive)이다.
constexpr int32 SpawnAlive = 1;
constexpr int32 SpawnDead = 0;
// Get ID At Spawn Index가 읽는 첫 생성 행이다.
constexpr int32 FirstSpawnIndex = 0;
// ID 표 밖 ID index다.
constexpr int32 FarIdIndex = 1 << 20;
constexpr int32 NoSource = -1;
constexpr uint32 QuatW = 3;

// A 생성이 쓰는 값이다(Particles.I는 Engine.ExecIndex). 압축(half)이면 시험이 A 열에서 읽은
// half 값과 견준다(0.6 같은 값은 half로 정확하지 않다 — 양쪽이 같은 half를 읽는다).
constexpr float ValueFloat = 1.5f;
constexpr float ValueVec2[] = {2.0f, 3.0f};
constexpr float ValueVec3[] = {4.0f, 5.0f, 6.0f};
constexpr float ValuePosition[] = {7.0f, 8.0f, 9.0f};
constexpr float ValueVec4[] = {1.0f, 2.0f, 3.0f, 4.0f};
constexpr float ValueColor[] = {0.25f, 0.5f, 0.75f, 0.5f};
constexpr float ValueQuat[] = {0.0f, 0.0f, 0.6f, 0.8f};

constexpr StringView ResolveTemplate =
    "Plume port {Class} of system {System} could not resolve emitter binding {Mode} {Name}; its "
    "functions return defaults";
constexpr StringView DisabledTemplate =
    "Plume port {Class} of system {System} reads emitter {Emitter}, which is disabled; its "
    "functions return defaults";
constexpr StringView NoNameTemplate = "Plume port {Class} function {Function} of system {System} "
                                      "has no attribute name; it returns defaults";
constexpr StringView UnreadableTemplate =
    "Plume port {Class} function {Function} of system {System} could not read attribute "
    "{Attribute} of emitter {Emitter}; check that the attribute is named correctly";
constexpr StringView AlternateTemplate =
    "Plume port {Class} function {Function} of system {System} reads vec3 attribute {Attribute} "
    "of emitter {Emitter} as a position";
constexpr StringView IdsTemplate =
    "Plume port {Class} function {Function} of system {System} needs persistent IDs on emitter "
    "{Emitter}; it returns defaults";

PlumeTypeId ReadTypeId() noexcept {
    auto found = PlumeTypeRegistry::Find(ReadType);
    Need(static_cast<bool>(found), "ParticleReadPort is not registered");
    return found.Value();
}

// 포트 Input 이름과 결합이다(근원마다 실행 객체 하나).
struct ReadPort {
    StringView input;
    PlumeEmitterBindingMode mode;
    StringView emitter;
};

constexpr ReadPort OtherA{"PA", PlumeEmitterBindingMode::Other, "A"};
constexpr ReadPort OtherA2{"PA2", PlumeEmitterBindingMode::Other, "a"};
constexpr ReadPort SelfB{"PSB", PlumeEmitterBindingMode::Self, ""};
constexpr ReadPort OtherC{"PC", PlumeEmitterBindingMode::Other, "C"};
constexpr ReadPort Missing{"PM", PlumeEmitterBindingMode::Other, "Missing"};
constexpr ReadPort SelfA{"PSA", PlumeEmitterBindingMode::Self, ""};
constexpr ReadPort SystemA{"SYA", PlumeEmitterBindingMode::Other, "A"};
constexpr ReadPort OtherB{"PB", PlumeEmitterBindingMode::Other, "B"};
constexpr ReadPort ReadPorts[] = {OtherA, OtherA2, SelfB, OtherC, Missing, SelfA, SystemA, OtherB};
constexpr usize ReadPortCount = sizeof(ReadPorts) / sizeof(ReadPorts[0]);

// 값 타입이다(성분 수·int 열·기본값).
enum class ValueKind : uint8 {
    Int,
    Bool,
    Float,
    Vec2,
    Vec3,
    Position,
    Vec4,
    Color,
    Quat,
    Id
};

constexpr uint32 Components(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Int:
    case ValueKind::Bool:
    case ValueKind::Float:
        return 1;
    case ValueKind::Vec2:
    case ValueKind::Id:
        return 2;
    case ValueKind::Vec3:
    case ValueKind::Position:
        return 3;
    case ValueKind::Vec4:
    case ValueKind::Color:
    case ValueKind::Quat:
        return 4;
    }

    return 0;
}

constexpr bool IntKind(ValueKind kind) noexcept {
    return kind == ValueKind::Int || kind == ValueKind::Bool || kind == ValueKind::Id;
}

constexpr StringView TypeName(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Int:
        return "int";
    case ValueKind::Bool:
        return "bool";
    case ValueKind::Float:
        return "float";
    case ValueKind::Vec2:
        return "vec2";
    case ValueKind::Vec3:
        return "vec3";
    case ValueKind::Position:
        return "position";
    case ValueKind::Vec4:
        return "vec4";
    case ValueKind::Color:
        return "color";
    case ValueKind::Quat:
        return "quat";
    case ValueKind::Id:
        return "id";
    }

    return StringView();
}

// 읽지 못한 행의 성분 값이다(9.16.5절 — color 흰색, quat 항등, id (−1, −1), 나머지 0).
constexpr float DefaultFloat(ValueKind kind, uint32 component) noexcept {
    if (kind == ValueKind::Color) {
        return 1.0f;
    }

    return kind == ValueKind::Quat && component == QuatW ? 1.0f : 0.0f;
}

constexpr int32 DefaultInt(ValueKind kind) noexcept {
    return kind == ValueKind::Id ? NoIndex : 0;
}

// B 입자 갱신의 속성 읽기 하나다: function(Attribute = attribute)의 Valid·Value를 B의
// target Valid·target에 쓴다. 기대값은 A의 Particles.{attribute} 열이다.
struct ReadCase {
    StringView function;
    StringView attribute;
    // A의 원 속성 이름이다(Particles. + attribute).
    StringView source;
    StringView target;
    StringView targetValid;
    ValueKind kind;
    bool byId;
};

constexpr ReadCase ReadCases[] = {
    {"Get Int By Index", "I", "Particles.I", "Particles.RI", "Particles.RIValid", ValueKind::Int,
     false},
    {"Get Bool By Index", "Bo", "Particles.Bo", "Particles.RBo", "Particles.RBoValid",
     ValueKind::Bool, false},
    {"Get Float By Index", "F", "Particles.F", "Particles.RF", "Particles.RFValid",
     ValueKind::Float, false},
    {"Get Vector 2D By Index", "V2", "Particles.V2", "Particles.RV2", "Particles.RV2Valid",
     ValueKind::Vec2, false},
    {"Get Vector By Index", "V3", "Particles.V3", "Particles.RV3", "Particles.RV3Valid",
     ValueKind::Vec3, false},
    // Vector 함수는 position 속성을 읽는다.
    {"Get Vector By Index", "P", "Particles.P", "Particles.RVP", "Particles.RVPValid",
     ValueKind::Vec3, false},
    {"Get Vector 4 By Index", "V4", "Particles.V4", "Particles.RV4", "Particles.RV4Valid",
     ValueKind::Vec4, false},
    {"Get Position By Index", "P", "Particles.P", "Particles.RP", "Particles.RPValid",
     ValueKind::Position, false},
    // position 함수의 vec3 속성은 읽고 경고한다(PUD324 — 압축이면 halfVec3라 경고 없음).
    {"Get Position By Index", "V3", "Particles.V3", "Particles.RPV", "Particles.RPVValid",
     ValueKind::Position, false},
    {"Get Color By Index", "C", "Particles.C", "Particles.RC", "Particles.RCValid",
     ValueKind::Color, false},
    {"Get Quaternion By Index", "Q", "Particles.Q", "Particles.RQ", "Particles.RQValid",
     ValueKind::Quat, false},
    {"Get ID By Index", "ID", "Particles.ID", "Particles.RID", "Particles.RIDValid", ValueKind::Id,
     false},
    {"Get Int By ID", "I", "Particles.I", "Particles.SI", "Particles.SIValid", ValueKind::Int,
     true},
    {"Get Bool By ID", "Bo", "Particles.Bo", "Particles.SBo", "Particles.SBoValid", ValueKind::Bool,
     true},
    {"Get Float By ID", "F", "Particles.F", "Particles.SF", "Particles.SFValid", ValueKind::Float,
     true},
    {"Get Vector 2D By ID", "V2", "Particles.V2", "Particles.SV2", "Particles.SV2Valid",
     ValueKind::Vec2, true},
    {"Get Vector By ID", "V3", "Particles.V3", "Particles.SV3", "Particles.SV3Valid",
     ValueKind::Vec3, true},
    {"Get Position By ID", "P", "Particles.P", "Particles.SP", "Particles.SPValid",
     ValueKind::Position, true},
    {"Get Vector 4 By ID", "V4", "Particles.V4", "Particles.SV4", "Particles.SV4Valid",
     ValueKind::Vec4, true},
    {"Get Color By ID", "C", "Particles.C", "Particles.SC", "Particles.SCValid", ValueKind::Color,
     true},
    {"Get Quaternion By ID", "Q", "Particles.Q", "Particles.SQ", "Particles.SQValid",
     ValueKind::Quat, true},
    {"Get ID By ID", "ID", "Particles.ID", "Particles.SID", "Particles.SIDValid", ValueKind::Id,
     true},
};

// 장면 바꿀 자리다.
struct SceneOptions {
    bool compress = false;
    // A 입자 갱신이 모든 입자를 버린다(죽은 입자 ID 시험).
    bool killA = false;
    // A 생성이 1행을 버린다(생성 수 SpawnKillCount — 생성 수가 남은 행만 센다).
    bool spawnKills = false;
    PlumeInterpolatedSpawnMode interpolation = PlumeInterpolatedSpawnMode::NoInterpolation;
    // A 입자 갱신이 B를 읽는다(서로 의존 — 한쪽이 지난 프레임).
    bool cycle = false;
    // A 입자 갱신이 Hit 이벤트를 쓰고, B 처리기(SpawnedParticles)가 Self(B) 수·생성 수를 읽는다.
    bool eventSelf = false;
};

// 이미터 B·A·C와 시스템 그래프다. 시험이 B·A 입자 갱신과 시스템 갱신 사슬에 읽기를 더하고
// Request가 사슬을 닫는다.
struct ReadScene {
    ReadScene(PortScriptEnv& environment, const SceneOptions& sceneOptions) noexcept
        : env(environment), options(sceneOptions), b(environment), a(environment), c(environment),
          doc(environment) {
        b.Pass(b.emitterSpawn);
        a.Pass(a.emitterSpawn);
        c.Pass(c.emitterSpawn);
        c.Pass(c.emitterUpdate);
        c.Pass(c.particleSpawn);
        c.Pass(c.particleUpdate);

        SpawnEvery(b, SpawnB);
        SpawnEvery(a, options.spawnKills ? SpawnKillCount : SpawnA);
        b.Pass(b.particleSpawn);
        WriteSourceAttributes();
        bIndex = ExecIndex(b);
        bUpdate = RuntimeFront{b.map, "Output"};
        aUpdate = RuntimeFront{a.map, "Output"};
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

    // 이미터 갱신이 프레임마다 count개를 만든다.
    static void SpawnEvery(SystemEmitterDoc& emitter, int32 count) noexcept {
        Guid node;
        StringView pin;
        emitter.Front(emitter.emitterUpdate, node, pin);
        const Guid info = emitter.doc.MapSet({{"Emitter.Info", PlumeSpawnInfoTypeName}});
        emitter.doc.SetValue(info, "Emitter.Info", SpawnInfoBytes(count));
        emitter.doc.Connect(node, pin, info, "Source");
        emitter.doc.Connect(info, "Dest", emitter.emitterUpdate, "Source");
    }

    static Guid ExecIndex(SystemEmitterDoc& emitter) noexcept {
        const Guid get = emitter.doc.MapGet({{"Engine.ExecIndex", "int"}});
        emitter.doc.Connect(emitter.map, "Output", get, "Source");
        return get;
    }

    // A 생성: I = Engine.ExecIndex, 나머지는 상수다. spawnKills면 Alive = Select(ExecIndex){0: 참,
    // 1: 거짓}(2행부터는 첫 경우).
    void WriteSourceAttributes() noexcept {
        ScriptDoc& graph = a.doc;
        const Guid index = ExecIndex(a);
        const Guid set = graph.MapSet({{"Particles.I", "int"},
                                       {"Particles.Bo", "bool"},
                                       {"Particles.F", "float"},
                                       {"Particles.V2", "vec2"},
                                       {"Particles.V3", "vec3"},
                                       {"Particles.P", "position"},
                                       {"Particles.V4", "vec4"},
                                       {"Particles.C", "color"},
                                       {"Particles.Q", "quat"}});
        graph.Connect(index, "Engine.ExecIndex", set, "Particles.I");
        graph.SetValue(set, "Particles.Bo", IntBytes({VmTrue}));
        graph.SetValue(set, "Particles.F", FloatBytes({ValueFloat}));
        graph.SetValue(set, "Particles.V2", FloatBytes({ValueVec2[0], ValueVec2[1]}));
        graph.SetValue(set, "Particles.V3", FloatBytes({ValueVec3[0], ValueVec3[1], ValueVec3[2]}));
        graph.SetValue(set, "Particles.P",
                       FloatBytes({ValuePosition[0], ValuePosition[1], ValuePosition[2]}));
        graph.SetValue(set, "Particles.V4",
                       FloatBytes({ValueVec4[0], ValueVec4[1], ValueVec4[2], ValueVec4[3]}));
        graph.SetValue(set, "Particles.C",
                       FloatBytes({ValueColor[0], ValueColor[1], ValueColor[2], ValueColor[3]}));
        graph.SetValue(set, "Particles.Q",
                       FloatBytes({ValueQuat[0], ValueQuat[1], ValueQuat[2], ValueQuat[3]}));
        graph.Connect(a.map, "Output", set, "Source");
        Guid front = set;
        if (options.spawnKills) {
            PlumeSelectNodeProperties select(env.allocator);
            env.Pins(select.outputs, {{"Value", "bool"}});
            const Guid choose = graph.Add(PlumeNodeKind::Select, select);
            const Guid alive = graph.MapSet({{"DataInstance.Alive", "bool"}});
            graph.Connect(index, "Engine.ExecIndex", choose, "Selector");
            // 0행은 살고 1행은 죽는다(2행부터는 첫 경우 — 산다).
            graph.SetValue(choose, "Value if 0", IntBytes({SpawnAlive}));
            graph.SetValue(choose, "Value if 1", IntBytes({SpawnDead}));
            graph.Connect(choose, "Value", alive, "DataInstance.Alive");
            graph.Connect(set, "Dest", alive, "Source");
            front = alive;
        }

        if (options.cycle) {
            // A 생성이 B 수를 읽는다(첫 프레임에는 B가 아직 돌지 않은 빈 원천).
            RuntimeFront spawnRead{front, "Dest"};
            Read(graph, spawnRead, OtherB, "Get Num Particles", false, {}, {}, {}, {},
                 {{"Particles.BSpawnNum", "int"}}, {"Num Particles"});
            front = spawnRead.node;
        }

        graph.Connect(front, "Dest", a.particleSpawn, "Source");
    }

    // 포트 Input 노드다(이름마다 하나 — Input 노드마다 근원이 따로다, PUD251).
    Guid Port(ScriptDoc& graph, const ReadPort& port) noexcept {
        for (usize index = 0; index < portCount; ++index) {
            if (ports[index].input == port.input) {
                return portNodes[index];
            }
        }

        Need(portCount < ReadPortCount, "too many read ports");
        ports[portCount] = port;
        portNodes[portCount] = PortInput(graph, port.input, ReadType);
        return portNodes[portCount++];
    }

    // graph front 사슬에 port의 function(attributed면 Attribute = attribute) 호출을 더한다.
    // fromPin이 있으면 from(fromPin)을 inputPin에 잇고(없으면 시험이 핀 값을 둔다), outputs를
    // set{targets}에 쓴다. 호출 노드다.
    Guid Read(ScriptDoc& graph, RuntimeFront& front, const ReadPort& port, StringView function,
              bool attributed, StringView attribute, StringView inputPin, Guid from,
              StringView fromPin, std::initializer_list<ScriptPin> targets,
              std::initializer_list<StringView> outputs) noexcept {
        const Guid call = attributed
                              ? PortCall(graph, ReadTypeId(), function, {{AttributeKey, attribute}})
                              : PortCall(graph, ReadTypeId(), function);
        graph.Connect(Port(graph, port), "Output", call, MemberPin);
        if (!fromPin.IsEmpty()) {
            graph.Connect(from, fromPin, call, inputPin);
        }

        const Guid set = graph.MapSet(targets);
        const StringView* output = outputs.begin();
        for (const ScriptPin& target : targets) {
            graph.Connect(call, *output, set, target.name);
            ++output;
        }

        graph.Connect(front.node, front.pin, set, "Source");
        front = RuntimeFront{set, "Dest"};
        return call;
    }

    // B 갱신에서 A를 By Index(Engine.ExecIndex)·By ID(Get ID By Index의 ID)로 읽는 22개다.
    void ReadValues() noexcept {
        const ReadCase& idCase = ReadCases[IdCase()];
        idCall = ReadValue(idCase);
        for (const ReadCase& read : ReadCases) {
            if (&read != &idCase) {
                (void)ReadValue(read);
            }
        }
    }

    static usize IdCase() noexcept {
        for (usize index = 0; index < sizeof(ReadCases) / sizeof(ReadCases[0]); ++index) {
            if (ReadCases[index].kind == ValueKind::Id && !ReadCases[index].byId) {
                return index;
            }
        }

        platform::Fatal("the read cases have no ID by index");
    }

    Guid ReadValue(const ReadCase& read) noexcept {
        const StringView type = TypeName(read.kind);
        return Read(b.doc, bUpdate, OtherA, read.function, true, read.attribute,
                    read.byId ? "Particle ID" : "Particle Index", read.byId ? idCall : bIndex,
                    read.byId ? "Value" : "Engine.ExecIndex",
                    {{read.targetValid, "bool"}, {read.target, type}}, {"Valid", "Value"});
    }

    // B 갱신에서 A의 수·생성 ID·ID 표, 둘째 근원, 꺼진 C, 없는 이름, B Self, 실패 행을 읽는다.
    void ReadCounts() noexcept {
        Read(b.doc, bUpdate, OtherA, "Get Num Particles", false, {}, {}, {}, {},
             {{"Particles.NumA", "int"}}, {"Num Particles"});
        Read(b.doc, bUpdate, OtherA, "Get Num Spawned Particles", false, {}, {}, {}, {},
             {{"Particles.SpawnedA", "int"}}, {"Num Spawned"});
        const Guid first =
            Read(b.doc, bUpdate, OtherA, "Get ID At Spawn Index", false, {}, "Spawn Index", {}, {},
                 {{"Particles.Spawn0Valid", "bool"}, {"Particles.Spawn0", "id"}}, {"Valid", "ID"});
        b.doc.SetValue(first, "Spawn Index", IntBytes({FirstSpawnIndex}));
        const Guid far = Read(
            b.doc, bUpdate, OtherA, "Get ID At Spawn Index", false, {}, "Spawn Index", {}, {},
            {{"Particles.SpawnFarValid", "bool"}, {"Particles.SpawnFar", "id"}}, {"Valid", "ID"});
        b.doc.SetValue(far, "Spawn Index", IntBytes({SpawnA * 2}));
        Read(b.doc, bUpdate, OtherA, "Get Particle Index", false, {}, "Particle ID", idCall,
             "Value", {{"Particles.PIndex", "int"}}, {"Index"});
        Read(b.doc, bUpdate, OtherA, "Get Particle Index From ID Table", false, {},
             "ID Table Index", bIndex, "Engine.ExecIndex",
             {{"Particles.TValid", "bool"}, {"Particles.TIndex", "int"}},
             {"Valid", "Particle Index"});
        const Guid farId =
            Read(b.doc, bUpdate, OtherA, "Get Int By ID", true, "I", "Particle ID", {}, {},
                 {{"Particles.FarValid", "bool"}, {"Particles.Far", "int"}}, {"Valid", "Value"});
        b.doc.SetValue(farId, "Particle ID", IntBytes({FarIdIndex, 0}));
        Read(b.doc, bUpdate, OtherA2, "Get Num Particles", false, {}, {}, {}, {},
             {{"Particles.NumA2", "int"}}, {"Num Particles"});
        Read(b.doc, bUpdate, OtherC, "GetLocalSpace", false, {}, {}, {}, {},
             {{"Particles.CLocal", "bool"}}, {"IsLocalSpace"});
        Read(b.doc, bUpdate, OtherC, "Get Num Particles", false, {}, {}, {}, {},
             {{"Particles.CNum", "int"}}, {"Num Particles"});
        Read(b.doc, bUpdate, Missing, "Get Num Particles", false, {}, {}, {}, {},
             {{"Particles.MNum", "int"}}, {"Num Particles"});
        Read(b.doc, bUpdate, SelfB, "Get Num Particles", false, {}, {}, {}, {},
             {{"Particles.SelfNum", "int"}}, {"Num Particles"});
        // B는 영속 ID가 없다: By ID는 경고 하나와 기본값이다.
        Read(b.doc, bUpdate, SelfB, "Get Int By ID", true, "RI", "Particle ID", idCall, "Value",
             {{"Particles.SelfIdValid", "bool"}}, {"Valid"});
    }

    // 경고만 내는 읽기다(빈 속성 이름·없는 속성·타입 불일치).
    void ReadWarnings() noexcept {
        Read(b.doc, bUpdate, OtherA, "Get Float By Index", true, "", "Particle Index", bIndex,
             "Engine.ExecIndex", {{"Particles.EmptyValid", "bool"}}, {"Valid"});
        Read(b.doc, bUpdate, OtherA, "Get Float By Index", true, "Nope", "Particle Index", bIndex,
             "Engine.ExecIndex", {{"Particles.NopeValid", "bool"}}, {"Valid"});
        Read(b.doc, bUpdate, OtherA, "Get Int By Index", true, "F", "Particle Index", bIndex,
             "Engine.ExecIndex", {{"Particles.MismatchValid", "bool"}}, {"Valid"});
    }

    // A 갱신 Self 읽기(지난 프레임 수, 갱신의 생성 ID는 수 0)와 시스템 갱신 Other A 읽기다.
    void ReadSelfAndSystem() noexcept {
        Read(a.doc, aUpdate, SelfA, "Get Num Particles", false, {}, {}, {}, {},
             {{"Particles.SelfNum", "int"}}, {"Num Particles"});
        const Guid spawned =
            Read(a.doc, aUpdate, SelfA, "Get ID At Spawn Index", false, {}, "Spawn Index", {}, {},
                 {{"Particles.SpawnValid", "bool"}}, {"Valid"});
        a.doc.SetValue(spawned, "Spawn Index", IntBytes({FirstSpawnIndex}));
        Read(doc, updateFront, SystemA, "Get Num Particles", false, {}, {}, {}, {},
             {{"System.ANum", "int"}}, {"Num Particles"});
    }

    // A 입자 갱신 사슬에 Hit 이벤트 쓰기를, B에 그 이벤트의 처리기(입자마다 하나 생성)를 둔다.
    // 처리기 스크립트가 B Self 수·생성 수를 읽는다.
    void EventSelfHandler() noexcept {
        const Guid write =
            a.doc.Event(PlumeNodeKind::WriteEvent, RuntimeEventName, {{"Value", "float"}});
        a.doc.SetValue(write, "Value", FloatBytes({RuntimeEventPayload}));
        a.doc.Connect(aUpdate.node, aUpdate.pin, write, "Source");
        aUpdate = RuntimeFront{write, "Dest"};
        const Guid handlerId{RuntimeHandlerHigh, RuntimeHandlerLow};
        const Guid output = b.doc.Output(PlumeScriptRole::ParticleEvent, handlerId);
        RuntimeFront front{b.map, "Output"};
        Read(b.doc, front, SelfB, "Get Num Particles", false, {}, {}, {}, {},
             {{"Particles.EventNum", "int"}}, {"Num Particles"});
        Read(b.doc, front, SelfB, "Get Num Spawned Particles", false, {}, {}, {}, {},
             {{"Particles.EventSpawned", "int"}}, {"Num Spawned"});
        b.doc.Connect(front.node, front.pin, output, "Source");
        handler.id = handlerId;
        handler.output = output;
        handler.mode = PlumeScriptExecutionMode::SpawnedParticles;
        handler.sourceEmitterId = StageEmitterId(SlotA);
        handler.sourceEventName = env.Intern(RuntimeEventName);
        handler.spawnNumber = RuntimeHandlerSpawn;
    }

    // B 갱신: 지난 프레임에 저장한 ID(Particles.PrevId)로 A를 읽고 이번 행의 ID를 저장한다.
    void ReadPrevious() noexcept {
        const Guid get = b.doc.MapGet({{"Particles.PrevId", "id"}});
        b.doc.Connect(b.map, "Output", get, "Source");
        Read(b.doc, bUpdate, OtherA, "Get Int By ID", true, "I", "Particle ID", get,
             "Particles.PrevId", {{"Particles.DeadValid", "bool"}}, {"Valid"});
        const Guid set = b.doc.MapSet({{"Particles.PrevId", "id"}});
        b.doc.Connect(idCall, "Value", set, "Particles.PrevId");
        b.doc.Connect(bUpdate.node, bUpdate.pin, set, "Source");
        bUpdate = RuntimeFront{set, "Dest"};
    }

    PlumeSystemCompileRequest Request(PlumeSystemCompileEmitter (&emitters)[EmitterCount],
                                      Span<const PlumeUserParameterDecl> users) noexcept {
        if (options.cycle) {
            Read(a.doc, aUpdate, OtherB, "Get Num Particles", false, {}, {}, {}, {},
                 {{"Particles.BNum", "int"}}, {"Num Particles"});
        }

        if (options.eventSelf) {
            EventSelfHandler();
        }

        if (options.killA) {
            const Guid alive = a.doc.MapSet({{"DataInstance.Alive", "bool"}});
            a.doc.SetValue(alive, "DataInstance.Alive", IntBytes({VmFalse}));
            a.doc.Connect(aUpdate.node, aUpdate.pin, alive, "Source");
            aUpdate = RuntimeFront{alive, "Dest"};
        }

        b.doc.Connect(bUpdate.node, bUpdate.pin, b.particleUpdate, "Source");
        a.doc.Connect(aUpdate.node, aUpdate.pin, a.particleUpdate, "Source");
        StageChain(doc, spawnFront.node, spawnFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(SlotB), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(SlotA), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(SlotC), PlumeScriptRole::EmitterSpawn)},
                   spawn);
        StageChain(doc, updateFront.node, updateFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(SlotB), PlumeScriptRole::EmitterUpdate),
                    StageEmitterRef(doc, StageEmitterId(SlotA), PlumeScriptRole::EmitterUpdate),
                    StageEmitterRef(doc, StageEmitterId(SlotC), PlumeScriptRole::EmitterUpdate)},
                   update);
        doc.Canonicalize();
        emitters[SlotB] = b.Entry(SlotB, EmitterReader);
        emitters[SlotA] = a.Entry(SlotA, EmitterSource);
        emitters[SlotA].persistentIds = true;
        emitters[SlotA].interpolatedSpawn = options.interpolation;
        emitters[SlotC] = c.Entry(SlotC, EmitterOff);
        emitters[SlotC].enabled = false;
        emitters[SlotC].localSpace = true;
        // 읽는 쪽이 원천에 의존한다(쿠킹이 EmitterDependencies로 채우는 칸 — 9.10.8절).
        dependsOnA = StageEmitterId(SlotA);
        dependsOnB = StageEmitterId(SlotB);
        emitters[SlotB].emitterDependencies = Span<const Guid>(&dependsOnA, 1);
        if (options.cycle) {
            emitters[SlotA].emitterDependencies = Span<const Guid>(&dependsOnB, 1);
        }

        if (options.eventSelf) {
            emitters[SlotB].eventHandlers = Span<const PlumeSystemCompileEventHandler>(&handler, 1);
        }

        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = Span<const PlumeSystemCompileEmitter>(emitters, EmitterCount);
        request.userParameters = users;
        request.compressAttributes = options.compress;
        return request;
    }

    PortScriptEnv& env;
    SceneOptions options;
    SystemEmitterDoc b;
    SystemEmitterDoc a;
    SystemEmitterDoc c;
    ScriptDoc doc;
    Guid spawn;
    Guid updateMap;
    Guid update;
    Guid bIndex;
    Guid idCall;
    Guid dependsOnA;
    Guid dependsOnB;
    PlumeSystemCompileEventHandler handler;
    RuntimeFront spawnFront;
    RuntimeFront updateFront;
    RuntimeFront bUpdate;
    RuntimeFront aUpdate;
    ReadPort ports[ReadPortCount] = {};
    Guid portNodes[ReadPortCount];
    usize portCount = 0;
};

// 시험 Registry의 포트 객체 하나와 그 실행 객체다(객체는 Registry가 가진다 — 끝에 지운다).
struct ReadObject {
    RootRef<ParticleReadPort> root;
    UniquePtr<PlumePortRuntime> runtime;
};

ReadObject MakeReadObject(PortScriptEnv& env, const ReadPort& binding) noexcept {
    ObjectRegistry& registry = env.objects;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto made = registry.NewObject<ParticleReadPort>(access, TypeIdOf<ParticleReadPort>());
    Need(static_cast<bool>(made), "particle read port object failed");
    ReadObject object;
    object.root = Move(made.Value());
    auto writable = registry.ResolveForWrite<ParticleReadPort>(access, object.root.Handle());
    Need(static_cast<bool>(writable), "particle read port write failed");
    auto pointer = writable.Value().Get();
    Need(static_cast<bool>(pointer), "particle read port pointer failed");
    ParticleReadPort& port = *pointer.Value();
    port.emitterBinding.mode = binding.mode;
    Need(port.emitterBinding.emitterName.TryAssign(binding.emitter).IsOk(), "emitter name failed");
    auto runtime = port.MakeRuntime(PlumePortRuntimeSource{});
    Need(static_cast<bool>(runtime), "particle read port runtime failed");
    object.runtime = Move(runtime.Value());
    return object;
}

// 장면 하나의 컴파일 결과·실행 객체·호스트다.
struct ReadRun {
    ReadRun(PortScriptEnv& environment, ReadScene& scene) noexcept
        : env(environment), bytes(environment.allocator), host(RuntimeRun::HostSettings({})) {
        Need(RegisterPlumeTypes(env.modules).IsOk(), "Plume object types did not register");
        for (usize index = 0; index < ReadPortCount; ++index) {
            objects[index] = MakeReadObject(env, ReadPorts[index]);
        }

        PlumeSystemCompileEmitter emitters[EmitterCount];
        auto compiled =
            CompilePlumeSystem(scene.Request(emitters, Span<const PlumeUserParameterDecl>()));
        Need(static_cast<bool>(compiled) && compiled.Value().succeeded,
             "particle read host compile failed");
        Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled.Value(), bytes)),
             "particle read host write failed");
        Need(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)),
             "particle read host read failed");
        PickRuntimes();
        emitterSettings[SlotA].interpolatedSpawn = scene.options.interpolation;
        emitterSettings[SlotC].localSpace = true;
    }

    ~ReadRun() {
        // Registry 객체만 여기서 지운다. 실행 객체는 멤버 차례상 호스트(묶음)보다 오래 산다.
        ObjectRegistry& registry = env.objects;
        for (ReadObject& object : objects) {
            const ObjectHandle handle = object.root.Handle();
            object.root.Reset();
            CHECK(static_cast<bool>(registry.Discard(registry.OwnerAccess(), handle)));
        }
    }

    // 원소 이름(Input 노드 이름)이 input으로 끝나는 근원의 실행 객체를 고른다.
    void PickRuntimes() noexcept {
        table.count = data.portSources.Size();
        Need(table.count <= RuntimeMaxSources, "too many port sources");
        for (usize index = 0; index < table.count; ++index) {
            const PlumeCompiledPortSourceData& source = data.portSources[index];
            const PlumeCompiledScriptData* script = PlumeCompiledScriptAt(data, source.script);
            Need(script != nullptr, "port source script is missing");
            const StringView name = script->ports[static_cast<usize>(source.element)].name.View();
            for (usize read = 0; read < ReadPortCount; ++read) {
                if (name.EndsWith(ReadPorts[read].input)) {
                    table.entries[index] = objects[read].runtime.Get();
                }
            }

            Need(table.entries[index] != nullptr, "port source has no runtime");
        }
    }

    PlumeSystemInstance* Add() noexcept {
        if (batch == nullptr) {
            PlumeSystemSimSettings settings;
            settings.compiled = &data;
            settings.randomSeed = RuntimeSystemSeed;
            settings.emitters = Span<const PlumeEmitterSimSettings>(emitterSettings, EmitterCount);
            settings.ports = table.View();
            auto added = host.AddSystem(settings);
            Need(static_cast<bool>(added), "particle read batch failed");
            batch = added.Value();
        }

        auto added = batch->AddInstance(PlumeInstanceSimSettings{});
        Need(static_cast<bool>(added), "particle read AddInstance failed");
        return added.Value();
    }

    void Tick() noexcept {
        Need(static_cast<bool>(host.Tick(RuntimeDelta)), "particle read tick failed");
    }

    // 이미터 slot 입자 name 속성의 변수와 저장 타입 layout이다.
    PlumeDataSetVariable Variable(usize slot, StringView name) const noexcept {
        const PlumeDataSetLayout& layout = data.emitters[slot].particleLayout;
        auto found = layout.FindVariable(name);
        Need(static_cast<bool>(found), "particle variable is missing");
        return layout.Variable(found.Value());
    }

    static const ParticleBuffer& Buffer(const PlumeSystemInstance& instance, usize slot) noexcept {
        const ParticleBuffer* buffer = instance.Emitter(slot).Particles().CurrentData();
        Need(buffer != nullptr, "particle buffer is missing");
        return *buffer;
    }

    // 성분 값이다(half 저장은 float로).
    float Float(const PlumeSystemInstance& instance, usize slot, StringView name, uint32 component,
                int32 row) const noexcept {
        const PlumeDataSetVariable variable = Variable(slot, name);
        const PlumeTypeLayout* type = PlumeTypeRegistry::Layout(variable.type);
        Need(type != nullptr, "particle variable type is unknown");
        const ParticleBuffer& buffer = Buffer(instance, slot);
        if (!type->halfOffsets.IsEmpty()) {
            return Float16::FromBits(buffer.HalfComponent(variable.halfStart + component)[row])
                .ToFloat();
        }

        return buffer.FloatComponent(variable.floatStart + component)[row];
    }

    int32 Int(const PlumeSystemInstance& instance, usize slot, StringView name, uint32 component,
              int32 row) const noexcept {
        const PlumeDataSetVariable variable = Variable(slot, name);
        return Buffer(instance, slot).Int32Component(variable.int32Start + component)[row];
    }

    int32 SystemInt(const PlumeSystemInstance& instance, StringView name) const noexcept {
        auto found = data.instanceLayout.FindVariable(name);
        Need(static_cast<bool>(found), "instance variable is missing");
        const PlumeInstanceDataRow at = instance.InstanceDataRow();
        Need(at.buffer != nullptr, "instance has no data row");
        return at.buffer->Int32Component(
            data.instanceLayout.Variable(found.Value()).int32Start)[at.row];
    }

    // 원소 이름이 input으로 끝나는 근원 번호다(없으면 −1).
    int32 SourceOf(StringView input) const noexcept {
        for (usize index = 0; index < data.portSources.Size(); ++index) {
            const PlumeCompiledPortSourceData& source = data.portSources[index];
            const PlumeCompiledScriptData* script = PlumeCompiledScriptAt(data, source.script);
            if (script != nullptr &&
                script->ports[static_cast<usize>(source.element)].name.View().EndsWith(input)) {
                return static_cast<int32>(index);
            }
        }

        return NoSource;
    }

    PortScriptEnv& env;
    Array<uint8> bytes;
    PlumeCompiledSystemData data;
    PlumeEmitterSimSettings emitterSettings[EmitterCount];
    ReadObject objects[ReadPortCount];
    RuntimeTable table;
    PlumeSimulationHost host;
    PlumeSystemBatch* batch = nullptr;
};

// B 행 row의 읽기 read가 A 행 source(−1이면 읽지 못함)와 맞는가.
bool MatchesRead(const ReadRun& run, const PlumeSystemInstance& instance, const ReadCase& read,
                 int32 row, int32 source) noexcept {
    const int32 valid = run.Int(instance, SlotB, read.targetValid, 0, row);
    if (valid != (source >= 0 ? VmTrue : VmFalse)) {
        return false;
    }

    for (uint32 component = 0; component < Components(read.kind); ++component) {
        if (IntKind(read.kind)) {
            const int32 got = run.Int(instance, SlotB, read.target, component, row);
            const int32 want = source >= 0
                                   ? run.Int(instance, SlotA, read.source, component, source)
                                   : DefaultInt(read.kind);
            if (got != want) {
                return false;
            }
        } else {
            const float got = run.Float(instance, SlotB, read.target, component, row);
            const float want = source >= 0
                                   ? run.Float(instance, SlotA, read.source, component, source)
                                   : DefaultFloat(read.kind, component);
            if (got != want) {
                return false;
            }
        }
    }

    return true;
}

// 근원 경고 수 기대값이다(인스턴스 초기화마다 한 번씩).
struct WarningCounts {
    uint32 resolve = 0;
    uint32 disabled = 0;
    uint32 noName = 0;
    uint32 unreadable = 0;
    uint32 alternate = 0;
    uint32 ids = 0;
};

// 진단 문구 칸 크기다(종류 여섯의 기대·실제 수).
constexpr usize WarningReportBytes = 256;

// 종류마다 수가 같은가. 다르면 기대·실제 수를 실패 문구로 남긴다(어느 종류가 틀렸는지 보인다).
bool SameWarnings(PlumeCompilerTestLogs& logs, const WarningCounts& want) noexcept {
    WarningCounts got;
    got.resolve = logs.Count(LogLevel::Warning, ResolveTemplate);
    got.disabled = logs.Count(LogLevel::Warning, DisabledTemplate);
    got.noName = logs.Count(LogLevel::Warning, NoNameTemplate);
    got.unreadable = logs.Count(LogLevel::Warning, UnreadableTemplate);
    got.alternate = logs.Count(LogLevel::Warning, AlternateTemplate);
    got.ids = logs.Count(LogLevel::Warning, IdsTemplate);
    const bool same = got.resolve == want.resolve && got.disabled == want.disabled &&
                      got.noName == want.noName && got.unreadable == want.unreadable &&
                      got.alternate == want.alternate && got.ids == want.ids;
    if (!same) {
        char buffer[WarningReportBytes] = {};
        FixedStringBuilder report(Span<char>(buffer, WarningReportBytes));
        (void)report.TryAppendFormat(
            "warnings resolve {}/{} disabled {}/{} noName {}/{} unreadable {}/{} alternate {}/{} "
            "ids {}/{} (got/want)",
            got.resolve, want.resolve, got.disabled, want.disabled, got.noName, want.noName,
            got.unreadable, want.unreadable, got.alternate, want.alternate, got.ids, want.ids);
        test::RecordFailure(report.CString(), __FILE__, __LINE__);
    }

    return same;
}

// 전체 장면(값·수·경고·Self·시스템 읽기)이다.
void FullScene(ReadScene& scene) noexcept {
    scene.ReadValues();
    scene.ReadCounts();
    scene.ReadWarnings();
    scene.ReadSelfAndSystem();
}

} // namespace

TEST(PlumeParticleRead_HostValues) {
    for (const bool compress : {false, true}) {
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        PortScriptEnv env;
        SceneOptions options;
        options.compress = compress;
        ReadScene scene(env, options);
        FullScene(scene);
        ReadRun run(env, scene);
        PlumeSystemInstance* instance = run.Add();
        // 첫 프레임: B는 갱신할 입자가 없다(이번 프레임에 만든다). A가 SpawnA개를 만든다.
        run.Tick();
        const int32 firstA = instance->Emitter(SlotA).NumParticles();
        CHECK(firstA == SpawnA);
        REQUIRE(instance->Emitter(SlotB).NumParticles() == SpawnB);
        // 둘째 프레임: B 갱신의 SpawnB행이 A(의존이 먼저 돌림 — 이번 프레임 값)를 읽는다.
        run.Tick();
        const PlumeEmitterInstance& a = instance->Emitter(SlotA);
        const int32 aCount = a.NumParticles();
        REQUIRE(aCount == SpawnA * 2);
        REQUIRE(aCount < SpawnB);
        const ParticleBuffer& aBuffer = ReadRun::Buffer(*instance, SlotA);
        const Span<const int32> table = aBuffer.IdToIndex();
        const Span<const int32> spawnedIds = a.Particles().SpawnedIds();
        REQUIRE(spawnedIds.Size() == static_cast<usize>(SpawnA));
        for (int32 row = 0; row < SpawnB; ++row) {
            const int32 source = row < aCount ? row : NoIndex;
            for (const ReadCase& read : ReadCases) {
                CHECK(MatchesRead(run, *instance, read, row, source));
            }

            CHECK(run.Int(*instance, SlotB, "Particles.NumA", 0, row) == aCount);
            CHECK(run.Int(*instance, SlotB, "Particles.NumA2", 0, row) == aCount);
            CHECK(run.Int(*instance, SlotB, "Particles.SpawnedA", 0, row) == SpawnA);
            CHECK(run.Int(*instance, SlotB, "Particles.Spawn0Valid", 0, row) == VmTrue);
            CHECK(run.Int(*instance, SlotB, "Particles.Spawn0", 0, row) == spawnedIds[0]);
            CHECK(run.Int(*instance, SlotB, "Particles.Spawn0", 1, row) ==
                  a.Particles().AcquireTag());
            // 범위 밖 생성 색인은 (거짓, (0, 0))이다(UE).
            CHECK(run.Int(*instance, SlotB, "Particles.SpawnFarValid", 0, row) == VmFalse);
            CHECK(run.Int(*instance, SlotB, "Particles.SpawnFar", 0, row) == 0);
            CHECK(run.Int(*instance, SlotB, "Particles.SpawnFar", 1, row) == 0);
            CHECK(run.Int(*instance, SlotB, "Particles.PIndex", 0, row) == source);
            const int32 tableIndex =
                static_cast<usize>(row) < table.Size() ? table[static_cast<usize>(row)] : NoIndex;
            CHECK(run.Int(*instance, SlotB, "Particles.TIndex", 0, row) == tableIndex);
            CHECK(run.Int(*instance, SlotB, "Particles.TValid", 0, row) ==
                  (tableIndex != NoIndex ? VmTrue : VmFalse));
            CHECK(run.Int(*instance, SlotB, "Particles.FarValid", 0, row) == VmFalse);
            // 꺼진 C의 GetLocalSpace는 slot의 값이고 나머지는 기본값이다.
            CHECK(run.Int(*instance, SlotB, "Particles.CLocal", 0, row) == VmTrue);
            CHECK(run.Int(*instance, SlotB, "Particles.CNum", 0, row) == 0);
            CHECK(run.Int(*instance, SlotB, "Particles.MNum", 0, row) == 0);
            // B Self는 지난 프레임 버퍼다.
            CHECK(run.Int(*instance, SlotB, "Particles.SelfNum", 0, row) == SpawnB);
            CHECK(run.Int(*instance, SlotB, "Particles.SelfIdValid", 0, row) == VmFalse);
            CHECK(run.Int(*instance, SlotB, "Particles.EmptyValid", 0, row) == VmFalse);
            CHECK(run.Int(*instance, SlotB, "Particles.NopeValid", 0, row) == VmFalse);
            CHECK(run.Int(*instance, SlotB, "Particles.MismatchValid", 0, row) == VmFalse);
        }

        // A 갱신의 Self: 지난 프레임 수, 갱신 중 생성 ID는 없다.
        for (int32 row = 0; row < firstA; ++row) {
            CHECK(run.Int(*instance, SlotA, "Particles.SelfNum", 0, row) == firstA);
            CHECK(run.Int(*instance, SlotA, "Particles.SpawnValid", 0, row) == VmFalse);
        }

        // 시스템 갱신은 이미터보다 먼저 돈다(지난 프레임 A 수).
        CHECK(run.SystemInt(*instance, "System.ANum") == firstA);
        WarningCounts want;
        want.resolve = 1;
        want.disabled = 1;
        want.noName = 1;
        want.unreadable = 2;
        want.alternate = compress ? 0 : 1;
        want.ids = 1;
        CHECK(SameWarnings(logs, want));
        // 다시 초기화하면 경고가 다시 남는다.
        REQUIRE(instance->Activate(PlumeResetMode::ReInit).IsOk());
        run.Tick();
        WarningCounts twice = want;
        twice.resolve *= 2;
        twice.disabled *= 2;
        twice.noName *= 2;
        twice.unreadable *= 2;
        twice.alternate *= 2;
        twice.ids *= 2;
        CHECK(SameWarnings(logs, twice));
    }
}

TEST(PlumeParticleRead_HostDeadIds) {
    // A 갱신이 모든 입자를 버리고 새로 만들면 지난 프레임 ID(같은 index 다른 tag 또는 빈 자리)는
    // 읽지 못한다.
    PortScriptEnv env;
    SceneOptions options;
    options.killA = true;
    ReadScene scene(env, options);
    scene.ReadValues();
    scene.ReadPrevious();
    ReadRun run(env, scene);
    PlumeSystemInstance* instance = run.Add();
    run.Tick();
    run.Tick();
    // 둘째 프레임 B 갱신 행 0..SpawnA−1이 저장한 ID는 둘째 프레임 A ID(그 tag)다.
    const int32 previousTag = instance->Emitter(SlotA).Particles().AcquireTag();
    REQUIRE(instance->Emitter(SlotA).NumParticles() == SpawnA);
    for (int32 row = 0; row < SpawnA; ++row) {
        CHECK(run.Int(*instance, SlotB, "Particles.PrevId", 1, row) == previousTag);
    }

    // 셋째 프레임: A가 그 입자를 모두 버리고 새로 만든다(다른 tag). B는 저장한 ID로 읽지 못하고,
    // 읽은 뒤 PrevId를 이번 프레임 ID로 덮는다.
    run.Tick();
    const int32 tag = instance->Emitter(SlotA).Particles().AcquireTag();
    CHECK(tag != previousTag);
    REQUIRE(instance->Emitter(SlotA).NumParticles() == SpawnA);
    for (int32 row = 0; row < SpawnA; ++row) {
        CHECK(run.Int(*instance, SlotB, "Particles.PrevId", 1, row) == tag);
        CHECK(run.Int(*instance, SlotB, "Particles.DeadValid", 0, row) == VmFalse);
        // 이번 프레임 ID로는 읽는다.
        CHECK(run.Int(*instance, SlotB, "Particles.SIValid", 0, row) == VmTrue);
    }
}

TEST(PlumeParticleRead_HostSpawnKills) {
    // 생성 스크립트가 죽인 행은 생성 수에 들지 않는다(실제로 남은 행 — PUD317).
    PortScriptEnv env;
    SceneOptions options;
    options.spawnKills = true;
    ReadScene scene(env, options);
    scene.ReadValues();
    scene.ReadCounts();
    ReadRun run(env, scene);
    PlumeSystemInstance* instance = run.Add();
    run.Tick();
    run.Tick();
    const PlumeEmitterInstance& a = instance->Emitter(SlotA);
    REQUIRE(a.NumParticles() == SpawnKillSurvivors * 2);
    for (int32 row = 0; row < SpawnB; ++row) {
        CHECK(run.Int(*instance, SlotB, "Particles.SpawnedA", 0, row) == SpawnKillSurvivors);
        CHECK(run.Int(*instance, SlotB, "Particles.NumA", 0, row) == SpawnKillSurvivors * 2);
    }
}

TEST(PlumeParticleRead_HostEventSelf) {
    // 이벤트 처리기 패스의 Self 읽기는 같은 프레임 주 패스 값이다(9.16.5절): 둘째 프레임에 A 입자
    // SpawnA개가 이벤트를 쓰면 B 주 패스의 생성 단계가 SpawnA개를 더 만들고(UE TotalNumSpawned),
    // 처리기 행은 그 뒤 B 수(두 프레임 생성 + 이벤트 생성)와 생성 수(SpawnB + 이벤트 생성)를
    // 읽는다. 주 패스 행은 처리기를 돌지 않는다.
    PortScriptEnv env;
    SceneOptions options;
    options.eventSelf = true;
    ReadScene scene(env, options);
    ReadRun run(env, scene);
    PlumeSystemInstance* instance = run.Add();
    run.Tick();
    REQUIRE(instance->Emitter(SlotB).NumParticles() == SpawnB);
    run.Tick();
    const int32 mainCount = SpawnB * 2;
    const int32 afterMain = mainCount + SpawnA;
    REQUIRE(instance->Emitter(SlotB).NumParticles() == afterMain);
    CHECK(run.Int(*instance, SlotB, "Particles.EventNum", 0, 0) == 0);
    for (int32 row = mainCount; row < afterMain; ++row) {
        CHECK(run.Int(*instance, SlotB, "Particles.EventNum", 0, row) == afterMain);
        CHECK(run.Int(*instance, SlotB, "Particles.EventSpawned", 0, row) == SpawnB + SpawnA);
    }
}

TEST(PlumeParticleRead_HostInterpolatedSpawn) {
    // 보간 생성 원천도 생성 수·생성 ID가 같다(생성 뒤 갱신이 돌아도 이번 프레임 생성).
    for (const PlumeInterpolatedSpawnMode mode :
         {PlumeInterpolatedSpawnMode::RunUpdateScript, PlumeInterpolatedSpawnMode::Interpolation}) {
        PortScriptEnv env;
        SceneOptions options;
        options.interpolation = mode;
        ReadScene scene(env, options);
        scene.ReadValues();
        scene.ReadCounts();
        ReadRun run(env, scene);
        PlumeSystemInstance* instance = run.Add();
        run.Tick();
        run.Tick();
        const PlumeEmitterInstance& a = instance->Emitter(SlotA);
        const Span<const int32> spawnedIds = a.Particles().SpawnedIds();
        REQUIRE(spawnedIds.Size() == static_cast<usize>(SpawnA));
        for (int32 row = 0; row < SpawnB; ++row) {
            CHECK(run.Int(*instance, SlotB, "Particles.SpawnedA", 0, row) == SpawnA);
            CHECK(run.Int(*instance, SlotB, "Particles.Spawn0", 0, row) == spawnedIds[0]);
            CHECK(run.Int(*instance, SlotB, "Particles.Spawn0", 1, row) ==
                  a.Particles().AcquireTag());
        }
    }
}

TEST(PlumeParticleRead_HostCycle) {
    // 서로 읽으면 한쪽은 지난 프레임이다. slot 0(B)부터 DFS가 B → A를 따라가고 A → B는 뒤
    // 간선이라 무시하므로 A가 먼저다(EmitterOrderCycle 경고 — 8.21.3절).
    PortScriptEnv env;
    SceneOptions options;
    options.cycle = true;
    ReadScene scene(env, options);
    scene.ReadValues();
    scene.ReadCounts();
    ReadRun run(env, scene);
    PlumeSystemInstance* instance = run.Add();
    run.Tick();
    run.Tick();
    const int32 aNow = instance->Emitter(SlotA).NumParticles();
    const int32 bNow = instance->Emitter(SlotB).NumParticles();
    REQUIRE((aNow == SpawnA * 2 && bNow == SpawnB * 2));
    const int32 readA = run.Int(*instance, SlotB, "Particles.NumA", 0, 0);
    const int32 readB = run.Int(*instance, SlotA, "Particles.BNum", 0, 0);
    CHECK(readA == aNow);
    CHECK(readB == SpawnB);
    // A가 먼저 도는 첫 프레임의 생성 행은 빈 원천 B(수 0)를, 둘째 프레임의 생성 행은 B의 첫
    // 프레임 수를 읽었다.
    CHECK(run.Int(*instance, SlotA, "Particles.BSpawnNum", 0, 0) == 0);
    CHECK(run.Int(*instance, SlotA, "Particles.BSpawnNum", 0, SpawnA) == SpawnB);
}

TEST(PlumeParticleRead_HostSources) {
    // Self는 원소의 sourceEmitter, 시스템 스크립트의 Other는 이름으로 푼다.
    PortScriptEnv env;
    ReadScene scene(env, SceneOptions{});
    FullScene(scene);
    ReadRun run(env, scene);
    const int32 selfB = run.SourceOf(SelfB.input);
    const int32 selfA = run.SourceOf(SelfA.input);
    const int32 system = run.SourceOf(SystemA.input);
    const int32 first = run.SourceOf(OtherA.input);
    const int32 second = run.SourceOf(OtherA2.input);
    REQUIRE((selfB != NoSource && selfA != NoSource && system != NoSource && first != NoSource &&
             second != NoSource));
    CHECK(first != second);
    CHECK(PlumeResolveEmitterBinding(PlumeEmitterBindingMode::Self, StringView(), run.data,
                                     static_cast<uint32>(selfB)) == static_cast<int32>(SlotB));
    CHECK(PlumeResolveEmitterBinding(PlumeEmitterBindingMode::Self, StringView(), run.data,
                                     static_cast<uint32>(selfA)) == static_cast<int32>(SlotA));
    CHECK(PlumeResolveEmitterBinding(PlumeEmitterBindingMode::Other, SystemA.emitter, run.data,
                                     static_cast<uint32>(system)) == static_cast<int32>(SlotA));
}

TEST(PlumeParticleRead_UserRejected) {
    // ParticleRead는 User 매개변수가 될 수 없다(NoUserParameter — 9.14.4절).
    constexpr StringView UserReaderName = "User.Reader";
    PortScriptEnv env;
    ReadScene scene(env, SceneOptions{});
    const PlumeUserParameterDecl decls[] = {{env.Intern(UserReaderName), ReadTypeId()}};
    PlumeSystemCompileEmitter emitters[EmitterCount];
    auto compiled =
        CompilePlumeSystem(scene.Request(emitters, Span<const PlumeUserParameterDecl>(decls)));
    REQUIRE(static_cast<bool>(compiled));
    CHECK(!compiled.Value().succeeded);
    // 다른 까닭의 실패가 아니라 User 선언 거절이다(9.14.4절 PUD298 — 메시지 하나).
    CHECK(SystemCount(compiled.Value(), PlumeCompileMessageCode::PortUserParameterNotAllowed) == 1);
    bool namesReader = false;
    for (const PlumeCompileMessage& message : compiled.Value().messages) {
        if (message.code == PlumeCompileMessageCode::PortUserParameterNotAllowed) {
            namesReader = message.subject.View() == UserReaderName;
        }
    }

    CHECK(namesReader);
}

} // namespace plume_particle_read_host_tests_file
