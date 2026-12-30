#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonSocketEditTestSupport.h"

#include <Base/InitializerList.h>

// 스킨 메시 창의 가상 본 편집 시험이다(Docs/Design/MeshEditor 17.9절 MX9e1): 더하기·이름 바꾸기·
// 지우기마다 스켈레톤의 가상 본과 이어진 소켓, 고른 것, 실행 취소 하나, 고칠 수 없는 에셋.
namespace skeleton_virtual_bone_editing_tests_file {

using namespace skeleton_socket_edit_test;

namespace {

constexpr SkeletonItemKind OnVirtual = SkeletonItemKind::VirtualBone;
constexpr StringView FailedText = "The virtual bones could not be changed.";

// 가상 본 하나의 이름과 두 본이다.
struct Link {
    StringView name;
    StringView source;
    StringView target;
};

struct VirtualBench : EditBench {
    // 스켈레톤의 가상 본이 차례까지 links와 같은지다. 이름은 대소문자도 본다.
    bool Links(Span<const Link> links) noexcept {
        Scene& scene = assets.scene;
        auto borrowed = scene.Registry().Resolve<Skeleton>(scene.Access(), assets.skeleton);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value || value.Value()->virtualBones.Size() != links.Size()) {
            return false;
        }

        for (usize index = 0; index < links.Size(); ++index) {
            const VirtualBone& bone = value.Value()->virtualBones[index];
            const auto name = scene.Registry().Names()->Acquire(bone.name);
            if (!name || name.Value().View() != links[index].name ||
                bone.sourceBone != scene.Intern(links[index].source) ||
                bone.targetBone != scene.Intern(links[index].target)) {
                return false;
            }
        }

        return true;
    }

    // "VB hand"를 소스로 쓰는 "VB far"와, "VB hand"에 붙은 두 에셋의 소켓 "Ring"을 더한다.
    bool AddFollowers() noexcept {
        const bool added = assets.Edit<Skeleton>(assets.skeleton, [this](Skeleton& value) noexcept {
            return assets.AddVirtual(value, "VB far", "VB hand", "tail") &&
                   assets.AddSocket(value.sockets, "Ring", "VB hand");
        }) && assets.Edit<SkeletalMesh>(assets.scene.body, [this](SkeletalMesh& mesh) noexcept {
            return assets.AddSocket(mesh.sockets, "Ring", "VB hand");
        });
        records = UndoCount();
        return added;
    }

    bool RingsAreOn(StringView bone) noexcept {
        return IsOn(OnSkeleton, "Ring", bone) && IsOn(OnMesh, "Ring", bone);
    }
};

constexpr Link Followed[] = {{"VB hand", "spine", "hand"}, {"VB far", "VB hand", "tail"}};

} // namespace

// 고른 본과 가상 본마다 하나를 더한다. 여럿이어도 실행 취소 하나이고, 더한 것을 고른다. 함께 고른
// 소켓은 보지 않는다.
TEST(SkeletonEditing_AddVirtualBones) {
    VirtualBench bench;
    REQUIRE(bench.ready);
    const Name tail = bench.assets.scene.Intern("tail");
    CHECK(!bench.editing.CanAddVirtualBones() &&
          bench.editing.AddVirtualBones(tail).Error() == ErrorCode::InvalidArgument);
    // 고르개를 연 뒤 바뀐 것은 까닭 없이 지나가지 않는다.
    CHECK(bench.Unchanged() && bench.window.notices == 1u &&
          bench.window.notice.View() == FailedText);
    REQUIRE(bench.Pick(OnSkeleton, "Back"));
    CHECK(!bench.editing.CanAddVirtualBones());

    const SkeletonItemRef picked[] = {
        bench.Ref(SkeletonItemKind::Bone, "root"), bench.Ref(OnSkeleton, "Back"),
        bench.Ref(OnVirtual, "VB hand"), bench.Ref(SkeletonItemKind::Bone, "spine")};
    REQUIRE(bench.Pick(picked) && bench.editing.CanAddVirtualBones());
    REQUIRE(bench.editing.AddVirtualBones(tail));
    CHECK(bench.Recorded("Add Virtual Bone to Skeleton") && bench.window.notices == 1u);
    constexpr Link added[] = {{"VB hand", "spine", "hand"},
                              {"VB root_tail", "root", "tail"},
                              {"VB VB hand_tail", "VB hand", "tail"},
                              {"VB spine_tail", "spine", "tail"}};
    CHECK(bench.Links(added));
    const Span<const SkeletonItemRef> now = bench.state->Selection().Items();
    CHECK(now.Size() == 3 && now[0] == bench.Ref(OnVirtual, "VB root_tail") &&
          now[1] == bench.Ref(OnVirtual, "VB VB hand_tail") &&
          now[2] == bench.Ref(OnVirtual, "VB spine_tail"));
    REQUIRE(bench.Undo());
    CHECK(bench.Links(Span<const Link>(added, 1)));
    REQUIRE(bench.Redo());
    CHECK(bench.Links(added));
}

