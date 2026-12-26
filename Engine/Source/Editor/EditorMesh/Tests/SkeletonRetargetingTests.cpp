#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonRetargeting.h"
#include "SkeletonModelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 본마다의 translation retargeting 방식을 고치는 규칙 시험이다(Docs/Design/MeshEditor 17.9절
// MX9e2): 고른 본, 스켈레톤 계층의 자손, 바뀐 것이 없음, 없는 본과 어긋난 에셋.
namespace skeleton_retargeting_tests_file {

using namespace rocks;
using namespace rocks::skeleton_model_test;
using editor::SkeletonRetargeting;
using Mode = BoneTranslationRetarget;

namespace {

// root → {spine → hand, tail → tip}이다. hand의 방식은 OrientAndScale, 나머지는 Animation이다.
struct RetargetRig : ModelRig {
    explicit RetargetRig(Allocator& owner) noexcept : ModelRig(owner), retargeting(owner) {
        constexpr BoneSpec bones[] = {{"root"}, {"spine", 0}, {"tail", 0}, {"hand", 1}, {"tip", 2}};
        ready = ready && SkeletonBones(bones) && skeleton.retargetModes.TryResize(5).IsOk();
        if (ready) {
            skeleton.retargetModes[3] = Mode::OrientAndScale;
            ready = retargeting.Read(skeleton).IsOk();
        }
    }

    bool Is(Span<const Mode> modes) const noexcept {
        bool same = retargeting.Modes().Size() == modes.Size();
        for (usize bone = 0; same && bone < modes.Size(); ++bone) {
            same = retargeting.Modes()[bone] == modes[bone];
        }

        return same;
    }

    SkeletonRetargeting retargeting;
};

} // namespace

// 고른 본만, 또는 스켈레톤 계층의 모든 자손까지 바꾼다.
TEST(SkeletonRetargeting_Set) {
    SystemAllocator allocator;
    RetargetRig rig(allocator);
    REQUIRE(rig.ready && !rig.retargeting.IsChanged());
    const Name spine[] = {rig.Of("SPINE")};
    REQUIRE(rig.retargeting.Set(spine, Mode::Skeleton, false));
    constexpr Mode one[] = {Mode::Animation, Mode::Skeleton, Mode::Animation, Mode::OrientAndScale,
                            Mode::Animation};
    CHECK(rig.Is(one) && rig.retargeting.IsChanged());

    const Name two[] = {rig.Of("spine"), rig.Of("tip")};
    REQUIRE(rig.retargeting.Set(two, Mode::AnimationScaled, true));
    constexpr Mode below[] = {Mode::Animation, Mode::AnimationScaled, Mode::Animation,
                              Mode::AnimationScaled, Mode::AnimationScaled};
    CHECK(rig.Is(below));

    const Name root[] = {rig.Of("root")};
    REQUIRE(rig.retargeting.Set(root, Mode::AnimationRelative, true));
    constexpr Mode all[] = {Mode::AnimationRelative, Mode::AnimationRelative,
                            Mode::AnimationRelative, Mode::AnimationRelative,
                            Mode::AnimationRelative};
    CHECK(rig.Is(all));
}

// 이미 그 방식이면 바뀐 것이 없다. 다시 읽으면 처음부터다.
TEST(SkeletonRetargeting_Unchanged) {
    SystemAllocator allocator;
    RetargetRig rig(allocator);
    REQUIRE(rig.ready);
    const Name hand[] = {rig.Of("hand")};
    REQUIRE(rig.retargeting.Set(hand, Mode::OrientAndScale, true) &&
            rig.retargeting.Set({}, Mode::Skeleton, true));
    CHECK(!rig.retargeting.IsChanged());
    REQUIRE(rig.retargeting.Set(hand, Mode::Skeleton, false) && rig.retargeting.IsChanged());
    REQUIRE(rig.retargeting.Read(rig.skeleton));
    CHECK(!rig.retargeting.IsChanged() && rig.retargeting.Modes()[3] == Mode::OrientAndScale);
}

// 없는 본이 하나라도 있거나 방식의 수가 본의 수와 다르면 아무것도 바꾸지 않는다.
TEST(SkeletonRetargeting_Refuses) {
    SystemAllocator allocator;
    RetargetRig rig(allocator);
    REQUIRE(rig.ready);
    const Name mixed[] = {rig.Of("spine"), rig.Of("nowhere")};
    CHECK(rig.retargeting.Set(mixed, Mode::Skeleton, false).Error() == ErrorCode::NotFound &&
          !rig.retargeting.IsChanged() && rig.retargeting.Modes()[1] == Mode::Animation);

    REQUIRE(rig.skeleton.retargetModes.TryResize(2) && rig.retargeting.Read(rig.skeleton));
    const Name root[] = {rig.Of("root")};
    CHECK(rig.retargeting.Set(root, Mode::Skeleton, false).Error() == ErrorCode::CorruptData &&
          !rig.retargeting.IsChanged());
    rig.retargeting.Clear();
    CHECK(rig.retargeting.Modes().IsEmpty());
}

} // namespace skeleton_retargeting_tests_file

#endif
