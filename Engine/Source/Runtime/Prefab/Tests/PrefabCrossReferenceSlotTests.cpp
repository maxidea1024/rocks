#include "PrefabExpandTestScene.h"

#include <World/SceneComponent.generated.h>

// 본문 → 중첩 참조 행 자리 판정 시험이다(Docs/Design/Prefab/18-Pf7c1Plan.ko.md 16.29.10절 PF7c1 —
// IsPrefabCrossReferenceSlot은 저장의 행 만들기와 같은 자리 판정): 강한 단일·weak 단일·struct
// 멤버·ObjectRefArray 원소는 참, attachParent·Map 자리·Required·참조가 아닌 끝·weak 불일치·풀리지
// 않는 경로·빈 경로는 거짓이다.
namespace rocks::prefab_cross_reference_slot_tests_file {

using namespace prefab_expand_test_support;
using world_fixture::NeedyComponent;
using world_fixture::PrefabLinkActor;
using world_fixture::PrefabLinkSlot;
using world_fixture::SubobjectActor;

namespace {

// 스키마에 없는 필드 id다.
constexpr Guid UnknownField{0x534c4f54ull, 1};

} // namespace

TEST(PrefabCrossReferenceSlot_Judges) {
    ExpandScene scene(780);
    REQUIRE(scene.Ready());
    World& world = *scene.source;
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    const ObjectHandle link = scene.Author<PrefabLinkActor>();
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    REQUIRE(!link.IsNull() && !owner.IsNull());
    auto needy = world.AddComponent<NeedyComponent>(owner);
    REQUIRE(needy);
    auto root =
        world.With<Actor>(owner, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root && !root.Value().IsNull());

    const auto judge = [&](ObjectHandle node, Span<const PathStep> path, bool weak) noexcept {
        auto rowable = IsPrefabCrossReferenceSlot(objects, access, node, path, weak);
        CHECK(rowable);
        return rowable && rowable.Value();
    };
    const auto one = [&](ObjectHandle node, Guid field, bool weak) noexcept {
        const PathStep steps[] = {{field, 0, PathSelector::None}};
        return judge(node, Span<const PathStep>(steps), weak);
    };

    // 참: 강한 단일, weak 단일, struct 멤버, ObjectRefArray 원소.
    CHECK(one(link, FieldOf<PrefabLinkActor>("strong"), false));
    CHECK(one(link, FieldOf<PrefabLinkActor>("weak"), true));
    const PathStep member[] = {{FieldOf<PrefabLinkActor>("slot"), 0, PathSelector::None},
                               {FieldOf<PrefabLinkSlot>("target"), 0, PathSelector::None}};
    CHECK(judge(link, Span<const PathStep>(member), false));
    const PathStep element[] = {{FieldOf<PrefabLinkActor>("crew"), 0, PathSelector::Index}};
    CHECK(judge(link, Span<const PathStep>(element), false));

    // 거짓: weak 불일치, Map 자리, 참조가 아닌 끝, InstancedStruct, Required, attachParent, 풀리지
    // 않는 필드, 빈 경로.
    CHECK(!one(link, FieldOf<PrefabLinkActor>("strong"), true));
    CHECK(!one(link, FieldOf<PrefabLinkActor>("weak"), false));
    CHECK(!one(link, FieldOf<PrefabLinkActor>("keyed"), true));
    CHECK(!one(link, FieldOf<PrefabLinkActor>("plain"), false));
    CHECK(!one(link, FieldOf<PrefabLinkActor>("payload"), false));
    CHECK(!one(needy.Value(), FieldOf<NeedyComponent>("needed"), false));
    CHECK(!one(root.Value(), FieldOf<SceneComponent>("attachParent"), false));
    CHECK(!one(link, UnknownField, false));
    CHECK(!judge(link, {}, false));
}

} // namespace rocks::prefab_cross_reference_slot_tests_file
