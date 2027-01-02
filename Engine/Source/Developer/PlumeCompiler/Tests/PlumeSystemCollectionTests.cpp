#include <PlumeTestFixtures/PlumeCollectionTestTable.h>
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeCompiledFormat.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeCompiler/PlumeSystemCompileKey.h>
#include <TestSupport/Test.h>

// PU11a1 컬렉션 컴파일 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.12절): 결합 규칙 3a(찾음·매개변수 없음·타입 다름·못
// 찾음 넷·찾기 null·대소문자), 시스템 단계 인스턴스 매개변수(PU11a2 — 12.12.10절), 코드 노드의
// NPC. 낱말, 컴파일 키의 "읽는 컬렉션" 항목.
namespace rocks::plume_compiler_test {

namespace {

constexpr AssetId CollectionWind = CollectionTestAsset(1);
constexpr AssetId CollectionOther = CollectionTestAsset(2);

// script의 uniform name 근원이 {kind, index, emitter}인가.
bool CollectionSourceIs(const PlumeCompiledScript& script, StringView name,
                        PlumeUniformSourceKind kind, int32 index, int32 emitter) noexcept {
    if (script.uniformSources.Size() != script.uniforms.Size()) {
        return false;
    }

    for (usize uniform = 0; uniform < script.uniforms.Size(); ++uniform) {
        if (script.uniforms[uniform].name.View() == name) {
            const PlumeUniformSource& source = script.uniformSources[uniform];
            return source.kind == kind && source.index == index && source.emitter == emitter;
        }
    }

    return false;
}

// script의 인스턴스 매개변수 name 근원이 {kind, index}인가.
bool CollectionParameterSourceIs(const PlumeCompiledScript& script, StringView name,
                                 PlumeUniformSourceKind kind, int32 index) noexcept {
    if (script.parameterSources.Size() != script.parameters.Size()) {
        return false;
    }

    for (usize parameter = 0; parameter < script.parameters.Size(); ++parameter) {
        if (script.parameters[parameter].name.View() == name) {
            const PlumeUniformSource& source = script.parameterSources[parameter];
            return source.kind == kind && source.index == index;
        }
    }

    return false;
}

// 컬렉션 매개변수 표에서 name(글자 그대로)의 번호다(없으면 -1).
int32 CollectionParameterIndex(const PlumeCompiledSystem& compiled, StringView name) noexcept {
    for (usize index = 0; index < compiled.collectionParameters.Size(); ++index) {
        if (compiled.collectionParameters[index].name.View() == name) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

bool CollectionKeySame(const ContentHash& left, const ContentHash& right) noexcept {
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        if (left.bytes[index] != right.bytes[index]) {
            return false;
        }
    }

    return true;
}

// code·subject 메시지다(없으면 null).
const PlumeCompileMessage* CollectionMessage(const PlumeCompiledSystem& compiled,
                                             PlumeCompileMessageCode code,
                                             StringView subject) noexcept {
    for (const PlumeCompileMessage& message : compiled.messages) {
        if (message.code == code && message.subject.View() == subject) {
            return &message;
        }
    }

    return nullptr;
}

// 이미터 A: 이미터 생성이 Engine.DeltaTime을 쓰고, 입자 갱신이 reads를 쓴다.
PlumeCompiledSystem CollectionCompile(ScriptEnv& env, std::initializer_list<SystemRead> reads,
                                      const PlumeCollectionResolver* collections,
                                      StringView probe = StringView()) noexcept {
    SystemEmitterDoc emitterA(env);
    SystemReads(emitterA, emitterA.emitterSpawn, {{"Engine.DeltaTime", "float", "Emitter.P1"}});
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    SystemReads(emitterA, emitterA.particleUpdate, reads);
    SystemDoc system(env, true, probe);
    system.collections = collections;
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    return system.Compile(env, emitters);
}

} // namespace

TEST(PlumeCompiler_SystemCollectionUniformSources) {
    // NPC.Wind.Speed(입자 갱신·시스템 생성)와 NPC.wind.DIR(대소문자만 다름)은 컬렉션 근원이다.
    // 컬렉션 표에는 읽은 컬렉션 하나, 매개변수 표에는 읽은 둘만(컬렉션 철자) 있고 읽지 않은
    // NPC.Wind.Gust는 없다. 시스템 단계 읽기는 uniform이 아니라 인스턴스 매개변수다(PUD539).
    ScriptEnv env;
    const PlumeUserParameterDecl wind[] = {{env.Intern("NPC.Wind.Speed"), PlumeTypes::Float},
                                           {env.Intern("NPC.Wind.Dir"), PlumeTypes::Vec3},
                                           {env.Intern("NPC.Wind.Gust"), PlumeTypes::Float}};
    CollectionTestTable table;
    table.Add("wind", CollectionWind, env.Intern("Wind"), wind);
    const PlumeCompiledSystem compiled = CollectionCompile(
        env,
        {{"NPC.Wind.Speed", "float", "Particles.Q1"}, {"NPC.wind.DIR", "vec3", "Particles.Q2"}},
        &table, "NPC.Wind.Speed");
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(table.calls > 0);
    REQUIRE(compiled.collections.Size() == 1);
    CHECK(compiled.collections[0].asset == CollectionWind);
    CHECK(compiled.collections[0].collectionNamespace.View() == "Wind");
    REQUIRE(compiled.collectionParameters.Size() == 2);
    const int32 speed = CollectionParameterIndex(compiled, "NPC.Wind.Speed");
    const int32 dir = CollectionParameterIndex(compiled, "NPC.Wind.Dir");
    REQUIRE(speed >= 0);
    REQUIRE(dir >= 0);
    CHECK(compiled.collectionParameters[static_cast<usize>(speed)].collection == 0);
    CHECK(compiled.collectionParameters[static_cast<usize>(speed)].type == PlumeTypes::Float);
    CHECK(compiled.collectionParameters[static_cast<usize>(dir)].type == PlumeTypes::Vec3);
    CHECK(CollectionParameterIndex(compiled, "NPC.Wind.Gust") < 0);

    using Kind = PlumeUniformSourceKind;
    CHECK(CollectionParameterSourceIs(compiled.systemSpawn, "NPC.Wind.Speed", Kind::Collection,
                                      speed));
    for (const PlumeCompiledUniform& uniform : compiled.systemSpawn.uniforms) {
        CHECK(uniform.name.View() != "NPC.Wind.Speed");
    }
    const PlumeCompiledEmitter& a = compiled.emitters[0];
    CHECK(CollectionSourceIs(a.particleUpdate, "NPC.Wind.Speed", Kind::Collection, speed, 0));
    CHECK(CollectionSourceIs(a.particleUpdate, "NPC.wind.DIR", Kind::Collection, dir, 0));
}

TEST(PlumeCompiler_SystemCollectionFormatRoundTrip) {
    // 형식 16 왕복(12.11.7·12.12.10절): 컬렉션 표(asset·컬렉션 철자 namespace)와 매개변수 표(형식
    // 순회 차례 — 시스템 생성 인스턴스 매개변수가 먼저 읽은 NPC.Wind.Speed가 0)가 읽히고, 입자
    // uniform·시스템 매개변수 근원은 Collection과 그 번호다. 읽지 않은 컬렉션 매개변수는 표에 없다.
    ScriptEnv env;
    const PlumeUserParameterDecl wind[] = {{env.Intern("NPC.Wind.Dir"), PlumeTypes::Vec3},
                                           {env.Intern("NPC.Wind.Speed"), PlumeTypes::Float},
                                           {env.Intern("NPC.Wind.Gust"), PlumeTypes::Float}};
    CollectionTestTable table;
    table.Add("wind", CollectionWind, env.Intern("Wind"), wind);
    const PlumeCompiledSystem compiled = CollectionCompile(
        env,
        {{"NPC.wind.DIR", "vec3", "Particles.Q1"}, {"NPC.Wind.Speed", "float", "Particles.Q2"}},
        &table, "NPC.Wind.Speed");
    REQUIRE(compiled.succeeded);
    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.collections.Size() == 1);
    CHECK(data.collections[0].asset == CollectionWind);
    CHECK(data.collections[0].collectionNamespace.View() == "Wind");
    REQUIRE(data.collectionParameters.Size() == 2);
    CHECK(data.collectionParameters[0].name.View() == "NPC.Wind.Speed");
    CHECK(data.collectionParameters[0].type == PlumeTypes::Float);
    CHECK(data.collectionParameters[1].name.View() == "NPC.Wind.Dir");
    CHECK(data.collectionParameters[1].type == PlumeTypes::Vec3);
    const auto sourceOf = [](const PlumeCompiledScriptData& script,
                             StringView name) noexcept -> const PlumeUniformSource* {
        for (const PlumeCompiledUniformData& uniform : script.uniforms) {
            if (uniform.name.View() == name) {
                return &uniform.source;
            }
        }

        return nullptr;
    };
    CHECK(sourceOf(data.systemSpawn, "NPC.Wind.Speed") == nullptr);
    const PlumeUniformSource* probe = nullptr;
    for (const PlumeCompiledParameterData& parameter : data.systemSpawn.parameters) {
        if (parameter.name.View() == "NPC.Wind.Speed") {
            probe = &parameter.source;
        }
    }

