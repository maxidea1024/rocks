#include <PlumeTestFixtures/PlumeCollectionTestTable.h>
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSections.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <TestSupport/Test.h>

// PU8c1 포트 근원 풀이 시험이다(9.9.2·9.9.3·9.9.4절 —
// Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md): Node 원소마다 자기 근원과 근원 차례(같은
// 함수를 두 스크립트가 부름 포함), User 근원·묶음·이미터 틀 쓰기, User. 아닌 선언, 인스턴스
// 스크립트의 인스턴스 이름 포트 읽기(Value·Binding 모드 — 스크립트·시스템 수준, 쓰는 곳 없음,
// 소비되지 않는 출력, Local. 그대로, 숫자 인스턴스 속성), 겹침·고리·타입 메시지(수와 위치), 보간
// 생성 공유, 형식 왕복.
namespace rocks::plume_port_source_test {

using namespace plume_compiler_test;

namespace {

constexpr StringView SourcePortType = "PlumeFixturePort";
constexpr StringView SourceOtherType = "PlumeFixtureOtherPort";
// 포트 읽기 결과(Scale)를 받는 시스템·입자 float 이름이다(읽기마다 하나 — 차례대로 쓴다).
constexpr usize SourceSystemFloatCount = 6;
constexpr usize SourceParticleFloatCount = 3;
constexpr StringView SourceSystemFloats[SourceSystemFloatCount] = {
    "System.F0", "System.F1", "System.F2", "System.F3", "System.F4", "System.F5"};
constexpr StringView SourceParticleFloats[SourceParticleFloatCount] = {
    "Particles.X0", "Particles.X1", "Particles.X2"};
// 형식 스크립트 번호다(시스템 생성·갱신, A 입자 생성·갱신 — 근원 script 칸과는 cast해 비교한다).
constexpr usize SourceSystemSpawn = 0;
constexpr usize SourceSystemUpdate = 1;
constexpr usize SourceParticleSpawn = 2;
constexpr usize SourceParticleUpdate = 3;
// 단계 스크립트 시험의 이미터 수(활성 Fire·비활성 Off)다.
constexpr usize SourceStageEmitterCount = 2;

// 단계 사슬의 끝이다(다음 노드의 Source가 node의 pin에 이어진다).
struct SourceFront {
    Guid node;
    StringView pin;
};

// 시스템 생성·갱신·이미터 A 갱신·입자 갱신 사슬을 시험이 채우는 시스템이다. 이미터 A의 이미터
// 생성·입자 생성은 기본 사슬이다. Compile이 사슬을 닫는다(한 번만 부른다).
struct SourceScene {
    explicit SourceScene(PortScriptEnv& environment) noexcept
        : env(environment), emitter(environment), doc(environment), callee(environment) {
        emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        emitter.WriteFloat(emitter.particleSpawn, "Particles.Age", SystemSpawnAge);
        emitterUpdate = SourceFront{emitter.map, "Output"};
        particleUpdate = SourceFront{emitter.map, "Output"};
        spawnMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({0}));
        doc.Connect(spawnMap, "Output", state, "Source");
        spawnFront = SourceFront{state, "Dest"};
        updateMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        update = doc.Output(PlumeScriptRole::SystemUpdate);
        updateFront = SourceFront{updateMap, "Output"};
    }

    SourceFront& Front(bool inSpawn) noexcept {
        return inSpawn ? spawnFront : updateFront;
    }

    // set을 단계 사슬 끝에 잇는다.
    void Append(ScriptDoc& graph, SourceFront& front, Guid set) noexcept {
        graph.Connect(front.node, front.pin, set, "Source");
        front = SourceFront{set, "Dest"};
    }

    // 시스템 생성(inSpawn)·갱신 사슬에 set{name: port 타입} ← port를 더한다.
    void WritePort(bool inSpawn, StringView name, Guid port,
                   StringView type = SourcePortType) noexcept {
        const Guid set = doc.MapSet({{name, type}});
        doc.Connect(port, "Output", set, name);
        Append(doc, Front(inSpawn), set);
    }

    // 시스템 생성·갱신 사슬에 get{name} → Scale → set{System.F<n>}을 더한다. get 노드 id다.
    Guid ReadPort(bool inSpawn, StringView name, StringView type = SourcePortType) noexcept {
        const Guid get = doc.MapGet({{name, type}});
        doc.Connect(inSpawn ? spawnMap : updateMap, "Output", get, "Source");
        ScaleInto(doc, Front(inSpawn), get, name, NextSystemFloat());
        return get;
    }

    // 시스템 생성·갱신 사슬에 get{read} → set{write}(포트 묶음)를 더한다.
    void Forward(bool inSpawn, StringView read, StringView write) noexcept {
        const Guid get = doc.MapGet({{read, SourcePortType}});
        const Guid set = doc.MapSet({{write, SourcePortType}});
        doc.Connect(inSpawn ? spawnMap : updateMap, "Output", get, "Source");
        doc.Connect(get, read, set, write);
        Append(doc, Front(inSpawn), set);
    }

    // 시스템 생성(inSpawn)·갱신 사슬에 함수 Fn 호출(피호출의 노출 안 된 포트 Input Hidden → Scale
    // → Out) → set{System.F<n>}을 더한다. 처음 부를 때 피호출을 만든다.
    void CallHidden(bool inSpawn) noexcept {
        if (!calleeReady) {
            const Guid hidden = PortInput(callee, "Hidden", SourcePortType, false);
            const Guid scale = PortCall(callee, env.ports.port, "Scale");
            const Guid out = FunctionOutput(callee, PlumeScriptRole::Function, {{"Out", "float"}});
            callee.Connect(hidden, "Output", scale, "Fixture");
            callee.Connect(scale, "result", out, "Out");
            scripts.Add(CallScriptId(1), callee);
            calleeReady = true;
        }

        // 호출 이름은 그래프 안에서 고유하다(시스템 그래프는 생성·갱신 단계를 함께 담는다).
        const Guid call = CallNode(doc, inSpawn ? "FnSpawn" : "FnUpdate", CallScriptId(1), {},
                                   {{"Out", "float"}});
        const StringView target = NextSystemFloat();
        const Guid set = doc.MapSet({{target, "float"}});
        doc.Connect(call, "Out", set, target);
        Append(doc, Front(inSpawn), set);
    }

