#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSections.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <TestSupport/Test.h>

// PU7d1 static 변수 기록 시험이다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.2·
// 10.17.8절): 주 데이터셋 이름의 static 쓰기 기록(스크립트·시스템), 한 사슬의 다른 값,
// static·static 아닌 쓰기 섞임, 이미터 사이 Particles. 값, 시스템 생성·갱신 값 차이, 꺼진 이미터,
// 형식 구역 왕복과 읽기 검사.
namespace rocks::plume_compiler_test {

namespace {

constexpr int32 StaticModeValue = 3;
constexpr int32 StaticOtherMode = 4;
constexpr int32 StaticCountValue = 5;
constexpr int32 StaticLocalValue = 9;
constexpr int32 StaticLodValue = 1;
constexpr int32 StaticQualitySpawn = 0;
constexpr int32 StaticQualityUpdate = 2;
constexpr int32 StaticAlphaValue = 6;
constexpr int32 StaticModeA = 1;
constexpr int32 StaticModeB = 2;
// bool 핀 저장 값의 참(mask)이다. 기록은 1이다(6.12.5절 static 값).
constexpr int32 StaticBoolStoredTrue = -1;
constexpr int32 StaticBoolRecordedTrue = 1;
constexpr int32 StaticBadBool = 2;
constexpr usize StaticTextAlignment = 4;
constexpr StringView StaticReaderCorrupt =
    "Compiled Plume system data is corrupt in {Section}: {Cause}";

// MapSet 하나로 쓰는 값이다(값은 핀 저장 값 — int·bool은 int32 byte).
struct StaticPinWrite {
    StringView name;
    StringView type;
    bool isStatic = false;
    int32 value = 0;
};

// node(pin)에서 시작해 writes마다 MapSet 하나를 잇는다. 마지막 MapSet이다(출력 핀 Dest).
Guid StaticSets(ScriptDoc& doc, Guid node, StringView pin,
                std::initializer_list<StaticPinWrite> writes) noexcept {
    Guid from = node;
    StringView fromPin = pin;
    for (const StaticPinWrite& write : writes) {
        const Guid set = doc.MapSet({{write.name, write.type, write.isStatic}});
        doc.SetValue(set, write.name, IntBytes({write.value}));
        doc.Connect(from, fromPin, set, "Source");
        from = set;
        fromPin = "Dest";
    }

    return from;
}

// emitter의 output 사슬을 writes로 채운다(이미터 생성은 실행 상태 쓰기 뒤).
void StaticEmitterChain(SystemEmitterDoc& emitter, Guid output,
                        std::initializer_list<StaticPinWrite> writes) noexcept {
    Guid node;
    StringView pin;
    emitter.Front(output, node, pin);
    const Guid last = StaticSets(emitter.doc, node, pin, writes);
    emitter.doc.Connect(last, last == node ? pin : StringView("Dest"), output, "Source");
}

// 이미터 네 출력을 잇는다: 이미터 생성은 lod, 입자 생성은 particle 쓰기, 나머지는 통과다.
void StaticEmitter(SystemEmitterDoc& emitter, std::initializer_list<StaticPinWrite> lod,
                   std::initializer_list<StaticPinWrite> particle) noexcept {
    StaticEmitterChain(emitter, emitter.emitterSpawn, lod);
    emitter.Pass(emitter.emitterUpdate);
    StaticEmitterChain(emitter, emitter.particleSpawn, particle);
    emitter.Pass(emitter.particleUpdate);
}

// 이미터 A·B를 모두 지나는 시스템 그래프다(생성은 실행 상태를 쓴다).
struct StaticTwoSystem {
    explicit StaticTwoSystem(ScriptEnv& env) noexcept : doc(env) {
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({0}));
        doc.Connect(map, "Output", state, "Source");
        StageChain(doc, state, "Dest",
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn)},
                   spawn);
        update =
            StageSystem(doc, PlumeScriptRole::SystemUpdate,
                        {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate),
                         StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate)});
    }

    PlumeCompiledSystem Compile(ScriptEnv& env,
                                Span<const PlumeSystemCompileEmitter> emitters) noexcept {
        doc.Canonicalize();
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
        return Move(compiled.Value());
    }

    ScriptDoc doc;
    Guid spawn;
    Guid update;
};

