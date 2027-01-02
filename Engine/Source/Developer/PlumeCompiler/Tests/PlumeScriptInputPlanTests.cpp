#include <PlumeTestFixtures/PlumeCollectionTestTable.h>
#include <PlumeTestFixtures/PlumeDataRunTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Math/Float16.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeEngineValue.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumePreviousUniform.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <Plume/PlumeCollectionRead.h>
#include <Plume/PlumeCollectionSource.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCompiledFormat.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <TestSupport/Test.h>

// PU5b1 스크립트 입력 채우기 계획 시험이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.5·8.16.9절): 같은 결과 형식·같은 값으로 계획이 채운 uniform
// slot과 매개변수 열이 시험 틀 DataRunFill과 bit로 같다(근원 다섯 종류, half User, 이미터 번호 있는
// Engine, bool User, 저장소에 없는 이름·타입 다른 이름 → 0과 인스턴스마다 경고 표지 한 번).
namespace rocks::plume_compiler_test {

namespace {

constexpr usize PlanRows = 3;
constexpr int32 PlanEmitter = 0;
constexpr int32 PlanSystemEmitter = -1;
constexpr int32 PlanNumParticlesBase = 40;
constexpr int32 PlanExecutionCountBase = 7;
constexpr int32 PlanTotalSpawnedBase = 1000;
constexpr int32 PlanTypedValue = 5;
// 사용자 이름 차례다(users 배열과 같다).
constexpr usize PlanUserAbsent = 3;
constexpr usize PlanUserHalf = 2;
constexpr usize PlanUserTyped = 4;
constexpr int32 PlanSecondRow = 1;
constexpr int32 PlanChangedSpawnGroup = 3;
constexpr uint8 PlanWarned = 1;

float PlanScale(usize row) noexcept {
    return 0.5f + static_cast<float>(row);
}

// binary16로 정확한 값이다(넓힌 float32가 같은 값).
float PlanHalf(usize row) noexcept {
    return 0.25f * static_cast<float>(row + 1) + 0.125f;
}

bool PlanFlag(usize row) noexcept {
    return row % 2 == 1;
}

// 행(인스턴스)마다 다른 프레임 값이다.
PlumeEngineFrame PlanFrame(usize row, Span<const PlumeEngineEmitterFrame> emitters) noexcept {
    PlumeEngineFrame frame;
    const float offset = static_cast<float>(row);
    frame.deltaTime = 0.125f + offset;
    frame.inverseDeltaTime = 1.0f / frame.deltaTime;
    frame.systemAge = 2.0f + offset * 0.5f;
    frame.ownerPosition = Vec3(10.0f + offset, 20.0f - offset, 30.5f);
    frame.ownerExecutionState =
        row % 2 == 0 ? PlumeExecutionState::Active : PlumeExecutionState::Inactive;
    frame.emitters = emitters;
    return frame;
}

PlumeEngineEmitterFrame PlanEmitterFrame(usize row) noexcept {
    PlumeEngineEmitterFrame emitter;
    emitter.id = PlanEmitter;
    emitter.numParticles = PlanNumParticlesBase + static_cast<int32>(row);
    emitter.executionCount = PlanExecutionCountBase + static_cast<int32>(row);
    emitter.totalSpawnedParticles = PlanTotalSpawnedBase + static_cast<int32>(row);
    return emitter;
}

// DataRunFill 값 함수: 엔진 값은 같은 프레임의 공급 함수, User 값은 기대 값(저장소와 따로 정함 —
// 없는 이름·타입 다른 이름은 0)이다.
struct PlanValues {
    uint32 operator()(PlumeUniformSourceKind kind, StringView name, uint32 component, int32 emitter,
                      usize row) const noexcept {
        if (kind == PlumeUniformSourceKind::Engine) {
            auto value = PlumeFindEngineValue(name);
            Need(static_cast<bool>(value), "plan test engine value is missing");
            const PlumeEngineValueContext context{
                &frames[row], emitter >= 0 ? emitter : scriptEmitter, scriptEmitter < 0};
            return PlumeEngineValueBits(value.Value(), context, component);
        }

        if (kind != PlumeUniformSourceKind::User || component != 0) {
            return 0;
        }

        if (name == "User.Scale") {
            return FloatBits(PlanScale(row));
        }

        if (name == "User.Half") {
            return FloatBits(PlanHalf(row));
        }

        if (name == "User.Flag") {
            return PlanFlag(row) ? 0xFFFFFFFFu : 0u;
        }

        return 0;
    }

