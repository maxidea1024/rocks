#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU4e2b1 속성 다듬기
// 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e2 다듬기, 시험
// 목록 06.12.12절): 렌더러·보존 목록 씨앗, 버린 속성만 읽는 사슬 버림, 남긴 사슬이 읽는 속성
// 남김(여러 바퀴), UniqueID 남김, 목록에 없는 이름 무시, trimmedAttributes 이름 순, 다듬기 전후
// 남은 속성 값 bit 같음, Previous·Initial 규칙, 끄면 그대로, 영속 ID 남김·인스턴스 데이터셋 그대로,
// 씨앗 없는 난수(남은 목록만)·코드 노드 읽기·UniqueID에서 나온 속성, 다듬을 것이 없으면 결과가 끈
// 것과 같음.
namespace rocks::plume_compiler_test {

namespace {

constexpr float TrimAge = 1.0f;
constexpr float TrimJunk = 3.0f;
constexpr float TrimKeep = 5.0f;
constexpr float TrimLife = 7.0f;
constexpr float TrimSeed = 9.0f;
constexpr float TrimOther = 2.0f;

// 생성: Age·Junk·Keep·Life·Seed를 쓴다. 갱신: Junk2 ← Junk, Size ← Keep, Keep ← Seed.
void TrimChains(SystemEmitterDoc& emitter) noexcept {
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    ScriptDoc& doc = emitter.doc;
    const Guid spawnSet = doc.MapSet({{"Particles.Age", "float"},
                                      {"Particles.Junk", "float"},
                                      {"Particles.Keep", "float"},
                                      {"Particles.Life", "float"},
                                      {"Particles.Seed", "float"}});
    doc.SetValue(spawnSet, "Particles.Age", FloatBytes({TrimAge}));
    doc.SetValue(spawnSet, "Particles.Junk", FloatBytes({TrimJunk}));
    doc.SetValue(spawnSet, "Particles.Keep", FloatBytes({TrimKeep}));
    doc.SetValue(spawnSet, "Particles.Life", FloatBytes({TrimLife}));
    doc.SetValue(spawnSet, "Particles.Seed", FloatBytes({TrimSeed}));
    doc.Connect(emitter.map, "Output", spawnSet, "Source");
    doc.Connect(spawnSet, "Dest", emitter.particleSpawn, "Source");

    const Guid get = doc.MapGet(
        {{"Particles.Junk", "float"}, {"Particles.Keep", "float"}, {"Particles.Seed", "float"}});
    const Guid set = doc.MapSet(
        {{"Particles.Junk2", "float"}, {"Particles.Size", "float"}, {"Particles.Keep", "float"}});
    doc.Connect(emitter.map, "Output", get, "Source");
    doc.Connect(emitter.map, "Output", set, "Source");
    doc.Connect(get, "Particles.Junk", set, "Particles.Junk2");
    doc.Connect(get, "Particles.Keep", set, "Particles.Size");
    doc.Connect(get, "Particles.Seed", set, "Particles.Keep");
    doc.Connect(set, "Dest", emitter.particleUpdate, "Source");
}

// 생성 → 갱신을 돌리고(생성 출력을 갱신 입력으로 옮김) 갱신 뒤 names 값의 bit다(행 순서, 이름마다).
Array<uint32> TrimOutputs(const PlumeCompiledEmitter& emitter,
                          std::initializer_list<StringView> names) noexcept {
    ScriptRun spawn(emitter.particleSpawn, SystemRows);
    spawn.SetUniform("Engine.A.TotalSpawnedParticles", 0, static_cast<uint32>(SystemSpawnedBefore));
    spawn.Execute();
    ScriptRun update(emitter.particleUpdate, SystemRows);
    const PlumeDataSetLayout& layout = emitter.particleUpdate.particleLayout;
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(index);
        for (usize row = 0; row < SystemRows; ++row) {
            for (uint32 component = 0; component < variable.floatCount; ++component) {
                update.SetFloat(variable.name, component, row,
                                spawn.OutFloat(variable.name, component, row));
            }

            for (uint32 component = 0; component < variable.int32Count; ++component) {
                update.SetInt(variable.name, component, row,
                              spawn.OutInt(variable.name, component, row));
            }
        }
    }

