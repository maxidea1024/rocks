#include "GameplayInteractionTestSupport.h"

#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <GameplayInteractions/Eqs/EnvQueryItemTypeSmartObject.h>

// Smart Object의 자리를 담는 EQS item 형식의 시험이다(Docs/Design/SmartObject 7.1절).
namespace rocks::test {

namespace env_query_item_smart_object_tests_file {

namespace {

using namespace interaction_test;
using ItemType = EnvQueryItemTypeSmartObject;

constexpr uint64 BoardId = 0x6200;
constexpr Vec3d ItemPlace(12.5, -30.0, 90.0);
constexpr BlackboardKey PlaceKey{0};
constexpr BlackboardKey SlotKey{1};
constexpr BlackboardKey ClaimKey{2};
constexpr BlackboardKey CountKey{3};

ItemType::ValueType SomeItem() noexcept {
    ItemType::ValueType item;
    item.location = ItemPlace;
    item.slot = StaleSlot;
    return item;
}

// key Place(Vector), Slot(자리 struct), Claim(다른 struct), Count(Int)인 blackboard의 layout이다.
// 실패하면 null이다.
SharedPtr<const BlackboardLayout> MakeLayout(InteractionTree& tree) noexcept {
    state_tree_test::TreeScene& scene = tree.scene;
    auto made =
        NewPackage(scene.registry, scene.access, asset_test::FixedId(BoardId), PackageKind::Editor);
    if (!made) {
        return {};
    }

    const ObjectHandle package = made.Value().Handle();
    if (!scene.packages.TryPushBack(Move(made.Value()))) {
        return {};
    }

    const ObjectHandle board =
        asset_test::Make<BlackboardData>(scene.registry, TypeIdOf<BlackboardData>(), package, "");
    auto* const data = tree.Get<BlackboardData>(board);
    if (data == nullptr) {
        return {};
    }

    const auto add = [&](StringView name, BlackboardKeyKind kind) noexcept -> BlackboardEntry* {
        auto added = data->keys.TryEmplaceBack(scene.env.allocator);
        if (!added) {
            return nullptr;
        }

        added.Value()->entryName = scene.N(name);
        added.Value()->keyType.kind = kind;
        return added.Value();
    };
    const auto holds = [&]<class T>(BlackboardEntry* entry, const T&) noexcept {
        return entry != nullptr &&
               entry->keyType.structDefault.Emplace<T>(scene.env.types, scene.env.allocator).IsOk();
    };
    if (add("Place", BlackboardKeyKind::Vector) == nullptr ||
        !holds(add("Slot", BlackboardKeyKind::Struct), SmartObjectSlotHandle{}) ||
        !holds(add("Claim", BlackboardKeyKind::Struct), SmartObjectClaimHandle{}) ||
        add("Count", BlackboardKeyKind::Int) == nullptr) {
        return {};
    }

    auto built = BuildBlackboardLayout(scene.registry, scene.access, board, scene.env.allocator);
    return built ? built.Value() : SharedPtr<const BlackboardLayout>();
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
    const SharedPtr<const BlackboardLayout> layout = MakeLayout(scene.tree);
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