    REQUIRE(probe != nullptr);
    CHECK(probe->kind == PlumeUniformSourceKind::Collection);
    CHECK(probe->index == 0);
    REQUIRE(!data.emitters.IsEmpty());
    const PlumeUniformSource* dir = sourceOf(data.emitters[0].particleUpdate, "NPC.wind.DIR");
    REQUIRE(dir != nullptr);
    CHECK(dir->kind == PlumeUniformSourceKind::Collection);
    CHECK(dir->index == 1);

    // 두 번 쓰면 같은 byte다.
    Array<uint8> again(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, again)));
    CHECK(SystemSameBytes(bytes, again));
}

TEST(PlumeCompiler_SystemCollectionParameterMissing) {
    // 찾은 컬렉션에 이름이 없거나(NPC.Wind.Calm) 타입이 다르면(NPC.Wind.Speed를 int로 읽음)
    // ParameterCollectionParameterMissing Error다: detail은 컬렉션 namespace(컬렉션 철자),
    // suggestion은 읽은 타입. 근원은 Unbound이고 ParameterNotProvided는 더하지 않는다.
    ScriptEnv env;
    const PlumeUserParameterDecl wind[] = {{env.Intern("NPC.Wind.Speed"), PlumeTypes::Float}};
    CollectionTestTable table;
    table.Add("wind", CollectionWind, env.Intern("Wind"), wind);
    const PlumeCompiledSystem compiled = CollectionCompile(
        env,
        {{"NPC.Wind.Calm", "float", "Particles.Q1"}, {"NPC.Wind.Speed", "int", "Particles.Q2"}},
        &table);
    CHECK(!compiled.succeeded);
    CHECK(compiled.messages.Size() == 2);
    using Code = PlumeCompileMessageCode;
    const PlumeCompileMessage* calm =
        CollectionMessage(compiled, Code::ParameterCollectionParameterMissing, "NPC.Wind.Calm");
    const PlumeCompileMessage* speed =
        CollectionMessage(compiled, Code::ParameterCollectionParameterMissing, "NPC.Wind.Speed");
    REQUIRE(calm != nullptr);
    REQUIRE(speed != nullptr);
    CHECK(calm->severity == PlumeCompileSeverity::Error);
    CHECK(calm->detail.View() == "Wind");
    CHECK(calm->suggestion.View() == "float");
    CHECK(speed->detail.View() == "Wind");
    CHECK(speed->suggestion.View() == "int");
    CHECK(SystemCount(compiled, Code::ParameterNotProvided) == 0);
    CHECK(CollectionSourceIs(compiled.emitters[0].particleUpdate, "NPC.Wind.Calm",
                             PlumeUniformSourceKind::Unbound, -1, -1));
}

