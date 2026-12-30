#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/AnimationGraphAssetMatch.h"
#include "../Private/Graph/AnimationGraphNameIssues.h"
#include "../Private/Graph/AnimationGraphNameLists.h"
#include "AnimationGraphCallTestBench.h"

#include <Animation/BoneBlendProfile.h>
#include <Animation/BoneBlendProfileMode.h>
#include <Animation/BranchFilter.generated.h>
#include <Animation/BranchFilter.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseCurveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.h>
#include <AnimationGraph/Nodes/AnimationRemoveCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncBetweenProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncMarkerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.generated.h>
#include <Object/InstancedStruct.h>

// Details가 쓰는 이름 목록, 없는 이름, 에셋의 판정이다(Docs/Design/AnimationGraph 24.8.3절).
namespace animation_graph_name_lists_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

struct ListsBench : CallBench {
    ListsBench() noexcept : lists(screen.allocator) {
    }

    bool OpenLists() noexcept {
        if (!OpenMembers()) {
            return false;
        }

        const auto object = OpenAssetObject(assets.Packages(), graphAsset);
        lists.Start({.packages = &assets.Packages(),
                     .nodes = &registration.Nodes().Documents(),
                     .model = Canvas().Model(),
                     .object = object ? object.Value() : ObjectHandle()});
        return object.IsOk();
    }

    // T의 field에 목록이 있는지다. 그런 필드가 없으면 거짓이다.
    template <class T>
    bool Offers(StringView field) noexcept {
        for (const FieldSchema& each : GeneratedType<T>::Schema().fields) {
            if (StringView(each.name.Data(), each.name.Size()) == field) {
                return lists.Offers(each.id);
            }
        }

        return false;
    }

    // source의 목록에 name이 있는지다.
    bool Lists(AnimationNameSource source, StringView name) noexcept {
        Array<String> found(screen.allocator);
        CHECK(lists.Collect(source, {}, found));
        for (const String& each : found) {
            if (each.View() == name) {
                return true;
            }
        }

        return false;
    }

    // 스켈레톤에 name인 프로필을 더한다.
    bool AddProfile(StringView name, BoneBlendProfileMode mode) noexcept {
        auto interned = assets.env.names.TryIntern(name);
        return interned &&
               assets.Change<Skeleton>(assets.Asset(SkeletonId), [&](Skeleton& skeleton) noexcept {
                   BoneBlendProfile profile(screen.allocator);
                   profile.name = interned.Value();
                   profile.mode = mode;
                   return skeleton.blendProfiles.TryPushBack(Move(profile)).IsOk();
               });
    }

    AnimationGraphNameLists lists;
};

} // namespace

// 이름을 고르는 칸마다 목록이 있다. 필드의 이름이 바뀌면 여기서 드러난다.
TEST(EditorAnimation_GraphNameListsOffers) {
    ListsBench bench;
    REQUIRE(bench.OpenLists());
    CHECK(bench.Offers<AnimationSlotNodeProperties>("slot"));
    CHECK(bench.Offers<BranchFilter>("boneName") && bench.Offers<AnimationPoseLayer>("mask"));
    CHECK(bench.Offers<AnimationLayerProperties>("blendProfile"));
    CHECK(bench.Offers<AnimationInertializeNodeProperties>("boneProfile"));
    CHECK(bench.Offers<AnimationStateTransitionProperties>("boneProfile"));
    CHECK(bench.Offers<AnimationStateTransitionProperties>("requiredSyncGroup"));
    CHECK(bench.Offers<AnimationSelectBlend>("boneProfile"));
    CHECK(bench.Offers<AnimationPoseCurveProperties>("name"));
    CHECK(bench.Offers<AnimationModifyCurvesProperties>("curves"));
    CHECK(bench.Offers<AnimationRemoveCurvesProperties>("curves"));
    CHECK(bench.Offers<AnimationStateSecondsProperties>("machine"));
    CHECK(bench.Offers<AnimationStateValueProperties>("machine"));
    CHECK(bench.Offers<AnimationStateValueProperties>("state"));
    CHECK(bench.Offers<AnimationClipNodeProperties>("syncGroup"));
    CHECK(bench.Offers<AnimationClipSampleProperties>("syncGroup"));
    CHECK(bench.Offers<AnimationBlendNodeProperties>("syncGroup"));
    CHECK(bench.Offers<AnimationBlendSampleProperties>("syncGroup"));
    CHECK(bench.Offers<AnimationSyncNodeProperties>("syncGroup"));
    CHECK(bench.Offers<AnimationSyncMarkerProperties>("syncGroup"));
    CHECK(bench.Offers<AnimationSyncBetweenProperties>("syncGroup"));
    CHECK(!bench.Offers<AnimationCallGraphProperties>("name"));

    // 저장한 pose의 이름은 쓰는 노드에서만 고른다.
    CHECK(!bench.Offers<AnimationSavedPoseProperties>("name"));
    AnimationNameReader reader{.kind = AnimationNodeKind::UsePose};
    REQUIRE(bench.lists.SetReaders(Span<const AnimationNameReader>(&reader, 1)));
    CHECK(bench.Offers<AnimationSavedPoseProperties>("name"));
    reader.kind = AnimationNodeKind::SavePose;
    REQUIRE(bench.lists.SetReaders(Span<const AnimationNameReader>(&reader, 1)));
    CHECK(!bench.Offers<AnimationSavedPoseProperties>("name"));

    bench.lists.Stop();
    CHECK(!bench.Offers<AnimationSlotNodeProperties>("slot"));
    Array<String> names(bench.screen.allocator);
    CHECK(bench.lists.Collect(AnimationNameSource::Slot, {}, names).Error() == ErrorCode::NotReady);
}

