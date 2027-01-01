#include <Base/Compiler.h>

#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallNodeProperties.h>
#include <PlumeSchema/PlumeInputNodeProperties.h>
#include <PlumeTools/PlumeEmitterGraphNodes.h>
#include <PlumeTools/PlumeGraphBuilder.h>
#include <PlumeTools/PlumeGraphChain.h>
#include <PlumeTools/PlumeSystemGraphNodes.h>
#include <TestSupport/Test.h>

// PU6e2 그래프 조립 API 시험이다(Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md
// 10.20.3절 PUD452): Begin 규칙, 노드 id 차례, 호출 노드의 핀 차례(함수·모듈), 없는 노드, 사슬의 앞
// 옮김, 시스템 단계 틀의 이미터 수 검사, 단계 틀로 만든 시스템이 경고 없이 컴파일됨. 시험 틀의
// ScriptDoc도 같은 조립을 쓰므로 Plume 컴파일·쿠킹 시험 전체가 이 구현의 회귀 시험이다.
namespace rocks::plume_tools_test {

namespace {

namespace pct = plume_compiler_test;

constexpr uint64 BuilderNodeHigh = 0x5050474255494c44ull;
constexpr Guid BuilderMainGraph{0x5050474255494c44ull, 0x4d41494e};
constexpr AssetId BuilderScript{Guid{0x5050474253435254ull, 1}};
constexpr Guid BuilderScriptVersion{0x5050474253435254ull, 2};
constexpr float BuilderRate = 4.0f;

// 호출 노드 속성을 읽는다.
PlumeCallNodeProperties ReadCall(pct::ScriptEnv& env, PlumeGraphBuilder& graph, Guid id) noexcept {
    PlumeCallNodeProperties properties(env.allocator);
    nodegraph::GraphNode* node = graph.Find(id);
    pct::Need(node != nullptr, "call node is missing");
    auto lease =
        env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(), TypeKind::Struct);
    pct::Need(static_cast<bool>(lease), "call properties type is missing");
    pct::Need(LoadStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                               node->properties.bytes.View(), lease.Value(), &properties)
                  .IsOk(),
              "call properties were not read");
    return properties;
}

bool PinsAre(pct::ScriptEnv& env, const Array<PlumeGraphPin>& pins,
             std::initializer_list<StringView> names) noexcept {
    if (pins.Size() != names.size()) {
        return false;
    }

    usize index = 0;
    for (const StringView name : names) {
        if (!(pins[index++].name == env.Intern(name))) {
            return false;
        }
    }

    return true;
}

} // namespace

// Begin 전 노드는 InvalidArgument, Begin은 도메인·주 그래프를 두고 두 번째 Begin은
// InvalidArgument다. 노드 id는 nodeIdHigh 아래 1부터 차례다.
TEST(PlumeGraphBuilder_BeginAndNodeIds) {
    pct::ScriptEnv env;
    nodegraph::GraphDocument document(env.allocator);
    PlumeGraphBuilder graph(env.allocator, document, env.names, env.objects,
                            env.objects.OwnerAccess(), BuilderNodeHigh);
    auto early = graph.Op("Add");
    CHECK((!early && early.Error() == ErrorCode::InvalidArgument));
    REQUIRE(graph.Begin(BuilderMainGraph));
    CHECK(document.mainGraph == BuilderMainGraph);
    CHECK(document.domain == env.Intern(PlumeSchemaDomainName));
    const auto twice = graph.Begin(BuilderMainGraph);
    CHECK((!twice && twice.Error() == ErrorCode::InvalidArgument));
    auto first = graph.Op("Add");
    auto second = graph.Output(PlumeScriptRole::ParticleSpawn);
    REQUIRE((first && second));
    CHECK(first.Value() == (Guid{BuilderNodeHigh, 1}));
    CHECK(second.Value() == (Guid{BuilderNodeHigh, 2}));
    CHECK(graph.Main().nodes.Size() == 2);
    const float rate[] = {BuilderRate};
    const auto missing = graph.SetFloats(Guid{BuilderNodeHigh, 99}, "A", Span<const float>(rate));
    CHECK((!missing && missing.Error() == ErrorCode::NotFound));
    CHECK(graph.Disable(Guid{BuilderNodeHigh, 99}).Error() == ErrorCode::NotFound);
    CHECK(graph.Disable(first.Value()));
    CHECK(graph.Find(first.Value())->enableState == nodegraph::NodeEnableState::Disabled);
}

