#include "AnimationAttributeTestSupport.h"
#include "BlendPlayerTestSupport.h"

#include <AnimationRuntime/Attributes/AnimationAttributeSearch.h>
#include <TestSupport/Test.h>

// 부모를 거슬러 속성을 찾는 규칙이다(Docs/Design/AnimationRuntime 10.5절).
namespace rocks::test {
namespace animation_attribute_search_tests_file {

using namespace blend_player_fixture;

using Lookup = AnimationAttributeLookup;

constexpr uint16 SceneRoot = 0;
constexpr uint16 SceneChild = 1;
constexpr uint16 SceneTip = 2;

struct SearchScene : BlendPlayerScene {
    SearchScene() noexcept : BlendPlayerScene(3), attributes(allocator) {
        ready = ready && AddStill(1, 1) && AddSample(0) && Start() && bones.BoneCount() == 3 &&
                bones.ParentIndex(SceneTip) == SceneChild &&
                bones.ParentIndex(SceneChild) == SceneRoot;
    }

    // 찾은 정수다. 없으면 −1이다.
    int32 Find(uint16 bone, Lookup lookup) noexcept {
        const AnimationAttributeValue* const found = FindAnimationAttribute(
            attributes, bones, {bone, N("Step"), AnimationAttributeType::Int}, lookup);
        return found != nullptr ? found->Get<int32>() : -1;
    }

    AnimationAttributeSet attributes;
};

TEST(AnimationAttributeSearch_GoesUpAsFarAsAsked) {
    SearchScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Find(SceneTip, Lookup::ParentHierarchy) == -1);

    REQUIRE(scene.attributes.TrySet(SceneRoot, scene.N("Step"), int32{1}));
    for (const Lookup lookup :
         {Lookup::BoneOnly, Lookup::ImmediateParent, Lookup::ParentHierarchy}) {
        CHECK(scene.Find(SceneRoot, lookup) == 1);
    }

    CHECK(scene.Find(SceneChild, Lookup::BoneOnly) == -1);
    CHECK(scene.Find(SceneChild, Lookup::ImmediateParent) == 1);
    CHECK(scene.Find(SceneTip, Lookup::BoneOnly) == -1);
    CHECK(scene.Find(SceneTip, Lookup::ImmediateParent) == -1);
    CHECK(scene.Find(SceneTip, Lookup::ParentHierarchy) == 1);

    // 가까운 본의 것이 먼저다.
    REQUIRE(scene.attributes.TrySet(SceneChild, scene.N("Step"), int32{2}));
    CHECK(scene.Find(SceneTip, Lookup::ImmediateParent) == 2);
    CHECK(scene.Find(SceneTip, Lookup::ParentHierarchy) == 2);
    REQUIRE(scene.attributes.TrySet(SceneTip, scene.N("Step"), int32{3}));
    CHECK(scene.Find(SceneTip, Lookup::ParentHierarchy) == 3);
}

// 이름이 같아도 타입이 다르면 지나쳐 올라간다. 메시에 없는 본은 아무것도 찾지 않는다.
TEST(AnimationAttributeSearch_SkipsOtherTypesAndBones) {
    SearchScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.attributes.TrySet(SceneRoot, scene.N("Step"), int32{1}) &&
            scene.attributes.TrySet(SceneTip, scene.N("Step"), 5.0f));
    CHECK(scene.Find(SceneTip, Lookup::BoneOnly) == -1);
    CHECK(scene.Find(SceneTip, Lookup::ParentHierarchy) == 1);
    REQUIRE(scene.attributes.TrySet(9, scene.N("Step"), int32{9}));
    CHECK(scene.Find(9, Lookup::ParentHierarchy) == -1);
}

} // namespace animation_attribute_search_tests_file
} // namespace rocks::test
