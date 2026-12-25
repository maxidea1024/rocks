#include "../Private/PlumeInterpolatedSpawnLink.h"

#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumePortLimits.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU8b1 보간 생성 link 포트 합치기 시험이다(9.8.7·9.8.11절 —
// Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md): 생성·갱신이 같은 Input 원소와
// 갱신에만 있는 원소, 합친 테이블·portSlot 다시 매김·같은 선언 합침·specifier가 다르면 따로, 갱신
// 쪽 역할 양성(Emit), 실행 값, 합친 테이블 상한.
namespace rocks::plume_link_port_test {

using namespace plume_compiler_test;

namespace {

constexpr usize PortLinkRows = 3;
// 상한 시험이 채우는 원소의 node id 상위 값이다.
constexpr uint64 PortLinkFillerHigh = 0x504c554d454c4e4bull;
constexpr float PortLinkStored = 5.0f;
// 생성이 쓰는 Particles.X(= Scale(5))와 갱신의 Scale(X)다.
constexpr float PortLinkSpawnX = PortLinkStored * PortRunScaleFactor;
constexpr float PortLinkUpdateY = PortLinkSpawnX * PortRunScaleFactor;
// 선언 상한 시험 MapSet 하나의 값 핀 수다(PlumeVmMaxExternals를 나눈다).
constexpr usize PortLinkLimitPins = 32;
static_assert(PlumeVmMaxExternals % PortLinkLimitPins == 0);

// 선언 상한 시험 index번째 값 핀 이름이다(Transient.T<index> — 글 수명은 env).
StringView PortLinkLimitPin(PortScriptEnv& env, usize index) noexcept {
    StringBuilder name(env.allocator);
    Need(name.TryAppendFormat("Transient.T{}", index).IsOk(), "pin name failed");
    return env.Text(env.Intern(name.View()));
}

// 한 쪽(생성·갱신 출력 output)을 link 입력으로 컴파일한다(최적화 끔 — link가 결과를 최적화한다).
// 시스템 결합 대신 uniform 근원을 모두 Unbound로 둔다(link는 근원 수 = uniform 수를 요구한다).
PlumeCompiledScript PortLinkCompile(ScriptDoc& doc, Guid output, PlumeSpawnLink link,
                                    Span<const PlumeScriptAttribute> attributes) noexcept {
    doc.spawnLink = link;
    doc.optimize = false;
    const bool spawnSide = link == PlumeSpawnLink::Spawn;
    PlumeCompiledScript compiled = doc.Compile(
        output, spawnSide ? PlumeScriptRole::ParticleSpawn : PlumeScriptRole::ParticleUpdate,
        attributes);
    for (usize index = compiled.uniformSources.Size(); index < compiled.uniforms.Size(); ++index) {
        const PlumeUniformSource unbound{PlumeUniformSourceKind::Unbound, -1, -1, false};
        Need(compiled.uniformSources.TryPushBack(unbound).IsOk(), "port link source failed");
    }

    return compiled;
}

// 이미터 그래프 하나: 생성 출력과 갱신 출력이 같은 포트 Input A(Port)를 쓰고, 갱신만 다른 Input
// B(이름도 Port)를 쓴다.
//   생성: X = Scale(A, 5), Z = Tagged(A)(Linear)
//   갱신: Emit(A) 사슬, Y = Scale(A, X), W = Scale(B, X), V = Tagged(A, Mode=Cubic)
struct PortLinkEmitter {
    explicit PortLinkEmitter(PortScriptEnv& environment) noexcept
        : env(environment), doc(environment) {
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        a = PortInput(doc, "Port");
        b = PortInput(doc, "Port");
        spawn = doc.Output(PlumeScriptRole::ParticleSpawn);
        update = doc.Output(PlumeScriptRole::ParticleUpdate);

        const Guid spawnScale = PortCall(doc, env.ports.port, "Scale");
        doc.Find(spawnScale).inputDefaults.Clear();
        doc.SetValue(spawnScale, "value", FloatBytes({PortLinkStored}));
        const Guid spawnTagged = PortCall(doc, env.ports.port, "Tagged");
        const Guid spawnSet = doc.MapSet({{"Particles.X", "float"}, {"Particles.Z", "vec3"}});
        doc.Connect(a, "Output", spawnScale, "Fixture");
        doc.Connect(a, "Output", spawnTagged, "Fixture");
        doc.Connect(map, "Output", spawnSet, "Source");
        doc.Connect(spawnScale, "result", spawnSet, "Particles.X");
        doc.Connect(spawnTagged, "result", spawnSet, "Particles.Z");
        doc.Connect(spawnSet, "Dest", spawn, "Source");

        const Guid emit = PortCall(doc, env.ports.port, "Emit");
        const Guid get = doc.MapGet({{"Particles.X", "float"}});
        const Guid scaleA = PortCall(doc, env.ports.port, "Scale");
        const Guid scaleB = PortCall(doc, env.ports.port, "Scale");
        const Guid tagged = PortCall(doc, env.ports.port, "Tagged", {{"Mode", "Cubic"}});
        const Guid set = doc.MapSet(
            {{"Particles.Y", "float"}, {"Particles.W", "float"}, {"Particles.V", "vec3"}});
        doc.Connect(a, "Output", emit, "Fixture");
        doc.Connect(map, "Output", emit, "Source");
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(a, "Output", scaleA, "Fixture");
        doc.Connect(b, "Output", scaleB, "Fixture");
        doc.Connect(a, "Output", tagged, "Fixture");
        doc.Connect(get, "Particles.X", scaleA, "value");
        doc.Connect(get, "Particles.X", scaleB, "value");
        doc.Connect(emit, "Dest", set, "Source");
        doc.Connect(scaleA, "result", set, "Particles.Y");
        doc.Connect(scaleB, "result", set, "Particles.W");
        doc.Connect(tagged, "result", set, "Particles.V");
        doc.Connect(set, "Dest", update, "Source");
    }