    Span<const PlumeEngineFrame> frames;
    int32 scriptEmitter = PlanSystemEmitter;
};

// 인스턴스(행)마다 User 저장소다: User.Absent는 넣지 않고 User.Typed는 int로 넣는다.
void PlanFillStore(PlumeParameterStore& store, usize row) noexcept {
    Need(static_cast<bool>(store.AddParameter("User.Scale", PlumeTypes::Float)) &&
             static_cast<bool>(store.AddParameter("User.Flag", PlumeTypes::Bool)) &&
             static_cast<bool>(store.AddParameter("User.Half", PlumeTypes::Half)) &&
             static_cast<bool>(store.AddParameter("User.Typed", PlumeTypes::Int)),
         "plan test store failed");
    Need(static_cast<bool>(store.SetFloat("User.Scale", PlanScale(row))) &&
             static_cast<bool>(store.SetBool("User.Flag", PlanFlag(row))) &&
             static_cast<bool>(store.SetHalf("User.Half", PlanHalf(row))) &&
             static_cast<bool>(store.SetInt("User.Typed", PlanTypedValue)),
         "plan test store values failed");
}

// 시험 시스템이다. 시스템 갱신은 호출 G(즉시 상수) 뒤 Engine.DeltaTime(uniform)·
// Engine.Owner.Position·Engine.Owner.ExecutionState·Engine.System.Age·User.Scale·User.Flag(bool)·
// 없는 User.Gone(매개변수)을 읽고, 이미터 A 갱신 틀은 Engine.Emitter.NumParticles(이미터 번호 있는
// 매개변수)를 읽는다. 입자 생성은 User.Scale·Engine.ExecutionCount, 입자 갱신은 System.S(인스턴스
// 속성)·User.Half·User.Absent·User.Typed·Engine.Emitter.NumParticles·Engine.ExecutionCount·
// Engine.Emitter.TotalSpawnedParticles·System.E(int 인스턴스 속성)·Emitter.SpawnGroup을 uniform으로
// 읽는다.
PlumeCompiledSystemData PlanCompile() noexcept {
    ScriptEnv env;
    ScriptDoc accel(env);
    SystemAccelModule(accel, "float", "System.Acc");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), accel);
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    SystemReads(emitterA, emitterA.emitterUpdate,
                {{"Engine.Emitter.NumParticles", "int", "Emitter.Count"}});
    SystemReads(
        emitterA, emitterA.particleSpawn,
        {{"User.Scale", "float", "Particles.U"}, {"Engine.ExecutionCount", "int", "Particles.C"}});
    SystemReads(emitterA, emitterA.particleUpdate,
                {{"System.S", "float", "Particles.S"},
                 {"User.Half", "half", "Particles.H"},
                 {"User.Absent", "float", "Particles.B"},
                 {"User.Typed", "float", "Particles.T"},
                 {"Engine.Emitter.NumParticles", "int", "Particles.N"},
                 {"Engine.ExecutionCount", "int", "Particles.E"},
                 {"Engine.Emitter.TotalSpawnedParticles", "int", "Particles.TS"},
                 {"System.E", PlumeExecutionStateTypeName, "Particles.ES"},
                 {"Emitter.SpawnGroup", "int", "Particles.SG"}});
    SystemDoc system(env, true, StringView(), {}, true);
    system.scripts = &scripts;
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Scale"), PlumeTypes::Float},
                                            {env.Intern("User.Flag"), PlumeTypes::Bool},
                                            {env.Intern("User.Half"), PlumeTypes::Half},
                                            {env.Intern("User.Absent"), PlumeTypes::Float},
                                            {env.Intern("User.Typed"), PlumeTypes::Float}};
    system.userParameters = users;
    ScriptDoc& doc = system.doc;
    const Guid call = ModuleCall(doc, "G", CallScriptId(1));
    const Guid get = doc.MapGet({{"Engine.DeltaTime", "float"},
                                 {"Engine.Owner.Position", "position"},
                                 {"Engine.Owner.ExecutionState", PlumeExecutionStateTypeName},
                                 {"Engine.System.Age", "float"},
                                 {"User.Scale", "float"},
                                 {"User.Flag", "bool"},
                                 {"User.Gone", "float"}});
    const Guid set = doc.MapSet({{"System.D", "float"},
                                 {"System.P", "position"},
                                 {"System.E", PlumeExecutionStateTypeName},
                                 {"System.A", "float"},
                                 {"System.S", "float"},
                                 {"System.F", "bool"},
                                 {"System.G", "float"}});
    doc.Connect(system.updateMap, "Output", call, "Source");
    doc.Connect(call, "Dest", get, "Source");
    doc.Connect(call, "Dest", set, "Source");
    doc.Connect(get, "Engine.DeltaTime", set, "System.D");
    doc.Connect(get, "Engine.Owner.Position", set, "System.P");
    doc.Connect(get, "Engine.Owner.ExecutionState", set, "System.E");
    doc.Connect(get, "Engine.System.Age", set, "System.A");
    doc.Connect(get, "User.Scale", set, "System.S");
    doc.Connect(get, "User.Flag", set, "System.F");
    doc.Connect(get, "User.Gone", set, "System.G");
    system.CloseUpdate(set, "Dest");
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    Need(compiled.succeeded, "plan test system did not compile");
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)),
         "plan test write failed");
    PlumeCompiledSystemData data;
    Need(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)),
         "plan test read failed");
    return data;
}

// 근원 종류가 kind인 첫 uniform 번호다(없으면 시험 실패).
usize PlanFindUniform(const PlumeCompiledScriptData& script, PlumeUniformSourceKind kind) noexcept {
    for (usize index = 0; index < script.uniforms.Size(); ++index) {
        if (script.uniforms[index].source.kind == kind) {
            return index;
        }
    }

    Need(false, "plan test uniform kind is missing");
    return 0;
}

// 보간 생성 역할로 바꾼 script에 uniforms[pair]의 이전 값 uniform(이름 name, 근원 kind, slot은
// uniform 끝 뒤)을 붙인다. 붙인 uniform의 첫 slot을 돌려준다(08.18.3절).
uint32 PlanAppendPrevious(PlumeCompiledScriptData& script, usize pair, StringView name,
                          PlumeUniformSourceKind kind) noexcept {
    script.role = PlumeScriptRole::ParticleSpawnInterpolated;
    PlumeCompiledUniformData previous(TestAllocator());
    const PlumeCompiledUniformData& current = script.uniforms[pair];
    previous.type = current.type;
    previous.firstSlot = script.stats.uniformCount;
    previous.slotCount = current.slotCount;
    previous.source = current.source;
    previous.source.kind = kind;
    previous.source.previous = true;
    Need(static_cast<bool>(previous.name.TryAppend(name)), "plan test previous name failed");
    script.stats.uniformCount += previous.slotCount;
    const uint32 first = previous.firstSlot;
    Need(static_cast<bool>(script.uniforms.TryPushBack(Move(previous))),
         "plan test previous uniform failed");
    return first;
}

// PREV_ 접두사를 붙인 짝 이름이다.
String PlanPreviousName(const PlumeCompiledScriptData& script, usize pair) noexcept {
    String name(TestAllocator());
    Need(static_cast<bool>(name.TryAppend(PlumePreviousUniformPrefix)) &&
             static_cast<bool>(name.TryAppend(script.uniforms[pair].name.View())),
         "plan test previous name failed");
    return name;
}

