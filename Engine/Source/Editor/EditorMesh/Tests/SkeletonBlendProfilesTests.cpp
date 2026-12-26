#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonBlendProfiles.h"
#include "SkeletonModelTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NameText.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 스켈레톤의 블렌드 프로필을 고치는 규칙 시험이다(Docs/Design/MeshEditor 17.9절 MX9e3): 만들기,
// 이름 바꾸기, 지우기, 본 하나와 자손의 값, 거절.
namespace skeleton_blend_profiles_tests_file {

using namespace rocks;
using namespace rocks::skeleton_model_test;
using editor::SkeletonBlendProfiles;
using Mode = BoneBlendProfileMode;

namespace {

// root → {spine → hand, tail → tip}이고, 가상 본 "VB grip"은 spine에서, "VB far"는 "VB grip"에서
// 나온다. 프로필 "Arm"은 hand 0.5, tail 2다.
struct BlendRig : ModelRig {
    explicit BlendRig(Allocator& owner) noexcept : ModelRig(owner), profiles(owner) {
        constexpr BoneSpec bones[] = {{"root"}, {"spine", 0}, {"tail", 0}, {"hand", 1}, {"tip", 2}};
        ready = ready && SkeletonBones(bones) && AddVirtual("VB grip", "spine", "hand") &&
                AddVirtual("VB far", "VB grip", "tip") &&
                skeleton.retargetModes.TryResize(5).IsOk() && profiles.Read(skeleton).IsOk() &&
                profiles.Create(Of("Arm"), Mode::TimeFactor).IsOk() && Set("Arm", "hand", 0.5f) &&
                Set("Arm", "tail", 2) &&
                editor::CopyBlendProfiles(profiles.All(), skeleton.blendProfiles).IsOk() &&
                profiles.Read(skeleton).IsOk();
    }

    bool Set(StringView profile, StringView bone, float scale, bool below = false) noexcept {
        return profiles.SetScale(Of(profile), Of(bone), scale, below).IsOk();
    }

    float Scale(StringView profile, StringView bone) noexcept {
        const BoneBlendProfile* const found = editor::FindBlendProfile(profiles.All(), Of(profile));
        return found != nullptr ? editor::BlendScaleOf(*found, Of(bone)) : -1.0f;
    }

    usize Entries(StringView profile) noexcept {
        const BoneBlendProfile* const found = editor::FindBlendProfile(profiles.All(), Of(profile));
        return found != nullptr ? found->bones.Size() : 0;
    }

    // 고친 것을 스켈레톤에 쓰면 규칙에 맞는지다.
    bool IsValid() noexcept {
        return editor::CopyBlendProfiles(profiles.All(), skeleton.blendProfiles).IsOk() &&
               ValidateSkeleton(skeleton, names, allocator).IsOk();
    }