// 같은 두 본을 잇는 것은 건너뛰고 알린다. 더할 것이 없으면 기록하지 않고 고른 것도 그대로다.
TEST(SkeletonEditing_AddVirtualBones_SkipsPairs) {
    VirtualBench bench;
    REQUIRE(bench.ready);
    const Name hand = bench.assets.scene.Intern("hand");
    const SkeletonItemRef two[] = {bench.Ref(SkeletonItemKind::Bone, "spine"),
                                   bench.Ref(SkeletonItemKind::Bone, "root")};
    REQUIRE(bench.Pick(two) && bench.editing.AddVirtualBones(hand));
    constexpr Link links[] = {{"VB hand", "spine", "hand"}, {"VB root_hand", "root", "hand"}};
    CHECK(bench.Recorded("Add Virtual Bone to Skeleton") && bench.Links(links) &&
          bench.Picked(OnVirtual, "VB root_hand") && bench.window.notices == 1u);
    CHECK(bench.window.notice.View() ==
          StringView("A virtual bone between these bones already exists."));

    REQUIRE(bench.Pick(two) && bench.editing.AddVirtualBones(hand));
    CHECK(bench.Unchanged() && bench.Links(links) && bench.window.notices == 2u &&
          bench.state->Selection().Items().Size() == 2);
}

// 본이나 가상 본이 쓰는 이름이면 번호를 붙인다.
TEST(SkeletonEditing_AddVirtualBones_FreeName) {
    VirtualBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [&](Skeleton& value) noexcept {
        constexpr RigBone bones[] = {
            {"root"}, {"tail", 0}, {"spine", 0}, {"hand", 2}, {"VB root_tail", 0}};
        return bench.assets.Fill(value.bones, bones) &&
               bench.assets.AddVirtual(value, "VB ROOT_tail_0", "root", "spine");
    }));
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "root") &&
            bench.editing.AddVirtualBones(bench.assets.scene.Intern("tail")));
    CHECK(bench.Picked(OnVirtual, "VB root_tail_1"));
}

