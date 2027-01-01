#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>

// PU5g1 이벤트 처리기 요청 검사 시험이다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md
// 8.21.2·8.21.6절): 맞는 처리기는 메시지 없이 지나고, 빈·겹친 id·enum 밖 mode·음수 수
// (InvalidNodeProperties), SingleParticle(UnsupportedFeature), 없는·역할이 다른·stageId가 다른
// 출력(OutputNodeMissing), 없는 원천(EmitterNotFound)은 오류, 비활성 원천은 Warning이다. 비활성
// 이미터의 처리기는 보지 않는다.
namespace rocks::plume_compiler_test::event_request_test {

namespace {

constexpr uint64 EventRequestHandlerLow = 0x5001;
constexpr uint64 EventRequestOtherHandlerLow = 0x5002;
constexpr uint64 EventRequestMissingLow = 0x5099;
constexpr uint64 EventRequestHigh = 0xE0E0;
constexpr int32 EventRequestSpawnNumber = 4;
constexpr int32 EventRequestBadMode = 3;
constexpr StringView EventRequestEventName = "LocationEvent";
// 읽을 수 없는 property record byte다.
constexpr uint8 EventRequestCorruptByte = 0xFF;
constexpr uint64 EventRequestDisabledLow = 0x5003;
constexpr uint64 EventRequestCorruptLow = 0x5004;
// 이미터 A 입자 갱신이 쓰는 이벤트 payload다(처리기 원천 — PU5g2부터 원천 생성기 검사).
constexpr float EventRequestPayload = 3.0f;

Guid EventRequestId(uint64 low) noexcept {
    return Guid{EventRequestHigh, low};
}

// id의 메시지 subject 글(RFC 9562 꼴)이다.
String EventRequestIdText(Guid id) noexcept {
    auto text = TryFormat(TestAllocator(), "{}", id);
    Need(static_cast<bool>(text), "id text failed");
    return Move(text.Value());
}

// 이미터 그래프에 ParticleEvent 역할 출력 노드를 더한다(stageId = handler). 노드 id다.
Guid EventRequestOutput(ScriptEnv& env, SystemEmitterDoc& emitter, Guid handler) noexcept {
    PlumeOutputNodeProperties properties(env.allocator);
    properties.role = PlumeScriptRole::ParticleEvent;
    properties.stageId = handler;
    return emitter.doc.Add(PlumeNodeKind::Output, properties);
}

// 맞는 처리기다(SpawnedParticles, 자기 원천).
PlumeSystemCompileEventHandler EventRequestHandler(ScriptEnv& env, Guid id, Guid output) noexcept {
    PlumeSystemCompileEventHandler handler;
    handler.id = id;
    handler.output = output;
    handler.mode = PlumeScriptExecutionMode::SpawnedParticles;
    handler.spawnNumber = EventRequestSpawnNumber;
    handler.sourceEventName = env.Intern(EventRequestEventName);
    return handler;
}

// 메시지가 하나뿐이고 code·subject·심각도·이미터가 맞는가.
bool EventRequestOnly(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
                      StringView subject, Guid emitter) noexcept {
    return SystemOnly(compiled, code, subject) && compiled.messages[0].emitter == emitter &&
           compiled.messages[0].role == PlumeScriptRole::SystemSpawn &&
           compiled.messages[0].severity == PlumeCompileMessageSeverity(code);
}

} // namespace

TEST(PlumeCompiler_SystemEventHandlerChecks) {
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemEventChains(emitterA, EventRequestEventName, EventRequestPayload);
    const Guid handlerId = EventRequestId(EventRequestHandlerLow);
    const Guid otherId = EventRequestId(EventRequestOtherHandlerLow);
    const Guid eventOutput = EventRequestOutput(env, emitterA, handlerId);
    const Guid otherOutput = EventRequestOutput(env, emitterA, otherId);
    // 꺼진 출력과 property가 손상된 출력이다.
    const Guid disabledId = EventRequestId(EventRequestDisabledLow);
    const Guid disabledOutput = EventRequestOutput(env, emitterA, disabledId);
    emitterA.doc.Disable(disabledOutput);
    // 손상된 출력은 다른 경우에 끼지 않게 따로 둔 이미터 문서에 둔다.
    SystemEmitterDoc emitterCorrupt(env);
    SystemDefaultChains(emitterCorrupt);
    const Guid corruptId = EventRequestId(EventRequestCorruptLow);
    const Guid corruptOutput = EventRequestOutput(env, emitterCorrupt, corruptId);
    for (nodegraph::GraphNode& node : emitterCorrupt.doc.Main().nodes) {
        if (node.id == corruptOutput) {
            node.properties.bytes.Clear();
            Need(node.properties.bytes.TryPushBack(EventRequestCorruptByte).IsOk(),
                 "corrupt bytes failed");
        }
    }

    SystemDoc system(env);
    const PlumeSystemCompileEmitter base = emitterA.Entry(0, SystemEmitterA);
    const Guid emitterId = base.id;
    const String handlerText = EventRequestIdText(handlerId);
    const PlumeSystemCompileEventHandler good = EventRequestHandler(env, handlerId, eventOutput);

    const auto compileWith = [&](Span<const PlumeSystemCompileEventHandler> handlers) noexcept {
        PlumeSystemCompileEmitter emitters[] = {base};
        emitters[0].eventHandlers = handlers;
        return system.Compile(env, emitters);
    };

    // 맞는 처리기 둘(다른 stageId)은 메시지 없이 지난다(출력 노드 겹침 Warning도 없다).
    {
        const PlumeSystemCompileEventHandler handlers[] = {
            good, EventRequestHandler(env, otherId, otherOutput)};
        const PlumeCompiledSystem compiled = compileWith(handlers);
        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
    }

    // 빈 id → InvalidNodeProperties(나머지 검사는 건너뛴다 — 출력 짝 오류가 함께 나지 않는다).
    {
        PlumeSystemCompileEventHandler handlers[] = {good};
        handlers[0].id = Guid();
        const PlumeCompiledSystem compiled = compileWith(handlers);
        CHECK(!compiled.succeeded);
        CHECK(EventRequestOnly(compiled, PlumeCompileMessageCode::InvalidNodeProperties,
                               EventRequestIdText(Guid()).View(), emitterId));
    }

    // 겹친 id → 뒤 처리기만 InvalidNodeProperties.
    {
        const PlumeSystemCompileEventHandler handlers[] = {good, good};
        const PlumeCompiledSystem compiled = compileWith(handlers);
        CHECK(!compiled.succeeded);
        CHECK(EventRequestOnly(compiled, PlumeCompileMessageCode::InvalidNodeProperties,
                               handlerText.View(), emitterId));
    }

    // enum 밖 mode와 음수 수 셋 → InvalidNodeProperties.
    const auto invalid = [&](auto mutate) noexcept {
        PlumeSystemCompileEventHandler handlers[] = {good};
        mutate(handlers[0]);
        const PlumeCompiledSystem compiled = compileWith(handlers);
        return !compiled.succeeded &&
               EventRequestOnly(compiled, PlumeCompileMessageCode::InvalidNodeProperties,
                                handlerText.View(), emitterId);
    };
    CHECK(invalid([](PlumeSystemCompileEventHandler& handler) noexcept {
        handler.mode = static_cast<PlumeScriptExecutionMode>(EventRequestBadMode);
    }));
    CHECK(invalid(
        [](PlumeSystemCompileEventHandler& handler) noexcept { handler.spawnNumber = -1; }));
    CHECK(invalid(
        [](PlumeSystemCompileEventHandler& handler) noexcept { handler.maxEventsPerFrame = -1; }));
    CHECK(invalid(
        [](PlumeSystemCompileEventHandler& handler) noexcept { handler.minSpawnNumber = -1; }));

    // SingleParticle → UnsupportedFeature(UE는 조용히 아무것도 안 한다 — PUD155).
    {
        PlumeSystemCompileEventHandler handlers[] = {good};
        handlers[0].mode = PlumeScriptExecutionMode::SingleParticle;
        const PlumeCompiledSystem compiled = compileWith(handlers);
        CHECK(!compiled.succeeded);
        CHECK(EventRequestOnly(compiled, PlumeCompileMessageCode::UnsupportedFeature,
                               "SingleParticle", emitterId));
    }

    // 출력이 없음·역할이 다름(입자 갱신 출력)·stageId가 다름(다른 처리기의 출력) →
    // OutputNodeMissing.
    for (const Guid output :
         {EventRequestId(EventRequestMissingLow), base.particleUpdateOutput, otherOutput}) {
        PlumeSystemCompileEventHandler handlers[] = {good};
        handlers[0].output = output;
        const PlumeCompiledSystem compiled = compileWith(handlers);
        CHECK(!compiled.succeeded);
        CHECK(EventRequestOnly(compiled, PlumeCompileMessageCode::OutputNodeMissing,
                               handlerText.View(), emitterId));
    }

    // 꺼진 출력은 없는 것으로 본다(자산 요청과 같다) → OutputNodeMissing.
    {
        const PlumeSystemCompileEventHandler handlers[] = {
            EventRequestHandler(env, disabledId, disabledOutput)};
        const PlumeCompiledSystem compiled = compileWith(handlers);
        CHECK(!compiled.succeeded);
        CHECK(EventRequestOnly(compiled, PlumeCompileMessageCode::OutputNodeMissing,
                               EventRequestIdText(disabledId).View(), emitterId));
    }

    // property가 손상된 출력은 OutputNodeMissing으로 바꾸지 않고 InvalidNodeProperties다.
    {
        const PlumeSystemCompileEventHandler handlers[] = {
            EventRequestHandler(env, corruptId, corruptOutput)};
        PlumeSystemCompileEmitter emitters[] = {emitterCorrupt.Entry(0, SystemEmitterA)};
        emitters[0].eventHandlers = handlers;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(!compiled.succeeded);
        CHECK(EventRequestOnly(compiled, PlumeCompileMessageCode::InvalidNodeProperties,
                               EventRequestIdText(corruptId).View(), emitterId));
    }

    // SingleParticle과 음수 수가 겹치면 두 메시지가 차례로(수·mode → SingleParticle) 난다.
    {
        PlumeSystemCompileEventHandler handlers[] = {good};
        handlers[0].mode = PlumeScriptExecutionMode::SingleParticle;
        handlers[0].spawnNumber = -1;
        const PlumeCompiledSystem compiled = compileWith(handlers);
        CHECK(!compiled.succeeded);
        REQUIRE(compiled.messages.Size() == 2);
        CHECK(compiled.messages[0].code == PlumeCompileMessageCode::InvalidNodeProperties);
        CHECK(compiled.messages[1].code == PlumeCompileMessageCode::UnsupportedFeature);
    }

    // 처리기가 있는 Gpu 이미터는 이미터 검사의 UnsupportedTarget 하나만 더해지고(UE GPU 이미터도
    // 처리기를 받지 않음 — 08.27.1절 1항) 처리기 검사는 그대로다.
    {
        const PlumeSystemCompileEventHandler handlers[] = {good};
        PlumeSystemCompileEmitter emitters[] = {base};
        emitters[0].eventHandlers = handlers;
        emitters[0].simTarget = PlumeSimTarget::Gpu;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::UnsupportedTarget, SystemEmitterA));
    }

    // 원천 이미터가 요청에 없음 → EmitterNotFound(subject 원천 id).
    {
        PlumeSystemCompileEventHandler handlers[] = {good};
        handlers[0].sourceEmitterId = EventRequestId(EventRequestMissingLow);
        const PlumeCompiledSystem compiled = compileWith(handlers);
        CHECK(!compiled.succeeded);
        CHECK(EventRequestOnly(compiled, PlumeCompileMessageCode::EmitterNotFound,
                               EventRequestIdText(EventRequestId(EventRequestMissingLow)).View(),
                               emitterId));
    }

    // 자기 id를 원천으로 적어도 된다.
    {
        PlumeSystemCompileEventHandler handlers[] = {good};
        handlers[0].sourceEmitterId = emitterId;
        const PlumeCompiledSystem compiled = compileWith(handlers);
        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
    }

    // 비활성 원천 → Warning EventSourceDisabled, 컴파일은 성공한다.
    {
        PlumeSystemCompileEventHandler handlers[] = {good};
        handlers[0].sourceEmitterId = StageEmitterId(1);
        PlumeSystemCompileEmitter emitters[] = {base, base};
        emitters[0].eventHandlers = handlers;
        emitters[1].id = StageEmitterId(1);
        emitters[1].name = SystemEmitterB;
        emitters[1].enabled = false;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(compiled.succeeded);
        CHECK(EventRequestOnly(compiled, PlumeCompileMessageCode::EventSourceDisabled,
                               handlerText.View(), emitterId));
        CHECK(compiled.messages[0].severity == PlumeCompileSeverity::Warning);
    }

    // 비활성 이미터의 처리기는 보지 않는다.
    {
        PlumeSystemCompileEventHandler handlers[] = {good};
        handlers[0].id = Guid();
        handlers[0].mode = PlumeScriptExecutionMode::SingleParticle;
        PlumeSystemCompileEmitter emitters[] = {base, base};
        emitters[1].id = StageEmitterId(1);
        emitters[1].name = SystemEmitterB;
        emitters[1].enabled = false;
        emitters[1].eventHandlers = handlers;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
    }
}

} // namespace rocks::plume_compiler_test::event_request_test