// 함수 호출은 핀을 그대로, 모듈 호출은 Source·입력들·Dest 차례로 둔다(편집기 호출 노드 차례).
TEST(PlumeGraphBuilder_CallPins) {
    pct::ScriptEnv env;
    nodegraph::GraphDocument document(env.allocator);
    PlumeGraphBuilder graph(env.allocator, document, env.names, env.objects,
                            env.objects.OwnerAccess(), BuilderNodeHigh);
    REQUIRE(graph.Begin(BuilderMainGraph));
    const PlumeGraphPinSpec inputs[] = {{"X", "float"}};
    const PlumeGraphPinSpec outputs[] = {{"Y", "float"}};
    auto function =
        graph.Call("Fn", BuilderScript, BuilderScriptVersion, Span<const PlumeGraphPinSpec>(inputs),
                   Span<const PlumeGraphPinSpec>(outputs));
    REQUIRE(function);
    const PlumeCallNodeProperties fn = ReadCall(env, graph, function.Value());
    CHECK(fn.name == env.Intern("Fn"));
    CHECK(fn.script == BuilderScript);
    CHECK(fn.scriptVersion == BuilderScriptVersion);
    CHECK(PinsAre(env, fn.inputs, {"X"}));
    CHECK(PinsAre(env, fn.outputs, {"Y"}));

    const PlumeGraphPinSpec statics[] = {{"Use Probability", "bool", true}, {"Curve", "CurvePort"}};
    auto module = graph.CallModule("SpawnRate", BuilderScript, BuilderScriptVersion,
                                   Span<const PlumeGraphPinSpec>(statics));
    REQUIRE(module);
    const PlumeCallNodeProperties call = ReadCall(env, graph, module.Value());
    CHECK(PinsAre(env, call.inputs, {"Source", "Use Probability", "Curve"}));
    CHECK(call.inputs[1].isStatic);
    CHECK(!call.inputs[2].isStatic);
    CHECK(PinsAre(env, call.outputs, {"Dest"}));
}

// callee 주 그래프의 노출 입력에서 호출 핀을 얻는다: 정적·포트 입력은 차례대로 들어가고, 맵·
// 비노출·Attribute 용도·엔진 상수·공통 입자 속성·같은 이름 반복은 빠진다. 주 그래프가 없으면
// CorruptData이고 out은 그대로다.
TEST(PlumeGraphBuilder_ModuleInputPins) {
    pct::ScriptEnv env;
    nodegraph::GraphDocument callee(env.allocator);
    PlumeGraphBuilder script(env.allocator, callee, env.names, env.objects,
                             env.objects.OwnerAccess(), BuilderNodeHigh + 1);
    REQUIRE(script.Begin(BuilderMainGraph));
    REQUIRE(script.Input("Map", "parameterMap", PlumeInputUsage::Parameter));
    REQUIRE(script.Input("Use Probability", "bool", PlumeInputUsage::Parameter, true));
    REQUIRE(script.Input("Curve", "CurvePort", PlumeInputUsage::Parameter));
    REQUIRE(script.Input("Engine.DeltaTime", "float", PlumeInputUsage::Parameter));
    REQUIRE(script.Input("Particles.Position", "Vector3f", PlumeInputUsage::Parameter));
    REQUIRE(script.Input("Curve", "CurvePort", PlumeInputUsage::Parameter));
    REQUIRE(script.Input("Rate", "float", PlumeInputUsage::Attribute));
    PlumeInputNodeProperties hidden(env.allocator);
    auto hiddenName = script.Intern("Hidden");
    auto hiddenType = script.Intern("float");
    REQUIRE((hiddenName && hiddenType));
    hidden.name = hiddenName.Value();
    hidden.type = hiddenType.Value();
    hidden.exposed = false;
    REQUIRE(script.AddRecord(PlumeNodeKind::Input, hidden));
    REQUIRE(script.Input("Rate", "float", PlumeInputUsage::Parameter));
    REQUIRE(script.Canonicalize());

    nodegraph::GraphDocument document(env.allocator);
    PlumeGraphBuilder graph(env.allocator, document, env.names, env.objects,
                            env.objects.OwnerAccess(), BuilderNodeHigh);
    REQUIRE(graph.Begin(BuilderMainGraph));
    Array<PlumeGraphPin> pins(env.allocator);
    REQUIRE(graph.AppendModuleInputPins(callee, pins));
    REQUIRE(PinsAre(env, pins, {"Use Probability", "Curve", "Rate"}));
    CHECK(pins[0].isStatic);
    CHECK(!pins[1].isStatic);
    CHECK(pins[1].type == env.Intern("CurvePort"));

    auto call = graph.CallModuleFor("SpawnRate", BuilderScript, BuilderScriptVersion, callee);
    REQUIRE(call);
    const PlumeCallNodeProperties properties = ReadCall(env, graph, call.Value());
    CHECK(PinsAre(env, properties.inputs, {"Source", "Use Probability", "Curve", "Rate"}));
    CHECK(PinsAre(env, properties.outputs, {"Dest"}));

    nodegraph::GraphDocument empty(env.allocator);
    const auto broken = graph.AppendModuleInputPins(empty, pins);
    CHECK((!broken && broken.Error() == ErrorCode::CorruptData));
    CHECK(pins.Size() == 3);
}