// 소스와 타깃은 스켈레톤의 것이어야 한다. 타깃은 본만 된다.
TEST(SkeletonEditing_AddVirtualBones_NeedsSkeletonBones) {
    VirtualBench bench;
    REQUIRE(bench.ready);
    REQUIRE(
        bench.assets.Edit<SkeletalMesh>(bench.assets.scene.body, [&](SkeletalMesh& mesh) noexcept {
            constexpr RigBone bones[] = {{"root"}, {"spine", 0}, {"hand", 1}, {"extra", 0}};
            return bench.assets.Fill(mesh.bones, bones);
        }));
    bench.records = bench.UndoCount();
    const SkeletonItemRef mixed[] = {bench.Ref(SkeletonItemKind::Bone, "root"),
                                     bench.Ref(SkeletonItemKind::Bone, "extra")};
    REQUIRE(bench.Pick(mixed));
    CHECK(!bench.editing.CanAddVirtualBones());
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "root") && bench.editing.CanAddVirtualBones());
    for (const StringView target : {"extra", "VB hand", "nothing"}) {
        CHECK(bench.editing.AddVirtualBones(bench.assets.scene.Intern(target)).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(bench.Unchanged());
}

// 이름을 바꾸면 그것을 쓰는 가상 본과 두 에셋의 소켓이 따른다. 실행 취소 하나로 모두 돌아온다.
TEST(SkeletonEditing_RenameVirtualBone) {
    VirtualBench bench;
    REQUIRE(bench.ready && bench.AddFollowers());
    REQUIRE(bench.Pick(OnVirtual, "VB hand") && bench.editing.RenameTarget().HasValue());
    REQUIRE(bench.editing.Rename(bench.Ref(OnVirtual, "VB hand"), "  wrist "));
    constexpr Link renamed[] = {{"VB wrist", "spine", "hand"}, {"VB far", "VB wrist", "tail"}};
    CHECK(bench.Recorded("Rename Virtual Bone in Skeleton") && bench.Links(renamed) &&
          bench.RingsAreOn("VB wrist") && bench.IsOn(OnMesh, "Grip", "hand") &&
          bench.Picked(OnVirtual, "VB wrist"));
    REQUIRE(bench.Undo());
    CHECK(bench.Links(Followed) && bench.RingsAreOn("VB hand"));
    REQUIRE(bench.Redo());
    CHECK(bench.Links(renamed) && bench.RingsAreOn("VB wrist"));
    REQUIRE(bench.Undo());

    // 고르지 않고 바꾸면 고른 것은 그대로다.
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "tail"));
    REQUIRE(bench.editing.Rename(bench.Ref(OnVirtual, "VB far"), "near", false));
    CHECK(bench.Recorded("Rename Virtual Bone in Skeleton") &&
          bench.Picked(SkeletonItemKind::Bone, "tail"));

    // 같은 글이면 기록하지 않고, 대소문자만 바꾸는 것은 바꾸기다.
    REQUIRE(bench.editing.Rename(bench.Ref(OnVirtual, "VB hand"), "hand"));
    CHECK(bench.Unchanged());
    REQUIRE(bench.editing.Rename(bench.Ref(OnVirtual, "VB hand"), "HAND"));
    constexpr Link cased[] = {{"VB HAND", "spine", "hand"}, {"VB near", "VB hand", "tail"}};
    CHECK(bench.Recorded("Rename Virtual Bone in Skeleton") && bench.Links(cased));
}

