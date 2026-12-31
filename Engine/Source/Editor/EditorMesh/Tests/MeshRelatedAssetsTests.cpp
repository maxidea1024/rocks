#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshEditorRegistration.h"
#include "../Private/MeshEditorWindow.h"
#include "MeshEditorWindowTestSupport.h"
#include "MeshSkeletonTestSupport.h"

#include <Core/Text/String.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <SkeletonView/RelatedAssetHistory.h>
#include <UiFramework/Controls/CheckBox.h>

// 스킨 메시 창의 관련 에셋 줄 시험이다(Docs/Design/MeshEditor 20.4절).
namespace mesh_related_assets_tests_file {

using namespace rocks;
using namespace mesh_skeleton_test;
using editor::MeshEditorKind;
using editor::MeshEditorRegistration;
using editor::MeshEditorWindow;
using editor::RelatedAssetBar;
using editor::RelatedAssetHistory;
using editor::RelatedAssetKind;
using mesh_editor_window_test::EmptyDetails;

namespace {

constexpr uint64 RagdollId = 7493;

// Body 메시와 그 스켈레톤, 아직 아무도 쓰지 않는 물리 에셋이 있는 셸이다.
struct RelatedScene {
    RelatedScene() noexcept
        : history(Memory()), kinds(Memory(), nullptr), extensions(Memory()), commands(Memory()),
          menus(Memory()) {
        auto made = extensions.RegisterAssetDetails(EmptyDetails(Memory()));
        if (!skeletons.ready || !made ||
            !RegisterPhysicsAssetsTypes(skeletons.scene.env.modules).IsOk() ||
            !skeletons.scene.Create("/Game/Ragdoll", ObjectTypeIdOf<PhysicsAsset>(), RagdollId)) {
            return;
        }

        details = Move(made.Value());
        ragdoll = RepresentativeOf(skeletons.scene.assets.session.Packages(), RagdollId);
        ready = !ragdoll.IsNull() &&
                AddKind(ObjectTypeIdOf<Skeleton>(), "Skeleton", skeletonKind) &&
                AddKind(ObjectTypeIdOf<PhysicsAsset>(), "Physics Asset", physicsKind);
    }

    Allocator& Memory() noexcept {
        return skeletons.scene.allocator;
    }

    bool AddKind(TypeId type, StringView name, editor::AssetKindToken& token) noexcept {
        auto registered =
            kinds.Register({.type = type,
                            .displayName = Text::FromValue(name),
                            .icon = ui::VectorImageKey::FromPath("Common/File"),
                            .open = editor::AssetOpener::CreateLambda(
                                [](AssetId) noexcept { return Result<void>::Success(); })});
        if (!registered) {
            return false;
        }

        token = Move(registered.Value());
        return true;
    }

    editor::AssetEditorArgs Args(MeshEditorKind kind) noexcept {
        Scene& scene = skeletons.scene;
        const bool isSkeletal = kind == MeshEditorKind::Skeletal;
        editor::AssetEditorArgs args;
        args.details.allocator = &scene.allocator;
        args.details.document = isSkeletal ? scene.bodyDoc : scene.boxDoc;
        args.details.commands = &scene.commands;
        args.details.object = isSkeletal ? scene.body : scene.box;
        args.details.shaper = scene.shaper;
        args.details.assets = &scene.assets.session;
        args.details.kinds = &kinds;
        return args;
    }

    Result<void> Build(MeshEditorWindow& window, const editor::AssetEditorArgs& args,
                       MeshEditorKind kind, RelatedAssetHistory* recent) noexcept {
        return window.Build(
            {.kind = kind, .editor = &args, .extensions = &extensions, .relatedAssets = recent});
    }

    // 저장하지 않는다.
    bool SetReferences(ObjectHandle skeleton, ObjectHandle body) noexcept {
        Scene& scene = skeletons.scene;
        return skeletons.Change<SkeletalMesh>(scene.body, [&](SkeletalMesh& mesh) noexcept {
            return scene.Registry()
                       .SetReference(scene.Access(), scene.body, mesh.skeleton, skeleton)
                       .IsOk() &&
                   scene.Registry()
                       .SetReference(scene.Access(), scene.body, mesh.physicsAsset, body)
                       .IsOk();
        });
    }

    bool SaysName(const RelatedAssetBar& bar, RelatedAssetKind kind, StringView expected) noexcept {
        const ui::CheckBox* const button = bar.OpenButton(kind);
        String text(Memory());
        return button != nullptr && button->GetAccessibleText(text) && text.View() == expected;
    }