// 사슬: Then·Write가 앞을 Dest로 옮기고, 이미터 참조는 OutputMap으로, End는 앞을 바꾸지 않는다.
TEST(PlumeGraphBuilder_ChainFront) {
    pct::ScriptEnv env;
    nodegraph::GraphDocument document(env.allocator);
    PlumeGraphBuilder graph(env.allocator, document, env.names, env.objects,
                            env.objects.OwnerAccess(), BuilderNodeHigh);
    REQUIRE(graph.Begin(BuilderMainGraph));
    auto map = graph.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    auto output = graph.Output(PlumeScriptRole::SystemSpawn);
    auto ref = graph.EmitterRef(pct::StageEmitterId(0), PlumeScriptRole::EmitterSpawn);
    REQUIRE((map && output && ref));
    PlumeGraphChain chain(graph, map.Value(), "Output");
    const float rate[] = {BuilderRate};
    auto set = chain.WriteFloats("System.Rate", "float", Span<const float>(rate));
    REQUIRE(set);
    CHECK(chain.Front() == set.Value());
    CHECK(chain.FrontPin() == "Dest");
    const Guid refs[] = {ref.Value()};
    REQUIRE(chain.ThroughEmitterRefs(Span<const Guid>(refs)));
    CHECK(chain.Front() == ref.Value());
    CHECK(chain.FrontPin() == "OutputMap");
    REQUIRE(chain.End(output.Value()));
    CHECK(chain.Front() == ref.Value());
    CHECK(graph.Main().edges.Size() == 3);
    CHECK(graph.Find(set.Value())->inputDefaults.Size() == 1);
}

// 시스템 단계 틀은 이미터 1개 이상 상한 이하만 받는다.
TEST(PlumeGraphBuilder_SystemStagesEmitterCount) {
    pct::ScriptEnv env;
    nodegraph::GraphDocument document(env.allocator);
    PlumeGraphBuilder graph(env.allocator, document, env.names, env.objects,
                            env.objects.OwnerAccess(), BuilderNodeHigh);
    REQUIRE(graph.Begin(BuilderMainGraph));
    const auto none = AddPlumeSystemStages(graph, Span<const Guid>());
    CHECK((!none && none.Error() == ErrorCode::InvalidArgument));
    Guid many[PlumeSystemGraphMaxEmitters + 1];
    for (usize index = 0; index < PlumeSystemGraphMaxEmitters + 1; ++index) {
        many[index] = pct::StageEmitterId(index);
    }

    const auto tooMany = AddPlumeSystemStages(graph, Span<const Guid>(many));
    CHECK((!tooMany && tooMany.Error() == ErrorCode::InvalidArgument));
    CHECK(graph.Main().nodes.IsEmpty());
}