// 기록이 이름·타입·값 차례로 expected와 같은가.
bool StaticWritesAre(ScriptEnv& env, Span<const PlumeStaticVariableWrite> writes,
                     std::initializer_list<StaticPinWrite> expected) noexcept {
    if (writes.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const StaticPinWrite& entry : expected) {
        const PlumeStaticVariableWrite& write = writes[index++];
        if (write.name != env.Intern(entry.name) ||
            write.type != PlumeTypeRegistry::Find(entry.type).Value() ||
            write.value != entry.value) {
            return false;
        }
    }

    return true;
}

// 합친 기록이 이름 글·타입·값 차례로 expected와 같은가.
bool StaticMergedAre(Span<const PlumeCompiledStaticVariable> variables,
                     std::initializer_list<StaticPinWrite> expected) noexcept {
    if (variables.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const StaticPinWrite& entry : expected) {
        const PlumeCompiledStaticVariable& variable = variables[index++];
        if (variable.name.View() != entry.name ||
            variable.type != PlumeTypeRegistry::Find(entry.type).Value() ||
            variable.value != entry.value) {
            return false;
        }
    }

    return true;
}

// 한 이미터(A)의 시스템이다: 시스템 생성은 System.Quality·System.alpha static을 쓴다.
PlumeCompiledSystem StaticCompileOne(ScriptEnv& env, SystemEmitterDoc& emitter,
                                     SystemDoc& system) noexcept {
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    return system.Compile(env, emitters);
}

// StaticVariables 구역 byte다(이름 글·타입 이름·값·표지).
struct StaticSectionEntry {
    StringView name;
    StringView type;
    int32 value = 0;
    uint32 flags = 0;
};

void StaticWriteText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    const uint8 zero = 0;
    while (writer.Size() % StaticTextAlignment != 0) {
        writer.WriteBytes(Span<const uint8>(&zero, 1));
    }
}

Array<uint8> StaticSection(std::initializer_list<StaticSectionEntry> entries) noexcept {
    Array<uint8> bytes(TestAllocator());
    ByteWriter writer(bytes);
    writer.WriteU32LE(static_cast<uint32>(entries.size()));
    for (const StaticSectionEntry& entry : entries) {
        StaticWriteText(writer, entry.name);
        StaticWriteText(writer, entry.type);
        writer.WriteU32LE(static_cast<uint32>(entry.value));
        writer.WriteU32LE(entry.flags);
    }

    Need(static_cast<bool>(writer.Status()), "static section write failed");
    return bytes;
}

// valid의 StaticVariables 구역을 section으로 바꾼 형식 byte다(빈 section이면 구역 없음).
Array<uint8> StaticRebuild(const Array<uint8>& valid, const Array<uint8>& section) noexcept {
    PlumeCompiledSections sections;
    Need(static_cast<bool>(ReadPlumeCompiledSystem(valid.View(), sections)),
         "static reader base did not frame");
    PlumeCompiledSectionView views[PlumeCompiledSectionCount];
    usize count = 0;
    for (uint32 kind = 1; kind <= PlumeCompiledSectionCount; ++kind) {
        const auto sectionKind = static_cast<PlumeCompiledSection>(kind);
        const Span<const uint8> bytes = sectionKind == PlumeCompiledSection::StaticVariables
                                            ? section.View()
                                            : sections.Get(sectionKind);
        if (!bytes.IsEmpty()) {
            views[count++] = PlumeCompiledSectionView{sectionKind, bytes};
        }
    }

    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(
             WritePlumeCompiledSystem(Span<const PlumeCompiledSectionView>(views, count), bytes)),
         "static reader bytes were not framed");
    return bytes;
}