TEST(EditorAnimation_GraphNameListsCollect) {
    ListsBench bench;
    REQUIRE(bench.OpenLists());
    REQUIRE(bench.AddProfile("Soft", BoneBlendProfileMode::WeightFactor) &&
            bench.AddProfile("Arms", BoneBlendProfileMode::BlendMask));
    CHECK(bench.Lists(AnimationNameSource::Slot, "DefaultSlot"));
    CHECK(bench.Lists(AnimationNameSource::BlendProfile, "Soft") &&
          !bench.Lists(AnimationNameSource::BlendProfile, "Arms"));
    CHECK(bench.Lists(AnimationNameSource::BlendMask, "Arms") &&
          !bench.Lists(AnimationNameSource::BlendMask, "Soft"));
}

// 배열 안의 없는 이름은 배열의 줄에도 표시한다. 같은 줄에는 처음 것만 적는다.
TEST(EditorAnimation_GraphNameIssuesInLayers) {
    ListsBench bench;
    REQUIRE(bench.OpenLists() && bench.AddProfile("Arms", BoneBlendProfileMode::BlendMask));
    auto arms = bench.assets.env.names.TryIntern("Arms");
    auto legs = bench.assets.env.names.TryIntern("Legs");
    InstancedStruct<> properties;
    REQUIRE(arms && legs &&
            properties.Emplace<AnimationLayeredBlendProperties>(bench.assets.env.types,
                                                                bench.screen.allocator));
    AnimationLayeredBlendProperties& layers = *properties.Get<AnimationLayeredBlendProperties>();
    layers.mode = AnimationLayerMode::Mask;
    layers.layers.Clear();
    const Name masks[] = {arms.Value(), legs.Value(), Name{}, legs.Value()};
    for (const Name mask : masks) {
        AnimationPoseLayer layer(bench.screen.allocator);
        layer.mask = mask;
        REQUIRE(layers.layers.TryPushBack(Move(layer)));
    }

    AnimationNameIssueFinder finder(bench.screen.allocator, bench.lists, bench.assets.env.names);
    Array<AnimationNameIssue> issues(bench.screen.allocator);
    const AnimationNameReader reader{};
    REQUIRE(finder.Collect(properties, reader, issues) && issues.Size() == 3);
    CHECK(issues[0].path.View() == "properties.layers");
    CHECK(issues[1].path.View() == "properties.layers[1].mask");
    CHECK(issues[2].path.View() == "properties.layers[3].mask");
    CHECK(issues[0].name.View() == "Legs" &&
          ShowsAs(issues[0].text, "The skeleton has no blend mask named Legs."));

    // 본 모드에서는 마스크의 이름을 쓰지 않는다.
    issues.Clear();
    layers.mode = AnimationLayerMode::Branch;
    REQUIRE(finder.Collect(properties, reader, issues));
    CHECK(issues.IsEmpty());
}

TEST(EditorAnimation_GraphAssetMatch) {
    ListsBench bench;
    REQUIRE(bench.OpenCaller());
    EditorPackageSet& packages = bench.assets.Packages();
    CHECK(UsesAnimationSkeleton(packages, FixedId(WalkId), FixedId(SkeletonId)));
    CHECK(!UsesAnimationSkeleton(packages, FixedId(WalkId), FixedId(OtherSkeletonId)));
    CHECK(UsesAnimationSkeleton(packages, FixedId(WalkId), AssetId{}));
    CHECK(UsesAnimationSkeleton(packages, bench.called, FixedId(SkeletonId)));
    CHECK(!UsesAnimationSkeleton(packages, FixedId(SkeletonId), FixedId(SkeletonId)));

    const auto calls = [&](AssetId root, AssetId graph) noexcept {
        const auto found = CallsAnimationGraph(packages, root, graph, bench.screen.allocator);
        CHECK(found);
        return found && found.Value();
    };
    // 저장하지 않은 부르는 관계도 본다.
    CHECK(calls(bench.graphAsset, bench.called) && !calls(bench.called, bench.graphAsset));
    CHECK(calls(bench.called, bench.called));
}

} // namespace animation_graph_name_lists_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