    update.Execute();
    Array<uint32> out(TestAllocator());
    for (const StringView name : names) {
        const PlumeDataSetVariable variable = layout.Variable(layout.FindVariable(name).Value());
        for (usize row = 0; row < SystemRows; ++row) {
            const uint32 bits = variable.floatCount > 0
                                    ? FloatBits(update.OutFloat(name, 0, row))
                                    : static_cast<uint32>(update.OutInt(name, 0, row));
            Need(static_cast<bool>(out.TryPushBack(bits)), "outputs failed");
        }
    }

    return out;
}

// layout 둘의 변수 이름·타입이 같은 순서로 같은가.
bool TrimSameLayout(const PlumeDataSetLayout& left, const PlumeDataSetLayout& right) noexcept {
    if (left.VariableCount() != right.VariableCount()) {
        return false;
    }

    for (int32 index = 0; index < left.VariableCount(); ++index) {
        if (left.Variable(index).name != right.Variable(index).name ||
            left.Variable(index).type != right.Variable(index).type) {
            return false;
        }
    }

    return true;
}

// 씨앗 없는 난수 Rand(1) 연산 노드다(결과 핀 Result).
Guid TrimRandom(ScriptEnv& env, ScriptDoc& doc, Guid map) noexcept {
    // 씨앗 없는 난수 — 코드 노드의 rand(1.0)(Numeric::Rand)이다.
    const Guid code = ScriptCodeNode(env, doc, "Out = rand(1.0);", "float", "Map");
    doc.Connect(map, "Output", code, "Map");
    return code;
}

bool TrimNamesAre(ScriptEnv& env, const Array<Name>& names,
                  std::initializer_list<StringView> expected) noexcept {
    if (names.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const StringView name : expected) {
        if (names[index++] != env.Intern(name)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(PlumeCompiler_SystemTrimKeepsDependencies) {
    // 렌더러가 묶은 Size가 Keep을 읽고, Keep 갱신 쓰기가 Seed를 읽어 셋이 남는다(여러 바퀴). 보존
    // 목록의 Age와 UniqueID도 남는다. 버린 Junk만 읽는 Junk2는 함께 버리고, 아무도 읽지 않는 Life도
    // 버린다. 목록에 없는 이름(NotThere)은 무시한다. 남은 속성 값은 다듬기 전과 bit가 같다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    TrimChains(emitterA);
    SystemDoc system(env);
    const Name renderer[] = {env.Intern("Particles.Size")};
    const Name preserve[] = {env.Intern("Particles.Age"), env.Intern("Particles.NotThere")};
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].rendererAttributes = renderer;
    emitters[0].attributesToPreserve = preserve;

    const PlumeCompiledSystem plain = system.Compile(env, emitters);
    REQUIRE(plain.succeeded);
    CHECK(plain.emitters[0].trimmedAttributes.IsEmpty());
    CHECK(SystemLayoutIs(plain.emitters[0].particleLayout,
                         {"Particles.Age", "Particles.Junk", "Particles.Junk2", "Particles.Keep",
                          "Particles.Life", "Particles.Seed", "Particles.Size",
                          "Particles.UniqueID"}));

    system.trim = true;
    const PlumeCompiledSystem trimmed = system.Compile(env, emitters);
    REQUIRE(trimmed.succeeded);
    CHECK(trimmed.messages.IsEmpty());
    const PlumeCompiledEmitter& a = trimmed.emitters[0];
    const std::initializer_list<StringView> kept = {"Particles.Age", "Particles.Keep",
                                                    "Particles.Seed", "Particles.Size",
                                                    "Particles.UniqueID"};
    CHECK(SystemLayoutIs(a.particleLayout, kept));
    CHECK(SystemLayoutIs(a.particleSpawn.particleLayout, kept));
    CHECK(SystemLayoutIs(a.particleUpdate.particleLayout, kept));
    CHECK(TrimNamesAre(env, a.trimmedAttributes,
                       {"Particles.Junk", "Particles.Junk2", "Particles.Life"}));

    const Array<uint32> before = TrimOutputs(plain.emitters[0], kept);
    const Array<uint32> after = TrimOutputs(a, kept);
    REQUIRE(before.Size() == after.Size());
    for (usize index = 0; index < before.Size(); ++index) {
        CHECK(before[index] == after[index]);
    }
}

TEST(PlumeCompiler_SystemTrimNothingToTrim) {
    // 모든 속성이 남으면 trimmedAttributes는 비고 layout은 그대로다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    TrimChains(emitterA);
    SystemDoc system(env);
    system.trim = true;
    const Name renderer[] = {env.Intern("Particles.Size"), env.Intern("Particles.Junk2"),
                             env.Intern("Particles.Life"), env.Intern("Particles.Age")};
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].rendererAttributes = renderer;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.emitters[0].trimmedAttributes.IsEmpty());
    CHECK(compiled.emitters[0].particleLayout.VariableCount() == 8);
}

TEST(PlumeCompiler_SystemTrimModifiers) {
    // 갱신이 Previous.Age로 Mass를 쓰면 원 속성 Age가 남고(IR 입력), 읽는 곳 없는 Previous.Age 열은
    // 버린다. Initial.Age로 쓰면 Initial.Age 열과 원 속성 Age가 함께 남는다. 생성만 쓰는 Other는
    // 버린다.
    ScriptEnv env;
    for (const bool initial : {false, true}) {
        SystemEmitterDoc emitterA(env);
        emitterA.Pass(emitterA.emitterSpawn);
        emitterA.Pass(emitterA.emitterUpdate);
        ScriptDoc& doc = emitterA.doc;
        const Guid spawnSet =
            doc.MapSet({{"Particles.Age", "float"}, {"Particles.Other", "float"}});
        doc.SetValue(spawnSet, "Particles.Age", FloatBytes({TrimAge}));
        doc.SetValue(spawnSet, "Particles.Other", FloatBytes({TrimOther}));
        doc.Connect(emitterA.map, "Output", spawnSet, "Source");
        doc.Connect(spawnSet, "Dest", emitterA.particleSpawn, "Source");
        const StringView modifier =
            initial ? StringView("Particles.Initial.Age") : "Particles.Previous.Age";
        const Guid get = doc.MapGet({{modifier, "float"}});
        const Guid set = doc.MapSet({{"Particles.Mass", "float"}});
        doc.Connect(emitterA.map, "Output", get, "Source");
        doc.Connect(emitterA.map, "Output", set, "Source");
        doc.Connect(get, modifier, set, "Particles.Mass");
        doc.Connect(set, "Dest", emitterA.particleUpdate, "Source");

        SystemDoc system(env);
        system.trim = true;
        const Name renderer[] = {env.Intern("Particles.Mass")};
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
        emitters[0].rendererAttributes = renderer;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        const PlumeCompiledEmitter& a = compiled.emitters[0];
        if (initial) {
            CHECK(SystemLayoutIs(a.particleLayout, {"Particles.Age", "Particles.Initial.Age",
                                                    "Particles.Mass", "Particles.UniqueID"}));
            CHECK(TrimNamesAre(env, a.trimmedAttributes, {"Particles.Other"}));
        } else {
            CHECK(SystemLayoutIs(a.particleLayout,
                                 {"Particles.Age", "Particles.Mass", "Particles.UniqueID"}));
            CHECK(TrimNamesAre(env, a.trimmedAttributes,
                               {"Particles.Other", "Particles.Previous.Age"}));
        }

        // 갱신 뒤 Mass는 생성의 Age 값이다(Previous는 갱신 시작 값, Initial은 생성 값).
        const Array<uint32> mass = TrimOutputs(a, {"Particles.Mass"});
        for (const uint32 bits : mass) {
            CHECK(bits == FloatBits(TrimAge));
        }
    }
}

TEST(PlumeCompiler_SystemTrimPersistentIdsAndInstance) {
    // 영속 ID를 켜면 Particles.ID도 남고(UE TrimAttributes 고정 보존), 인스턴스 데이터셋은 다듬기와
    // 무관하게 그대로다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    TrimChains(emitterA);
    SystemDoc system(env);
    const Name renderer[] = {env.Intern("Particles.Size")};
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].rendererAttributes = renderer;
    emitters[0].persistentIds = true;
    const PlumeCompiledSystem plain = system.Compile(env, emitters);
    system.trim = true;
    const PlumeCompiledSystem trimmed = system.Compile(env, emitters);
    REQUIRE(plain.succeeded);
    REQUIRE(trimmed.succeeded);
    CHECK(SystemLayoutIs(trimmed.emitters[0].particleLayout,
                         {"Particles.ID", "Particles.Keep", "Particles.Seed", "Particles.Size",
                          "Particles.UniqueID"}));
    CHECK(TrimSameLayout(plain.instanceLayout, trimmed.instanceLayout));
    CHECK(trimmed.systemExecutionState == plain.systemExecutionState);
    CHECK(trimmed.emitters[0].executionState == plain.emitters[0].executionState);
}