bool PlanHasKind(const PlumeScriptInputPlan& plan, PlumeUniformSourceKind kind) noexcept {
    for (const PlumeScriptInputItem& item : plan.Uniforms()) {
        if (item.kind == kind) {
            return true;
        }
    }

    return false;
}

// 계획 uniform이 DataRunFill uniform과 bit로 같은가(LiveConstant는 FillConstants).
bool PlanUniformsMatch(const PlumeScriptInputPlan& plan, const DataRun& run,
                       const PlumeScriptInputSources& sources) noexcept {
    Array<uint32> uniforms(TestAllocator());
    Need(static_cast<bool>(uniforms.TryResize(plan.UniformCount())), "plan uniforms failed");
    for (uint32& slot : uniforms) {
        slot = 0xDEADBEEFu;
    }

    plan.FillConstants(uniforms.View());
    plan.FillUniforms(uniforms.View(), sources);
    if (uniforms.Size() != run.uniforms.Size()) {
        return false;
    }

    for (usize slot = 0; slot < uniforms.Size(); ++slot) {
        if (uniforms[slot] != run.uniforms[slot]) {
            return false;
        }
    }

    return true;
}

// 계획 매개변수 열(행마다 그 행의 프레임·저장소)이 DataRunFill 열과 bit로 같은가.
bool PlanParametersMatch(const PlumeScriptInputPlan& plan, const DataRun& run,
                         Span<const PlumeEngineFrame> frames, Span<PlumeParameterStore*> stores,
                         Span<const int32> userIndices, Span<uint8> warnings) noexcept {
    const uint32 floatColumns = run.parameterLayout.FloatComponentCount();
    const uint32 intColumns = run.parameterLayout.Int32ComponentCount();
    Array<Array<float>> floats(TestAllocator());
    Array<Array<int32>> ints(TestAllocator());
    Array<float*> floatPointers(TestAllocator());
    Array<int32*> intPointers(TestAllocator());
    for (uint32 index = 0; index < floatColumns; ++index) {
        Array<float> column(TestAllocator());
        Need(static_cast<bool>(column.TryResize(PlanRows)) &&
                 static_cast<bool>(floats.TryPushBack(Move(column))),
             "plan float column failed");
    }

    for (uint32 index = 0; index < intColumns; ++index) {
        Array<int32> column(TestAllocator());
        Need(static_cast<bool>(column.TryResize(PlanRows)) &&
                 static_cast<bool>(ints.TryPushBack(Move(column))),
             "plan int column failed");
    }

    for (Array<float>& column : floats) {
        Need(static_cast<bool>(floatPointers.TryPushBack(column.Data())), "plan pointers failed");
    }

    for (Array<int32>& column : ints) {
        Need(static_cast<bool>(intPointers.TryPushBack(column.Data())), "plan pointers failed");
    }

    for (usize row = 0; row < PlanRows; ++row) {
        PlumeScriptInputSources sources;
        sources.frame = &frames[row];
        sources.users = stores[row];
        sources.userIndices =
            userIndices.Slice(row * userIndices.Size() / PlanRows, userIndices.Size() / PlanRows);
        sources.userWarnings =
            warnings.Slice(row * warnings.Size() / PlanRows, warnings.Size() / PlanRows);
        plan.FillParameterRow(floatPointers.View(), intPointers.View(), row, sources);
    }

    bool same = true;
    for (usize row = 0; row < PlanRows; ++row) {
        for (uint32 index = 0; index < floatColumns; ++index) {
            same = same && FloatBits(floats[index][row]) == run.data.parameterFloatIn[index][row];
        }

        for (uint32 index = 0; index < intColumns; ++index) {
            same = same &&
                   static_cast<uint32>(ints[index][row]) == run.data.parameterIntIn[index][row];
        }
    }

    return same;
}

} // namespace