TEST(PlumeCompiler_SystemCollectionNotFound) {
    // 못 찾음 넷(이름 꼴·없음·겹침·잘못됨)은 ParameterCollectionNotFound Error이고 detail이 이유다.
    // 찾기가 null이면 모든 namespace가 없음이다.
    ScriptEnv env;
    CollectionTestTable table;
    table.Fail("twin", ErrorCode::AlreadyExists);
    table.Fail("bad", ErrorCode::CorruptData);
    const PlumeCompiledSystem compiled = CollectionCompile(env,
                                                           {{"NPC.Rate", "float", "Particles.Q1"},
                                                            {"NPC.None.X", "float", "Particles.Q2"},
                                                            {"NPC.Twin.X", "float", "Particles.Q3"},
                                                            {"NPC.Bad.X", "float", "Particles.Q4"}},
                                                           &table);
    CHECK(!compiled.succeeded);
    CHECK(compiled.messages.Size() == 4);
    using Code = PlumeCompileMessageCode;
    struct Expected {
        StringView subject;
        StringView detail;
    };

    for (const Expected& entry :
         {Expected{"NPC.Rate", "the name has no collection namespace"},
          Expected{"NPC.None.X", "no parameter collection has this namespace"},
          Expected{"NPC.Twin.X", "more than one parameter collection has this namespace"},
          Expected{"NPC.Bad.X", "the parameter collection is invalid"}}) {
        const PlumeCompileMessage* message =
            CollectionMessage(compiled, Code::ParameterCollectionNotFound, entry.subject);
        REQUIRE(message != nullptr);
        CHECK(message->severity == PlumeCompileSeverity::Error);
        CHECK(message->detail.View() == entry.detail);
    }

    CHECK(compiled.collections.IsEmpty());
    CHECK(compiled.collectionParameters.IsEmpty());

    ScriptEnv nullEnv;
    const PlumeCompiledSystem none =
        CollectionCompile(nullEnv, {{"NPC.Wind.Speed", "float", "Particles.Q1"}}, nullptr);
    CHECK(!none.succeeded);
    const PlumeCompileMessage* missing =
        CollectionMessage(none, Code::ParameterCollectionNotFound, "NPC.Wind.Speed");
    REQUIRE(missing != nullptr);
    CHECK(missing->detail.View() == "no parameter collection has this namespace");
}