    // 입자 갱신 사슬에 get{name} → Scale → set{Particles.X<n>}을 더한다.
    void ReadParticlePort(StringView name, StringView type = SourcePortType) noexcept {
        const Guid get = emitter.doc.MapGet({{name, type}});
        emitter.doc.Connect(emitter.map, "Output", get, "Source");
        ScaleInto(emitter.doc, particleUpdate, get, name, NextParticleFloat());
    }

    // 입자 갱신 사슬에 포트 Input name → Scale → set{Particles.X<n>}을 더한다.
    void ParticleInput(StringView name) noexcept {
        const Guid port = PortInput(emitter.doc, name);
        ScaleInto(emitter.doc, particleUpdate, port, "Output", NextParticleFloat());
    }

    // 이미터 A 갱신 사슬에 set{Emitter.<name>} ← 포트 Input input을 더한다.
    void WriteEmitterPort(StringView name, StringView input) noexcept {
        const Guid port = PortInput(emitter.doc, input);
        const Guid set = emitter.doc.MapSet({{name, SourcePortType}});
        emitter.doc.Connect(port, "Output", set, name);
        Append(emitter.doc, emitterUpdate, set);
    }

    // from(pin) → Scale → set{target}을 front 사슬에 더한다.
    void ScaleInto(ScriptDoc& graph, SourceFront& front, Guid from, StringView pin,
                   StringView target) noexcept {
        const Guid scale = PortCall(graph, env.ports.port, "Scale");
        const Guid set = graph.MapSet({{target, "float"}});
        graph.Connect(from, pin, scale, "Fixture");
        graph.Connect(scale, "result", set, target);
        Append(graph, front, set);
    }

    StringView NextSystemFloat() noexcept {
        Need(systemFloats < SourceSystemFloatCount,
             "port source scene ran out of system float names");
        return SourceSystemFloats[systemFloats++];
    }

    StringView NextParticleFloat() noexcept {
        Need(particleFloats < SourceParticleFloatCount,
             "port source scene ran out of particle float names");
        return SourceParticleFloats[particleFloats++];
    }

    PlumeCompiledSystem Compile(
        Span<const PlumeUserParameterDecl> users = Span<const PlumeUserParameterDecl>(),
        PlumeInterpolatedSpawnMode mode = PlumeInterpolatedSpawnMode::NoInterpolation) noexcept {
        Need(!closed, "port source scene compiled twice");
        closed = true;
        emitter.doc.Connect(emitterUpdate.node, emitterUpdate.pin, emitter.emitterUpdate, "Source");
        if (particleFloats == 0) {
            emitter.WriteFloat(emitter.particleUpdate, "Particles.Mass", SystemUpdateMass);
        } else {
            emitter.doc.Connect(particleUpdate.node, particleUpdate.pin, emitter.particleUpdate,
                                "Source");
        }

        StageChain(doc, spawnFront.node, spawnFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn)}, spawn);
        StageChain(doc, updateFront.node, updateFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate)},
                   update);
        doc.Canonicalize();
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        emitters[0].interpolatedSpawn = mode;
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.userParameters = users;
        request.scripts = &scripts;
        request.collections = collections;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled), "port source compile failed");
        return Move(compiled.Value());
    }

    PortScriptEnv& env;
    SystemEmitterDoc emitter;
    ScriptDoc doc;
    ScriptDoc callee;
    ScriptLibrary scripts;
    // 요청 collections다(PU11a1 컬렉션 포트 근원 — 12.11.6절).
    const PlumeCollectionResolver* collections = nullptr;
    bool calleeReady = false;
    Guid spawnMap;
    Guid spawn;
    Guid updateMap;
    Guid update;
    SourceFront spawnFront;
    SourceFront updateFront;
    SourceFront emitterUpdate;
    SourceFront particleUpdate;
    usize systemFloats = 0;
    usize particleFloats = 0;
    bool closed = false;
};

// 이름이 name인 원소다(없으면 null).
const PlumeCompiledPortData* SourceFind(const PlumeCompiledScriptPorts& script,
                                        StringView name) noexcept {
    for (const PlumeCompiledPortData& port : script.ports) {
        if (port.name.View() == name) {
            return &port;
        }
    }

    return nullptr;
}

// 형식 스크립트 script의 이름 name 원소 근원 번호다(원소가 없으면 시험 실패).
uint32 SourceOf(const PlumeCompiledSystem& compiled, usize script, StringView name) noexcept {
    Need(script < compiled.portBindings.Size(), "port source script is out of range");
    const PlumeCompiledPortData* port = SourceFind(compiled.portBindings[script], name);
    Need(port != nullptr, "port source element was not found");
    return port->source;
}

// 메시지 code·subject의 수다.
usize SourceMessages(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
                     StringView subject) noexcept {
    usize count = 0;
    for (const PlumeCompileMessage& message : compiled.messages) {
        count += message.code == code && message.subject.View() == subject ? 1 : 0;
    }

    return count;
}

// code 메시지가 하나뿐이고 그 자리 role이 role인가(실패는 CHECK가 센다 — 시험을 멈추지 않는다).
bool SourceMessageAt(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
                     PlumeScriptRole role) noexcept {
    const PlumeCompileMessage* found = nullptr;
    usize count = 0;
    for (const PlumeCompileMessage& message : compiled.messages) {
        if (message.code == code) {
            found = &message;
            ++count;
        }
    }

    return count == 1 && found->role == role;
}