TEST(PlumeCompiler_InputPlanMatchesDataRunFill) {
    const PlumeCompiledSystemData data = PlanCompile();
    REQUIRE(data.emitters.Size() == 1);
    REQUIRE(data.userNames.Size() == 5);
    REQUIRE(data.userNames[PlanUserAbsent].View() == "User.Absent");
    REQUIRE(data.userNames[PlanUserTyped].View() == "User.Typed");

    // 행(인스턴스)마다 프레임·이미터 프레임·User 저장소다.
    PlumeEngineEmitterFrame emitterFrames[PlanRows];
    PlumeEngineFrame frames[PlanRows];
    PlumeParameterStore storeValues[PlanRows] = {PlumeParameterStore({.userRedirection = true}),
                                                 PlumeParameterStore({.userRedirection = true}),
                                                 PlumeParameterStore({.userRedirection = true})};
    PlumeParameterStore* stores[PlanRows];
    const usize userCount = data.userNames.Size();
    Array<int32> userIndices(TestAllocator());
    Array<uint8> warnings(TestAllocator());
    REQUIRE(static_cast<bool>(userIndices.TryResize(userCount * PlanRows)));
    REQUIRE(static_cast<bool>(warnings.TryResize(userCount * PlanRows)));
    for (uint8& warning : warnings) {
        warning = 0;
    }

    for (usize row = 0; row < PlanRows; ++row) {
        emitterFrames[row] = PlanEmitterFrame(row);
        frames[row] = PlanFrame(row, Span<const PlumeEngineEmitterFrame>(&emitterFrames[row], 1));
        PlanFillStore(storeValues[row], row);
        stores[row] = &storeValues[row];
        PlumeResolveUserIndices(data, storeValues[row],
                                userIndices.View().Slice(row * userCount, userCount));
    }

    CHECK(userIndices[PlanUserAbsent] == -1);
    CHECK(userIndices[PlanUserTyped] >= 0);

    // 시스템 생성·갱신: uniform(행 0 값)과 매개변수 열(행마다)이 같다.
    const PlanValues systemValues{Span<const PlumeEngineFrame>(frames, PlanRows),
                                  PlanSystemEmitter};
    for (const PlumeCompiledScriptData* script : {&data.systemSpawn, &data.systemUpdate}) {
        auto plan = PlumeScriptInputPlan::Build(*script, data, PlanSystemEmitter);
        REQUIRE(static_cast<bool>(plan));
        DataRun run(*script, data.instanceLayout, PlanRows);
        DataRunFill(run, data, nullptr, systemValues);
        PlumeScriptInputSources sources;
        sources.frame = &frames[DataRunInstanceRow];
        sources.users = stores[DataRunInstanceRow];
        sources.userIndices = userIndices.View().Slice(0, userCount);
        CHECK(PlanUniformsMatch(plan.Value(), run, sources));
        CHECK(PlanParametersMatch(plan.Value(), run, Span<const PlumeEngineFrame>(frames, PlanRows),
                                  Span<PlumeParameterStore*>(stores, PlanRows), userIndices.View(),
                                  warnings.View()));
    }

    auto update = PlumeScriptInputPlan::Build(data.systemUpdate, data, PlanSystemEmitter);
    REQUIRE(static_cast<bool>(update));
    CHECK(PlanHasKind(update.Value(), PlumeUniformSourceKind::Engine));
    CHECK(PlanHasKind(update.Value(), PlumeUniformSourceKind::LiveConstant));
    bool emitterParameter = false;
    bool unboundParameter = false;
    for (const PlumeScriptInputItem& item : update.Value().Parameters()) {
        emitterParameter = emitterParameter || (item.kind == PlumeUniformSourceKind::Engine &&
                                                item.emitter == PlanEmitter);
        unboundParameter = unboundParameter || item.kind == PlumeUniformSourceKind::Unbound;
    }

    CHECK(emitterParameter);
    CHECK(unboundParameter);

    // 시스템 갱신을 돌려 인스턴스 데이터셋(행 0)을 만든다 — 입자 스크립트의 InstanceAttribute 근원.
    DataRun systemUpdate(data.systemUpdate, data.instanceLayout, PlanRows);
    DataRunFill(systemUpdate, data, nullptr, systemValues);
    systemUpdate.Execute();
    ParticleSet instances;
    REQUIRE(static_cast<bool>(instances.Init(data.instanceLayout)));
    auto destination = instances.BeginSimulate();
    REQUIRE(static_cast<bool>(destination));
    REQUIRE(static_cast<bool>(instances.Allocate(static_cast<int32>(PlanRows))));
    ParticleBuffer& buffer = *instances.DestinationData();
    for (int32 index = 0; index < data.instanceLayout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = data.instanceLayout.Variable(index);
        REQUIRE(variable.halfCount == 0);
        for (usize row = 0; row < PlanRows; ++row) {
            for (uint32 component = 0; component < variable.floatCount; ++component) {
                buffer.FloatComponent(variable.floatStart + component)[row] =
                    systemUpdate.OutFloat(variable.name, component, row);
            }

            for (uint32 component = 0; component < variable.int32Count; ++component) {
                buffer.Int32Component(variable.int32Start + component)[row] =
                    systemUpdate.OutInt(variable.name, component, row);
            }
        }
    }

    instances.SetDestinationCount(static_cast<int32>(PlanRows));
    instances.EndSimulate();

    // 입자 생성·갱신: uniform이 같다(인스턴스 행 0). 갱신은 다섯 근원 중 InstanceAttribute·Engine·
    // User를 갖고, 없는 User.Absent·타입 다른 User.Typed는 0과 경고 표지 한 번이다.
    const PlanValues particleValues{Span<const PlumeEngineFrame>(frames, PlanRows), PlanEmitter};
    const PlumeCompiledEmitterData& emitter = data.emitters[0];
    for (const PlumeCompiledScriptData* script :
         {&emitter.particleSpawn, &emitter.particleUpdate}) {
        auto plan = PlumeScriptInputPlan::Build(*script, data, PlanEmitter);
        REQUIRE(static_cast<bool>(plan));
        DataRun run(*script, emitter.particleLayout, PlanRows);
        DataRunFill(run, data, &systemUpdate, particleValues);
        Array<uint8> rowWarnings(TestAllocator());
        REQUIRE(static_cast<bool>(rowWarnings.TryResize(userCount)));
        for (uint8& warning : rowWarnings) {
            warning = 0;
        }

        PlumeScriptInputSources sources;
        sources.frame = &frames[DataRunInstanceRow];
        sources.users = stores[DataRunInstanceRow];
        sources.userIndices = userIndices.View().Slice(0, userCount);
        sources.userWarnings = rowWarnings.View();
        sources.instances = instances.CurrentData();
        sources.instanceRow = static_cast<int32>(DataRunInstanceRow);
        CHECK(PlanUniformsMatch(plan.Value(), run, sources));
        if (script == &emitter.particleUpdate) {
            CHECK(PlanHasKind(plan.Value(), PlumeUniformSourceKind::InstanceAttribute));
            CHECK(PlanHasKind(plan.Value(), PlumeUniformSourceKind::User));
            CHECK(rowWarnings[PlanUserAbsent] == PlanWarned);
            CHECK(rowWarnings[PlanUserTyped] == PlanWarned);
            CHECK(rowWarnings[PlanUserHalf] == 0);
            // 두 번째 채우기는 표지가 이미 서 있어 경고를 다시 내지 않는다.
            CHECK(PlanUniformsMatch(plan.Value(), run, sources));
            CHECK(rowWarnings[PlanUserAbsent] == PlanWarned);

            // 인스턴스 행 1: InstanceAttribute slot이 시스템 갱신 출력 1행이다(float·int 성분 —
            // DataRunFill은 0행만 읽으므로 출력과 직접 비교한다).
            sources.instanceRow = PlanSecondRow;
            Array<uint32> rowOne(TestAllocator());
            REQUIRE(static_cast<bool>(rowOne.TryResize(plan.Value().UniformCount())));
            plan.Value().FillUniforms(rowOne.View(), sources);
            const usize second = static_cast<usize>(PlanSecondRow);
            bool rowSame = true;
            usize floatSlots = 0;
            usize intSlots = 0;
            for (const PlumeScriptInputItem& item : plan.Value().Uniforms()) {
                if (item.kind != PlumeUniformSourceKind::InstanceAttribute) {
                    continue;
                }

                const PlumeDataSetVariable variable = data.instanceLayout.Variable(item.index);
                for (uint32 component = 0; component < item.count; ++component) {
                    const bool isFloat = component < variable.floatCount;
                    const uint32 expected =
                        isFloat ? FloatBits(systemUpdate.OutFloat(variable.name, component, second))
                                : static_cast<uint32>(systemUpdate.OutInt(
                                      variable.name, component - variable.floatCount, second));
                    rowSame = rowSame && rowOne[item.first + component] == expected;
                    floatSlots += isFloat ? 1 : 0;
                    intSlots += isFloat ? 0 : 1;
                }
            }

            CHECK(rowSame);
            CHECK(floatSlots > 0);
            CHECK(intSlots > 0);
        }
    }
}

