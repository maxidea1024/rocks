#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeUserParameterDecl.h>
#include <TestSupport/Test.h>

// PU8f4 다듬기 시험이다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.6절):
// 이미터 입자 스크립트가 자기 속성을 통째로 읽는 포트(ReadsOwnerEmitterAttributes — Export)를
// 부르면 다듬기를 건너뛰고(UE bIgnoreParticleReadsForAttributeTrim 꺼짐), 무시를 켜거나 다듬기를
// 끄면 평소대로다.
namespace plume_export_port_trim_tests_file {

using namespace rocks;
using namespace rocks::plume_compiler_test;

namespace {

constexpr StringView TrimExportType = "ExportPort";
constexpr StringView TrimExportMember = "Export interface";
constexpr StringView TrimUserExport = "User.EX";
// 읽는 곳 없는 생성 속성이다(다듬기가 지운다).
constexpr StringView TrimUnread = "Particles.Age";
constexpr int32 TrimPinTrue = -1;
constexpr float TrimZero = 0.0f;

PlumeTypeId TrimExportTypeId() noexcept {
    auto found = PlumeTypeRegistry::Find(TrimExportType);
    Need(static_cast<bool>(found), "ExportPort is not registered");
    return found.Value();
}

// 이미터 생성 Rate, 입자 생성 Age, 입자 갱신은 withExport면 get{User.EX} → ExportParticleData,
// 아니면 그냥 잇는다.
void TrimChains(SystemEmitterDoc& emitter, bool withExport) noexcept {
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
    emitter.WriteFloat(emitter.particleSpawn, TrimUnread, SystemSpawnAge);
    if (!withExport) {
        emitter.Pass(emitter.particleUpdate);
        return;
    }

    ScriptDoc& doc = emitter.doc;
    const Guid get = doc.MapGet({{TrimUserExport, TrimExportType}});
    doc.Connect(emitter.map, "Output", get, "Source");
    const Guid call = PortCall(doc, TrimExportTypeId(), "ExportParticleData");
    doc.Connect(get, TrimUserExport, call, TrimExportMember);
    doc.Connect(emitter.map, "Output", call, "Source");
    doc.SetValue(call, "Store Data", IntBytes({TrimPinTrue}));
    doc.SetValue(call, "Position", FloatBytes({TrimZero, TrimZero, TrimZero}));
    doc.SetValue(call, "Size", FloatBytes({TrimZero}));
    doc.SetValue(call, "Velocity", FloatBytes({TrimZero, TrimZero, TrimZero}));
    doc.Connect(call, "Dest", emitter.particleUpdate, "Source");
}

} // namespace

TEST(PlumeExportPort_TrimBlocked) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    const PlumeUserParameterDecl users[] = {{env.Intern(TrimUserExport), TrimExportTypeId()}};
    for (const bool withExport : {false, true}) {
        for (const bool trim : {false, true}) {
            for (const bool ignore : {false, true}) {
                SystemEmitterDoc emitter(env);
                TrimChains(emitter, withExport);
                const PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
                SystemDoc system(env);
                system.trim = trim;
                system.ignoreParticleReads = ignore;
                system.userParameters = users;
                const PlumeCompiledSystem compiled = system.Compile(env, emitters);
                REQUIRE(compiled.succeeded);
                CHECK(compiled.messages.IsEmpty());
                // 다듬기를 켜고, Export가 있고 무시가 꺼졌을 때만 다듬기를 건너뛴다.
                const bool trimmed = trim && !(withExport && !ignore);
                const bool kept =
                    static_cast<bool>(compiled.emitters[0].particleLayout.FindVariable(TrimUnread));
                CHECK(kept == !trimmed);
            }
        }
    }
}

} // namespace plume_export_port_trim_tests_file
