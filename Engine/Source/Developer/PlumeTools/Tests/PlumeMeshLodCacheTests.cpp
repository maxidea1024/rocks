#include <Base/Compiler.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeTools/PlumeMeshLodCache.h>
#include <TestSupport/Test.h>

#include "PlumeToolsTestScene.h"

// PU7d1 Mesh LOD 값 채우기 시험이다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md
// 10.17.2·10.17.8절): 빈 binding은 값 byte, static int 기록은 그 값(level·bias 따로, Emitter.
// 풀이), 기록 없음·타입 다름은 기본값과 미해결 항목(지금 lodMode가 쓰는 binding만), compiled null은
// 기본값만, 값 byte 손상·Particles. 이름은 오류.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks::plume_tools_test {

namespace {

constexpr StringView LodEmitter = "Fire";
constexpr int32 LodStoredLevel = 2;
constexpr int32 LodStoredBias = 1;
constexpr int32 LodRecordLevel = 3;
constexpr int32 LodRecordBias = -1;
constexpr int32 LodRecordFlag = 1;
constexpr int32 LodUntouched = 77;
constexpr usize LodShortBytes = 2;

// 기록 셋(ASCII 대소문자 무시 순): Fire.Lod int, System.Bias int, System.Flag bool.
PlumeCompiledSystemData LodCompiled() noexcept {
    PlumeCompiledSystemData data;
    const struct {
        StringView name;
        PlumeTypeId type;
        int32 value;
    } records[] = {{"Fire.Lod", PlumeTypes::Int, LodRecordLevel},
                   {"System.Bias", PlumeTypes::Int, LodRecordBias},
                   {"System.Flag", PlumeTypes::Bool, LodRecordFlag}};
    for (const auto& record : records) {
        PlumeCompiledStaticVariable variable(data.staticVariables.GetAllocator());
        variable.type = record.type;
        variable.value = record.value;
        Need(variable.name.TryAppend(record.name) &&
                 data.staticVariables.TryPushBack(Move(variable)),
             "LOD cache test record failed");
    }

    return data;
}

// binding 이름과 int 값 byte를 정한다.
void LodSet(PlumeParameterBindingWithValue& binding, StringView name, int32 value) noexcept {
    Need(binding.binding.name.TryAssign(name) && PlumeSetBindingInt(binding, value).IsOk(),
         "LOD cache test binding failed");
}

} // namespace

TEST(PlumeTools_MeshLodCacheValues) {
    // 빈 binding은 값 byte다(기록이 있어도). Emitter.Lod는 Fire.Lod 기록, System.Bias는 그
    // 기록이다.
    ToolsScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddEntry(ObjectHandle{}));
    REQUIRE(scene.AddEntry(ObjectHandle{}));
    PlumeMeshRendererMesh& plain = scene.properties->meshes[0];
    LodSet(plain.lodLevelBinding, "", LodStoredLevel);
    LodSet(plain.lodBiasBinding, "", LodStoredBias);
    PlumeMeshRendererMesh& bound = scene.properties->meshes[1];
    LodSet(bound.lodLevelBinding, "Emitter.Lod", LodStoredLevel);
    LodSet(bound.lodBiasBinding, "System.Bias", LodStoredBias);
    const PlumeCompiledSystemData compiled = LodCompiled();
    Array<PlumeMeshLodUnresolved> unresolved(TestAllocator());
    REQUIRE(PlumeCacheMeshLodValues(*scene.properties, LodEmitter, &compiled, unresolved));
    CHECK(unresolved.IsEmpty());
    CHECK(plain.lodLevel == LodStoredLevel);
    CHECK(plain.lodBias == LodStoredBias);
    CHECK(bound.lodLevel == LodRecordLevel);
    CHECK(bound.lodBias == LodRecordBias);
}

TEST(PlumeTools_MeshLodCacheUnresolved) {
    // 기록 없음(System.Missing)·타입 다름(System.Flag bool)은 기본값이고, 원소의 lodMode가 쓰는
    // binding만 미해결 항목이다(LodLevel 원소의 bias, LodBias 원소의 level은 없다). compiled null은
    // 기본값만이고 미해결이 없다.
    ToolsScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddEntry(ObjectHandle{}));
    REQUIRE(scene.AddEntry(ObjectHandle{}));
    PlumeMeshRendererMesh& level = scene.properties->meshes[0];
    level.lodMode = PlumeMeshLodMode::LodLevel;
    LodSet(level.lodLevelBinding, "System.Missing", LodStoredLevel);
    LodSet(level.lodBiasBinding, "System.Missing", LodStoredBias);
    PlumeMeshRendererMesh& bias = scene.properties->meshes[1];
    bias.lodMode = PlumeMeshLodMode::LodBias;
    LodSet(bias.lodLevelBinding, "System.Flag", LodStoredLevel);
    LodSet(bias.lodBiasBinding, "System.Flag", LodStoredBias);
    const PlumeCompiledSystemData compiled = LodCompiled();
    Array<PlumeMeshLodUnresolved> unresolved(TestAllocator());
    REQUIRE(PlumeCacheMeshLodValues(*scene.properties, LodEmitter, &compiled, unresolved));
    REQUIRE(unresolved.Size() == 2);
    CHECK(unresolved[0].meshIndex == 0);
    CHECK(unresolved[0].field == PlumeMeshLodField::Level);
    CHECK(unresolved[0].resolvedName.View() == "System.Missing");
    CHECK(unresolved[0].defaultValue == LodStoredLevel);
    CHECK(unresolved[1].meshIndex == 1);
    CHECK(unresolved[1].field == PlumeMeshLodField::Bias);
    CHECK(unresolved[1].resolvedName.View() == "System.Flag");
    CHECK(unresolved[1].defaultValue == LodStoredBias);
    CHECK(level.lodLevel == LodStoredLevel);
    CHECK(bias.lodBias == LodStoredBias);

    level.lodLevel = LodUntouched;
    Array<PlumeMeshLodUnresolved> none(TestAllocator());
    REQUIRE(PlumeCacheMeshLodValues(*scene.properties, LodEmitter, nullptr, none));
    CHECK(none.IsEmpty());
    CHECK(level.lodLevel == LodStoredLevel);
    CHECK(bias.lodLevel == LodStoredLevel);
}

TEST(PlumeTools_MeshLodCacheErrors) {
    // 값 byte 길이가 int 크기와 다르면 InvalidArgument, binding 이름이 Particles.면
    // InvalidArgument다.
    ToolsScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddEntry(ObjectHandle{}));
    PlumeMeshRendererMesh& entry = scene.properties->meshes[0];
    const PlumeCompiledSystemData compiled = LodCompiled();
    Array<PlumeMeshLodUnresolved> unresolved(TestAllocator());
    REQUIRE(entry.lodLevelBinding.value.TryResize(LodShortBytes));
    auto shortBytes = PlumeCacheMeshLodValues(*scene.properties, LodEmitter, &compiled, unresolved);
    CHECK(!shortBytes && shortBytes.Error() == ErrorCode::InvalidArgument);

    LodSet(entry.lodLevelBinding, "Particles.Lod", LodStoredLevel);
    auto particles = PlumeCacheMeshLodValues(*scene.properties, LodEmitter, &compiled, unresolved);
    CHECK(!particles && particles.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::plume_tools_test
#endif