Array<uint8> SourceWrite(const PlumeCompiledSystem& compiled) noexcept {
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)),
         "port source write failed");
    return bytes;
}

// 읽은 근원 테이블이 합성 결과와 칸마다 같은가.
bool SourceSameTable(const PlumeCompiledSystemData& data,
                     const PlumeCompiledSystem& compiled) noexcept {
    if (data.portSources.Size() != compiled.portSources.Size()) {
        return false;
    }

    for (usize index = 0; index < data.portSources.Size(); ++index) {
        const PlumeCompiledPortSourceData& read = data.portSources[index];
        const PlumeCompiledPortSourceData& written = compiled.portSources[index];
        if (read.kind != written.kind || read.type != written.type ||
            read.name.View() != written.name.View() || read.script != written.script ||
            read.element != written.element) {
            return false;
        }
    }

    return true;
}

// 렌더러 정보 포트 이름이다(9.14.1절).
constexpr StringView SourceSpriteInfoType = "SpriteRendererInfoPort";
constexpr StringView SourceMeshInfoType = "MeshRendererInfoPort";
// ParticleRead 포트도 NoUserParameter다(9.16.1절 PU8f5 — PlumeParticleRead_UserRejected).
constexpr StringView SourceParticleReadType = "ParticleReadPort";
constexpr StringView SourceParticleReadMemberPin = "Particle Reader";
constexpr StringView SourceSpriteMemberPin = "SpriteRendererInfo";
constexpr StringView SourceMeshMemberPin = "MeshRendererInfo";
constexpr StringView SourceEmitterPropertiesType = "EmitterPropertiesPort";
constexpr StringView SourceEmitterPropertiesMemberPin = "Emitter";

PlumeTypeId SourceTypeOf(StringView name) noexcept {
    auto type = PlumeTypeRegistry::Find(name);
    Need(static_cast<bool>(type), "port source renderer info type is missing");
    return type.Value();
}

// graph 사슬 front에 from(pin) → 렌더러 정보 함수 function(Sprite IsValid → bool, Mesh
// GetNumMeshes → int) → set{target}을 더한다.
void SourceInfoInto(ScriptDoc& graph, SourceFront& front, Guid from, StringView pin, bool sprite,
                    StringView target) noexcept {
    const Guid call =
        PortCall(graph, SourceTypeOf(sprite ? SourceSpriteInfoType : SourceMeshInfoType),
                 sprite ? "IsValid" : "GetNumMeshes");
    const Guid set = graph.MapSet({{target, sprite ? "bool" : "int"}});
    graph.Connect(from, pin, call, sprite ? SourceSpriteMemberPin : SourceMeshMemberPin);
    graph.Connect(call, sprite ? "IsValid" : "OutNumMeshes", set, target);
    graph.Connect(front.node, front.pin, set, "Source");
    front = SourceFront{set, "Dest"};
}

// 입자 갱신 사슬에 get{name: 렌더러 정보 타입} → 함수 → set{target}을 더한다. Compile이 입자 갱신
// 사슬을 잇도록 입자 float 이름 하나를 쓴 것으로 센다.
void SourceInfoParticleRead(SourceScene& scene, StringView name, bool sprite,
                            StringView target) noexcept {
    (void)scene.NextParticleFloat();
    const Guid get =
        scene.emitter.doc.MapGet({{name, sprite ? SourceSpriteInfoType : SourceMeshInfoType}});
    scene.emitter.doc.Connect(scene.emitter.map, "Output", get, "Source");
    SourceInfoInto(scene.emitter.doc, scene.particleUpdate, get, name, sprite, target);
}

// 활성 이미터 Fire(slot 0)의 EmitterRef다. 시스템 단계 그래프에는 활성 이미터마다 EmitterRef가
// 있어야 한다(EmitterRefMissing). 꺼진 EmitterRef도 있음으로 보므로 이미터 그래프 없이 꺼진 노드를
// 둔다.
void SourceDisabledFireRef(ScriptDoc& doc) noexcept {
    const Guid fire = StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate);
    doc.Find(fire).enableState = nodegraph::NodeEnableState::Disabled;
}

} // namespace

TEST(PlumeCompiler_PortSourcesNode) {
    // 한 포트 Input을 시스템 생성·갱신이 함께 쓰면 원소마다 근원이다(근원 둘 — PUD263). 이미터
    // 입자 갱신 Input도 자기 근원이다. 번호는 처음 쓰인 차례, origin 칸은 그 원소다.
    PortScriptEnv env;
    SourceScene scene(env);
    const Guid shared = PortInput(scene.doc, "SPort");
    scene.ScaleInto(scene.doc, scene.spawnFront, shared, "Output", scene.NextSystemFloat());
    scene.ScaleInto(scene.doc, scene.updateFront, shared, "Output", scene.NextSystemFloat());
    scene.ParticleInput("Port");
    const PlumeCompiledSystem compiled = scene.Compile();
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.portSources.Size() == 3);
    CHECK(SourceOf(compiled, SourceSystemSpawn, "SPort") == 0);
    CHECK(SourceOf(compiled, SourceSystemUpdate, "SPort") == 1);
    CHECK(SourceOf(compiled, SourceParticleUpdate, "A.Port") == 2);
    for (usize index = 0; index < compiled.portSources.Size(); ++index) {
        const PlumeCompiledPortSourceData& source = compiled.portSources[index];
        CHECK(source.kind == PlumePortSourceKind::Object);
        CHECK(source.type == env.ports.port);
        CHECK(source.name.IsEmpty());
        CHECK(source.element == 0);
    }

    CHECK(compiled.portSources[0].script == static_cast<int32>(SourceSystemSpawn));
    CHECK(compiled.portSources[1].script == static_cast<int32>(SourceSystemUpdate));
    CHECK(compiled.portSources[2].script == static_cast<int32>(SourceParticleUpdate));

    // 형식 왕복(같은 입력 같은 byte는 PlumeCompiler_PortBindingsFormat이 본다).
    const Array<uint8> bytes = SourceWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    CHECK(SourceSameTable(data, compiled));
    REQUIRE(data.emitters.Size() == 1);
    REQUIRE(data.emitters[0].particleUpdate.ports.Size() == 1);
    CHECK(data.emitters[0].particleUpdate.ports[0].source == 2);
    PlumeCompiledSections sections;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystem(bytes.View(), sections)));
    CHECK(!sections.Get(PlumeCompiledSection::PortSources).IsEmpty());
}

