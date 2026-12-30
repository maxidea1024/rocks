#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonBlendProfiles.h"
#include "SkeletonSocketEditTestSupport.h"

#include <Base/InitializerList.h>

// 스킨 메시 창의 블렌드 프로필 편집 시험이다(Docs/Design/MeshEditor 17.9절 MX9e3): 만들기, 이름
// 바꾸기, 지우기, 값과 자손까지, 바뀐 것이 없음, 고칠 수 없는 것.
namespace skeleton_blend_editing_tests_file {

using namespace skeleton_socket_edit_test;
using Mode = BoneBlendProfileMode;

namespace {

constexpr StringView FailedText = "The blend profiles could not be changed.";

struct BlendEditBench : EditBench {
    usize Count() noexcept {
        return state->Model().BlendProfiles().Size();
    }

    // 이름이 대소문자까지 name인 프로필이다(없으면 null).
    const BoneBlendProfile* Profile(StringView name) noexcept {
        const BoneBlendProfile* const found =
            editor::FindBlendProfile(state->Model().BlendProfiles(), assets.scene.Intern(name));
        if (found == nullptr) {
            return nullptr;
        }

        const auto text = assets.scene.Registry().Names()->Acquire(found->name);
        return text && text.Value().View() == name ? found : nullptr;
    }

    // 적지 않은 본은 1이다. 프로필이 없으면 -1이다.
    float Scale(StringView profile, StringView bone) noexcept {
        const BoneBlendProfile* const found = Profile(profile);
        return found != nullptr ? editor::BlendScaleOf(*found, assets.scene.Intern(bone)) : -1.0f;
    }

    Result<void> Set(StringView profile, SkeletonItemKind kind, StringView bone, float scale,
                     bool dragged = false) noexcept {
        return editing.SetBlendScale(assets.scene.Intern(profile), Ref(kind, bone), scale, dragged);
    }

    bool BlendNameError(StringView profile, StringView text, StringView expected) noexcept {
        Text error;
        const Name current = profile.IsEmpty() ? Name{} : assets.scene.Intern(profile);
        return !editing.ValidateBlendProfileName(current, text, error) && ShowsAs(error, expected);
    }

    // 알림이 하나 늘었고 실패의 글인지다. 센 수를 새로 잡는다.
    bool Failed() noexcept {
        const bool added = window.notices == seen + 1u && window.notice.View() == FailedText;
        seen = window.notices;
        return added && Unchanged();
    }