TEST(PlumeCompiler_InputPlanRunRefill) {
    // 실행마다 바뀌는 값(ExecutionCount·TotalSpawnedParticles·SpawnGroup)만 다시 쓰고 나머지 slot은
    // 그대로다.
    const PlumeCompiledSystemData data = PlanCompile();
    const PlumeCompiledScriptData& script = data.emitters[0].particleUpdate;
    auto plan = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
    REQUIRE(static_cast<bool>(plan));
    PlumeEngineEmitterFrame emitterFrame = PlanEmitterFrame(0);
    const PlumeEngineFrame frame =
        PlanFrame(0, Span<const PlumeEngineEmitterFrame>(&emitterFrame, 1));
    Array<uint32> uniforms(TestAllocator());
    REQUIRE(static_cast<bool>(uniforms.TryResize(plan.Value().UniformCount())));
    PlumeScriptInputSources sources;
    sources.frame = &frame;
    plan.Value().FillConstants(uniforms.View());
    plan.Value().FillUniforms(uniforms.View(), sources);
    Array<uint32> before(TestAllocator());
    REQUIRE(static_cast<bool>(before.TryAppend(uniforms.View())));

    PlumeEngineEmitterFrame changed = emitterFrame;
    changed.executionCount = 99;
    changed.totalSpawnedParticles = 12345;
    changed.numParticles = 777;
    changed.spawnGroup = PlanChangedSpawnGroup;
    const PlumeEngineFrame next = PlanFrame(0, Span<const PlumeEngineEmitterFrame>(&changed, 1));
    plan.Value().RefillRunUniforms(uniforms.View(), next);
    usize changedSlots = 0;
    bool numParticlesKept = true;
    for (const PlumeScriptInputItem& item : plan.Value().Uniforms()) {
        const bool run = item.kind == PlumeUniformSourceKind::Engine &&
                         (item.engineValue == PlumeEngineValue::ExecutionCount ||
                          item.engineValue == PlumeEngineValue::EmitterTotalSpawnedParticles ||
                          item.engineValue == PlumeEngineValue::EmitterSpawnGroup);
        for (uint32 component = 0; component < item.count; ++component) {
            const usize slot = item.first + component;
            if (run) {
                changedSlots += uniforms[slot] != before[slot] ? 1 : 0;
            } else {
                numParticlesKept = numParticlesKept && uniforms[slot] == before[slot];
            }
        }
    }

    CHECK(changedSlots == 3);
    CHECK(numParticlesKept);
}

TEST(PlumeCompiler_InputPlanRejectsCorruptSources) {
    // 결과 형식과 어긋난 근원은 CorruptData, User 타입 layout이 slot 수와 다르면 TypeMismatch다.
    PlumeCompiledSystemData data = PlanCompile();
    PlumeCompiledScriptData& script = data.emitters[0].particleUpdate;
    REQUIRE(!script.uniforms.IsEmpty());
    PlumeCompiledUniformData& uniform = script.uniforms[0];
    const PlumeUniformSource saved = uniform.source;
    const uint32 savedSlot = uniform.firstSlot;

    uniform.firstSlot = script.stats.uniformCount;
    auto outside = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
    REQUIRE(!outside);
    CHECK(outside.Error() == ErrorCode::CorruptData);
    uniform.firstSlot = savedSlot;

    uniform.source.kind = PlumeUniformSourceKind::Engine;
    uniform.source.index = static_cast<int32>(PlumeEngineValueCount);
    auto engine = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
    REQUIRE(!engine);
    CHECK(engine.Error() == ErrorCode::CorruptData);

    uniform.source.kind = PlumeUniformSourceKind::User;
    uniform.source.index = static_cast<int32>(data.userNames.Size());
    auto user = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
    REQUIRE(!user);
    CHECK(user.Error() == ErrorCode::CorruptData);

    uniform.source.kind = PlumeUniformSourceKind::LiveConstant;
    uniform.source.index = static_cast<int32>(data.liveConstants.Size());
    auto live = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
    REQUIRE(!live);
    CHECK(live.Error() == ErrorCode::CorruptData);

    uniform.source.kind = PlumeUniformSourceKind::InstanceAttribute;
    uniform.source.index = data.instanceLayout.VariableCount();
    auto instance = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
    REQUIRE(!instance);
    CHECK(instance.Error() == ErrorCode::CorruptData);

    // Collection 근원 번호가 형식 컬렉션 매개변수 표 밖이다(Docs/Design/Plume/
    // 12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.6절).
    uniform.source.kind = PlumeUniformSourceKind::Collection;
    uniform.source.index = static_cast<int32>(data.collectionParameters.Size());
    auto collection = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
    REQUIRE(!collection);
    CHECK(collection.Error() == ErrorCode::CorruptData);

    // User 근원인데 타입 layout 성분 수가 slot 수와 다르다(matrix 16 ≠ slot 수).
    uniform.source.kind = PlumeUniformSourceKind::User;
    uniform.source.index = 0;
    const PlumeTypeId savedType = uniform.type;
    uniform.type = PlumeTypes::Matrix;
    auto layout = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
    REQUIRE(!layout);
    CHECK(layout.Error() == ErrorCode::TypeMismatch);
    uniform.type = savedType;
    uniform.source = saved;
    CHECK(static_cast<bool>(PlumeScriptInputPlan::Build(script, data, PlanEmitter)));
}

