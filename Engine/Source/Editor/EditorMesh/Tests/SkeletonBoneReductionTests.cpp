// LOD Bone Reduction 메뉴 시험이다(Docs/Design/MeshEditor 19.8절): 켜지는 조건, LOD와 그 아래에
// 더하기, 자식, 실행 취소, LOD 설정 에셋, 쓰이지 않는 본, 읽지 못한 원본.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonBoneReduction.h"
#include "SkeletonTreeEditTestSupport.h"

#include <Base/InitializerList.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.h>

namespace skeleton_bone_reduction_tests_file {

namespace {

using namespace mesh_skeleton_tree_test;
using editor::BoneReductionTarget;

constexpr StringView Selected = "Remove Selected...";
constexpr StringView Children = "Remove Children...";
constexpr StringView Unused = "Remove All Unused";

struct ReductionBench : SocketTreeBench {
    // LOD마다 뺄 본을 ','로, LOD를 '|'로 이은 글이 text인지다.
    bool Removes(StringView text) noexcept {
        String shown(assets.scene.allocator);
        const bool read =
            assets.Change<SkeletalMesh>(assets.scene.body, [&](const SkeletalMesh& mesh) noexcept {
                bool made = true;
                for (usize lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
                    made = made && (lod == 0 || shown.TryAppend("|"));
                    const Array<Name>& bones = mesh.sourceLods[lod].bonesToRemove;
                    for (usize bone = 0; bone < bones.Size(); ++bone) {
                        made = made && (bone == 0 || shown.TryAppend(",")) &&
                               shown.TryAppend(TextOf(bones[bone]));
                    }
                }

                return made;
            });
        return read && shown.View() == text;
    }

    // 이 시험이 쓰는 본의 글이다(다른 이름이면 "?").
    StringView TextOf(Name name) noexcept {
        for (const StringView text : {"root", "spine", "hand", "tail"}) {
            if (name == assets.scene.Intern(text)) {
                return text;
            }
        }

        return "?";
    }

    // 본 name을 고르고 문맥 메뉴를 연다.
    void OpenOn(StringView name) noexcept {
        SkeletonTreeRow* const row = Bone(name);
        REQUIRE(row != nullptr);
        OpenMenu(*row);
    }

    // 열린 메뉴의 하위 메뉴 parent에서 text를 부른다.
    bool RunSub(StringView parent, StringView text) noexcept {
        ui::MenuRow* const row = Entry(Tree().ContextMenu()->MenuContent(), parent);
        if (row == nullptr || !row->IsEnabled() || !row->HasSubMenu() ||
            !row->OpenSubMenuFocused(SectionTestUser)) {
            return false;
        }

        Frames();
        ui::MenuRow* const entry = Entry(row->MenuContent(), text);
        if (entry == nullptr || !entry->IsEnabled()) {
            return false;
        }

        entry->Invoke();
        Frames();
        return true;
    }