TEST(PlumeCompiler_PortSourcesScriptOwner) {
    // 같은 함수(피호출의 Hidden 포트 Input)를 시스템 생성·갱신이 부르면 원소도 근원도 둘이다(owner
    // Script — PUD263). 근원 번호는 형식 스크립트 차례다.
    PortScriptEnv env;
    SourceScene scene(env);
    scene.CallHidden(true);
    scene.CallHidden(false);
    const PlumeCompiledSystem compiled = scene.Compile();
    if (!compiled.succeeded) {
        PrintCompileMessages(compiled.messages);
    }

    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.portSources.Size() == 2);
    for (const usize script : {SourceSystemSpawn, SourceSystemUpdate}) {
        const PlumeCompiledScriptPorts& ports = compiled.portBindings[script];
        REQUIRE(ports.ports.Size() == 1);
        const PlumeCompiledPortData& port = ports.ports[0];
        CHECK(port.kind == PlumeCompiledPortKind::Node);
        CHECK(port.owner == PlumePortOwnerKind::Script);
        CHECK(port.script == CallScriptId(1));
        CHECK(port.source == static_cast<uint32>(script));
        const PlumeCompiledPortSourceData& source = compiled.portSources[script];
        CHECK(source.kind == PlumePortSourceKind::Object);
        CHECK(source.script == static_cast<int32>(script));
        CHECK(source.element == 0);
        CHECK(source.name.IsEmpty());
    }

    const Array<uint8> bytes = SourceWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    CHECK(SourceSameTable(data, compiled));
}

TEST(PlumeCompiler_PortSourcesUser) {
    // User 근원: 시스템 갱신과 입자 갱신의 User.Fx 읽기는 한 근원(선언 이름). 시스템 갱신이
    // User.Fx를 System.Fx에 쓰면 입자의 System.Fx 읽기도 그 User 근원이다(묶음). 이미터 틀의
    // Emitter.P 쓰기(A.P)를 입자가 읽으면 그 Input 원소의 객체 근원이다(이름 A.P).
    PortScriptEnv env;
    SourceScene scene(env);
    scene.ReadPort(false, "User.Fx");
    scene.Forward(false, "User.Fx", "System.Fx");
    scene.WriteEmitterPort("Emitter.P", "EP");
    scene.ReadParticlePort("User.Fx");
    scene.ReadParticlePort("System.Fx");
    scene.ReadParticlePort("Emitter.P");
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Fx"), env.ports.port}};
    const PlumeCompiledSystem compiled = scene.Compile(users);
    REQUIRE(compiled.succeeded);
    const uint32 user = SourceOf(compiled, SourceSystemUpdate, "User.Fx");
    REQUIRE(user < compiled.portSources.Size());
    CHECK(compiled.portSources[user].kind == PlumePortSourceKind::User);
    CHECK(compiled.portSources[user].name.View() == "User.Fx");
    CHECK(compiled.portSources[user].script == -1 && compiled.portSources[user].element == -1);
    CHECK(SourceOf(compiled, SourceParticleUpdate, "User.Fx") == user);
    CHECK(SourceOf(compiled, SourceParticleUpdate, "System.Fx") == user);
    const uint32 frame = SourceOf(compiled, SourceSystemUpdate, "A.EP");
    REQUIRE(frame < compiled.portSources.Size());
    CHECK(compiled.portSources[frame].kind == PlumePortSourceKind::Object);
    CHECK(compiled.portSources[frame].name.View() == "A.P");
    CHECK(SourceOf(compiled, SourceParticleUpdate, "A.P") == frame);
    CHECK(compiled.portSources.Size() == 2);

    const Array<uint8> bytes = SourceWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    CHECK(SourceSameTable(data, compiled));
}

TEST(PlumeCompiler_PortSourcesCollection) {
    // 컬렉션 근원(12.11.6절): 시스템 갱신과 입자 갱신의 NPC.Wind.Fx·NPC.wind.FX 읽기는 한 근원
    // (kind Collection, 컬렉션 철자 이름, script·element -1)이고, 시스템 갱신이 그것을 System.Fx에
    // 쓰면 입자의 System.Fx 읽기도 그 근원이다(묶음 System.Fx → NPC.Wind.Fx). 컬렉션 매개변수
    // 표에 든다. 형식 왕복도 같다.
    PortScriptEnv env;
    const PlumeUserParameterDecl wind[] = {{env.Intern("NPC.Wind.Fx"), env.ports.port}};
    CollectionTestTable table;
    table.Add("wind", CollectionTestAsset(1), env.Intern("Wind"), wind);
    SourceScene scene(env);
    scene.collections = &table;
    scene.ReadPort(false, "NPC.Wind.Fx");
    scene.Forward(false, "NPC.Wind.Fx", "System.Fx");
    scene.ReadParticlePort("NPC.wind.FX");
    scene.ReadParticlePort("System.Fx");
    const PlumeCompiledSystem compiled = scene.Compile();
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const uint32 source = SourceOf(compiled, SourceSystemUpdate, "NPC.Wind.Fx");
    REQUIRE(source < compiled.portSources.Size());
    CHECK(compiled.portSources[source].kind == PlumePortSourceKind::Collection);
    CHECK(compiled.portSources[source].name.View() == "NPC.Wind.Fx");
    CHECK(compiled.portSources[source].script == -1 && compiled.portSources[source].element == -1);
    CHECK(SourceOf(compiled, SourceParticleUpdate, "NPC.wind.FX") == source);
    CHECK(SourceOf(compiled, SourceParticleUpdate, "System.Fx") == source);
    CHECK(compiled.portSources.Size() == 1);
    REQUIRE(compiled.collectionParameters.Size() == 1);
    CHECK(compiled.collectionParameters[0].name.View() == "NPC.Wind.Fx");
    CHECK(compiled.collectionParameters[0].type == env.ports.port);

    const Array<uint8> bytes = SourceWrite(compiled);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    CHECK(SourceSameTable(data, compiled));
    REQUIRE(data.collectionParameters.Size() == 1);
    CHECK(data.collectionParameters[0].name.View() == "NPC.Wind.Fx");
}