// 빈 이름과, 본이나 다른 가상 본이 쓰는 이름은 막는다. 소켓의 이름은 보지 않는다.
TEST(SkeletonEditing_VirtualBoneNames) {
    VirtualBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [&](Skeleton& value) noexcept {
        constexpr RigBone bones[] = {
            {"root"}, {"tail", 0}, {"spine", 0}, {"hand", 2}, {"VB odd", 0}};
        return bench.assets.Fill(value.bones, bones) &&
               bench.assets.AddVirtual(value, "VB far", "VB hand", "tail") &&
               bench.assets.AddSocket(value.sockets, "VB held", "hand");
    }));
    bench.records = bench.UndoCount();
    CHECK(bench.NameError(OnVirtual, "VB hand", "  ", "Virtual bones must have a name!") &&
          bench.NameError(OnVirtual, "VB hand", " FAR ", "Name in use!") &&
          bench.NameError(OnVirtual, "VB hand", "odd", "Name in use!"));
    const SkeletonItemRef hand = bench.Ref(OnVirtual, "VB hand");
    for (const StringView text : {"", "far", "odd"}) {
        CHECK(bench.editing.Rename(hand, text).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(bench.Unchanged() && bench.window.notices == 0u);
    REQUIRE(bench.editing.Rename(hand, "held"));
    CHECK(bench.Picked(OnVirtual, "VB held"));
}

// 지우면 이어진 가상 본은 소스와 타깃을 물려받고, 붙어 있던 소켓은 타깃 본에 붙는다.
TEST(SkeletonEditing_DeleteVirtualBones) {
    VirtualBench bench;
    REQUIRE(bench.ready && bench.AddFollowers());
    REQUIRE(bench.Pick(OnVirtual, "VB hand") && bench.editing.CanDelete() &&
            bench.editing.DeleteSelected());
    constexpr Link left[] = {{"VB far", "spine", "tail"}};
    CHECK(bench.Recorded("Remove Virtual Bone from Skeleton") && bench.Links(left) &&
          bench.RingsAreOn("hand") && bench.state->Selection().Items().IsEmpty());
    REQUIRE(bench.Undo());
    CHECK(bench.Links(Followed) && bench.RingsAreOn("VB hand"));

    // 소켓과 본을 함께 골랐으면 소켓과 가상 본을 지우고 본은 고른 채로 둔다.
    const SkeletonItemRef mixed[] = {bench.Ref(OnVirtual, "VB far"),
                                     bench.Ref(SkeletonItemKind::Bone, "hand"),
                                     bench.Ref(OnMesh, "Ring"), bench.Ref(OnVirtual, "VB hand")};
    REQUIRE(bench.Pick(mixed) && bench.editing.DeleteSelected());
    const StringView mesh[] = {"Grip"};
    CHECK(bench.Recorded("Delete Sockets and Virtual Bones") && bench.Links({}) &&
          bench.Names(OnMesh, mesh) && bench.IsOn(OnSkeleton, "Ring", "hand") &&
          bench.Picked(SkeletonItemKind::Bone, "hand"));
}

// 물려받은 결과로 같은 두 본을 잇는 것이 둘이 되면 아무것도 바꾸지 않고 까닭을 알린다.
TEST(SkeletonEditing_DeleteVirtualBones_RepeatedPair) {
    VirtualBench bench;
    REQUIRE(bench.ready && bench.AddFollowers());
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [&](Skeleton& value) noexcept {
        return bench.assets.AddVirtual(value, "VB other", "spine", "tail");
    }));
    bench.records = bench.UndoCount();
    const SkeletonItemRef two[] = {bench.Ref(OnMesh, "Grip"), bench.Ref(OnVirtual, "VB hand")};
    REQUIRE(bench.Pick(two));
    CHECK(bench.editing.DeleteSelected().Error() == ErrorCode::AlreadyExists);
    constexpr Link kept[] = {
        {"VB hand", "spine", "hand"}, {"VB far", "VB hand", "tail"}, {"VB other", "spine", "tail"}};
    CHECK(bench.Unchanged() && bench.Links(kept) && bench.IsOn(OnMesh, "Grip", "hand") &&
          bench.state->Selection().Items().Size() == 2 && bench.window.notices == 1u);
    CHECK(bench.window.notice.View() ==
          StringView("Another virtual bone would connect the same bones."));
}

// 메시를 고칠 수 없으면 메시의 소켓이 따라야 하는 편집은 실패하고 두 에셋은 그대로다. 스켈레톤을
// 고칠 수 없으면 가상 본의 명령이 꺼진다.
TEST(SkeletonEditing_VirtualBones_ReadOnly) {
    VirtualBench bench;
    REQUIRE(bench.ready && bench.AddFollowers());
    bench.assets.scene.bodyDoc->SetReadOnly(true);
    REQUIRE(bench.Pick(OnVirtual, "VB hand"));
    CHECK(bench.editing.CanDelete() && bench.editing.RenameTarget().HasValue());
    CHECK(bench.editing.DeleteSelected().Error() == ErrorCode::PermissionDenied &&
          bench.window.notices == 1u && bench.window.notice.View() == FailedText);
    CHECK(bench.editing.Rename(bench.Ref(OnVirtual, "VB hand"), "wrist").Error() ==
              ErrorCode::PermissionDenied &&
          bench.window.notices == 2u && bench.window.notice.View() == FailedText);
    CHECK(bench.Unchanged() && bench.Links(Followed) && bench.RingsAreOn("VB hand") &&
          bench.Picked(OnVirtual, "VB hand"));

    // 메시의 소켓이 붙지 않은 가상 본은 고친다.
    REQUIRE(bench.editing.Rename(bench.Ref(OnVirtual, "VB far"), "near"));
    CHECK(bench.Recorded("Rename Virtual Bone in Skeleton"));
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "root") && bench.editing.CanAddVirtualBones());

    REQUIRE(
        bench.assets.scene.assets.session.Packages().MarkWriteProtected(FixedId(BodySkeletonId)));
    CHECK(!bench.editing.CanAddVirtualBones());
    REQUIRE(bench.Pick(OnVirtual, "VB hand"));
    CHECK(!bench.editing.CanDelete() && !bench.editing.RenameTarget().HasValue());
}

} // namespace skeleton_virtual_bone_editing_tests_file

#endif
