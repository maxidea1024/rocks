#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonSelection.h"
#include "../Private/Skeleton/SkeletonTreeFilter.h"
#include "../Private/Skeleton/SkeletonTreeKeys.h"
#include "SkeletonModelTestSupport.h"

#include <Core/Delegate.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// Skeleton 트리의 모델·거르기·고르기 시험이다(Docs/Design/MeshEditor 17.3·17.4절).
using namespace rocks;

namespace skeleton_model_tests_file {

using editor::NoSkeletonItem;
using editor::SkeletonBoneFilter;
using editor::SkeletonItem;
using editor::SkeletonItemKind;
using editor::SkeletonItemMatch;
using editor::SkeletonItemRef;
using editor::SkeletonModel;
using editor::SkeletonSelection;
using editor::SkeletonSocketFilter;
using editor::SkeletonTreeFilter;
using skeleton_model_test::BoneSpec;
using skeleton_model_test::ModelRig;
using skeleton_model_test::NamesOf;

namespace {

// 메시는 root → spine → {arm_l → hand_l, arm_r}, 스켈레톤은 그 위에 tail과 tail_end가 더 있고 본의
// 차례가 다르다. 가상 본 하나, 두 에셋에 같은 이름의 소켓 하나와 저마다 하나씩이다.
constexpr BoneSpec MeshBones[] = {
    {"root", NoParentBone}, {"spine", 0}, {"arm_l", 1}, {"hand_l", 2}, {"arm_r", 1}};
constexpr BoneSpec SkeletonBones[] = {
    {"root", NoParentBone}, {"tail", 0},   {"tail_end", 1}, {"spine", 0},
    {"arm_l", 3},           {"hand_l", 4}, {"arm_r", 3}};

bool Fill(ModelRig& rig) noexcept {
    return rig.ready && rig.MeshBones(MeshBones) && rig.SkeletonBones(SkeletonBones) &&
           rig.AddVirtual("VB spine_hand", "spine", "hand_l") &&
           rig.AddSocket(rig.skeleton.sockets, "Grip", "hand_l") &&
           rig.AddSocket(rig.skeleton.sockets, "Back", "spine") &&
           rig.AddSocket(rig.meshSockets, "Grip", "arm_l") &&
           rig.AddSocket(rig.meshSockets, "Hat", "spine") && rig.Build(rig.model).IsOk();
}

bool Same(const String& text, StringView expected) noexcept {
    return text.View() == expected;
}

} // namespace

// 메시의 본이 앞이고 스켈레톤에만 있는 본이 뒤다. 번호는 스켈레톤의 번호다.
TEST(SkeletonModel_MergesMeshAndSkeleton) {
    SystemAllocator allocator;
    ModelRig rig(allocator);
    REQUIRE(Fill(rig));
    const SkeletonModel& model = rig.model;
    const Span<const SkeletonItem> items = model.Items();
    REQUIRE(items.Size() == 12);
    CHECK(model.HasSkeleton());
    constexpr uint32 numbers[] = {0, 3, 4, 5, 6, 1, 2, 7};
    for (uint32 item = 0; item < 8; ++item) {
        CHECK(items[item].number == numbers[item]);
        CHECK(items[item].inMesh == (item < 5));
        CHECK(items[item].required == (item < 5));
        CHECK(items[item].weighted == (item < 5));
    }

    CHECK(Same(NamesOf(allocator, model, model.Roots()), "root"));
    CHECK(Same(NamesOf(allocator, model, model.ChildrenOf(0)), "spine tail"));
    // 가상 본과 소켓이 앞이고 나중에 만든 것이 먼저다.
    CHECK(
        Same(NamesOf(allocator, model, model.ChildrenOf(1)), "Hat Back VB spine_hand arm_l arm_r"));
    CHECK(Same(NamesOf(allocator, model, model.ChildrenOf(2)), "Grip hand_l"));
    CHECK(Same(NamesOf(allocator, model, model.PreOrder()),
               "root spine Hat Back VB spine_hand arm_l Grip hand_l Grip arm_r tail tail_end"));

    CHECK(items[7].ref.kind == SkeletonItemKind::VirtualBone);
    CHECK(items[7].target == rig.Of("hand_l"));
    // 두 에셋에 있는 이름만 짝이 있다.
    CHECK(items[8].shared);
    CHECK(!items[9].shared);
    CHECK(items[10].shared);
    CHECK(!items[11].shared);
    CHECK(items[8].number == NoSkeletonItem);
    CHECK(model.Find({.kind = SkeletonItemKind::MeshSocket, .name = rig.Of("grip")}) == 10);
    CHECK(model.Find({.kind = SkeletonItemKind::SkeletonSocket, .name = rig.Of("Grip")}) == 8);
    CHECK(model.Find({.kind = SkeletonItemKind::Bone, .name = rig.Of("Grip")}) == NoSkeletonItem);
}

// 스켈레톤이 없으면 메시의 본과 소켓뿐이고 번호는 메시의 것이다. 메시에만 있는 본은 번호가 없다.
TEST(SkeletonModel_NumbersFollowTheReferenceSkeleton) {
    SystemAllocator allocator;
    ModelRig alone(allocator);
    REQUIRE(alone.ready && alone.MeshBones(MeshBones) &&
            alone.AddSocket(alone.meshSockets, "Hat", "spine") && alone.Build(alone.model).IsOk());
    CHECK(!alone.model.HasSkeleton());
    REQUIRE(alone.model.Items().Size() == 6);
    CHECK(alone.model.Items()[4].number == 4);
    CHECK(alone.model.Items()[5].number == NoSkeletonItem);

    ModelRig partial(allocator);
    constexpr BoneSpec rootOnly[] = {{"root", NoParentBone}};
    REQUIRE(partial.ready && partial.MeshBones(MeshBones) && partial.SkeletonBones(rootOnly) &&
            partial.Build(partial.model).IsOk());
    CHECK(partial.model.Items()[0].number == 0);
    CHECK(partial.model.Items()[1].number == NoSkeletonItem);
}

// 부모 본이 없는 소켓과 소스가 없는 가상 본, 부모 번호가 틀린 본은 뿌리에 있다. 가상 본에 붙은
// 소켓은 가상 본의 자식이다.
TEST(SkeletonModel_UnknownParentsAreRoots) {
    SystemAllocator allocator;
    ModelRig rig(allocator);
    constexpr BoneSpec broken[] = {{"root", NoParentBone}, {"loop", 1}, {"late", 7}};
    REQUIRE(rig.ready && rig.MeshBones(broken) && rig.SkeletonBones(SkeletonBones) &&
            rig.AddVirtual("VB lost", "nowhere", "spine") &&
            rig.AddVirtual("VB kept", "spine", "tail") &&
            rig.AddSocket(rig.meshSockets, "Lost", "nowhere") &&
            rig.AddSocket(rig.meshSockets, "OnVirtual", "VB kept") && rig.Build(rig.model).IsOk());
    const SkeletonModel& model = rig.model;
    CHECK(Same(NamesOf(allocator, model, model.Roots()), "Lost VB lost late loop root"));
    const uint32 kept =
        model.Find({.kind = SkeletonItemKind::VirtualBone, .name = rig.Of("VB kept")});
    REQUIRE(kept != NoSkeletonItem);
    CHECK(Same(NamesOf(allocator, model, model.ChildrenOf(kept)), "OnVirtual"));
    CHECK(model.PreOrder().Size() == model.Items().Size());
}

// 형제 본은 앞부분의 byte 차례(대소문자 구분), 끝 숫자의 값, 길이의 차례다.
TEST(SkeletonModel_SortsSiblingsByPrefixNumberAndLength) {
    SystemAllocator allocator;
    ModelRig rig(allocator);
    constexpr BoneSpec bones[] = {{"root", NoParentBone},
                                  {"b_10", 0},
                                  {"b_2", 0},
                                  {"b_1", 0},
                                  {"b_01", 0},
                                  {"b_00", 0},
                                  {"b_0", 0},
                                  {"b_", 0},
                                  {"a_99999999999999999999", 0},
                                  {"a_100000000000000000000", 0},
                                  {"Z_1", 0}};
    REQUIRE(rig.ready && rig.MeshBones(bones) && rig.Build(rig.model).IsOk());
    CHECK(Same(NamesOf(allocator, rig.model, rig.model.ChildrenOf(0)),
               "Z_1 a_99999999999999999999 a_100000000000000000000 "
               "b_ b_0 b_00 b_01 b_1 b_2 b_10"));
}

// LOD의 본은 이름으로 받고, 가중치는 조상까지 칠한다. 스켈레톤에만 있는 본은 필요한 본이 되지
// 않는다.
TEST(SkeletonModel_LodBonesMarkAncestors) {
    SystemAllocator allocator;
    ModelRig rig(allocator);
    REQUIRE(Fill(rig));
    const Name required[] = {rig.Of("root"), rig.Of("spine"), rig.Of("arm_l"), rig.Of("tail"),
                             rig.Of("unknown")};
    const Name weighted[] = {rig.Of("arm_l"), rig.Of("unknown")};
    rig.model.SetLodBones(required, weighted);
    const Span<const SkeletonItem> items = rig.model.Items();
    constexpr bool isRequired[] = {true, true, true, false, false, false, false};
    constexpr bool isWeighted[] = {true, true, true, false, false, false, false};
    for (uint32 item = 0; item < 7; ++item) {
        CHECK(items[item].required == isRequired[item]);
        CHECK(items[item].weighted == isWeighted[item]);
    }

    // LOD만 달라도 다른 모델이다.
    SkeletonModel fresh(allocator);
    REQUIRE(rig.Build(fresh));
    CHECK(!fresh.IsSame(rig.model));
    fresh.SetLodBones(required, weighted);
    CHECK(fresh.IsSame(rig.model));
}

// 재료가 없으면 오류이고, 실패하면 앞에 만든 것도 비운다.
TEST(SkeletonModel_FailedBuildIsEmpty) {
    SystemAllocator system;
    ModelRig rig(system);
    REQUIRE(Fill(rig));
    const SkeletonModel::Input nothing{};
    CHECK(rig.model.Build(nothing).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.model.Items().IsEmpty() && rig.model.Roots().IsEmpty());
    CHECK(rig.model.Find({.kind = SkeletonItemKind::Bone, .name = rig.Of("root")}) ==
          NoSkeletonItem);

    bool built = false;
    uint32 failures = 0;
    for (usize attempt = 1; !built && attempt < 200; ++attempt) {
        test::NFailAllocator allocator(system);
        SkeletonModel model(allocator);
        allocator.FailOnAttempt(attempt);
        built = rig.Build(model).IsOk();
        if (!built) {
            ++failures;
            CHECK(model.Items().IsEmpty() && model.Roots().IsEmpty() && !model.HasSkeleton());
        }
    }

    CHECK(built && failures > 0);
}

// 본 거르기는 자손이 보이는 부모의 자리를 지키고, 가상 본에는 걸리지 않는다.
TEST(SkeletonTreeFilter_BoneAndSocketFilters) {
    SystemAllocator allocator;
    ModelRig rig(allocator);
    REQUIRE(Fill(rig));
    const Name lod[] = {rig.Of("root"), rig.Of("spine"), rig.Of("arm_l")};
    const Name weighted[] = {rig.Of("spine")};
    rig.model.SetLodBones(lod, weighted);
    SkeletonTreeFilter filter(allocator);
    const auto shown = [&](SkeletonBoneFilter bones, SkeletonSocketFilter sockets,
                           bool hideParents) noexcept {
        String text(allocator);
        if (!filter.Apply(rig.model,
                          {.bones = bones, .sockets = sockets, .hideParents = hideParents})) {
            return text;
        }

        Array<uint32> rows(allocator);
        for (const uint32 item : rig.model.PreOrder()) {
            if (filter.IsVisible(item)) {
                (void)rows.TryPushBack(item);
            }
        }

        return NamesOf(allocator, rig.model, rows.View());
    };

    // Active는 같은 이름의 메시 소켓이 있는 스켈레톤 소켓을 뺀다.
    CHECK(Same(shown(SkeletonBoneFilter::All, SkeletonSocketFilter::Active, false),
               "root spine Hat Back VB spine_hand arm_l Grip hand_l arm_r tail tail_end"));
    CHECK(Same(shown(SkeletonBoneFilter::Mesh, SkeletonSocketFilter::None, false),
               "root spine VB spine_hand arm_l hand_l arm_r"));
    CHECK(Same(shown(SkeletonBoneFilter::Lod, SkeletonSocketFilter::None, false),
               "root spine VB spine_hand arm_l"));
    CHECK(Same(shown(SkeletonBoneFilter::Weighted, SkeletonSocketFilter::None, false),
               "root spine VB spine_hand"));
    CHECK(Same(shown(SkeletonBoneFilter::None, SkeletonSocketFilter::Skeleton, true),
               "Back VB spine_hand Grip"));
    CHECK(Same(NamesOf(allocator, rig.model, filter.Roots()), "Back VB spine_hand Grip"));
    CHECK(Same(shown(SkeletonBoneFilter::None, SkeletonSocketFilter::Mesh, false),
               "root spine Hat VB spine_hand arm_l Grip"));
    CHECK(filter.MatchOf(0) == SkeletonItemMatch::Descendant);
    CHECK(filter.MatchOf(3) == SkeletonItemMatch::Hidden);
    CHECK(filter.MatchOf(10) == SkeletonItemMatch::Shown);
}

// 찾는 글은 자손만 맞은 부모를 흐리게 남긴다. Hide Parents는 그 부모를 빼고 자손을 끌어올리고,
// Flatten은 깊이를 없앤다.
TEST(SkeletonTreeFilter_TextKeepsRaisesOrFlattens) {
    SystemAllocator allocator;
    ModelRig rig(allocator);
    REQUIRE(Fill(rig));
    const SkeletonModel& model = rig.model;
    SkeletonTreeFilter filter(allocator);
    REQUIRE(filter.Apply(model, {.text = " ARM_L ", .sockets = SkeletonSocketFilter::None}));
    CHECK(Same(NamesOf(allocator, model, filter.Roots()), "root"));
    CHECK(Same(NamesOf(allocator, model, filter.ChildrenOf(0)), "spine"));
    CHECK(Same(NamesOf(allocator, model, filter.ChildrenOf(1)), "arm_l"));
    CHECK(filter.ChildrenOf(2).IsEmpty());
    CHECK(filter.MatchOf(1) == SkeletonItemMatch::Descendant);
    CHECK(filter.MatchOf(2) == SkeletonItemMatch::Highlighted);
    CHECK(filter.ParentOf(2) == 1);
    CHECK(filter.ParentOf(0) == NoSkeletonItem);
    CHECK(filter.ParentOf(3) == NoSkeletonItem && !filter.IsVisible(3));

    // spine이 맞고 그 자손 VB spine_hand와 hand_l은 끌어올려져도 차례를 지킨다.
    REQUIRE(filter.Apply(
        model, {.text = "hand", .sockets = SkeletonSocketFilter::None, .hideParents = true}));
    CHECK(Same(NamesOf(allocator, model, filter.Roots()), "VB spine_hand hand_l"));
    CHECK(filter.ParentOf(3) == NoSkeletonItem && filter.IsVisible(3));

    REQUIRE(filter.Apply(model, {.text = "arm", .flatten = true}));
    CHECK(Same(NamesOf(allocator, model, filter.Roots()), "arm_l arm_r"));
    // 글이 없으면 Flatten을 따르지 않는다.
    REQUIRE(filter.Apply(model, {.text = "  ", .flatten = true}));
    CHECK(Same(NamesOf(allocator, model, filter.Roots()), "root"));

    REQUIRE(filter.Apply(model, {.text = "nothing has this"}));
    CHECK(filter.Roots().IsEmpty());
}

// 고른 것은 이름으로 남는다. 바뀔 때만 알리고, 새 모델에 없는 항목은 뺀다.
TEST(SkeletonSelection_KeepsItemsByName) {
    SystemAllocator allocator;
    ModelRig rig(allocator);
    REQUIRE(Fill(rig));
    SkeletonSelection selection(allocator);
    uint32 changes = 0;
    REQUIRE(selection.OnChanged().TryAddLambda([&changes]() noexcept { ++changes; }));
    const SkeletonItemRef hand{.kind = SkeletonItemKind::Bone, .name = rig.Of("hand_l")};
    const SkeletonItemRef grip{.kind = SkeletonItemKind::MeshSocket, .name = rig.Of("Grip")};
    REQUIRE(selection.SelectOne(hand));
    REQUIRE(selection.SelectOne(hand));
    CHECK(changes == 1);
    REQUIRE(selection.Toggle(grip));
    CHECK(changes == 2 && selection.Items().Size() == 2 && selection.IsSelected(grip));
    // 같은 이름의 스켈레톤 소켓은 다른 항목이다.
    CHECK(
        !selection.IsSelected({.kind = SkeletonItemKind::SkeletonSocket, .name = rig.Of("Grip")}));

    selection.KeepIn(rig.model);
    CHECK(changes == 2);
    rig.meshSockets.Clear();
    REQUIRE(rig.Build(rig.model));
    // 모델이 바뀐 것을 듣는 쪽이 고른 것도 다시 읽으므로 따로 알리지 않는다.
    selection.KeepIn(rig.model);
    CHECK(changes == 2);
    REQUIRE(selection.Items().Size() == 1);
    CHECK(selection.Items()[0] == hand);

    REQUIRE(selection.Toggle(hand));
    CHECK(changes == 3 && selection.Items().IsEmpty());
    selection.Clear();
    CHECK(changes == 3);
}

// 같은 종류에 같은 이름이 둘인 망가진 에셋도 행마다 키가 다르다. 찾기는 먼저 것을 준다.
TEST(SkeletonModel_RepeatedNamesHaveTheirOwnKeys) {
    SystemAllocator allocator;
    ModelRig rig(allocator);
    REQUIRE(Fill(rig));
    REQUIRE(rig.AddSocket(rig.meshSockets, "Grip", "hand_l"));
    REQUIRE(rig.Build(rig.model));
    editor::SkeletonTreeKeys keys(allocator);
    REQUIRE(keys.Assign(rig.model));
    const uint32 first =
        rig.model.Find({.kind = SkeletonItemKind::MeshSocket, .name = rig.Of("Grip")});
    const uint32 last = static_cast<uint32>(rig.model.Items().Size()) - 1;
    REQUIRE(first != last && rig.model.TextOf(last) == "Grip");
    CHECK(keys.KeyOf(first) != keys.KeyOf(last));
    CHECK(keys.ItemOf(keys.KeyOf(first)) == first && keys.ItemOf(keys.KeyOf(last)) == last);
}

} // namespace skeleton_model_tests_file

#endif