TEST(PlumeCompiler_SystemCollectionPrefixCase) {
    // NPC. 접두만 대소문자를 구분한다(PUD527 — 번역기 외부 이름 규칙): npc.Wind.Speed는 외부 이름이
    // 아니라 읽기 규칙 7의 지역 값(기본값 0)이라 컬렉션·uniform·메시지가 없다. NPC.WIND.speed는
    // 컬렉션 Wind의 NPC.Wind.Speed다. Name은 대소문자를 무시하므로(한 그래프면 앞 읽기가 기록한
    // 지역 값을 뒤 읽기도 읽는다) 두 읽기는 따로 컴파일한다(12.11.12절).
    ScriptEnv env;
    const PlumeUserParameterDecl wind[] = {{env.Intern("NPC.Wind.Speed"), PlumeTypes::Float}};
    CollectionTestTable table;
    table.Add("wind", CollectionWind, env.Intern("Wind"), wind);
    const PlumeCompiledSystem lower =
        CollectionCompile(env, {{"npc.Wind.Speed", "float", "Particles.Q1"}}, &table);
    REQUIRE(lower.succeeded);
    if (!lower.messages.IsEmpty()) {
        PrintCompileMessages(lower.messages);
    }

    CHECK(lower.messages.IsEmpty());
    CHECK(lower.collections.IsEmpty());
    CHECK(lower.collectionParameters.IsEmpty());

    const PlumeCompiledSystem upper =
        CollectionCompile(env, {{"NPC.WIND.speed", "float", "Particles.Q2"}}, &table);
    REQUIRE(upper.succeeded);
    CHECK(upper.messages.IsEmpty());
    REQUIRE(upper.collectionParameters.Size() == 1);
    CHECK(upper.collectionParameters[0].name.View() == "NPC.Wind.Speed");
    CHECK(CollectionSourceIs(upper.emitters[0].particleUpdate, "NPC.WIND.speed",
                             PlumeUniformSourceKind::Collection, 0, 0));
}

