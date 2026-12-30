#include <PlumeTestFixtures/PlumeHostTimeSupport.h>

#include <Base/InitializerList.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

// PU7d3a 객체 User 매개변수 시험이다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md
// 10.17.4·10.17.8절): 선언의 기본 객체가 인스턴스 User 저장소에 들어가고, 처음 값의 Object 원소가
// 덮는다. 값 byte가 있는 Object 원소·DataPort 원소·객체를 가진 값 타입 원소는 InvalidArgument이고,
// 묶음 만들기도 객체 칸이 타입 등급과 맞지 않는 선언을 거절한다. solo로 옮긴 인스턴스도 객체를
// 그대로 갖는다.
namespace plume_user_object_tests_file {

using namespace rocks;
using namespace rocks::plume_host_time_test;

constexpr StringView ObjectMeshName = "User.Mesh";
constexpr StringView ObjectMaterialName = "User.Material";
constexpr StringView ObjectPortName = "User.Port";
constexpr StringView ObjectStateName = "User.State";
// 시험 handle이다(저장소는 handle만 갖는다 — 살아 있는지는 읽는 쪽이 본다).
constexpr ObjectHandle ObjectDefault{1, 2, 3};
constexpr ObjectHandle ObjectOverride{1, 4, 5};
constexpr int32 ObjectIntValue = 9;
// 손 조립 설정 User 다섯 뒤 객체 셋이다.
constexpr usize ObjectHandUsers = 5;
constexpr usize ObjectMeshSlot = ObjectHandUsers;
constexpr usize ObjectMaterialSlot = ObjectHandUsers + 1;
constexpr usize ObjectPortSlot = ObjectHandUsers + 2;
constexpr usize ObjectUserCount = ObjectHandUsers + 3;
// 손 조립 User.State(int) 자리다.
constexpr usize ObjectStateSlot = 0;

// 손 조립 설정 User 다섯과 객체 선언 셋(기본 객체 있는 staticMesh·비어 있는 material·dataPort)이다.
struct ObjectSettings {
    explicit ObjectSettings(const PlumeCompiledSystemData& data) noexcept : hand(data) {
        for (usize index = 0; index < ObjectHandUsers; ++index) {
            users[index] = hand.users[index];
        }

        users[ObjectMeshSlot] = {ObjectMeshName, PlumeTypes::StaticMesh, {}, ObjectDefault};
        users[ObjectMaterialSlot] = {ObjectMaterialName, PlumeTypes::Material, {}, {}};
        users[ObjectPortSlot] = {ObjectPortName, PlumeTypes::DataPort, {}, {}};
        hand.settings.userParameters = Span<const PlumeSimUserParameter>(users);
    }

    HandSettings hand;
    PlumeSimUserParameter users[ObjectUserCount];
};

ObjectHandle ObjectOf(const PlumeSystemInstance& instance, StringView name) noexcept {
    auto object = instance.Users().GetObject(name);
    Need(static_cast<bool>(object), "user object was not read");
    return object.Value();
}

Span<const uint8> ObjectIntBytes(const int32& value) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value));
}

// 선언의 기본 객체가 들어가고 비어 있는 선언은 객체 없음이다. DataPort 칸도 생기지만 비어 있다.
// 처음 값의 Object 원소가 기본 객체를 덮는다.
TEST(Plume_UserObjectDefaults) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    ObjectSettings objects(data);
    PlumeSimulationHost host;
    PlumeSystemBatch* batch = AddHostSystem(host, objects.hand.settings);

    PlumeSystemInstance* plain = AddSpawning(*batch);
    CHECK(ObjectOf(*plain, ObjectMeshName) == ObjectDefault);
    CHECK(ObjectOf(*plain, ObjectMaterialName).IsNull());
    auto port = plain->Users().GetPort(ObjectPortName);
    REQUIRE(static_cast<bool>(port));
    CHECK(port.Value().IsNull());

    const PlumeSimUserParameter values[] = {
        {ObjectMeshName, PlumeTypes::StaticMesh, {}, ObjectOverride},
        {ObjectMaterialName, PlumeTypes::Material, {}, ObjectDefault}};
    PlumeInstanceSimSettings settings;
    settings.userValues = Span<const PlumeSimUserParameter>(values);
    auto overridden = batch->AddInstance(settings);
    REQUIRE(static_cast<bool>(overridden));
    CHECK(ObjectOf(*overridden.Value(), ObjectMeshName) == ObjectOverride);
    CHECK(ObjectOf(*overridden.Value(), ObjectMaterialName) == ObjectDefault);
    // 다른 인스턴스의 기본 객체는 그대로다.
    CHECK(ObjectOf(*plain, ObjectMeshName) == ObjectDefault);

    // 빈 handle 처음 값은 기본 객체를 지운다(객체 없음 — UE nullptr).
    const PlumeSimUserParameter cleared[] = {{ObjectMeshName, PlumeTypes::StaticMesh, {}, {}}};
    settings.userValues = Span<const PlumeSimUserParameter>(cleared);
    auto emptied = batch->AddInstance(settings);
    REQUIRE(static_cast<bool>(emptied));
    CHECK(ObjectOf(*emptied.Value(), ObjectMeshName).IsNull());
}