TEST(PlumeCompiler_SystemTrimRandomCodeAndUniqueId) {
    // 생성이 씨앗 없는 난수로 Junk·Keep을, UniqueID로 Tag를 쓴다. 갱신의 코드 노드가 Junk를 읽어
    // Junk2를, Keep을 읽어 Size를 쓴다. 렌더러가 Size만 묶으면 Keep(코드 노드가 남긴 출력이 읽음)과
    // Size·UniqueID가 남고, Junk·Junk2(버린 출력만 읽음)와 Tag(UniqueID에서 나왔지만 읽는 곳
    // 없음)는 버린다. 난수 흐름이 바뀌어 남은 값은 다를 수 있으므로 값은 단언하지 않는다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    ScriptDoc& doc = emitterA.doc;
    const Guid junk = TrimRandom(env, doc, emitterA.map);
    const Guid keep = TrimRandom(env, doc, emitterA.map);
    const Guid unique = doc.MapGet({{"Particles.UniqueID", "int"}});
    const Guid spawnSet = doc.MapSet(
        {{"Particles.Junk", "float"}, {"Particles.Keep", "float"}, {"Particles.Tag", "int"}});
    doc.Connect(emitterA.map, "Output", unique, "Source");
    doc.Connect(emitterA.map, "Output", spawnSet, "Source");
    doc.Connect(junk, "Out", spawnSet, "Particles.Junk");
    doc.Connect(keep, "Out", spawnSet, "Particles.Keep");
    doc.Connect(unique, "Particles.UniqueID", spawnSet, "Particles.Tag");
    doc.Connect(spawnSet, "Dest", emitterA.particleSpawn, "Source");

    const Guid junkCode = ScriptCodeNode(env, doc, "Out = Particles.Junk * 2;", "float", "Map");
    const Guid keepCode = ScriptCodeNode(env, doc, "Out = Particles.Keep + 1;", "float", "Map");
    const Guid updateSet = doc.MapSet({{"Particles.Junk2", "float"}, {"Particles.Size", "float"}});
    doc.Connect(emitterA.map, "Output", junkCode, "Map");
    doc.Connect(emitterA.map, "Output", keepCode, "Map");
    doc.Connect(emitterA.map, "Output", updateSet, "Source");
    doc.Connect(junkCode, "Out", updateSet, "Particles.Junk2");
    doc.Connect(keepCode, "Out", updateSet, "Particles.Size");
    doc.Connect(updateSet, "Dest", emitterA.particleUpdate, "Source");

    SystemDoc system(env);
    system.trim = true;
    const Name renderer[] = {env.Intern("Particles.Size")};
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].rendererAttributes = renderer;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    const PlumeCompiledEmitter& a = compiled.emitters[0];
    CHECK(SystemLayoutIs(a.particleLayout,
                         {"Particles.Keep", "Particles.Size", "Particles.UniqueID"}));
    CHECK(TrimNamesAre(env, a.trimmedAttributes,
                       {"Particles.Junk", "Particles.Junk2", "Particles.Tag"}));
}