// 시스템 갱신에 System State 호출을 주면 맵 → 호출 → 첫 이미터 갱신 참조 차례다(PUD549). 시스템
// 생성 사슬은 그대로이고, 주지 않으면 맵이 바로 참조로 간다.
TEST(PlumeGraphBuilder_SystemStagesSystemState) {
    pct::ScriptEnv env;
    nodegraph::GraphDocument callee(env.allocator);
    PlumeGraphBuilder script(env.allocator, callee, env.names, env.objects,
                             env.objects.OwnerAccess(), BuilderNodeHigh + 1);
    REQUIRE(script.Begin(BuilderMainGraph));
    REQUIRE(script.Input("Map", "parameterMap", PlumeInputUsage::Parameter));
    REQUIRE(script.Canonicalize());

    const auto edgeTo = [](const nodegraph::Graph& main, Guid node) noexcept {
        for (const nodegraph::GraphEdge& edge : main.edges) {
            if (edge.toNode == node) {
                return edge.fromNode;
            }
        }

        return Guid();
    };
    const Guid ids[] = {pct::StageEmitterId(0)};
    for (const bool withState : {false, true}) {
        nodegraph::GraphDocument document(env.allocator);
        PlumeGraphBuilder graph(env.allocator, document, env.names, env.objects,
                                env.objects.OwnerAccess(), BuilderNodeHigh);
        REQUIRE(graph.Begin(BuilderMainGraph));
        Guid state;
        if (withState) {
            auto call =
                graph.CallModuleFor("SystemState", BuilderScript, BuilderScriptVersion, callee);
            REQUIRE(call);
            state = call.Value();
        }

        auto stages = AddPlumeSystemStages(graph, Span<const Guid>(ids), state);
        REQUIRE(stages);
        const nodegraph::Graph& main = graph.Main();
        const Guid firstUpdate = stages.Value().updateRefs[0];
        if (withState) {
            CHECK(edgeTo(main, firstUpdate) == state);
            CHECK(!(edgeTo(main, state) == Guid()));
        } else {
            CHECK(!(edgeTo(main, firstUpdate) == Guid()));
        }

        CHECK(edgeTo(main, stages.Value().update) == firstUpdate);
    }
}