    // 한 쪽을 link 입력으로 컴파일한다.
    PlumeCompiledScript Compile(PlumeSpawnLink link) noexcept {
        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.X"), PlumeTypes::Float},
                                                   {env.Intern("Particles.Y"), PlumeTypes::Float},
                                                   {env.Intern("Particles.W"), PlumeTypes::Float},
                                                   {env.Intern("Particles.Z"), PlumeTypes::Vec3},
                                                   {env.Intern("Particles.V"), PlumeTypes::Vec3}};
        return PortLinkCompile(doc, link == PlumeSpawnLink::Spawn ? spawn : update, link,
                               attributes);
    }

    PortScriptEnv& env;
    ScriptDoc doc;
    Guid a;
    Guid b;
    Guid spawn;
    Guid update;
};

// float 속성 Particles.P<index>다(이름 수명은 env).
StringView PortLinkAttribute(PortScriptEnv& env, usize index) noexcept {
    StringBuilder name(env.allocator);
    Need(name.TryAppendFormat("Particles.P{}", index).IsOk(), "attribute name failed");
    return env.Text(env.Intern(name.View()));
}

// 이미터 그래프 둘째(Parameter·이름 다시 매김): 포트 Input A·B·C는 이름이 모두 Port다.
//   생성: P0 = Scale(User.Fx[PlumeFixturePort]), P1 = Scale(User.Hx), P2 = Scale(A), P3 = Scale(C)
//   갱신: P4 = Value(User.Fx[PlumeFixtureOtherPort]), P5 = Scale(User.Hx), P6 = Scale(A),
//         P7 = Scale(B)
// User.Hx는 같은 글·타입이라 하나로 합치고, 타입이 다른 User.Fx는 둘(뒤 User.Fx#2)이다. 갱신에만
// 있는 B는 갱신 쪽 이름 Port#2의 #2를 떼고 다시 매겨 Port#3이다(A·C가 Port·Port#2).
struct PortLinkNameEmitter {
    static constexpr usize Attributes = 8;

    explicit PortLinkNameEmitter(PortScriptEnv& environment) noexcept
        : env(environment), doc(environment) {
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        a = PortInput(doc, "Port");
        b = PortInput(doc, "Port");
        c = PortInput(doc, "Port");
        spawn = doc.Output(PlumeScriptRole::ParticleSpawn);
        update = doc.Output(PlumeScriptRole::ParticleUpdate);
        const Guid spawnSet = Set(map, 0);
        const Guid updateSet = Set(map, Attributes / 2);
        doc.Connect(spawnSet, "Dest", spawn, "Source");
        doc.Connect(updateSet, "Dest", update, "Source");
        Read(map, spawnSet, 0, "User.Fx", "PlumeFixturePort");
        Read(map, spawnSet, 1, "User.Hx", "PlumeFixturePort");
        Use(spawnSet, 2, a);
        Use(spawnSet, 3, c);
        Read(map, updateSet, 4, "User.Fx", "PlumeFixtureOtherPort");
        Read(map, updateSet, 5, "User.Hx", "PlumeFixturePort");
        Use(updateSet, 6, a);
        Use(updateSet, 7, b);
    }

