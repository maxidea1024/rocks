#pragma once

#include "GameplayInteractionTestSupport.h"

#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Ai/Blackboard/BlackboardLayout.h>

// 자리와 예약을 담는 blackboard의 시험 도움이다(Docs/Design/SmartObject 7.1·7.2절).
namespace rocks::interaction_test {

inline constexpr uint64 SlotBoardId = 0x6200;
inline constexpr BlackboardKey PlaceKey{0};
inline constexpr BlackboardKey SlotKey{1};
inline constexpr BlackboardKey ClaimKey{2};
inline constexpr BlackboardKey CountKey{3};

// key Place(Vector), Slot(자리 struct), Claim(다른 struct), Count(Int)인 blackboard의 layout이다.
// 실패하면 null이다.
inline SharedPtr<const BlackboardLayout> MakeSlotBoardLayout(InteractionTree& tree) noexcept {
    state_tree_test::TreeScene& scene = tree.scene;
    auto made = NewPackage(scene.registry, scene.access, asset_test::FixedId(SlotBoardId),
                           PackageKind::Editor);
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

} // namespace rocks::interaction_test