TEST(PlumeCompiler_InputPlanPreviousSources) {
    // 이전 값 근원(08.18.4절): 보간 생성이 아닌 역할·즉시 상수 이전 값·짝 없음·접두사 없음은
    // CorruptData다. User 이전 값은 FillUniforms가 건너뛰고 FillPreviousCopies가 짝 slot의 이전
    // 사본에서 복사하며, Engine 이전 값은 짝 없이 previousFrame에서 읽는다.
    using K = PlumeUniformSourceKind;
    {
        PlumeCompiledSystemData data = PlanCompile();
        PlumeCompiledScriptData& script = data.emitters[0].particleUpdate;
        const usize user = PlanFindUniform(script, K::User);
        const String name = PlanPreviousName(script, user);
        PlanAppendPrevious(script, user, name.View(), K::User);
        script.role = PlumeScriptRole::ParticleSpawn;
        auto role = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
        REQUIRE(!role);
        CHECK(role.Error() == ErrorCode::CorruptData);
    }

    {
        PlumeCompiledSystemData data = PlanCompile();
        PlumeCompiledScriptData& script = data.emitters[0].particleUpdate;
        const usize user = PlanFindUniform(script, K::User);
        const String name = PlanPreviousName(script, user);
        PlanAppendPrevious(script, user, name.View(), K::LiveConstant);
        auto live = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
        REQUIRE(!live);
        CHECK(live.Error() == ErrorCode::CorruptData);
    }

    for (const StringView badName : {StringView("PREV_User.Nope"), StringView("User.Previous")}) {
        PlumeCompiledSystemData data = PlanCompile();
        PlumeCompiledScriptData& script = data.emitters[0].particleUpdate;
        PlanAppendPrevious(script, PlanFindUniform(script, K::User), badName, K::User);
        auto unpaired = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
        REQUIRE(!unpaired);
        CHECK(unpaired.Error() == ErrorCode::CorruptData);
    }

    // User 이전 값: 짝 slot의 이전 사본 값이 이전 값 slot에 들어가고 다른 slot은 그대로다.
    {
        PlumeCompiledSystemData data = PlanCompile();
        PlumeCompiledScriptData& script = data.emitters[0].particleUpdate;
        const usize user = PlanFindUniform(script, K::User);
        const uint32 pairFirst = script.uniforms[user].firstSlot;
        const uint32 count = script.uniforms[user].slotCount;
        const String name = PlanPreviousName(script, user);
        const uint32 first = PlanAppendPrevious(script, user, name.View(), K::User);
        auto plan = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
        REQUIRE(static_cast<bool>(plan));
        CHECK(plan.Value().HasPreviousCopies());
        constexpr uint32 untouched = 0xDEADBEEFu;
        constexpr uint32 previousBase = 0x1000u;
        Array<uint32> uniforms(TestAllocator());
        Array<uint32> previous(TestAllocator());
        REQUIRE(static_cast<bool>(uniforms.TryResize(plan.Value().UniformCount())));
        REQUIRE(static_cast<bool>(previous.TryResize(plan.Value().UniformCount())));
        for (usize slot = 0; slot < uniforms.Size(); ++slot) {
            uniforms[slot] = untouched;
            previous[slot] = previousBase + static_cast<uint32>(slot);
        }

        // FillUniforms는 User 이전 값 slot을 쓰지 않는다.
        PlumeScriptInputSources sources;
        plan.Value().FillUniforms(uniforms.View(), sources);
        for (uint32 component = 0; component < count; ++component) {
            CHECK(uniforms[first + component] == untouched);
        }

        for (uint32& slot : uniforms) {
            slot = untouched;
        }

        plan.Value().FillPreviousCopies(uniforms.View(), previous.View());
        for (usize slot = 0; slot < uniforms.Size(); ++slot) {
            const bool copied = slot >= first && slot < first + count;
            const uint32 expected =
                copied ? previousBase + pairFirst + static_cast<uint32>(slot - first) : untouched;
            CHECK(uniforms[slot] == expected);
        }
    }

    // Engine 이전 값: 짝 사본이 없고(HasPreviousCopies false) 값은 previousFrame에서 읽는다.
    {
        PlumeCompiledSystemData data = PlanCompile();
        PlumeCompiledScriptData& script = data.emitters[0].particleUpdate;
        const usize engine = PlanFindUniform(script, K::Engine);
        const uint32 current = script.uniforms[engine].firstSlot;
        const uint32 count = script.uniforms[engine].slotCount;
        const String name = PlanPreviousName(script, engine);
        const uint32 first = PlanAppendPrevious(script, engine, name.View(), K::Engine);
        auto plan = PlumeScriptInputPlan::Build(script, data, PlanEmitter);
        REQUIRE(static_cast<bool>(plan));
        CHECK(!plan.Value().HasPreviousCopies());
        PlumeEngineEmitterFrame emitterFrames[2] = {PlanEmitterFrame(0), PlanEmitterFrame(1)};
        const PlumeEngineFrame now =
            PlanFrame(0, Span<const PlumeEngineEmitterFrame>(&emitterFrames[0], 1));
        const PlumeEngineFrame before =
            PlanFrame(1, Span<const PlumeEngineEmitterFrame>(&emitterFrames[1], 1));
        const usize constant = static_cast<usize>(script.uniforms[engine].source.index);
        REQUIRE(constant < PlumeEngineConstants().Size());
        auto value = PlumeFindEngineValue(PlumeEngineConstants()[constant].name);
        REQUIRE(static_cast<bool>(value));
        Array<uint32> uniforms(TestAllocator());
        REQUIRE(static_cast<bool>(uniforms.TryResize(plan.Value().UniformCount())));
        PlumeScriptInputSources sources;
        sources.frame = &now;
        sources.previousFrame = &before;
        plan.Value().FillUniforms(uniforms.View(), sources);
        const PlumeEngineValueContext nowContext{&now, PlanEmitter, false};
        const PlumeEngineValueContext beforeContext{&before, PlanEmitter, false};
        for (uint32 component = 0; component < count; ++component) {
            CHECK(uniforms[current + component] ==
                  PlumeEngineValueBits(value.Value(), nowContext, component));
            CHECK(uniforms[first + component] ==
                  PlumeEngineValueBits(value.Value(), beforeContext, component));
        }

        CHECK(PlumeEngineValueBits(value.Value(), nowContext, 0) !=
              PlumeEngineValueBits(value.Value(), beforeContext, 0));
    }
}