// valid의 StaticVariables 구역을 section으로 바꾼 형식 byte가 cause로 거절되는가.
bool StaticReaderRejects(const Array<uint8>& valid, const Array<uint8>& section,
                         StringView cause) noexcept {
    const Array<uint8> bytes = StaticRebuild(valid, section);
    PlumeCompiledSystemData data;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto read = ReadPlumeCompiledSystemData(bytes.View(), data);
    String expected(TestAllocator());
    Need(expected.TryAppend("Section=StaticVariables;Cause=") && expected.TryAppend(cause) &&
             expected.TryAppend(";"),
         "static reader text failed");
    return !read && read.Error() == ErrorCode::CorruptData && data.staticVariables.IsEmpty() &&
           logs.CountWith(LogLevel::Error, StaticReaderCorrupt, expected.View()) == 1;
}

} // namespace

TEST(PlumeCompiler_StaticWritesRecorded) {
    // 입자 생성의 Particles. static int·bool 쓰기는 그 스크립트 기록이고(bool 참은 1), static이
    // 아닌 쓰기와 Local. static 쓰기는 기록이 없다. 이미터 생성의 Emitter.Lod는 시스템 생성 기록
    // A.Lod, 시스템 생성의 System.Quality도 기록이다. 시스템 합친 기록은 System.·이미터 이름만이다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    StaticEmitter(emitter, {{"Emitter.Lod", "int", true, StaticLodValue}},
                  {{"Particles.Mode", "int", true, StaticModeValue},
                   {"Particles.Flagged", "bool", true, StaticBoolStoredTrue},
                   {"Particles.Count", "int", false, StaticCountValue},
                   {"Local.Temp", "int", true, StaticLocalValue}});
    SystemDoc system(env, true, StringView(), {{"System.Quality", "int", true}});
    const PlumeCompiledSystem compiled = StaticCompileOne(env, emitter, system);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(StaticWritesAre(env, compiled.emitters[0].particleSpawn.staticVariablesWritten.View(),
                          {{"Particles.Flagged", "bool", true, StaticBoolRecordedTrue},
                           {"Particles.Mode", "int", true, StaticModeValue}}));
    CHECK(compiled.emitters[0].particleUpdate.staticVariablesWritten.IsEmpty());
    CHECK(StaticWritesAre(env, compiled.systemSpawn.staticVariablesWritten.View(),
                          {{"A.Lod", "int", true, StaticLodValue},
                           {"System.Quality", "int", true, StaticQualitySpawn}}));
    CHECK(StaticMergedAre(compiled.staticVariables.View(),
                          {{"A.Lod", "int", true, StaticLodValue},
                           {"System.Quality", "int", true, StaticQualitySpawn}}));
}

TEST(PlumeCompiler_StaticWritesAcrossBoundary) {
    // 이미터 생성이 닫을 때 가려지는 Transient.Temp를 쓰면 이미터 경계가 사슬을 다시 잇는다. 경계
    // 앞의 static 쓰기(시스템 생성 System.Quality, 이미터 생성 Emitter.Lod)는 기록에 남고, 경계 뒤
    // 같은 이름의 static 쓰기는 섞임(TypeMismatch)이 아니다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    StaticEmitter(
        emitter,
        {{"Emitter.Lod", "int", true, StaticLodValue}, {"Transient.Temp", "float", false, 0}}, {});
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid spawn = doc.Output(PlumeScriptRole::SystemSpawn);
    const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
    doc.SetValue(state, "System.ExecutionState", IntBytes({0}));
    doc.Connect(map, "Output", state, "Source");
    const Guid before =
        StaticSets(doc, state, "Dest", {{"System.Quality", "int", true, StaticQualityUpdate}});
    const Guid ref = StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn);
    doc.Connect(before, "Dest", ref, "InputMap");
    const Guid after =
        StaticSets(doc, ref, "OutputMap", {{"System.Quality", "int", true, StaticQualityUpdate}});
    doc.Connect(after, "Dest", spawn, "Source");
    const Guid update =
        StageSystem(doc, PlumeScriptRole::SystemUpdate,
                    {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate)});
    doc.Canonicalize();
    PlumeSystemCompileRequest request{doc.document, env.registry};
    request.spawnOutput = spawn;
    request.updateOutput = update;
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    request.emitters = emitters;
    auto compiled = CompilePlumeSystem(request);
    REQUIRE(compiled);
    CHECK(compiled.Value().succeeded);
    CHECK(SystemCount(compiled.Value(), PlumeCompileMessageCode::TypeMismatch) == 0);
    CHECK(StaticMergedAre(compiled.Value().staticVariables.View(),
                          {{"A.Lod", "int", true, StaticLodValue},
                           {"System.Quality", "int", true, StaticQualityUpdate}}));
}