TEST(PlumeCompiler_SystemTrimNothingMatchesUntrimmed) {
    // 다듬을 것이 없으면 다듬기를 켠 결과가 끈 결과와 같다(layout·바이트 코드 — 다시 컴파일하지
    // 않으므로 같은 첫 컴파일 결과다).
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    TrimChains(emitterA);
    SystemDoc system(env);
    const Name renderer[] = {env.Intern("Particles.Size"), env.Intern("Particles.Junk2"),
                             env.Intern("Particles.Life"), env.Intern("Particles.Age")};
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].rendererAttributes = renderer;
    const PlumeCompiledSystem plain = system.Compile(env, emitters);
    system.trim = true;
    const PlumeCompiledSystem trimmed = system.Compile(env, emitters);
    REQUIRE(plain.succeeded);
    REQUIRE(trimmed.succeeded);
    const PlumeCompiledEmitter& left = plain.emitters[0];
    const PlumeCompiledEmitter& right = trimmed.emitters[0];
    CHECK(right.trimmedAttributes.IsEmpty());
    CHECK(TrimSameLayout(left.particleLayout, right.particleLayout));
    CHECK(SystemSameBytes(left.particleSpawn.vm.bytecode, right.particleSpawn.vm.bytecode));
    CHECK(SystemSameBytes(left.particleUpdate.vm.bytecode, right.particleUpdate.vm.bytecode));
}