TEST(PlumeCompiler_InputPlanSystemCollectionRows) {
    // 시스템 단계의 half User·NPC. 읽기는 인스턴스 매개변수 열이다(Docs/Design/Plume/
    // 12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.10절 PUD539·PUD548). half는
    // float 열로 넓고, 두 행(인스턴스)이 다른 User 값·다른 컬렉션 byte·다른 tile이면 행마다 값이
    // 다르다(position은 World 값 − 그 행 tile 원점).
    ScriptEnv env;
    const PlumeUserParameterDecl wind[] = {{env.Intern("NPC.Wind.Speed"), PlumeTypes::Float},
                                           {env.Intern("NPC.Wind.At"), PlumeTypes::Position},
                                           {env.Intern("NPC.Wind.Gust"), PlumeTypes::Half}};
    CollectionTestTable table;
    table.Add("wind", CollectionTestAsset(1), env.Intern("Wind"), wind);
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    emitterA.Pass(emitterA.particleUpdate);
    SystemDoc system(env, true, StringView(), {}, true);
    const PlumeUserParameterDecl users[] = {{env.Intern("User.H"), PlumeTypes::Half}};
    system.userParameters = users;
    system.collections = &table;
    ScriptDoc& doc = system.doc;
    const Guid get = doc.MapGet({{"User.H", "half"},
                                 {"NPC.Wind.Speed", "float"},
                                 {"NPC.Wind.At", "position"},
                                 {"NPC.Wind.Gust", "half"}});
    const Guid set = doc.MapSet({{"System.H", "half"},
                                 {"System.W", "float"},
                                 {"System.At", "position"},
                                 {"System.G", "half"}});
    doc.Connect(system.updateMap, "Output", get, "Source");
    doc.Connect(system.updateMap, "Output", set, "Source");
    doc.Connect(get, "User.H", set, "System.H");
    doc.Connect(get, "NPC.Wind.Speed", set, "System.W");
    doc.Connect(get, "NPC.Wind.At", set, "System.At");
    doc.Connect(get, "NPC.Wind.Gust", set, "System.G");
    system.CloseUpdate(set, "Dest");
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    if (!compiled.succeeded) {
        PrintCompileMessages(compiled.messages);
    }

    REQUIRE(compiled.succeeded);
    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    const PlumeCompiledScriptData& script = data.systemUpdate;
    for (const PlumeCompiledUniformData& uniform : script.uniforms) {
        CHECK(uniform.source.kind != PlumeUniformSourceKind::Collection);
        CHECK(uniform.name.View() != "User.H");
    }

    CHECK(script.parameterLayout.HalfComponentCount() == 0);
    const auto column = [&](StringView name) noexcept {
        auto found = script.parameterLayout.FindVariable(name);
        Need(static_cast<bool>(found), "plan test parameter is missing");
        return script.parameterLayout.Variable(found.Value());
    };
    const PlumeDataSetVariable half = column("User.H");
    const PlumeDataSetVariable speed = column("NPC.Wind.Speed");
    const PlumeDataSetVariable at = column("NPC.Wind.At");
    const PlumeDataSetVariable gust = column("NPC.Wind.Gust");
    CHECK(half.floatCount == 1);
    CHECK(gust.floatCount == 1);
    CHECK(at.floatCount == 3);
    auto plan = PlumeScriptInputPlan::Build(script, data, PlanSystemEmitter);
    REQUIRE(static_cast<bool>(plan));

    // 컬렉션 byte 꼴: Speed float 0, At double 3개 8, Gust half 32(레이아웃과 같은 정렬).
    constexpr usize ValueBytes = 40;
    const auto writeRow = [](uint8(&out)[ValueBytes], float strength, const Vec3d& world,
                             float gustValue) noexcept {
        platform::MemoryZero(out, ValueBytes);
        platform::MemoryCopy(out, &strength, sizeof(strength));
        const double components[3] = {world.x, world.y, world.z};
        platform::MemoryCopy(out + 8, components, sizeof(components));
        const uint16 bits = Float16::FromFloat(gustValue).bits;
        platform::MemoryCopy(out + 32, &bits, sizeof(bits));
    };
    uint8 rowBytes[2][ValueBytes];
    writeRow(rowBytes[0], 2.0f, Vec3d(1000.0, 20.0, 0.0), 0.25f);
    writeRow(rowBytes[1], 3.0f, Vec3d(1000.0, 20.0, 0.0), 0.75f);
    Array<PlumeCollectionRead> reads(TestAllocator());
    for (const PlumeCompiledCollectionParameterData& parameter : data.collectionParameters) {
        PlumeCollectionRead read;
        read.store = 0;
        read.type = parameter.type;
        if (parameter.name.View() == "NPC.Wind.At") {
            read.offset = 8;
            read.form = PlumeCollectionValueForm::Position;
        } else if (parameter.name.View() == "NPC.Wind.Gust") {
            read.offset = 32;
        }

        REQUIRE(static_cast<bool>(reads.TryPushBack(read)));
    }

    const Vec3d tiles[2] = {Vec3d(0.0, 0.0, 0.0), Vec3d(500.0, 0.0, 0.0)};
    const float halves[2] = {0.5f, 0.125f};
    constexpr usize Rows = 2;
    Array<float> floatValues(TestAllocator());
    Array<int32> intValues(TestAllocator());
    REQUIRE(static_cast<bool>(
        floatValues.TryResize(script.parameterLayout.FloatComponentCount() * Rows)));
    REQUIRE(static_cast<bool>(
        intValues.TryResize(script.parameterLayout.Int32ComponentCount() * Rows + 1)));
    Array<float*> floatColumns(TestAllocator());
    Array<int32*> intColumns(TestAllocator());
    for (uint32 index = 0; index < script.parameterLayout.FloatComponentCount(); ++index) {
        REQUIRE(static_cast<bool>(floatColumns.TryPushBack(floatValues.Data() + index * Rows)));
    }

    for (uint32 index = 0; index < script.parameterLayout.Int32ComponentCount(); ++index) {
        REQUIRE(static_cast<bool>(intColumns.TryPushBack(intValues.Data() + index * Rows)));
    }

    for (usize row = 0; row < Rows; ++row) {
        PlumeParameterStore store({.userRedirection = true});
        REQUIRE(static_cast<bool>(store.AddParameter("User.H", PlumeTypes::Half)));
        REQUIRE(store.SetHalf("User.H", halves[row]).IsOk());
        Array<int32> indices(TestAllocator());
        REQUIRE(static_cast<bool>(indices.TryResize(data.userNames.Size())));
        PlumeResolveUserIndices(data, store, indices.View());
        const PlumeCollectionSource source{Span<const uint8>(rowBytes[row], ValueBytes)};
        PlumeEngineFrame frame;
        PlumeScriptInputSources sources;
        sources.frame = &frame;
        sources.users = &store;
        sources.userIndices = indices.View();
        sources.collections = Span<const PlumeCollectionSource>(&source, 1);
        sources.collectionReads = reads.View();
        sources.tileOrigin = tiles[row];
        plan.Value().FillParameterRow(floatColumns.View(), intColumns.View(), row, sources);
    }

    CHECK(floatColumns[half.floatStart][0] == 0.5f);
    CHECK(floatColumns[half.floatStart][1] == 0.125f);
    CHECK(floatColumns[speed.floatStart][0] == 2.0f);
    CHECK(floatColumns[speed.floatStart][1] == 3.0f);
    CHECK(floatColumns[gust.floatStart][0] == 0.25f);
    CHECK(floatColumns[gust.floatStart][1] == 0.75f);
    CHECK(floatColumns[at.floatStart][0] == 1000.0f);
    CHECK(floatColumns[at.floatStart][1] == 500.0f);
    CHECK(floatColumns[at.floatStart + 1][0] == 20.0f);
    CHECK(floatColumns[at.floatStart + 1][1] == 20.0f);
}