TEST(PlumeCompiler_PortSourcesCollectionErrors) {
    // 포트 타입이 다르면 ParameterCollectionParameterMissing, 컬렉션이 없으면
    // ParameterCollectionNotFound다(규칙 3a와 같은 메시지 — 12.11.6절). 근원은 생기지 않는다.
    PortScriptEnv env;
    const PlumeUserParameterDecl wind[] = {{env.Intern("NPC.Wind.Fx"), env.ports.other}};
    CollectionTestTable table;
    table.Add("wind", CollectionTestAsset(1), env.Intern("Wind"), wind);
    {
        SourceScene scene(env);
        scene.collections = &table;
        scene.ReadPort(false, "NPC.Wind.Fx");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::ParameterCollectionParameterMissing,
                         "NPC.Wind.Fx"));
        CHECK(compiled.portSources.IsEmpty());
    }

    {
        SourceScene scene(env);
        scene.collections = &table;
        scene.ReadPort(false, "NPC.Rain.Fx");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::ParameterCollectionNotFound,
                         "NPC.Rain.Fx"));
        CHECK(compiled.portSources.IsEmpty());
    }
}

TEST(PlumeCompiler_PortSourcesNonUserDecl) {
    // User. 이름공간이 아닌 포트 선언(System.P)은 User 근원이 아니다(9.9.2절 모으기 1). 그 이름을
    // 읽고 쓰는 곳이 없으면 PortParameterUnwritten이고, 시스템 생성이 쓰면 그 객체 근원이다(쓰기 뒤
    // 자체 읽기 확인이 통과한다).
    PortScriptEnv env;
    const PlumeUserParameterDecl users[] = {{env.Intern("System.P"), env.ports.port}};
    {
        SourceScene scene(env);
        scene.ReadPort(false, "System.P");
        const PlumeCompiledSystem compiled = scene.Compile(users);
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::PortParameterUnwritten, "System.P"));
    }

    {
        SourceScene scene(env);
        scene.WritePort(true, "System.P", PortInput(scene.doc, "SPort"));
        scene.ReadPort(false, "System.P");
        const PlumeCompiledSystem compiled = scene.Compile(users);
        REQUIRE(compiled.succeeded);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::PortParameterAssignedTwice) == 0);
        const uint32 source = SourceOf(compiled, SourceSystemUpdate, "System.P");
        REQUIRE(source < compiled.portSources.Size());
        CHECK(compiled.portSources[source].kind == PlumePortSourceKind::Object);
        CHECK(source == SourceOf(compiled, SourceSystemSpawn, "SPort"));
        const Array<uint8> bytes = SourceWrite(compiled);
        PlumeCompiledSystemData data;
        CHECK(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    }
}

TEST(PlumeCompiler_PortSourcesInstanceRead) {
    PortScriptEnv env;
    // 시스템 생성의 System.P 쓰기 → 시스템 갱신의 System.P 읽기는 Parameter 원소이고 생성 원소의
    // 객체 근원이다(9.9.3절).
    {
        SourceScene scene(env);
        scene.WritePort(true, "System.P", PortInput(scene.doc, "SPort"));
        scene.ReadPort(false, "System.P");
        const PlumeCompiledSystem compiled = scene.Compile();
        REQUIRE(compiled.succeeded);
        const PlumeCompiledPortData* read =
            SourceFind(compiled.portBindings[SourceSystemUpdate], "System.P");
        REQUIRE(read != nullptr);
        CHECK(read->kind == PlumeCompiledPortKind::Parameter);
        CHECK(read->mapRead.View() == "System.P");
        CHECK(read->source == SourceOf(compiled, SourceSystemSpawn, "SPort"));
        CHECK(compiled.portSources[read->source].name.View() == "System.P");
    }

    // 쓰는 곳이 없으면 PortParameterUnwritten(시스템 갱신 자리) 하나다.
    {
        SourceScene scene(env);
        scene.ReadPort(false, "System.Q");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::PortParameterUnwritten, "System.Q"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::PortParameterUnwritten,
                              PlumeScriptRole::SystemUpdate));
        CHECK(compiled.portSources.IsEmpty() && compiled.portBindings.IsEmpty());
    }

    // 소비되지 않는 System.Q 출력도 원소라 PortParameterUnwritten이다(9.9.3절 행동 변화 — 같은
    // MapGet의 User.F float 출력만 쓴다).
    {
        SourceScene scene(env);
        const Guid get = scene.doc.MapGet({{"System.Q", SourcePortType}, {"User.F", "float"}});
        const Guid set = scene.doc.MapSet({{"System.F0", "float"}});
        scene.doc.Connect(scene.updateMap, "Output", get, "Source");
        scene.doc.Connect(get, "User.F", set, "System.F0");
        scene.Append(scene.doc, scene.updateFront, set);
        const PlumeUserParameterDecl users[] = {{env.Intern("User.F"), PlumeTypes::Float}};
        const PlumeCompiledSystem compiled = scene.Compile(users);
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::PortParameterUnwritten, "System.Q"));
    }

    // Local. 읽기는 지금처럼 Missing 마커 — 소비 자리의 PortValueMissing이다.
    {
        SourceScene scene(env);
        scene.ReadPort(false, "Local.L");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SourceMessages(compiled, PlumeCompileMessageCode::PortValueMissing, "Local.L") == 1);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::PortParameterUnwritten) == 0);
    }

    // 시스템 생성이 숫자로 쓴 System.N을 갱신이 포트로 읽으면 포트 할당이 없어
    // PortParameterUnwritten이다(숫자 속성은 포트 근원이 아니다).
    {
        SourceScene scene(env);
        const Guid set = scene.doc.MapSet({{"System.N", "float"}});
        scene.doc.SetValue(set, "System.N", FloatBytes({1.0f}));
        scene.Append(scene.doc, scene.spawnFront, set);
        scene.ReadPort(false, "System.N");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SourceMessages(compiled, PlumeCompileMessageCode::PortParameterUnwritten,
                             "System.N") == 1);
    }
}