    Guid Set(Guid map, usize first) noexcept {
        PlumePinListProperties properties(env.allocator);
        for (usize index = first; index < first + Attributes / 2; ++index) {
            env.Pins(properties.inputs, {{PortLinkAttribute(env, index), "float"}});
        }

        const Guid set = doc.Add(PlumeNodeKind::MapSet, properties);
        doc.Connect(map, "Output", set, "Source");
        return set;
    }

    // name을 type으로 읽어 그 포트의 함수(Scale·Value) 결과를 P<index>에 쓴다.
    void Read(Guid map, Guid set, usize index, StringView name, StringView type) noexcept {
        const Guid get = doc.MapGet({{name, type}});
        doc.Connect(map, "Output", get, "Source");
        const bool other = type == "PlumeFixtureOtherPort";
        const Guid call =
            PortCall(doc, other ? env.ports.other : env.ports.port, other ? "Value" : "Scale");
        doc.Connect(get, name, call, other ? "Other" : "Fixture");
        doc.Connect(call, "result", set, PortLinkAttribute(env, index));
    }

    void Use(Guid set, usize index, Guid port) noexcept {
        const Guid call = PortCall(doc, env.ports.port, "Scale");
        doc.Connect(port, "Output", call, "Fixture");
        doc.Connect(call, "result", set, PortLinkAttribute(env, index));
    }

    PlumeCompiledScript Compile(PlumeSpawnLink link) noexcept {
        Array<PlumeScriptAttribute> attributes(env.allocator);
        for (usize index = 0; index < Attributes; ++index) {
            const PlumeScriptAttribute attribute{env.Intern(PortLinkAttribute(env, index)),
                                                 PlumeTypes::Float};
            Need(attributes.TryPushBack(attribute).IsOk(), "attribute failed");
        }

        return PortLinkCompile(doc, link == PlumeSpawnLink::Spawn ? spawn : update, link,
                               attributes.View());
    }

    PortScriptEnv& env;
    ScriptDoc doc;
    Guid a;
    Guid b;
    Guid c;
    Guid spawn;
    Guid update;
};

const PlumeCompiledPort* PortLinkNamed(PortScriptEnv& env, const PlumeCompiledScript& script,
                                       StringView name) noexcept {
    for (const PlumeCompiledPort& port : script.ports) {
        if (env.Text(port.name) == name) {
            return &port;
        }
    }

    return nullptr;
}

const PlumeCompiledExternal* PortLinkExternal(PortScriptEnv& env, const PlumeCompiledScript& script,
                                              StringView function, uint16 port,
                                              StringView mode = StringView()) noexcept {
    const PlumeCompiledExternal* found = nullptr;
    usize count = 0;
    for (const PlumeCompiledExternal& external : script.externals) {
        if (external.port != port || env.Text(external.function) != function) {
            continue;
        }

        bool modeMatches = mode.IsEmpty();
        for (const PlumePortSpecifierValue& specifier : external.specifiers) {
            modeMatches = modeMatches ||
                          (env.Text(specifier.key) == "Mode" && env.Text(specifier.value) == mode);
        }

        if (modeMatches) {
            found = &external;
            ++count;
        }
    }

    return count == 1 ? found : nullptr;
}

} // namespace

