#include "InteractionBlackboardTestSupport.h"

#include <GameplayInteractions/Eqs/EnvQueryItemTypeSmartObject.h>

// Smart Object의 자리를 담는 EQS item 형식의 시험이다(Docs/Design/SmartObject 7.1절).
namespace rocks::test {

namespace env_query_item_smart_object_tests_file {

namespace {

using namespace interaction_test;
using ItemType = EnvQueryItemTypeSmartObject;

constexpr Vec3d ItemPlace(12.5, -30.0, 90.0);

ItemType::ValueType SomeItem() noexcept {
    ItemType::ValueType item;
    item.location = ItemPlace;
    item.slot = StaleSlot;
    return item;
}

} // namespace

TEST(EnvQueryItemTypeSmartObject_KeepsTheValue) {
    const ItemType& type = ItemType::Get();
    CHECK(&type == &ItemType::Get() && type.IsChildOf(EnvQueryItemTypeVectorBase::Get()));
    CHECK(type.ValueSize() == sizeof(ItemType::ValueType));

    // item 자료는 정렬되어 있지 않을 수 있다.
    uint8 raw[sizeof(ItemType::ValueType) + 1] = {};
    ItemType::SetValue(raw + 1, SomeItem());
    const ItemType::ValueType read = ItemType::Value(raw + 1);
    CHECK(read.location == ItemPlace && read.slot == StaleSlot);
}

TEST(EnvQueryItemTypeSmartObject_StoresInTheBlackboard) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    const SharedPtr<const BlackboardLayout> layout = MakeSlotBoardLayout(scene.tree);
    REQUIRE(layout);
    World& world = scene.world.Current();
    const ObjectHandle owner = scene.world.Spawn<Actor>();
    const auto made = world.AddComponent<BlackboardComponent>(owner);
    REQUIRE(made);
    uint8 raw[sizeof(ItemType::ValueType)] = {};
    ItemType::SetValue(raw, SomeItem());
    const ItemType& type = ItemType::Get();
    CHECK(type.ItemLocation(world, raw) == ItemPlace);

    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    REQUIRE(world.With<BlackboardComponent>(
        made.Value(), [&](BlackboardComponent& blackboard) noexcept {
            CHECK(blackboard.InitializeBlackboard(layout));
            CHECK(type.StoreInBlackboard(world, blackboard, PlaceKey, raw));
            CHECK(blackboard.GetValueAsVector(PlaceKey) == ItemPlace);
            CHECK(type.StoreInBlackboard(world, blackboard, SlotKey, raw));
            const auto* const stored = blackboard.GetValueAsStruct<SmartObjectSlotHandle>(SlotKey);
            CHECK(stored != nullptr && *stored == StaleSlot);

            // 다른 형식의 key는 조용히 거절한다.
            CHECK(!type.StoreInBlackboard(world, blackboard, ClaimKey, raw));
            CHECK(!type.StoreInBlackboard(world, blackboard, CountKey, raw));
        }));
    static_cast<void>(logs.logs.Pump());
    CHECK(logs.capture.count == 0);
}

} // namespace env_query_item_smart_object_tests_file

} // namespace rocks::test