TEST(PlumeCompiler_StaticWritesInconsistent) {
    // 한 사슬의 같은 static 변수에 다른 값이 있으면 StaticVariableInconsistent다. 마지막 쓰기만이
    // 아니라 앞선 쓰기도 비교한다(3 → 4 → 3). 같은 값 두 번은 기록 하나·메시지 없음이다.
    ScriptEnv env;
    SystemEmitterDoc differ(env);
    StaticEmitter(differ, {},
                  {{"Particles.Mode", "int", true, StaticModeValue},
                   {"Particles.Mode", "int", true, StaticOtherMode},
                   {"Particles.Mode", "int", true, StaticModeValue}});
    SystemDoc system(env);
    const PlumeCompiledSystem failed = StaticCompileOne(env, differ, system);
    CHECK(!failed.succeeded);
    CHECK(CountMessages(failed.emitters[0].particleSpawn,
                        PlumeCompileMessageCode::StaticVariableInconsistent) == 1);
    CHECK(SystemCount(failed, PlumeCompileMessageCode::StaticVariableInconsistent) == 1);
    for (const PlumeCompileMessage& message : failed.messages) {
        if (message.code == PlumeCompileMessageCode::StaticVariableInconsistent) {
            CHECK(message.subject.View() == "Particles.Mode");
        }
    }

    SystemEmitterDoc same(env);
    StaticEmitter(same, {},
                  {{"Particles.Mode", "int", true, StaticModeValue},
                   {"Particles.Mode", "int", true, StaticModeValue}});
    SystemDoc sameSystem(env);
    const PlumeCompiledSystem passed = StaticCompileOne(env, same, sameSystem);
    REQUIRE(passed.succeeded);
    CHECK(passed.messages.IsEmpty());
    CHECK(StaticWritesAre(env, passed.emitters[0].particleSpawn.staticVariablesWritten.View(),
                          {{"Particles.Mode", "int", true, StaticModeValue}}));
}

TEST(PlumeCompiler_StaticWritesMixedWithNonStatic) {
    // 같은 이름의 static 쓰기와 static이 아닌 쓰기가 섞이면 두 차례 모두 TypeMismatch다(UE는 다른
    // 타입 — 10.17.2절).
    ScriptEnv env;
    for (const bool staticFirst : {true, false}) {
        SystemEmitterDoc emitter(env);
        if (staticFirst) {
            StaticEmitter(emitter, {},
                          {{"Particles.Mode", "int", true, StaticModeValue},
                           {"Particles.Mode", "int", false, StaticOtherMode}});
        } else {
            StaticEmitter(emitter, {},
                          {{"Particles.Mode", "int", false, StaticOtherMode},
                           {"Particles.Mode", "int", true, StaticModeValue}});
        }

        SystemDoc system(env);
        const PlumeCompiledSystem compiled = StaticCompileOne(env, emitter, system);
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled.emitters[0].particleSpawn,
                            PlumeCompileMessageCode::TypeMismatch) == 1);
    }
}