TEST(PlumeCompiler_PortInstanceReadScript) {
    // 단계 스크립트 수준: 시스템 갱신의 System.P 읽기(Value)와 Binding 모드 Local.Fx → System.Bound
    // 읽기는 Parameter 원소다. 활성 이미터 이름(Fire.P)도 같고, 비활성 이미터 이름(Off.P)은 Missing
    // 마커다(PortValueMissing).
    PortScriptEnv env;
    PlumeStageEmitter stageEmitters[SourceStageEmitterCount];
    stageEmitters[0].id = StageEmitterId(0);
    stageEmitters[0].name = "Fire";
    stageEmitters[1].id = StageEmitterId(1);
    stageEmitters[1].name = "Off";
    stageEmitters[1].enabled = false;
    struct Case {
        StringView read;
        bool binding;
        StringView mapRead;
    };

    const Case cases[] = {{"System.P", false, "System.P"},
                          {"Local.Fx", true, "System.Bound"},
                          {"Fire.P", false, "Fire.P"}};
    for (const Case& entry : cases) {
        ScriptDoc doc(env);
        doc.emitters = stageEmitters;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{entry.read, SourcePortType}});
        const Guid scale = PortCall(doc, env.ports.port, "Scale");
        const Guid set = doc.MapSet({{"System.F0", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, entry.read, scale, "Fixture");
        doc.Connect(scale, "result", set, "System.F0");
        doc.Connect(set, "Dest", output, "Source");
        SourceDisabledFireRef(doc);
        const PlumeCompileVariable variables[] = {{env.Intern("Local.Fx"), env.ports.port,
                                                   PlumeDefaultMode::Binding,
                                                   env.Intern("System.Bound")}};
        if (entry.binding) {
            doc.variables = variables;
        }

        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
        if (!compiled.succeeded) {
            PrintCompileMessages(compiled.messages);
        }

        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].kind == PlumeCompiledPortKind::Parameter);
        CHECK(env.Text(compiled.ports[0].mapRead) == entry.mapRead);
    }

    {
        ScriptDoc doc(env);
        doc.emitters = stageEmitters;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Off.P", SourcePortType}});
        const Guid scale = PortCall(doc, env.ports.port, "Scale");
        const Guid set = doc.MapSet({{"System.F0", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Off.P", scale, "Fixture");
        doc.Connect(scale, "result", set, "System.F0");
        doc.Connect(set, "Dest", output, "Source");
        SourceDisabledFireRef(doc);
        CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::SystemUpdate),
                          PlumeCompileMessageCode::PortValueMissing, "Off.P"));
    }
}

TEST(PlumeCompiler_PortSourcesErrors) {
    PortScriptEnv env;
    const PlumeUserParameterDecl users[] = {{env.Intern("User.A"), env.ports.port},
                                            {env.Intern("User.B"), env.ports.port}};
    // 할당 둘(생성·갱신이 다른 Input을 System.D에) → PortParameterAssignedTwice 하나(둘째 자리 —
    // 시스템 갱신). 막힌 이름을 읽는 입자 원소는 메시지를 더 내지 않는다.
    {
        SourceScene scene(env);
        scene.WritePort(true, "System.D", PortInput(scene.doc, "SPort"));
        scene.WritePort(false, "System.D", PortInput(scene.doc, "TPort"));
        scene.ReadParticlePort("System.D");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(
            SystemOnly(compiled, PlumeCompileMessageCode::PortParameterAssignedTwice, "System.D"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::PortParameterAssignedTwice,
                              PlumeScriptRole::SystemUpdate));
    }

    // 묶음 둘(User.A·User.B를 System.D에)과 할당 하나·묶음 하나 → 같은 메시지 하나(둘째 자리).
    {
        SourceScene scene(env);
        scene.Forward(true, "User.A", "System.D");
        scene.Forward(false, "User.B", "System.D");
        const PlumeCompiledSystem compiled = scene.Compile(users);
        CHECK(!compiled.succeeded);
        CHECK(
            SystemOnly(compiled, PlumeCompileMessageCode::PortParameterAssignedTwice, "System.D"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::PortParameterAssignedTwice,
                              PlumeScriptRole::SystemUpdate));
    }

    {
        SourceScene scene(env);
        scene.WritePort(true, "System.D", PortInput(scene.doc, "SPort"));
        scene.Forward(false, "User.A", "System.D");
        const PlumeCompiledSystem compiled = scene.Compile(users);
        CHECK(!compiled.succeeded);
        CHECK(
            SystemOnly(compiled, PlumeCompileMessageCode::PortParameterAssignedTwice, "System.D"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::PortParameterAssignedTwice,
                              PlumeScriptRole::SystemUpdate));
    }

    // 고리(생성 System.B → System.A, 갱신 System.A → System.B·System.C)와 고리로 들어가는 System.C
    // → PortParameterBindingCycle 하나(subject는 묶음을 처음 만든 System.A, 자리는 시스템 생성).
    // System.C를 읽는 입자 원소는 메시지를 더 내지 않는다.
    {
        SourceScene scene(env);
        scene.Forward(true, "System.B", "System.A");
        const Guid get = scene.doc.MapGet({{"System.A", SourcePortType}});
        const Guid set =
            scene.doc.MapSet({{"System.B", SourcePortType}, {"System.C", SourcePortType}});
        scene.doc.Connect(scene.updateMap, "Output", get, "Source");
        scene.doc.Connect(get, "System.A", set, "System.B");
        scene.doc.Connect(get, "System.A", set, "System.C");
        scene.Append(scene.doc, scene.updateFront, set);
        scene.ReadParticlePort("System.C");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::PortParameterBindingCycle, "System.A"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::PortParameterBindingCycle,
                              PlumeScriptRole::SystemSpawn));
    }

    // 다른 타입 객체 근원(OtherPort Input을 System.O에)을 입자가 시험 포트로 읽음 → TypeMismatch.
    {
        SourceScene scene(env);
        const Guid other = PortInput(scene.doc, "OPort", SourceOtherType);
        scene.WritePort(false, "System.O", other, SourceOtherType);
        scene.ReadParticlePort("System.O");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::TypeMismatch, "System.O"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::TypeMismatch,
                              PlumeScriptRole::ParticleUpdate));
    }

    // 메시지는 이름·code마다 한 번이다: 입자와 시스템 갱신이 함께 System.Z를 읽어도 하나(첫 원소
    // 자리 — 시스템 갱신).
    {
        SourceScene scene(env);
        scene.ReadPort(false, "System.Z");
        scene.ReadParticlePort("System.Z");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::PortParameterUnwritten, "System.Z"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::PortParameterUnwritten,
                              PlumeScriptRole::SystemUpdate));
    }
}