TEST(PlumeCompiler_CodeNodeCollectionType) {
    // 핀 없이 코드만으로 읽는 NPC.Wind.Dir(와 .x 성분)은 컬렉션 선언의 타입(vec3)으로
    // 컴파일된다(PUD531). 컬렉션이 없으면 CodeUnknownParameterType이다.
    for (const bool found : {true, false}) {
        ScriptEnv env;
        const PlumeUserParameterDecl wind[] = {{env.Intern("NPC.Wind.Dir"), PlumeTypes::Vec3}};
        CollectionTestTable table;
        if (found) {
            table.Add("wind", CollectionWind, env.Intern("Wind"), wind);
        }

        ScriptDoc doc(env);
        doc.collections = &table;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid node =
            ScriptCodeNode(env, doc, "Out = NPC.Wind.Dir.x + NPC.Wind.Dir.y;", "float", "Map");
        doc.Connect(map, "Output", node, "Map");
        const Guid set = doc.MapSet({{"Particles.Out", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(node, "Out", set, "Particles.Out");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        if (!found) {
            CHECK(!compiled.succeeded);
            bool unknown = false;
            for (const PlumeCompileMessage& message : compiled.messages) {
                unknown =
                    unknown || (message.code == PlumeCompileMessageCode::CodeUnknownParameterType &&
                                message.subject.View() == "NPC.Wind.Dir");
            }

            CHECK(unknown);
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        const PlumeCompiledUniform* uniform = StageUniform(compiled, "NPC.Wind.Dir");
        REQUIRE(uniform != nullptr);
        CHECK(uniform->type == PlumeTypes::Vec3);
    }
}

TEST(PlumeCompiler_SystemCompileKeyCollections) {
    // 키의 "읽는 컬렉션" 항목(12.11.8절): 매개변수 이름·타입을 바꾸거나 더하면 바뀌고, 컬렉션
    // asset id가 바뀌어도 바뀌며, 없음 → 찾음도 바뀐다. 읽지 않는 컬렉션은 키에 들지 않는다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemReads(emitterA, emitterA.emitterSpawn, {{"Engine.DeltaTime", "float", "Emitter.P1"}});
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    SystemReads(emitterA, emitterA.particleUpdate, {{"NPC.Wind.Speed", "float", "Particles.Q1"}});
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    auto keyWith = [&](const PlumeCollectionResolver* collections) noexcept {
        system.collections = collections;
        auto key = ComputePlumeSystemCompileKey(system.Request(env, emitters));
        Need(static_cast<bool>(key), "ComputePlumeSystemCompileKey failed");
        return key.Value();
    };

    const PlumeUserParameterDecl base[] = {{env.Intern("NPC.Wind.Speed"), PlumeTypes::Float}};
    const PlumeUserParameterDecl retyped[] = {{env.Intern("NPC.Wind.Speed"), PlumeTypes::Int}};
    const PlumeUserParameterDecl renamed[] = {{env.Intern("NPC.Wind.Pace"), PlumeTypes::Float}};
    const PlumeUserParameterDecl added[] = {{env.Intern("NPC.Wind.Speed"), PlumeTypes::Float},
                                            {env.Intern("NPC.Wind.Gust"), PlumeTypes::Float}};
    CollectionTestTable baseTable;
    baseTable.Add("wind", CollectionWind, env.Intern("Wind"), base);
    const auto baseKey = keyWith(&baseTable);
    CHECK(CollectionKeySame(keyWith(&baseTable), baseKey));

    CollectionTestTable retypedTable;
    retypedTable.Add("wind", CollectionWind, env.Intern("Wind"), retyped);
    CHECK(!CollectionKeySame(keyWith(&retypedTable), baseKey));

    CollectionTestTable renamedTable;
    renamedTable.Add("wind", CollectionWind, env.Intern("Wind"), renamed);
    CHECK(!CollectionKeySame(keyWith(&renamedTable), baseKey));

    CollectionTestTable addedTable;
    addedTable.Add("wind", CollectionWind, env.Intern("Wind"), added);
    CHECK(!CollectionKeySame(keyWith(&addedTable), baseKey));

    CollectionTestTable movedTable;
    movedTable.Add("wind", CollectionOther, env.Intern("Wind"), base);
    CHECK(!CollectionKeySame(keyWith(&movedTable), baseKey));

    CollectionTestTable missingTable;
    const auto missingKey = keyWith(&missingTable);
    CHECK(!CollectionKeySame(missingKey, baseKey));
    CHECK(CollectionKeySame(keyWith(nullptr), missingKey));

    CollectionTestTable ambiguousTable;
    ambiguousTable.Fail("wind", ErrorCode::AlreadyExists);
    CHECK(!CollectionKeySame(keyWith(&ambiguousTable), missingKey));

    // 읽지 않는 컬렉션은 키에 들지 않는다.
    CollectionTestTable extraTable;
    extraTable.Add("wind", CollectionWind, env.Intern("Wind"), base);
    extraTable.Add("rain", CollectionOther, env.Intern("Rain"), base);
    CHECK(CollectionKeySame(keyWith(&extraTable), baseKey));
}

TEST(PlumeCompiler_SystemCompileKeyCollectionCode) {
    // 코드 노드 원문의 NPC. 낱말도 키에 든다(주석 안 글도 — 모으기는 넓다).
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemReads(emitterA, emitterA.emitterSpawn, {{"Engine.DeltaTime", "float", "Emitter.P1"}});
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    ScriptDoc& doc = emitterA.doc;
    const Guid node =
        ScriptCodeNode(env, doc, "Out = 1; // NPC.Rain.Drops.", "float", StringView());
    const Guid set = doc.MapSet({{"Particles.Q1", "float"}});
    Guid front;
    StringView frontPin;
    emitterA.Front(emitterA.particleUpdate, front, frontPin);
    doc.Connect(front, frontPin, set, "Source");
    doc.Connect(node, "Out", set, "Particles.Q1");
    doc.Connect(set, "Dest", emitterA.particleUpdate, "Source");
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeUserParameterDecl rain[] = {{env.Intern("NPC.Rain.Drops"), PlumeTypes::Float}};
    CollectionTestTable missing;
    CollectionTestTable foundTable;
    foundTable.Add("rain", CollectionWind, env.Intern("Rain"), rain);
    system.collections = &missing;
    auto before = ComputePlumeSystemCompileKey(system.Request(env, emitters));
    system.collections = &foundTable;
    auto after = ComputePlumeSystemCompileKey(system.Request(env, emitters));
    REQUIRE(static_cast<bool>(before));
    REQUIRE(static_cast<bool>(after));
    CHECK(!CollectionKeySame(before.Value(), after.Value()));
    CHECK(foundTable.calls > 0);
}

} // namespace rocks::plume_compiler_test