    uint32 seen = 0;
};

} // namespace

// 만들면 끝에 붙는다. 있는 이름이면 기록하지 않고 그 프로필을 준다.
TEST(SkeletonEditing_CreateBlendProfile) {
    BlendEditBench bench;
    REQUIRE(bench.ready && bench.Count() == 0u);
    const auto time = bench.editing.CreateBlendProfile("  FastArm ", Mode::TimeFactor);
    REQUIRE(time && time.Value() == bench.assets.scene.Intern("FastArm"));
    CHECK(bench.Recorded("Create new blend profile."));
    const BoneBlendProfile* made = bench.Profile("FastArm");
    REQUIRE(made != nullptr);
    CHECK(made->mode == Mode::TimeFactor && made->bones.IsEmpty());

    REQUIRE(bench.editing.CreateBlendProfile("Upper", Mode::WeightFactor));
    CHECK(bench.Recorded("Create new blend profile.") && bench.Count() == 2u);
    made = bench.Profile("Upper");
    CHECK(made != nullptr && made->mode == Mode::WeightFactor);

    const auto known = bench.editing.CreateBlendProfile("fastarm", Mode::WeightFactor);
    REQUIRE(known && known.Value() == time.Value());
    CHECK(bench.Unchanged() && bench.Count() == 2u && bench.window.notices == 0u &&
          bench.Profile("FastArm")->mode == Mode::TimeFactor);

    for (const StringView text : {StringView(""), StringView("  "), StringView("None")}) {
        CHECK(bench.editing.CreateBlendProfile(text, Mode::TimeFactor).Error() ==
                  ErrorCode::InvalidArgument &&
              bench.Failed());
    }

    REQUIRE(bench.Undo() && bench.Count() == 1u && bench.Undo());
    CHECK(bench.Count() == 0u);
    REQUIRE(bench.Redo());
    CHECK(bench.Profile("FastArm") != nullptr);
}

// 이름만 바뀌고 방식과 값은 남는다. 대소문자만 바꿀 수도 있다.
TEST(SkeletonEditing_RenameBlendProfile) {
    BlendEditBench bench;
    REQUIRE(bench.ready && bench.editing.CreateBlendProfile("Arm", Mode::WeightFactor) &&
            bench.editing.CreateBlendProfile("Leg", Mode::TimeFactor) &&
            bench.Set("Arm", SkeletonItemKind::Bone, "hand", 3.0f));
    bench.records = bench.UndoCount();
    const Name arm = bench.assets.scene.Intern("Arm");
    CHECK(bench.BlendNameError("Arm", " ", "Blend profiles must have a name!") &&
          bench.BlendNameError("", "", "Blend profiles must have a name!") &&
          bench.BlendNameError("Arm", "leg", "Name in use!"));
    Text error;
    // 자기 이름과 새로 만들 때의 있는 이름은 막지 않는다.
    CHECK(bench.editing.ValidateBlendProfileName(arm, "ARM", error) &&
          bench.editing.ValidateBlendProfileName({}, "leg", error));

    REQUIRE(bench.editing.RenameBlendProfile(arm, "Arm"));
    CHECK(bench.Unchanged());
    REQUIRE(bench.editing.RenameBlendProfile(arm, "ARM"));
    CHECK(bench.Recorded("Rename Blend Profile") && bench.Profile("ARM") != nullptr);
    const auto renamed = bench.editing.RenameBlendProfile(arm, "Upper");
    REQUIRE(renamed && renamed.Value() == bench.assets.scene.Intern("Upper"));
    CHECK(bench.Recorded("Rename Blend Profile") && bench.Count() == 2u &&
          bench.Scale("Upper", "hand") == 3.0f &&
          bench.Profile("Upper")->mode == Mode::WeightFactor);

    for (const StringView text : {StringView(""), StringView("Leg")}) {
        CHECK(bench.editing.RenameBlendProfile(renamed.Value(), text).Error() ==
                  ErrorCode::InvalidArgument &&
              bench.Failed());
    }

    CHECK(!bench.editing.RenameBlendProfile({}, "Other") && bench.Failed());
    CHECK(!bench.editing.RenameBlendProfile(arm, "Other") && bench.Failed());
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(bench.Profile("Arm") != nullptr);
}

// 지운 프로필은 값까지 실행 취소로 돌아온다.
TEST(SkeletonEditing_RemoveBlendProfile) {
    BlendEditBench bench;
    REQUIRE(bench.ready && bench.editing.CreateBlendProfile("Arm", Mode::TimeFactor) &&
            bench.editing.CreateBlendProfile("Leg", Mode::TimeFactor) &&
            bench.Set("Arm", SkeletonItemKind::Bone, "hand", 0.25f));
    bench.records = bench.UndoCount();
    const Name arm = bench.assets.scene.Intern("Arm");
    REQUIRE(bench.editing.RemoveBlendProfile(arm));
    CHECK(bench.Recorded("Remove Blend Profile") && bench.Count() == 1u &&
          bench.Profile("Leg") != nullptr);
    CHECK(!bench.editing.RemoveBlendProfile(arm) && bench.Failed());
    CHECK(!bench.editing.RemoveBlendProfile({}) && bench.Failed());
    REQUIRE(bench.Undo());
    CHECK(bench.Count() == 2u && bench.Scale("Arm", "hand") == 0.25f);
}

// 그 본만 바꾼다. 제목은 끌었는지에 따른다. 값이 그대로면 기록하지 않고, 1이면 적은 것을 뺀다.
TEST(SkeletonEditing_SetBlendScale) {
    BlendEditBench bench;
    REQUIRE(bench.ready && bench.editing.CreateBlendProfile("Arm", Mode::WeightFactor));
    bench.records = bench.UndoCount();
    REQUIRE(bench.Set("Arm", SkeletonItemKind::Bone, "spine", 2.0f, true));
    CHECK(bench.Recorded("Modify Blend Profile Value") && bench.Scale("Arm", "spine") == 2.0f &&
          bench.Scale("Arm", "hand") == 1.0f && bench.Scale("Arm", "VB hand") == 1.0f);
    REQUIRE(bench.Set("Arm", SkeletonItemKind::VirtualBone, "VB hand", 0.0f));
    CHECK(bench.Recorded("Set Blend Profile Value") && bench.Scale("Arm", "VB hand") == 0.0f);
    REQUIRE(bench.Set("Arm", SkeletonItemKind::Bone, "spine", 2.0f));
    REQUIRE(bench.Set("Arm", SkeletonItemKind::Bone, "tail", 1.0f));
    CHECK(bench.Unchanged());
    REQUIRE(bench.Set("Arm", SkeletonItemKind::Bone, "spine", 1.0f));
    CHECK(bench.Recorded("Set Blend Profile Value") && bench.Profile("Arm")->bones.Size() == 1u);

    CHECK(!bench.Set("Arm", SkeletonItemKind::Bone, "spine", -0.5f) && bench.Failed());
    CHECK(!bench.Set("Missing", SkeletonItemKind::Bone, "spine", 2.0f) && bench.Failed());
    CHECK(!bench.Set("Arm", OnSkeleton, "Back", 2.0f) && bench.Failed());
    CHECK(!bench.Set("Arm", SkeletonItemKind::Bone, "nowhere", 2.0f) && bench.Failed());
    REQUIRE(bench.Undo());
    CHECK(bench.Scale("Arm", "spine") == 2.0f);
}

// 본을 하나만 골랐을 때 그 본의 값을 자손과 그 본들에서 나온 가상 본에 쓴다.
TEST(SkeletonEditing_SetBlendScaleRecursive) {
    BlendEditBench bench;
    REQUIRE(bench.ready && bench.editing.CreateBlendProfile("Arm", Mode::WeightFactor) &&
            bench.Set("Arm", SkeletonItemKind::Bone, "spine", 4.0f));
    bench.records = bench.UndoCount();
    const Name arm = bench.assets.scene.Intern("Arm");
    CHECK(!bench.editing.SingleBlendBone().HasValue() &&
          !bench.editing.CanSetBlendScaleRecursive(arm));
    REQUIRE(bench.Pick(SkeletonItemKind::VirtualBone, "VB hand"));
    CHECK(!bench.editing.CanSetBlendScaleRecursive(arm) &&
          !bench.editing.SetBlendScaleRecursive(arm) && bench.Failed());
    const SkeletonItemRef two[] = {bench.Ref(SkeletonItemKind::Bone, "spine"),
                                   bench.Ref(SkeletonItemKind::Bone, "tail")};
    REQUIRE(bench.Pick(two));
    CHECK(!bench.editing.CanSetBlendScaleRecursive(arm));

    // 본 하나와 함께 고른 소켓은 보지 않는다.
    const SkeletonItemRef mixed[] = {bench.Ref(SkeletonItemKind::Bone, "spine"),
                                     bench.Ref(OnMesh, "Grip")};
    REQUIRE(bench.Pick(mixed) && bench.editing.CanSetBlendScaleRecursive(arm));
    CHECK(!bench.editing.CanSetBlendScaleRecursive(bench.assets.scene.Intern("Missing")));
    REQUIRE(bench.editing.SetBlendScaleRecursive(arm));
    CHECK(bench.Recorded("Recursively Set Blend Profile Scales") &&
          bench.Scale("Arm", "spine") == 4.0f && bench.Scale("Arm", "hand") == 4.0f &&
          bench.Scale("Arm", "VB hand") == 4.0f && bench.Scale("Arm", "root") == 1.0f &&
          bench.Scale("Arm", "tail") == 1.0f && bench.state->Selection().Items().Size() == 2u);
    REQUIRE(bench.editing.SetBlendScaleRecursive(arm));
    CHECK(bench.Unchanged());
    REQUIRE(bench.Undo());
    CHECK(bench.Scale("Arm", "hand") == 1.0f && bench.Scale("Arm", "spine") == 4.0f);
}

// 스켈레톤에 없는 본과 쓰기 금지된 스켈레톤은 고치지 않는다.
TEST(SkeletonEditing_BlendProfiles_Refused) {
    BlendEditBench bench;
    REQUIRE(bench.ready && bench.editing.CreateBlendProfile("Arm", Mode::TimeFactor));
    REQUIRE(
        bench.assets.Edit<SkeletalMesh>(bench.assets.scene.body, [&](SkeletalMesh& mesh) noexcept {
            constexpr RigBone bones[] = {{"root"}, {"spine", 0}, {"hand", 1}, {"extra", 0}};
            return bench.assets.Fill(mesh.bones, bones);
        }));
    bench.records = bench.UndoCount();
    const Name arm = bench.assets.scene.Intern("Arm");
    CHECK(!bench.Set("Arm", SkeletonItemKind::Bone, "extra", 0.5f) && bench.Failed());
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "extra"));
    CHECK(bench.editing.SingleBlendBone().HasValue() &&
          !bench.editing.CanSetBlendScaleRecursive(arm));

    REQUIRE(
        bench.assets.scene.assets.session.Packages().MarkWriteProtected(FixedId(BodySkeletonId)));
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "spine"));
    CHECK(!bench.editing.CanSetBlendScaleRecursive(arm));
    CHECK(bench.editing.CreateBlendProfile("Leg", Mode::TimeFactor).Error() ==
              ErrorCode::PermissionDenied &&
          bench.window.notices == bench.seen + 1u && bench.Unchanged());
    CHECK(!bench.editing.RenameBlendProfile(arm, "Leg") && !bench.editing.RemoveBlendProfile(arm) &&
          !bench.Set("Arm", SkeletonItemKind::Bone, "spine", 0.5f) && bench.Unchanged());
    CHECK(bench.Count() == 1u && bench.Scale("Arm", "spine") == 1.0f);
}

} // namespace skeleton_blend_editing_tests_file

#endif