TEST(PlumeCompiler_PortSourcesInterpolated) {
    // 보간 생성 이미터: 입자 갱신 Input 원소는 link가 입자 생성에 합친 같은 origin 원소의 근원을
    // 쓴다(origin은 생성 쪽). 보간이 아니면 따로다(입자 생성에 원소가 없다).
    PortScriptEnv env;
    for (const PlumeInterpolatedSpawnMode mode :
         {PlumeInterpolatedSpawnMode::Interpolation, PlumeInterpolatedSpawnMode::NoInterpolation}) {
        SourceScene scene(env);
        scene.ParticleInput("Port");
        const PlumeCompiledSystem compiled =
            scene.Compile(Span<const PlumeUserParameterDecl>(), mode);
        REQUIRE(compiled.succeeded);
        const uint32 updated = SourceOf(compiled, SourceParticleUpdate, "A.Port");
        REQUIRE(updated < compiled.portSources.Size());
        const bool interpolated = mode != PlumeInterpolatedSpawnMode::NoInterpolation;
        if (interpolated) {
            CHECK(SourceOf(compiled, SourceParticleSpawn, "A.Port") == updated);
            CHECK(compiled.portSources[updated].script == static_cast<int32>(SourceParticleSpawn));
            CHECK(compiled.portSources.Size() == 1);
        } else {
            CHECK(compiled.portBindings[SourceParticleSpawn].ports.IsEmpty());
            CHECK(compiled.portSources[updated].script == static_cast<int32>(SourceParticleUpdate));
        }

        const Array<uint8> bytes = SourceWrite(compiled);
        PlumeCompiledSystemData data;
        REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
        CHECK(SourceSameTable(data, compiled));
    }
}