TEST(PlumeCompiler_StaticWritesAcrossEmitters) {
    // 두 이미터가 Particles.Mode static에 다른 값을 써도 성공하고(이미터마다 입자 데이터셋), 각
    // 스크립트 기록만 있고 시스템 합친 기록에는 없다. 꺼진 이미터 B의 이미터 단계 기록(B.Lod)은
    // 없다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    StaticEmitter(emitterA, {{"Emitter.Lod", "int", true, StaticLodValue}},
                  {{"Particles.Mode", "int", true, StaticModeA}});
    SystemEmitterDoc emitterB(env);
    StaticEmitter(emitterB, {{"Emitter.Lod", "int", true, StaticLodValue}},
                  {{"Particles.Mode", "int", true, StaticModeB}});
    StaticTwoSystem system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                            emitterB.Entry(1, SystemEmitterB)};
    const PlumeCompiledSystem both = system.Compile(env, emitters);
    REQUIRE(both.succeeded);
    CHECK(StaticWritesAre(env, both.emitters[0].particleSpawn.staticVariablesWritten.View(),
                          {{"Particles.Mode", "int", true, StaticModeA}}));
    CHECK(StaticWritesAre(env, both.emitters[1].particleSpawn.staticVariablesWritten.View(),
                          {{"Particles.Mode", "int", true, StaticModeB}}));
    CHECK(StaticMergedAre(both.staticVariables.View(), {{"A.Lod", "int", true, StaticLodValue},
                                                        {"B.Lod", "int", true, StaticLodValue}}));

    emitters[1].enabled = false;
    const PlumeCompiledSystem disabled = system.Compile(env, emitters);
    REQUIRE(disabled.succeeded);
    CHECK(
        StaticMergedAre(disabled.staticVariables.View(), {{"A.Lod", "int", true, StaticLodValue}}));
}

TEST(PlumeCompiler_StaticWritesSpawnUpdateDiffer) {
    // 시스템 생성·갱신이 System.Quality static에 다른 값을 쓰면 합친 기록은 갱신 값이고
    // StaticVariableScriptsDiffer Warning 하나(subject 이름)다. 같은 값이면 메시지가 없다.
    ScriptEnv env;
    for (const int32 updateValue : {StaticQualityUpdate, StaticQualitySpawn}) {
        SystemEmitterDoc emitter(env);
        SystemDefaultChains(emitter);
        SystemDoc system(env, true, StringView(), {{"System.Quality", "int", true}}, true);
        const Guid last = StaticSets(system.doc, system.updateMap, "Output",
                                     {{"System.Quality", "int", true, updateValue}});
        system.CloseUpdate(last, "Dest");
        const PlumeCompiledSystem compiled = StaticCompileOne(env, emitter, system);
        REQUIRE(compiled.succeeded);
        CHECK(StaticMergedAre(compiled.staticVariables.View(),
                              {{"System.Quality", "int", true, updateValue}}));
        const bool differ = updateValue != StaticQualitySpawn;
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::StaticVariableScriptsDiffer) ==
              (differ ? 1u : 0u));
        // 합친 기록의 표지가 메시지와 같고 형식을 왕복한다(10.19.4.3절).
        REQUIRE(compiled.staticVariables.Size() == 1);
        CHECK(compiled.staticVariables[0].scriptsDiffer == differ);
        Array<uint8> bytes(TestAllocator());
        REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
        PlumeCompiledSystemData read;
        REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), read)));
        REQUIRE(read.staticVariables.Size() == 1);
        CHECK(read.staticVariables[0].scriptsDiffer == differ);
        if (differ) {
            CHECK(SystemOnly(compiled, PlumeCompileMessageCode::StaticVariableScriptsDiffer,
                             "System.Quality"));
            CHECK(compiled.messages[0].severity == PlumeCompileSeverity::Warning);
            CHECK(compiled.messages[0].role == PlumeScriptRole::SystemUpdate);
        }
    }
}