TEST(PlumeCompiler_PortLink) {
    using plume_compiler_detail::PlumeLinkInterpolatedSpawn;
    PortScriptEnv env;
    for (const PlumeInterpolatedSpawnMode mode :
         {PlumeInterpolatedSpawnMode::Interpolation, PlumeInterpolatedSpawnMode::RunUpdateScript}) {
        for (const bool optimize : {false, true}) {
            PortLinkEmitter emitter(env);
            PlumeCompiledScript spawn = emitter.Compile(PlumeSpawnLink::Spawn);
            const PlumeCompiledScript update = emitter.Compile(PlumeSpawnLink::Update);
            REQUIRE(spawn.succeeded && update.succeeded);
            // 갱신 쪽 단독 테이블: A는 Port, B는 Port#2다. 생성 쪽은 A 하나다.
            REQUIRE(spawn.ports.Size() == 1 && update.ports.Size() == 2);
            CHECK(env.Text(update.ports[1].name) == "Port#2");
            REQUIRE(static_cast<bool>(
                PlumeLinkInterpolatedSpawn(spawn, update, mode, 0, optimize, env.names)));

            // 합친 테이블: 생성 그대로(A) 뒤에 갱신에만 있는 B(이름 규칙 다시 적용 — Port#2).
            REQUIRE(spawn.ports.Size() == 2);
            CHECK(spawn.ports[0].node == emitter.a);
            CHECK(spawn.ports[1].node == emitter.b);
            CHECK(env.Text(spawn.ports[0].name) == "Port");
            CHECK(env.Text(spawn.ports[1].name) == "Port#2");
            CHECK(spawn.ports[1].mapWrites.IsEmpty());

            // 선언: Scale(A)는 두 쪽이 하나로, Tagged는 specifier가 달라 둘(같은 portSlot 0),
            // Scale(B)는 다시 매긴 portSlot 1, Emit(A)는 갱신에서 왔다. 모두 다섯이다.
            CHECK(spawn.externals.Size() == 5);
            CHECK(spawn.ir.ExternalCount() == spawn.externals.Size());
            CHECK(PortLinkExternal(env, spawn, "Scale", 0) != nullptr);
            CHECK(PortLinkExternal(env, spawn, "Scale", 1) != nullptr);
            CHECK(PortLinkExternal(env, spawn, "Tagged", 0, "Linear") != nullptr);
            CHECK(PortLinkExternal(env, spawn, "Tagged", 0, "Cubic") != nullptr);
            const PlumeCompiledExternal* emit = PortLinkExternal(env, spawn, "Emit", 0);
            REQUIRE(emit != nullptr);
            for (uint32 index = 0; index < spawn.ir.ExternalCount(); ++index) {
                CHECK(spawn.ir.External(index).portSlot == spawn.externals[index].port);
            }

            // 실행: 생성 X = 15, 갱신 Y = W = 45, Z = Linear, V = Cubic, Emit은 행마다 1.
            ScriptRun run(spawn, PortLinkRows);
            PortBindings bindings(env, spawn);
            run.data.externals = bindings.bound.View();
            run.Execute();
            for (usize row = 0; row < PortLinkRows; ++row) {
                CHECK(run.OutFloat("Particles.X", 0, row) == PortLinkSpawnX);
                CHECK(run.OutFloat("Particles.Y", 0, row) == PortLinkUpdateY);
                CHECK(run.OutFloat("Particles.W", 0, row) == PortLinkUpdateY);
                for (uint32 component = 0; component < 3; ++component) {
                    CHECK(run.OutFloat("Particles.Z", component, row) == PortRunLinear[component]);
                    CHECK(run.OutFloat("Particles.V", component, row) == PortRunCubic[component]);
                }
            }

            CHECK(bindings.emit.total == static_cast<int32>(PortLinkRows));
        }
    }

    // 합친 포트가 상한을 넘으면 CapacityExceeded(ScriptTooLarge)이고 생성은 바뀌지 않는다. 생성
    // 쪽 테이블을 상한까지 채운 사본(다른 node의 원소)에 갱신에만 있는 B가 더해지면 넘는다.
    {
        PortLinkEmitter emitter(env);
        PlumeCompiledScript spawn = emitter.Compile(PlumeSpawnLink::Spawn);
        const PlumeCompiledScript update = emitter.Compile(PlumeSpawnLink::Update);
        REQUIRE(spawn.succeeded && update.succeeded);
        for (usize index = spawn.ports.Size(); index < PlumeMaxScriptPorts; ++index) {
            PlumeCompiledPort filler(env.allocator);
            filler.name = env.Intern("Filler");
            filler.type = env.ports.port;
            filler.owner = PlumePortOwnerKind::Request;
            filler.node = Guid{PortLinkFillerHigh, index};
            Need(spawn.ports.TryPushBack(Move(filler)).IsOk(), "filler failed");
        }

        const PlumeScriptRole role = spawn.role;
        auto linked = PlumeLinkInterpolatedSpawn(
            spawn, update, PlumeInterpolatedSpawnMode::Interpolation, 0, false, env.names);
        CHECK(!linked && linked.Error() == ErrorCode::CapacityExceeded);
        CHECK(spawn.role == role && spawn.ports.Size() == PlumeMaxScriptPorts);
    }
}