    SkeletonBlendProfiles profiles;
};

} // namespace

// 만들고 이름을 바꾸고 지운다. 이름은 대소문자를 무시하고 견준다.
TEST(SkeletonBlendProfiles_CreateRenameRemove) {
    SystemAllocator allocator;
    BlendRig rig(allocator);
    REQUIRE(rig.ready && !rig.profiles.IsChanged());
    REQUIRE(rig.profiles.Create(rig.Of("Leg"), Mode::WeightFactor));
    CHECK(rig.profiles.IsChanged() && rig.profiles.All().Size() == 2 &&
          rig.profiles.All()[1].mode == Mode::WeightFactor && rig.IsValid());
    CHECK(rig.profiles.Create(rig.Of("ARM"), Mode::TimeFactor).Error() == ErrorCode::AlreadyExists);
    CHECK(rig.profiles.Create({}, Mode::TimeFactor).Error() == ErrorCode::InvalidArgument);

    // 대소문자만 바꿔도 바뀐 것이고, 값은 따라간다.
    REQUIRE(rig.profiles.Read(rig.skeleton) && !rig.profiles.IsChanged());
    REQUIRE(rig.profiles.Rename(rig.Of("arm"), rig.Of("Arm")));
    CHECK(!rig.profiles.IsChanged());
    REQUIRE(rig.profiles.Rename(rig.Of("arm"), rig.Of("ARM")));
    CHECK(rig.profiles.IsChanged() && IsSameNameText(rig.profiles.All()[0].name, rig.Of("ARM")) &&
          rig.Scale("Arm", "hand") == 0.5f);
    CHECK(rig.profiles.Rename(rig.Of("Arm"), rig.Of("leg")).Error() == ErrorCode::AlreadyExists);
    CHECK(rig.profiles.Rename(rig.Of("Arm"), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.profiles.Rename(rig.Of("Nothing"), rig.Of("Any")).Error() == ErrorCode::NotFound);

    REQUIRE(rig.profiles.Remove(rig.Of("arm")));
    CHECK(rig.profiles.All().Size() == 1 && rig.profiles.All()[0].name == rig.Of("Leg") &&
          rig.IsValid());
    CHECK(rig.profiles.Remove(rig.Of("arm")).Error() == ErrorCode::NotFound);
}

// 본 하나의 값은 자손에 미치지 않는다. 1로 바꾸면 적은 것이 없어지고, 같은 값이면 바뀐 것이 없다.
TEST(SkeletonBlendProfiles_SetScale) {
    SystemAllocator allocator;
    BlendRig rig(allocator);
    REQUIRE(rig.ready);
    CHECK(rig.Scale("Arm", "HAND") == 0.5f && rig.Scale("Arm", "spine") == 1.0f);
    REQUIRE(rig.Set("Arm", "hand", 0.5f) && rig.Set("Arm", "spine", 1));
    CHECK(!rig.profiles.IsChanged());

    REQUIRE(rig.Set("Arm", "spine", 0));
    CHECK(rig.profiles.IsChanged() && rig.Scale("Arm", "spine") == 0.0f &&
          rig.Scale("Arm", "hand") == 0.5f && rig.Scale("Arm", "VB grip") == 1.0f &&
          rig.Entries("Arm") == 3);
    REQUIRE(rig.Set("Arm", "VB grip", 4) && rig.Set("Arm", "hand", 1));
    CHECK(rig.Scale("Arm", "VB grip") == 4.0f && rig.Entries("Arm") == 3 && rig.IsValid());
}

// 자손까지 쓰면 스켈레톤 계층의 자손과 그 본들에서 나온 가상 본이 모두 같은 값이다.
TEST(SkeletonBlendProfiles_SetScaleBelow) {
    SystemAllocator allocator;
    BlendRig rig(allocator);
    REQUIRE(rig.ready && rig.Set("Arm", "spine", 3, true));
    constexpr StringView Below[] = {"spine", "hand", "VB grip", "VB far"};
    for (const StringView below : Below) {
        CHECK(rig.Scale("Arm", below) == 3.0f);
    }

    CHECK(rig.Scale("Arm", "tail") == 2.0f && rig.Scale("Arm", "tip") == 1.0f &&
          rig.Scale("Arm", "root") == 1.0f && rig.Entries("Arm") == 5 && rig.IsValid());
    // 뿌리에 1을 쓰면 모두 없어진다.
    REQUIRE(rig.Set("Arm", "root", 1, true));
    CHECK(rig.Entries("Arm") == 0 && rig.IsValid());
}

// 없는 것과 쓸 수 없는 값은 거절하고 아무것도 바꾸지 않는다.
TEST(SkeletonBlendProfiles_Refuses) {
    SystemAllocator allocator;
    BlendRig rig(allocator);
    REQUIRE(rig.ready);
    const Name arm = rig.Of("Arm");
    const Name hand = rig.Of("hand");
    CHECK(rig.profiles.SetScale(arm, rig.Of("nowhere"), 2, true).Error() == ErrorCode::NotFound);
    CHECK(rig.profiles.SetScale(rig.Of("Nothing"), hand, 2, false).Error() == ErrorCode::NotFound);
    CHECK(rig.profiles.SetScale(arm, hand, -1, false).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.profiles.SetScale(arm, hand, platform::PlatformMath::Infinity<float>(), false)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(!rig.profiles.IsChanged() && rig.Scale("Arm", "hand") == 0.5f);
    CHECK(editor::AreSameBlendProfiles(rig.profiles.All(), rig.skeleton.blendProfiles.View()));
    REQUIRE(rig.Set("Arm", "hand", 0.25f));
    CHECK(!editor::AreSameBlendProfiles(rig.profiles.All(), rig.skeleton.blendProfiles.View()));
    rig.profiles.Clear();
    CHECK(rig.profiles.All().IsEmpty() && !rig.profiles.IsChanged());
}

} // namespace skeleton_blend_profiles_tests_file

#endif