TEST(PlumeCompiler_InputPlanShiftPreviousPositions) {
    // LWC tile을 옮기면 보간 생성 이전 사본의 User position 짝 slot에만 shift가 더해진다(Docs/
    // Design/Plume/12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.6절 PUD547).
    // float User 읽기의 짝 slot과 그 밖 slot은 그대로다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    SystemReads(emitterA, emitterA.particleSpawn,
                {{"User.P", "position", "Particles.P"}, {"User.F", "float", "Particles.F"}});
    emitterA.Pass(emitterA.particleUpdate);
    SystemDoc system(env);
    const PlumeUserParameterDecl users[] = {{env.Intern("User.P"), PlumeTypes::Position},
                                            {env.Intern("User.F"), PlumeTypes::Float}};
    system.userParameters = users;
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    if (!compiled.succeeded) {
        PrintCompileMessages(compiled.messages);
    }

    REQUIRE(compiled.succeeded);
    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.emitters.Size() == 1);
    auto plan = PlumeScriptInputPlan::Build(data.emitters[0].particleSpawn, data, PlanEmitter);
    REQUIRE(static_cast<bool>(plan));
    REQUIRE(plan.Value().HasPreviousCopies());

    // 짝 slot(지금 값 slot)마다 이전 값 원소의 타입이다.
    Array<uint32> previous(TestAllocator());
    REQUIRE(static_cast<bool>(previous.TryResize(plan.Value().UniformCount())));
    Array<uint8> kinds(TestAllocator());
    REQUIRE(static_cast<bool>(kinds.TryResize(plan.Value().UniformCount())));
    for (usize slot = 0; slot < previous.Size(); ++slot) {
        previous[slot] = platform::BitCast<uint32>(static_cast<float>(slot) + 0.5f);
        kinds[slot] = 0;
    }

    bool sawPosition = false;
    bool sawFloat = false;
    for (const PlumeScriptInputItem& item : plan.Value().Uniforms()) {
        if (!item.previous || item.kind != PlumeUniformSourceKind::User) {
            continue;
        }

        const bool position = item.type == PlumeTypes::Position;
        sawPosition = sawPosition || position;
        sawFloat = sawFloat || item.type == PlumeTypes::Float;
        for (uint32 component = 0; component < item.count; ++component) {
            kinds[item.pairFirst + component] = position ? static_cast<uint8>(1 + component) : 0;
        }
    }

    REQUIRE(sawPosition);
    CHECK(sawFloat);
    const Vec3 shift(1024.0f, -2048.0f, 512.0f);
    plan.Value().ShiftPreviousPositions(Span<uint32>(previous.Data(), previous.Size()), shift);
    const float components[3] = {shift.x, shift.y, shift.z};
    for (usize slot = 0; slot < previous.Size(); ++slot) {
        const float base = static_cast<float>(slot) + 0.5f;
        const float expected = kinds[slot] == 0 ? base : base + components[kinds[slot] - 1];
        CHECK(platform::BitCast<float>(previous[slot]) == expected);
    }
}

} // namespace rocks::plume_compiler_test