TEST(PlumeCompiler_PortLinkNames) {
    using plume_compiler_detail::PlumeLinkInterpolatedSpawn;
    PortScriptEnv env;
    PortLinkNameEmitter emitter(env);
    PlumeCompiledScript spawn = emitter.Compile(PlumeSpawnLink::Spawn);
    const PlumeCompiledScript update = emitter.Compile(PlumeSpawnLink::Update);
    REQUIRE(spawn.succeeded && update.succeeded);
    REQUIRE(spawn.ports.Size() == 4 && update.ports.Size() == 4);
    REQUIRE(static_cast<bool>(PlumeLinkInterpolatedSpawn(
        spawn, update, PlumeInterpolatedSpawnMode::Interpolation, 0, false, env.names)));

    // 생성 넷 + 갱신에만 있는 둘(User.Fx 다른 타입·B)이다.
    REQUIRE(spawn.ports.Size() == 6);
    const PlumeCompiledPort* fixture = PortLinkNamed(env, spawn, "User.Fx");
    const PlumeCompiledPort* other = PortLinkNamed(env, spawn, "User.Fx#2");
    REQUIRE(fixture != nullptr && other != nullptr);
    CHECK(fixture->type == env.ports.port && other->type == env.ports.other);
    CHECK(env.Text(other->mapRead) == "User.Fx");
    usize hx = 0;
    for (const PlumeCompiledPort& port : spawn.ports) {
        if (port.kind == PlumeCompiledPortKind::Parameter && env.Text(port.mapRead) == "User.Hx") {
            ++hx;
        }
    }

    CHECK(hx == 1);
    const PlumeCompiledPort* named = PortLinkNamed(env, spawn, "Port");
    const PlumeCompiledPort* second = PortLinkNamed(env, spawn, "Port#2");
    const PlumeCompiledPort* third = PortLinkNamed(env, spawn, "Port#3");
    REQUIRE(named != nullptr && second != nullptr && third != nullptr);
    CHECK((named->node == emitter.a && second->node == emitter.c) ||
          (named->node == emitter.c && second->node == emitter.a));
    CHECK(third->node == emitter.b);
    // 선언: Scale(User.Fx)·Scale(User.Hx)·Scale(A)·Scale(C)·Value(User.Fx#2)·Scale(B) — User.Hx와
    // A의 Scale은 두 쪽이 하나다.
    CHECK(spawn.externals.Size() == 6);
    CHECK(spawn.ir.ExternalCount() == spawn.externals.Size());
}

TEST(PlumeCompiler_PortLinkExternalLimit) {
    // 합친 외부 함수 선언이 상한을 넘으면 CapacityExceeded다: 생성 쪽이 specifier 값만 다른
    // Tagged 선언 PlumeVmMaxExternals개를 갖고 갱신 쪽이 Scale 선언 하나를 더한다.
    using plume_compiler_detail::PlumeLinkInterpolatedSpawn;
    PortScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid port = PortInput(doc, "Port");
    const Guid spawn = doc.Output(PlumeScriptRole::ParticleSpawn);
    const Guid update = doc.Output(PlumeScriptRole::ParticleUpdate);
    Guid head = map;
    StringView headPin = "Output";
    for (usize first = 0; first < PlumeVmMaxExternals; first += PortLinkLimitPins) {
        PlumePinListProperties properties(env.allocator);
        for (usize index = first; index < first + PortLinkLimitPins; ++index) {
            env.Pins(properties.inputs, {{PortLinkLimitPin(env, index), "vec3"}});
        }

        const Guid set = doc.Add(PlumeNodeKind::MapSet, properties);
        doc.Connect(head, headPin, set, "Source");
        for (usize index = first; index < first + PortLinkLimitPins; ++index) {
            StringBuilder mode(env.allocator);
            Need(mode.TryAppendFormat("Mode{}", index).IsOk(), "mode failed");
            const Guid tagged = PortCall(doc, env.ports.port, "Tagged", {{"Mode", mode.View()}});
            doc.Connect(port, "Output", tagged, "Fixture");
            doc.Connect(tagged, "result", set, PortLinkLimitPin(env, index));
        }

        head = set;
        headPin = "Dest";
    }

    doc.Connect(head, headPin, spawn, "Source");
    const Guid scale = PortCall(doc, env.ports.port, "Scale");
    const Guid set = doc.MapSet({{"Particles.X", "float"}});
    doc.Connect(port, "Output", scale, "Fixture");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(scale, "result", set, "Particles.X");
    doc.Connect(set, "Dest", update, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.X"), PlumeTypes::Float}};
    PlumeCompiledScript spawnScript =
        PortLinkCompile(doc, spawn, PlumeSpawnLink::Spawn, attributes);
    const PlumeCompiledScript updateScript =
        PortLinkCompile(doc, update, PlumeSpawnLink::Update, attributes);
    REQUIRE(spawnScript.succeeded && updateScript.succeeded);
    REQUIRE(spawnScript.externals.Size() == PlumeVmMaxExternals);
    auto linked = PlumeLinkInterpolatedSpawn(
        spawnScript, updateScript, PlumeInterpolatedSpawnMode::Interpolation, 0, false, env.names);
    CHECK(!linked && linked.Error() == ErrorCode::CapacityExceeded);
    CHECK(spawnScript.externals.Size() == PlumeVmMaxExternals);
}

} // namespace rocks::plume_link_port_test