TEST(PlumeCompiler_StaticVariablesFormat) {
    // 합친 기록은 형식 구역 StaticVariables로 왕복하고 차례는 ASCII 대소문자 무시 순이다
    // (System.alpha가 System.Quality 앞 — byte 순과 반대). 찾기는 대소문자를 무시하고 없으면
    // null이다. static 쓰기가 없으면 구역도 없다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    StaticEmitter(emitter, {{"Emitter.Lod", "int", true, StaticLodValue}}, {});
    SystemDoc system(env, true, StringView(),
                     {{"System.Quality", "int", true}, {"System.alpha", "int", true}});
    const PlumeCompiledSystem compiled = StaticCompileOne(env, emitter, system);
    REQUIRE(compiled.succeeded);
    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    CHECK(StaticMergedAre(data.staticVariables.View(),
                          {{"A.Lod", "int", true, StaticLodValue},
                           {"System.alpha", "int", true, StaticQualitySpawn},
                           {"System.Quality", "int", true, StaticQualitySpawn}}));
    const PlumeCompiledStaticVariable* found =
        PlumeFindCompiledStaticVariable(data, "system.QUALITY");
    REQUIRE(found != nullptr);
    CHECK(found->name.View() == "System.Quality");
    CHECK(PlumeFindCompiledStaticVariable(data, "a.lod") != nullptr);
    CHECK(PlumeFindCompiledStaticVariable(data, "System.Missing") == nullptr);

    SystemEmitterDoc plainEmitter(env);
    SystemDefaultChains(plainEmitter);
    SystemDoc plainSystem(env);
    const PlumeCompiledSystem plain = StaticCompileOne(env, plainEmitter, plainSystem);
    REQUIRE(plain.succeeded);
    Array<uint8> plainBytes(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(plain, plainBytes)));
    PlumeCompiledSections sections;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystem(plainBytes.View(), sections)));
    CHECK(sections.Get(PlumeCompiledSection::StaticVariables).IsEmpty());
}

TEST(PlumeCompiler_StaticVariablesReaderChecks) {
    // 빈 구역, 차례 어긋남, 대소문자만 다른 이름 둘, bool 값이 0·1 밖, int32 하나가 아닌 타입은
    // CorruptData와 구역·원인 Error 로그다. 바르게 만든 구역은 읽힌다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    StaticEmitter(emitter, {{"Emitter.Lod", "int", true, StaticLodValue}}, {});
    SystemDoc system(env);
    const PlumeCompiledSystem compiled = StaticCompileOne(env, emitter, system);
    REQUIRE(compiled.succeeded);
    Array<uint8> valid(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, valid)));

    CHECK(StaticReaderRejects(valid, StaticSection({}), "an empty section is present"));
    CHECK(StaticReaderRejects(
        valid,
        StaticSection({{"System.b", "int", StaticModeValue}, {"System.A", "int", StaticModeValue}}),
        "static variable names are not in order or appear twice"));
    CHECK(StaticReaderRejects(
        valid,
        StaticSection({{"System.A", "int", StaticModeValue}, {"system.a", "int", StaticModeValue}}),
        "static variable names are not in order or appear twice"));
    CHECK(StaticReaderRejects(valid, StaticSection({{"System.Flag", "bool", StaticBadBool}}),
                              "a static bool value is not 0 or 1"));
    CHECK(StaticReaderRejects(valid, StaticSection({{"System.Speed", "float", StaticModeValue}}),
                              "a static variable type is not a single int32 value"));
    CHECK(StaticReaderRejects(valid, StaticSection({{"System.A", "int", StaticModeValue, 2u}}),
                              "a static variable has unknown flags"));

    const Array<uint8> good = StaticSection(
        {{"System.a", "int", StaticAlphaValue}, {"System.B", "bool", StaticBoolRecordedTrue, 1u}});
    const Array<uint8> rebuilt = StaticRebuild(valid, good);
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(rebuilt.View(), data)));
    CHECK(StaticMergedAre(data.staticVariables.View(),
                          {{"System.a", "int", true, StaticAlphaValue},
                           {"System.B", "bool", true, StaticBoolRecordedTrue}}));
    REQUIRE(data.staticVariables.Size() == 2);
    CHECK(!data.staticVariables[0].scriptsDiffer);
    CHECK(data.staticVariables[1].scriptsDiffer);
}

} // namespace rocks::plume_compiler_test