    SkeletonScene skeletons;
    RelatedAssetHistory history;
    editor::AssetKindRegistry kinds;
    editor::ShellExtensions extensions;
    editor::EditorCommands commands;
    editor::MenuRegistry menus;
    editor::ShellExtensionToken details;
    editor::AssetKindToken skeletonKind;
    editor::AssetKindToken physicsKind;
    ObjectHandle ragdoll;
    bool ready = false;
};

} // namespace

// 줄은 저장하지 않은 스켈레톤과 물리 에셋을 바로 따른다.
TEST(MeshRelatedAssets_FollowTheOpenMesh) {
    RelatedScene bench;
    REQUIRE(bench.ready);
    MeshEditorWindow window(bench.Memory());
    const editor::AssetEditorArgs args = bench.Args(MeshEditorKind::Skeletal);
    REQUIRE(bench.Build(window, args, MeshEditorKind::Skeletal, &bench.history));
    const SharedPtr<RelatedAssetBar> bar = window.RelatedAssets();
    REQUIRE(bar);
    CHECK(bench.SaysName(*bar, RelatedAssetKind::Skeleton, "Skeleton: BodySkeleton"));
    CHECK(bench.SaysName(*bar, RelatedAssetKind::SkeletalMesh, "Skeletal Mesh: Body"));
    CHECK(bar->OpenButton(RelatedAssetKind::PhysicsAsset) == nullptr);
    const Span<const AssetId> recent = bench.history.Assets();
    CHECK(recent.Size() == 1 && recent[0] == FixedId(BodyId));

    REQUIRE(bench.SetReferences(bench.skeletons.skeleton, bench.ragdoll));
    bar->Refresh();
    CHECK(bench.SaysName(*bar, RelatedAssetKind::PhysicsAsset, "Physics: Ragdoll"));

    REQUIRE(bench.SetReferences({}, bench.ragdoll));
    bar->Refresh();
    CHECK(bar->OpenButton(RelatedAssetKind::Skeleton) == nullptr);
    CHECK(bar->OpenButton(RelatedAssetKind::SkeletalMesh) != nullptr &&
          bar->OpenButton(RelatedAssetKind::PhysicsAsset) != nullptr);

    // 창을 놓은 뒤에는 메시를 읽지 않는다.
    window.Release();
    CHECK(!window.RelatedAssets());
    REQUIRE(bench.SetReferences(bench.skeletons.skeleton, {}));
    bar->Refresh();
    CHECK(bar->OpenButton(RelatedAssetKind::Skeleton) == nullptr);
}

// 기록이나 종류 등록부가 없는 창과 정적 메시 창에는 줄이 없다.
TEST(MeshRelatedAssets_NeedHistoryAndKinds) {
    RelatedScene bench;
    REQUIRE(bench.ready);
    editor::AssetEditorArgs args = bench.Args(MeshEditorKind::Skeletal);
    MeshEditorWindow noHistory(bench.Memory());
    REQUIRE(bench.Build(noHistory, args, MeshEditorKind::Skeletal, nullptr));
    CHECK(!noHistory.RelatedAssets());

    args.details.kinds = nullptr;
    MeshEditorWindow noKinds(bench.Memory());
    REQUIRE(bench.Build(noKinds, args, MeshEditorKind::Skeletal, &bench.history));
    CHECK(!noKinds.RelatedAssets());

    const editor::AssetEditorArgs box = bench.Args(MeshEditorKind::Static);
    MeshEditorWindow still(bench.Memory());
    REQUIRE(bench.Build(still, box, MeshEditorKind::Static, &bench.history));
    CHECK(!still.RelatedAssets());
    CHECK(bench.history.Assets().IsEmpty());
}

// 등록이 만든 스킨 메시 창은 줄을 툴바 끝에 놓는다.
TEST(MeshRelatedAssets_StandInTheToolBar) {
    RelatedScene bench;
    REQUIRE(bench.ready);
    MeshEditorRegistration registration(bench.Memory());
    REQUIRE(registration.Register({.extensions = bench.extensions,
                                   .kinds = bench.kinds,
                                   .commands = bench.commands,
                                   .menus = bench.menus,
                                   .relatedAssets = &bench.history},
                                  {}));
    auto skeletal = bench.extensions.MakeAssetEditor(ObjectTypeIdOf<SkeletalMesh>(),
                                                     bench.Args(MeshEditorKind::Skeletal));
    REQUIRE(skeletal);
    CHECK(ui::ElementCast<RelatedAssetBar>(skeletal.Value().toolBarEnd.Get()) != nullptr);
    skeletal.Value().release.Execute();
    auto still = bench.extensions.MakeAssetEditor(ObjectTypeIdOf<StaticMesh>(),
                                                  bench.Args(MeshEditorKind::Static));
    REQUIRE(still);
    CHECK(!still.Value().toolBarEnd);
    still.Value().release.Execute();
    registration.Release();
}

} // namespace mesh_related_assets_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