// 단계 틀(이미터 둘)로 만든 시스템이 실행 상태 경고 없이 컴파일되고 두 이미터 결과가 있다.
namespace {

// 단계 틀로 이미터 둘·시스템을 조립해 컴파일한다. random이 None이 아니면 이미터 입자 생성에
// "Numeric::Rand Float"(Max를 잇지 않음)을 두어 그 결과를 Particles.PlumeRandom에 쓴다.
enum class StagesRandom : uint8 {
    None,
    Untyped,
    Typed
};

Result<PlumeCompiledSystem> CompileStages(pct::ScriptEnv& env, StagesRandom random) noexcept {
    nodegraph::GraphDocument emitterDocuments[2] = {nodegraph::GraphDocument(env.allocator),
                                                    nodegraph::GraphDocument(env.allocator)};
    PlumeSystemCompileEmitter emitters[2];
    const StringView names[] = {pct::SystemEmitterA, pct::SystemEmitterB};
    for (usize index = 0; index < 2; ++index) {
        PlumeGraphBuilder emitter(env.allocator, emitterDocuments[index], env.names, env.objects,
                                  env.objects.OwnerAccess(), BuilderNodeHigh + index);
        pct::Need(static_cast<bool>(emitter.Begin(BuilderMainGraph)), "stage graph was not built");
        auto stages = AddPlumeEmitterStages(emitter);
        pct::Need(static_cast<bool>(stages), "stage graph was not built");
        const PlumeEmitterGraphNodes& nodes = stages.Value();
        PlumeGraphChain emitterSpawn(emitter, nodes.map, "Output");
        const int32 active[] = {0};
        pct::Need(static_cast<bool>(emitterSpawn.WriteInts("Emitter.ExecutionState",
                                                           PlumeExecutionStateTypeName,
                                                           Span<const int32>(active))),
                  "stage graph was not built");
        pct::Need(static_cast<bool>(emitterSpawn.End(nodes.emitterSpawn)),
                  "stage graph was not built");
        pct::Need(static_cast<bool>(
                      PlumeGraphChain(emitter, nodes.map, "Output").End(nodes.emitterUpdate)),
                  "stage graph was not built");
        PlumeGraphChain particleSpawn(emitter, nodes.map, "Output");
        const float age[] = {pct::SystemSpawnAge};
        pct::Need(static_cast<bool>(
                      particleSpawn.WriteFloats("Particles.Age", "float", Span<const float>(age))),
                  "stage graph was not built");
        if (random != StagesRandom::None) {
            const PlumeGraphPinSpec types[] = {{"Max", "float"}};
            auto op = random == StagesRandom::Typed
                          ? emitter.Op("Numeric::Rand Float", Span<const PlumeGraphPinSpec>(types))
                          : emitter.Op("Numeric::Rand Float");
            pct::Need(static_cast<bool>(op), "stage graph was not built");
            if (random == StagesRandom::Typed) {
                const float max[] = {1.0f};
                pct::Need(
                    static_cast<bool>(emitter.SetFloats(op.Value(), "Max", Span<const float>(max))),
                    "stage graph was not built");
            }

            pct::Need(static_cast<bool>(particleSpawn.Store(op.Value(), "Result",
                                                            "Particles.PlumeRandom", "float")),
                      "stage graph was not built");
        }

        pct::Need(static_cast<bool>(particleSpawn.End(nodes.particleSpawn)),
                  "stage graph was not built");
        pct::Need(static_cast<bool>(
                      PlumeGraphChain(emitter, nodes.map, "Output").End(nodes.particleUpdate)),
                  "stage graph was not built");
        pct::Need(static_cast<bool>(emitter.Canonicalize()), "stage graph was not built");
        emitters[index].id = pct::StageEmitterId(index);
        emitters[index].name = names[index];
        emitters[index].document = &emitterDocuments[index];
        emitters[index].emitterSpawnOutput = nodes.emitterSpawn;
        emitters[index].emitterUpdateOutput = nodes.emitterUpdate;
        emitters[index].particleSpawnOutput = nodes.particleSpawn;
        emitters[index].particleUpdateOutput = nodes.particleUpdate;
    }

    nodegraph::GraphDocument systemDocument(env.allocator);
    PlumeGraphBuilder system(env.allocator, systemDocument, env.names, env.objects,
                             env.objects.OwnerAccess(), BuilderNodeHigh + 2);
    pct::Need(static_cast<bool>(system.Begin(BuilderMainGraph)), "stage graph was not built");
    const Guid ids[] = {pct::StageEmitterId(0), pct::StageEmitterId(1)};
    auto stages = AddPlumeSystemStages(system, Span<const Guid>(ids));
    pct::Need(static_cast<bool>(stages), "stage graph was not built");
    CHECK(stages.Value().emitterCount == 2);
    pct::Need(static_cast<bool>(system.Canonicalize()), "stage graph was not built");
    PlumeSystemCompileRequest request{systemDocument, env.registry};
    request.spawnOutput = stages.Value().spawn;
    request.updateOutput = stages.Value().update;
    request.emitters = Span<const PlumeSystemCompileEmitter>(emitters);
    return CompilePlumeSystem(request);
}

} // namespace

// 단계 틀로 만든 시스템이 상태 경고 없이 컴파일된다.
TEST(PlumeGraphBuilder_StagesCompile) {
    pct::ScriptEnv env;
    auto compiled = CompileStages(env, StagesRandom::None);
    REQUIRE(compiled);
    CHECK(pct::SystemCount(compiled.Value(), PlumeCompileMessageCode::SystemStateNotWritten) == 0);
    CHECK(pct::SystemCount(compiled.Value(), PlumeCompileMessageCode::EmitterStateNotWritten) == 0);
    CHECK(compiled.Value().emitters.Size() == 2);
}

// 잇지 않은 GenericNumeric 연산 입력은 UnresolvedNumeric이고(이미터마다 하나), Op(name, pinTypes)로
// 타입을 정하면 컴파일된다(Sandbox plume-sprites의 깊이 정렬 이미터가 쓰는 길).
TEST(PlumeGraphBuilder_OpPinTypes) {
    pct::ScriptEnv env;
    auto untyped = CompileStages(env, StagesRandom::Untyped);
    REQUIRE(untyped);
    CHECK(pct::SystemCount(untyped.Value(), PlumeCompileMessageCode::UnresolvedNumeric) == 2);
    pct::ScriptEnv typedEnv;
    auto typed = CompileStages(typedEnv, StagesRandom::Typed);
    REQUIRE(typed);
    CHECK(pct::SystemCount(typed.Value(), PlumeCompileMessageCode::UnresolvedNumeric) == 0);
    CHECK(typed.Value().emitters.Size() == 2);
}

} // namespace rocks::plume_tools_test