// 처음 값 거절: 값 byte가 있는 Object 원소, DataPort 원소(PU15 전), 객체를 가진 int 원소. 거절된
// 인스턴스는 더해지지 않는다.
TEST(Plume_UserObjectInstanceRejects) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    ObjectSettings objects(data);
    PlumeSimulationHost host;
    PlumeSystemBatch* batch = AddHostSystem(host, objects.hand.settings);
    const int32 value = ObjectIntValue;
    const PlumeSimUserParameter withBytes[] = {
        {ObjectMeshName, PlumeTypes::StaticMesh, ObjectIntBytes(value), ObjectOverride}};
    const PlumeSimUserParameter withPort[] = {
        {ObjectPortName, PlumeTypes::DataPort, {}, ObjectOverride}};
    const PlumeSimUserParameter emptyPort[] = {{ObjectPortName, PlumeTypes::DataPort, {}, {}}};
    const PlumeSimUserParameter intWithObject[] = {
        {ObjectStateName, PlumeTypes::Int, ObjectIntBytes(value), ObjectOverride}};
    for (const Span<const PlumeSimUserParameter> rejected :
         {Span<const PlumeSimUserParameter>(withBytes), Span<const PlumeSimUserParameter>(withPort),
          Span<const PlumeSimUserParameter>(emptyPort),
          Span<const PlumeSimUserParameter>(intWithObject)}) {
        PlumeInstanceSimSettings settings;
        settings.userValues = rejected;
        auto added = batch->AddInstance(settings);
        REQUIRE(!added);
        CHECK(added.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(batch->PendingCount() == 0);
}

// 묶음 만들기 거절: 값 byte가 있는 Object 선언, 객체를 가진 DataPort 선언, 객체를 가진 int 선언.
TEST(Plume_UserObjectDeclarationRejects) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    const int32 value = ObjectIntValue;
    struct Rejected {
        usize slot;
        PlumeSimUserParameter declaration;
    };

    const Rejected rejected[] = {
        {ObjectMeshSlot, {ObjectMeshName, PlumeTypes::StaticMesh, ObjectIntBytes(value), {}}},
        {ObjectPortSlot, {ObjectPortName, PlumeTypes::DataPort, {}, ObjectDefault}},
        {ObjectStateSlot,
         {ObjectStateName, PlumeTypes::Int, ObjectIntBytes(value), ObjectDefault}}};
    for (const Rejected& entry : rejected) {
        ObjectSettings objects(data);
        objects.users[entry.slot] = entry.declaration;
        auto batch = PlumeSystemBatch::Create(objects.hand.settings);
        REQUIRE(!batch);
        CHECK(batch.Error() == ErrorCode::InvalidArgument);
    }
}

// solo로 옮긴 인스턴스는 User 저장소를 그대로 가져가 객체가 남고, home으로 돌아와도 같다.
TEST(Plume_UserObjectSolo) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    ObjectSettings objects(data);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, objects.hand.settings);
    PlumeSystemInstance* instance = AddSpawning(*home);
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    REQUIRE(static_cast<bool>(host.SetSolo(*instance, true)));
    CHECK(instance->Batch() != home);
    CHECK(ObjectOf(*instance, ObjectMeshName) == ObjectDefault);
    REQUIRE(static_cast<bool>(host.SetSolo(*instance, false)));
    CHECK(instance->Batch() == home);
    CHECK(ObjectOf(*instance, ObjectMeshName) == ObjectDefault);
}

} // namespace plume_user_object_tests_file