TEST(PlumeCompiler_SystemTrimKeepsAliveSources) {
    // 갱신이 Particles.Dead를 읽어 DataInstance.Alive를 쓰면 Dead는 렌더러가 묶지 않아도
    // 남는다(남김 mask는 입자를 죽이는 효과다). 아무도 읽지 않는 Junk는 버린다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    ScriptDoc& doc = emitterA.doc;
    const Guid spawnSet = doc.MapSet(
        {{"Particles.Dead", "bool"}, {"Particles.Junk", "float"}, {"Particles.Size", "float"}});
    doc.Connect(emitterA.map, "Output", spawnSet, "Source");
    doc.Connect(spawnSet, "Dest", emitterA.particleSpawn, "Source");
    const Guid get = doc.MapGet({{"Particles.Dead", "bool"}});
    const Guid set = doc.MapSet({{"DataInstance.Alive", "bool"}});
    doc.Connect(emitterA.map, "Output", get, "Source");
    doc.Connect(emitterA.map, "Output", set, "Source");
    doc.Connect(get, "Particles.Dead", set, "DataInstance.Alive");
    doc.Connect(set, "Dest", emitterA.particleUpdate, "Source");

    SystemDoc system(env);
    system.trim = true;
    const Name renderer[] = {env.Intern("Particles.Size")};
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].rendererAttributes = renderer;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    const PlumeCompiledEmitter& a = compiled.emitters[0];
    CHECK(SystemLayoutIs(a.particleLayout,
                         {"Particles.Dead", "Particles.Size", "Particles.UniqueID"}));
    CHECK(TrimNamesAre(env, a.trimmedAttributes, {"Particles.Junk"}));
}

} // namespace rocks::plume_compiler_test
