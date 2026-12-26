#include <Base/Compiler.h>

#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/RandomStream.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

#include "EnginePlumeObjectScene.h"

// PU7d3a 실행 데이터의 객체 User 매개변수 시험이다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.4·10.17.8절): 에셋 Registry 안 시스템 자산의 Object 선언은
// userParameterObjects의 같은 차례 handle을 기본 객체로 갖고, DataPort 선언은 칸만 있다(스크립트가
// 쓰지 않는 포트 값은 경고 없이 남는다 — 쓰면 User 포트 실행 객체, Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.7절). 그 실행 설정으로 만든 인스턴스 저장소에 기본 객체가
// 들어가고, 객체를 지우면 저장소 handle은 풀리지 않는다.
namespace engine_plume_user_object_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

// PU8d1까지 있던 경고다(PU8d2에서 없앴다 — 다시 나오지 않음을 본다).
constexpr const char* PortWarning =
    "Plume system {System} has {Count} data port user parameter values; data port parameters are "
    "not used until PU15";
constexpr const char* OldObjectWarning =
    "Plume system {System} has {Count} object user parameter values; object parameters are not "
    "used yet";

// 실행 데이터: Object 선언은 이름·타입과 기본 handle(값 byte 없음), 비어 있는 Object 선언은 빈
// handle, DataPort 선언은 칸만 있고 빈 handle이다. 포트 값이 없으면 경고가 없고 옛 객체 경고도
// 없다.
TEST(EnginePlume_UserObjectRuntimeData) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    ObjectScene scene;
    REQUIRE(scene.ready);
    auto made = scene.Make();
    REQUIRE(made);
    const PlumeSystemRuntimeData& data = *made.Value();
    REQUIRE(data.userParameters.Size() == ObjectUserCount);
    CHECK(data.settings.userParameters.Size() == ObjectUserCount);
    const PlumeSimUserParameter* mesh = scene.Find(data, ObjectMeshName);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->type == PlumeTypes::StaticMesh);
    CHECK(mesh->value.IsEmpty());
    CHECK(mesh->object == scene.mesh);
    const PlumeSimUserParameter* empty = scene.Find(data, ObjectEmptyName);
    REQUIRE(empty != nullptr);
    CHECK(empty->type == PlumeTypes::Material);
    CHECK(empty->object.IsNull());
    const PlumeSimUserParameter* port = scene.Find(data, ObjectPortName);
    REQUIRE(port != nullptr);
    CHECK(port->type == PlumeTypes::DataPort);
    CHECK(port->object.IsNull());
    // 값 타입 선언은 그대로다(객체 칸 없음).
    const PlumeSimUserParameter* state = scene.Find(data, ObjectStateName);
    REQUIRE(state != nullptr);
    CHECK(state->object.IsNull());
    CHECK(state->value.Size() == sizeof(int32));
    CHECK(logs.Count(PortWarning) == 0);
    CHECK(logs.Count(OldObjectWarning) == 0);
}

// 포트 선언에 값이 있어도 스크립트가 쓰지 않으면(포트 근원 없음) 경고·실행 객체가 없고 실행
// 데이터의 포트 handle은 비어 있다(9.10.7절).
TEST(EnginePlume_UserObjectPortValueUnused) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    ObjectScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetPortValue());
    auto made = scene.Make();
    REQUIRE(made);
    const PlumeSimUserParameter* port = scene.Find(*made.Value(), ObjectPortName);
    REQUIRE(port != nullptr);
    CHECK(port->object.IsNull());
    CHECK(made.Value()->userPorts.IsEmpty());
    CHECK(made.Value()->settings.ports.IsEmpty());
    CHECK(logs.Count(PortWarning) == 0);
    CHECK(logs.Count(OldObjectWarning) == 0);
}

// 실행 설정으로 만든 인스턴스 저장소에 기본 객체가 들어간다. 객체를 지우면(Discard — 패키지 정책
// Registry의 파괴) 저장소의 handle은 남지만 Registry에서 풀리지 않는다(읽는 쪽은 없음으로 본다 —
// 10.17.5절).
TEST(EnginePlume_UserObjectInstanceStore) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    auto made = scene.Make();
    REQUIRE(made);
    auto batch = PlumeSystemBatch::Create(made.Value()->settings);
    REQUIRE(batch);
    RandomStream stream(SystemSeed, PlumeHostRandomStream);
    auto instance = batch.Value()->AddInstance(PlumeInstanceSimSettings{}, stream);
    REQUIRE(instance);
    auto object = instance.Value()->Users().GetObject(ObjectMeshName);
    REQUIRE(object);
    CHECK(object.Value() == scene.mesh);
    auto empty = instance.Value()->Users().GetObject(ObjectEmptyName);
    REQUIRE(empty);
    CHECK(empty.Value().IsNull());

    ObjectRegistry& registry = *scene.env.source;
    REQUIRE(registry.Resolve<Object>(registry.OwnerAccess(), scene.mesh));
    REQUIRE(registry.Discard(registry.OwnerAccess(), scene.mesh));
    auto after = instance.Value()->Users().GetObject(ObjectMeshName);
    REQUIRE(after);
    CHECK(after.Value() == scene.mesh);
    CHECK(!registry.Resolve<Object>(registry.OwnerAccess(), after.Value()));
    CHECK(batch.Value()->RemoveInstance(instance.Value()));
}

} // namespace engine_plume_user_object_tests_file