    usize UndoCount() noexcept {
        return assets.scene.bodyDoc->History().UndoCount();
    }
};

} // namespace

// 뿌리만 고르면 자식만 뺄 수 있고, 잎은 자신만, 메시에 없는 본은 아무것도 뺄 수 없다. 읽기 전용
// 문서에서는 모두 꺼진다.
TEST(SkeletonBoneReduction_Enabled) {
    ReductionBench bench;
    REQUIRE(bench.ready);
    struct Case {
        StringView bone;
        bool selected;
        bool children;
    };

    for (const Case& one : {Case{"root", false, true}, Case{"spine", true, true},
                            Case{"hand", true, false}, Case{"tail", false, false}}) {
        bench.OpenOn(one.bone);
        CHECK(bench.IsMenuEnabled(Selected) == one.selected);
        CHECK(bench.IsMenuEnabled(Children) == one.children);
        CHECK(bench.IsMenuEnabled(Unused));
        bench.CloseMenu();
    }

    bench.assets.scene.bodyDoc->SetReadOnly(true);
    bench.OpenOn("spine");
    CHECK(!bench.IsMenuEnabled(Selected) && !bench.IsMenuEnabled(Children) &&
          !bench.IsMenuEnabled(Unused));
    bench.CloseMenu();
    bench.assets.scene.bodyDoc->SetReadOnly(false);
}

// 화면의 LOD부터 모두, 또는 그 LOD에만 더한다. 이미 있는 본은 기록하지 않고, 한 번이 실행 취소
// 하나다.
TEST(SkeletonBoneReduction_RemovesSelected) {
    ReductionBench bench;
    REQUIRE(bench.ready && bench.Removes("||"));
    bench.tools.Reduction()->SetShownLod(1);
    const usize undos = bench.UndoCount();
    bench.OpenOn("hand");
    REQUIRE(bench.RunSub(Selected, "From LOD 1 and below"));
    CHECK(bench.Removes("|hand|hand") && bench.UndoCount() == undos + 1);

    // 메뉴를 연 뒤 화면의 LOD가 바뀌어도 글에 적힌 LOD에 쓴다.
    bench.OpenOn("spine");
    bench.tools.Reduction()->SetShownLod(2);
    REQUIRE(bench.RunSub(Selected, "From LOD 1 only"));
    CHECK(bench.Removes("|hand,spine|hand") && bench.UndoCount() == undos + 2);

    bench.OpenOn("hand");
    REQUIRE(bench.RunSub(Selected, "From LOD 2 only"));
    CHECK(bench.Removes("|hand,spine|hand") && bench.UndoCount() == undos + 2);

    REQUIRE(bench.assets.Undo() && bench.assets.Undo());
    CHECK(bench.Removes("||"));
    REQUIRE(bench.assets.Redo());
    CHECK(bench.Removes("|hand|hand") && bench.window.notices == 0u);
}

// LOD 설정 에셋이 정하는 LOD의 본은 메시에서 뺄 수 없다. 알리고 기록하지 않는다. 뒤 LOD는 뺄 수
// 있다.
TEST(SkeletonBoneReduction_AssetLods) {
    ReductionBench bench;
    REQUIRE(bench.ready);
    auto& scene = bench.assets.scene;
    constexpr uint64 SettingsId = 7402;
    REQUIRE(scene.Create("/Game/OneLod", ObjectTypeIdOf<SkeletalMeshLodSettings>(), SettingsId));
    auto document = scene.editing->OpenDocument(FixedId(SettingsId));
    REQUIRE(document);
    const ObjectHandle settings = RepresentativeOf(scene.assets.session.Packages(), SettingsId);
    const StringView lods[] = {"lods"};
    const StringView reference[] = {"lodSettings"};
    bool made = false;
    REQUIRE(scene.EditMesh<SkeletalMeshLodSettings>(
        document.Value(), settings, lods, [&](SkeletalMeshLodSettings& value) noexcept {
            made = value.lods.TryPushBack(SkeletalMeshLodPreset(scene.allocator)).IsOk() &&
                   value.lods.TryPushBack(SkeletalMeshLodPreset(scene.allocator)).IsOk();
        }));
    REQUIRE(made && scene.EditBody(reference, [&](SkeletalMesh& mesh) noexcept {
        made = scene.Registry()
                   .SetReference(scene.Access(), scene.body, mesh.lodSettings, settings)
                   .IsOk();
    }));
    REQUIRE(made);
    const usize undos = bench.UndoCount();
    bench.tools.Reduction()->SetShownLod(1);
    bench.OpenOn("hand");
    REQUIRE(bench.RunSub(Selected, "From LOD 1 and below"));
    CHECK(bench.Removes("||") && bench.UndoCount() == undos && bench.window.notices == 1u);
    bench.tools.Reduction()->SetShownLod(2);
    bench.OpenOn("hand");
    REQUIRE(bench.RunSub(Selected, "From LOD 2 only"));
    CHECK(bench.Removes("||hand") && bench.UndoCount() == undos + 1);
    CHECK(bench.window.notices == 1u);
}

// 고른 본의 바로 아래 자식만 더한다. 메시에 없는 자식(tail)은 빠진다.
TEST(SkeletonBoneReduction_RemovesChildren) {
    ReductionBench bench;
    REQUIRE(bench.ready);
    bench.OpenOn("root");
    REQUIRE(bench.RunSub(Children, "From LOD 0 and below"));
    CHECK(bench.Removes("spine|spine|spine"));

    // 본 둘을 고르면 둘의 자식이다.
    bench.Click(*bench.Bone("root"));
    bench.ClickHeld(*bench.Bone("spine"), input::Key::LeftControl);
    bench.OpenOn("spine");
    REQUIRE(bench.RunSub(Children, "From LOD 0 only"));
    CHECK(bench.Removes("spine,hand|spine|spine"));
}

// 어느 원본(baked 포함)에서도 쓰지 않는 본을 모든 LOD에서 뺀다. 쓰지 않는 본이 없으면 알리기만
// 한다.
TEST(SkeletonBoneReduction_RemovesUnused) {
    ReductionBench bench;
    REQUIRE(bench.ready);
    REQUIRE(
        bench.assets.Change<SkeletalMesh>(bench.assets.scene.body, [](SkeletalMesh& mesh) noexcept {
            mesh.sourceLods[2].hasBakedSource = true;
            return true;
        }));
    const usize undos = bench.UndoCount();
    bench.OpenOn("root");
    REQUIRE(bench.RunMenu(Unused));
    CHECK(bench.Removes("hand|hand|hand") && bench.UndoCount() == undos + 1 &&
          bench.window.notices == 0u);
    REQUIRE(bench.assets.Undo());

    // spine이 잎이면 모든 본이 쓰인다.
    REQUIRE(bench.assets.Edit<SkeletalMesh>(
        bench.assets.scene.body, [&bench](SkeletalMesh& mesh) noexcept {
            constexpr RigBone bones[] = {{"root"}, {"spine", 0}};
            return bench.assets.Fill(mesh.bones, bones);
        }));
    bench.Frames();
    const usize before = bench.UndoCount();
    bench.OpenOn("root");
    REQUIRE(bench.RunMenu(Unused));
    CHECK(bench.Removes("||") && bench.UndoCount() == before && bench.window.notices == 1u &&
          !bench.window.logLink && bench.window.notice.View() == "Every bone of the mesh is used.");
}

// 원본 하나라도 읽지 못하면 아무것도 쓰지 않고 알린다. 원본이 없는 메시도 같다.
TEST(SkeletonBoneReduction_UnreadableSource) {
    ReductionBench bench;
    REQUIRE(bench.ready);
    REQUIRE(
        bench.assets.Change<SkeletalMesh>(bench.assets.scene.body, [](SkeletalMesh& mesh) noexcept {
            BulkDataRef& topology = mesh.sourceLods[1].source.topology;
            topology.bulkId = 7700;
            ++topology.rawBytes;
            return true;
        }));
    WarningCapture warnings;
    const usize undos = bench.UndoCount();
    bench.OpenOn("root");
    REQUIRE(bench.RunMenu(Unused));
    CHECK(bench.Removes("||") && bench.UndoCount() == undos && warnings.Take() == 2u &&
          bench.window.notices == 1u && bench.window.logLink &&
          bench.window.notice.View() == "The bones could not be removed from the LOD.");

    REQUIRE(
        bench.assets.Change<SkeletalMesh>(bench.assets.scene.body, [](SkeletalMesh& mesh) noexcept {
            for (SkeletalMeshSourceLod& lod : mesh.sourceLods) {
                lod.hasSource = false;
            }

            return true;
        }));
    bench.OpenOn("root");
    REQUIRE(bench.RunMenu(Unused));
    CHECK(bench.Removes("||") && bench.window.notices == 2u);
}

// 없는 LOD는 거절하고 알린다. 놓은 뒤에는 모두 꺼진다.
TEST(SkeletonBoneReduction_BadLodAndRelease) {
    ReductionBench bench;
    REQUIRE(bench.ready);
    bench.Click(*bench.Bone("hand"));
    const SharedPtr<editor::SkeletonBoneReduction> reduction = bench.tools.Reduction();
    auto refused = reduction->Remove(BoneReductionTarget::Selected, 3, true);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument && bench.Removes("||") &&
          bench.window.notices == 1u);
    CHECK(reduction->CanRemove(BoneReductionTarget::Selected));
    reduction->Release();
    CHECK(!reduction->CanEdit() && !reduction->CanRemove(BoneReductionTarget::Selected));
    refused = reduction->RemoveUnused();
    CHECK(!refused && refused.Error() == ErrorCode::PermissionDenied);
}

} // namespace skeleton_bone_reduction_tests_file

#endif
