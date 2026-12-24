#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonSocketEditTestSupport.h"

#include <Base/InitializerList.h>

// 스킨 메시 창의 translation retargeting 편집 시험이다(Docs/Design/MeshEditor 17.9절 MX9e2): 본
// 하나, 고른 본과 자손, 바뀐 것이 없음, 고칠 수 없는 것.
namespace skeleton_retarget_editing_tests_file {

using namespace skeleton_socket_edit_test;
using Mode = BoneTranslationRetarget;

namespace {

constexpr StringView FailedText = "The retargeting modes could not be changed.";
// 스켈레톤의 본은 root, tail, spine, hand의 차례다.
constexpr Mode Untouched[] = {Mode::Animation, Mode::Animation, Mode::Animation, Mode::Animation};

// 모델의 본 name이 mode를 보이는지다. mode가 비면 방식이 없는 본이다.
bool Shows(EditBench& bench, StringView name, Optional<Mode> mode) noexcept {
    const uint32 item = bench.assets.Find(*bench.state, SkeletonItemKind::Bone, name);
    return item != NoSkeletonItem && bench.state->Model().Items()[item].retargetMode == mode;
}

} // namespace

// 본 하나의 방식만 바꾸고 고른 것은 그대로다. 같은 방식이면 기록하지 않는다.
TEST(SkeletonEditing_SetRetargetMode) {
    EditBench bench;
    REQUIRE(bench.ready && bench.Pick(SkeletonItemKind::Bone, "tail"));
    CHECK(Shows(bench, "spine", Mode::Animation));
    const Name spine = bench.assets.scene.Intern("spine");
    REQUIRE(bench.editing.SetRetargetMode(spine, Mode::Skeleton));
    constexpr Mode changed[] = {Mode::Animation, Mode::Animation, Mode::Skeleton, Mode::Animation};
    CHECK(bench.Recorded("Set Bone Translation Retargeting Mode") &&
          bench.assets.HasModes(changed) && Shows(bench, "spine", Mode::Skeleton) &&
          bench.Picked(SkeletonItemKind::Bone, "tail"));
    REQUIRE(bench.editing.SetRetargetMode(spine, Mode::Skeleton));
    CHECK(bench.Unchanged());
    REQUIRE(bench.Undo());
    CHECK(bench.assets.HasModes(Untouched) && Shows(bench, "spine", Mode::Animation) &&
          bench.window.notices == 0u);
}

// 고른 본마다 스켈레톤 계층의 자손까지 바꾼다. 함께 고른 가상 본과 소켓은 보지 않는다.
TEST(SkeletonEditing_SetRetargetModeRecursive) {
    EditBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Pick(SkeletonItemKind::VirtualBone, "VB hand"));
    CHECK(!bench.editing.CanSetRetargetModeRecursive() &&
          bench.editing.SetRetargetModeRecursive(Mode::Skeleton).Error() ==
              ErrorCode::InvalidArgument &&
          bench.window.notices == 1u && bench.window.notice.View() == FailedText);

    const SkeletonItemRef picked[] = {bench.Ref(SkeletonItemKind::VirtualBone, "VB hand"),
                                      bench.Ref(SkeletonItemKind::Bone, "spine"),
                                      bench.Ref(OnMesh, "Grip")};
    REQUIRE(bench.Pick(picked) && bench.editing.CanSetRetargetModeRecursive());
    REQUIRE(bench.editing.SetRetargetModeRecursive(Mode::OrientAndScale));
    constexpr Mode changed[] = {Mode::Animation, Mode::Animation, Mode::OrientAndScale,
                                Mode::OrientAndScale};
    CHECK(bench.Recorded("Set Bone Translation Retargeting Mode Recursive") &&
          bench.assets.HasModes(changed) && bench.state->Selection().Items().Size() == 3);
    REQUIRE(bench.editing.SetRetargetModeRecursive(Mode::OrientAndScale));
    CHECK(bench.Unchanged());
    REQUIRE(bench.Undo());
    CHECK(bench.assets.HasModes(Untouched));
}

// 스켈레톤에 없는 본, 본의 수와 방식의 수가 다른 스켈레톤, 쓰기 금지된 스켈레톤은 고치지 않는다.
TEST(SkeletonEditing_RetargetModes_Refused) {
    EditBench bench;
    REQUIRE(bench.ready);
    REQUIRE(
        bench.assets.Edit<SkeletalMesh>(bench.assets.scene.body, [&](SkeletalMesh& mesh) noexcept {
            constexpr RigBone bones[] = {{"root"}, {"spine", 0}, {"hand", 1}, {"extra", 0}};
            return bench.assets.Fill(mesh.bones, bones);
        }));
    bench.records = bench.UndoCount();
    CHECK(Shows(bench, "extra", {}));
    CHECK(
        bench.editing.SetRetargetMode(bench.assets.scene.Intern("extra"), Mode::Skeleton).Error() ==
            ErrorCode::InvalidArgument &&
        bench.window.notices == 1u && bench.window.notice.View() == FailedText);
    const SkeletonItemRef mixed[] = {bench.Ref(SkeletonItemKind::Bone, "spine"),
                                     bench.Ref(SkeletonItemKind::Bone, "extra")};
    REQUIRE(bench.Pick(mixed));
    CHECK(!bench.editing.CanSetRetargetModeRecursive());

    const Name spine = bench.assets.scene.Intern("spine");
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [](Skeleton& value) noexcept {
        return value.retargetModes.TryResize(2).IsOk();
    }));
    bench.records = bench.UndoCount();
    CHECK(Shows(bench, "spine", {}));
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "spine"));
    CHECK(!bench.editing.CanSetRetargetModeRecursive());
    CHECK(bench.editing.SetRetargetMode(spine, Mode::Skeleton).Error() == ErrorCode::CorruptData &&
          bench.window.notices == 2u && bench.window.notice.View() == FailedText &&
          bench.Unchanged());
    REQUIRE(bench.Undo() && bench.assets.HasModes(Untouched));

    REQUIRE(
        bench.assets.scene.assets.session.Packages().MarkWriteProtected(FixedId(BodySkeletonId)));
    CHECK(bench.editing.SetRetargetMode(spine, Mode::Skeleton).Error() ==
              ErrorCode::PermissionDenied &&
          bench.window.notices == 3u && bench.Unchanged());
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "spine"));
    CHECK(!bench.editing.CanSetRetargetModeRecursive() && bench.assets.HasModes(Untouched));
}

} // namespace skeleton_retarget_editing_tests_file

#endif