TEST(PlumeCompiler_PortNamespaceFlags) {
    // PU8f3 이름공간 제한(9.14.4절 — PUD298): 렌더러 정보 포트의 User 선언은 읽지 않아도
    // PortUserParameterNotAllowed(자리 시스템 생성)이고, Sprite 값의 System. 쓰기·시스템과 입자의
    // System. 읽기는 PortNamespaceNotAllowed 하나다(막힌 이름은 뒤 포트 메시지가 없다).
    // ParticleRead(PU8f5)의 User 선언도 같다.
    PortScriptEnv env;
    const PlumeTypeId sprite = SourceTypeOf(SourceSpriteInfoType);
    const PlumeTypeId mesh = SourceTypeOf(SourceMeshInfoType);
    const PlumeTypeId read = SourceTypeOf(SourceParticleReadType);
    for (const PlumeTypeId type : {mesh, sprite, read}) {
        SourceScene scene(env);
        const PlumeUserParameterDecl users[] = {{env.Intern("User.Info"), type}};
        const PlumeCompiledSystem compiled = scene.Compile(users);
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::PortUserParameterNotAllowed,
                         "User.Info"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::PortUserParameterNotAllowed,
                              PlumeScriptRole::SystemSpawn));
    }

    // Sprite System. 쓰기와 입자 읽기: 쓰기 자리(시스템 생성)의 메시지 하나.
    {
        SourceScene scene(env);
        scene.WritePort(true, "System.S", PortInput(scene.doc, "SP", SourceSpriteInfoType),
                        SourceSpriteInfoType);
        SourceInfoParticleRead(scene, "System.S", true, "Particles.Valid");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::PortNamespaceNotAllowed, "System.S"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::PortNamespaceNotAllowed,
                              PlumeScriptRole::SystemSpawn));
    }

    // 쓰는 곳 없이 입자가 읽기만 해도 하나다(PortParameterUnwritten 없음 — 자리는 읽은 입자 갱신).
    {
        SourceScene scene(env);
        SourceInfoParticleRead(scene, "System.S", true, "Particles.Valid");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::PortNamespaceNotAllowed, "System.S"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::PortNamespaceNotAllowed,
                              PlumeScriptRole::ParticleUpdate));
    }

    // 시스템 스크립트가 쓰는 곳 없이 읽기만 해도 하나다(자리는 읽은 시스템 갱신).
    {
        SourceScene scene(env);
        const Guid get = scene.doc.MapGet({{"System.S", SourceSpriteInfoType}});
        scene.doc.Connect(scene.updateMap, "Output", get, "Source");
        SourceInfoInto(scene.doc, scene.updateFront, get, "System.S", true, "System.Valid");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::PortNamespaceNotAllowed, "System.S"));
        CHECK(SourceMessageAt(compiled, PlumeCompileMessageCode::PortNamespaceNotAllowed,
                              PlumeScriptRole::SystemUpdate));
    }

    // 된다: Mesh System. 쓰기·읽기, Sprite Emitter. 쓰기·읽기, Sprite 모듈 입력(포트 Input).
    {
        SourceScene scene(env);
        scene.WritePort(true, "System.M", PortInput(scene.doc, "MP", SourceMeshInfoType),
                        SourceMeshInfoType);
        SourceInfoParticleRead(scene, "System.M", false, "Particles.Count");
        const Guid emitterPort = PortInput(scene.emitter.doc, "EP", SourceSpriteInfoType);
        const Guid emitterSet = scene.emitter.doc.MapSet({{"Emitter.S", SourceSpriteInfoType}});
        scene.emitter.doc.Connect(emitterPort, "Output", emitterSet, "Emitter.S");
        scene.Append(scene.emitter.doc, scene.emitterUpdate, emitterSet);
        SourceInfoParticleRead(scene, "Emitter.S", true, "Particles.Valid");
        const Guid modulePort = PortInput(scene.emitter.doc, "Module", SourceSpriteInfoType);
        SourceInfoInto(scene.emitter.doc, scene.particleUpdate, modulePort, "Output", true,
                       "Particles.ModuleValid");
        const PlumeCompiledSystem compiled = scene.Compile();
        if (!compiled.succeeded) {
            PrintCompileMessages(compiled.messages);
        }

        CHECK(compiled.succeeded);
        CHECK(compiled.portSources.Size() == 3);
    }
}

TEST(PlumeCompiler_CpuOnlyPortGpuTarget) {
    // 엔진 포트의 CPU만 class(ParticleReadPort — GPU 함수는 PU9g5 이후)의 함수를 GPU 이미터가
    // 부르면 포트 대상 오류 PortFunctionTargetUnsupported(subject 함수 이름)다. GPU 입자 단계
    // 번역은 PU9b1부터 열려 포트 검사에 닿는다(08.27.1절). 렌더러 정보(PU9g2)·이미터 속성(PU9g4)이
    // GPU 함수를 얻어 이 시험이 ParticleReadPort로 옮겨 왔다(08.31-Pu9g4EmitterPropertiesGpu.ko.md
    // 8.31.6절 — 함수 대상 규칙은 PlumeScriptPortCallTests의 GpuOnly).
    PortScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid port = PortInput(doc, "Port", SourceParticleReadType);
    const Guid call = PortCall(doc, SourceTypeOf(SourceParticleReadType), "GetLocalSpace");
    const Guid set = doc.MapSet({{"Particles.Local", "bool"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(port, "Output", call, SourceParticleReadMemberPin);
    doc.Connect(call, "IsLocalSpace", set, "Particles.Local");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Local"), PlumeTypes::Bool}};
    CHECK(OnlyMessage(
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes, {}, PlumeSimTarget::Gpu),
        PlumeCompileMessageCode::PortFunctionTargetUnsupported, "GetLocalSpace"));
    CHECK(doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes).succeeded);
}

TEST(PlumeCompiler_EmitterPropertiesSetGpuTarget) {
    // Cpu|Gpu class 안의 Cpu만 함수(EmitterPropertiesPort SetFixedBounds — UE에서도 CPU만)를 GPU
    // 입자 갱신이 부르면 PortFunctionTargetUnsupported(subject SetFixedBounds)다. 번역기는 대상
    // 검사가 역할 검사보다 먼저다(08.31.7절 — PlumeScriptTranslatorPorts.cpp).
    PortScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid port = PortInput(doc, "Port", SourceEmitterPropertiesType);
    const Guid call = PortCall(doc, SourceTypeOf(SourceEmitterPropertiesType), "SetFixedBounds");
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", call, "Source");
    doc.Connect(port, "Output", call, SourceEmitterPropertiesMemberPin);
    doc.Connect(call, "Dest", output, "Source");
    CHECK(OnlyMessage(
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, {}, {}, PlumeSimTarget::Gpu),
        PlumeCompileMessageCode::PortFunctionTargetUnsupported, "SetFixedBounds"));
}

TEST(PlumeCompiler_ArrayWriteGpuTarget) {
    // 배열 쓰기 함수는 PU9g3b 전까지 CPU만이라(08.30-Pu9g3ArrayPortsGpuRead.ko.md 8.30.1절) GPU
    // 입자 갱신의 Add는 PortFunctionTargetUnsupported(subject Add)다. 같은 그래프는 CPU면 된다.
    PortScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid port = PortInput(doc, "Values", "FloatArrayPort");
    const Guid add = PortCall(doc, SourceTypeOf("FloatArrayPort"), "Add");
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", add, "Source");
    doc.Connect(port, "Output", add, "Array interface");
    doc.Connect(add, "Dest", output, "Source");
    CHECK(OnlyMessage(
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, {}, {}, PlumeSimTarget::Gpu),
        PlumeCompileMessageCode::PortFunctionTargetUnsupported, "Add"));
    CHECK(doc.Compile(output, PlumeScriptRole::ParticleUpdate, {}).succeeded);
}

} // namespace rocks::plume_port_source_test
