#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Clothing/ClothCreatePanel.h"
#include "../Private/Clothing/ClothEditing.h"
#include "MeshClothPaintWindowTestSupport.h"
#include "MeshClothTestSupport.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <Mesh/Common/MeshSectionInfoEntry.h>
#include <UiCore/ManualClock.h>

// 섹션에서 천 만들기의 시험이다(Docs/Design/MeshEditor 13.6·13.9절 MX5c): 만들기·LOD 만들기의 값과
// 실행 취소 하나, 실패하면 메시 그대로, 설정 판의 기본값과 대상 고르기.
namespace mesh_cloth_create_tests_file {

using namespace mesh_cloth_test;
using editor::ClothCreatePanel;
using editor::ClothEditing;

namespace {

constexpr Vec2 CreatePanelView{400, 400};
constexpr uint32 Cloak = 0;
constexpr uint32 Belt = 1;

// Body를 고치는 편집 명령이다.
struct EditBench {
    explicit EditBench(bool cloths, bool masks = false) noexcept
        : window(scene.allocator, ""), editing(scene.allocator) {
        ready = scene.ready && (!cloths || AddCloths(scene, masks));
        if (ready) {
            editing.Set(*scene.bodyDoc, scene.commands, scene.body, &window);
        }
    }

    ~EditBench() noexcept {
        editing.Reset();
    }

    usize UndoCount() noexcept {
        return scene.bodyDoc->History().UndoCount();
    }

    usize ClothCount() noexcept {
        usize count = 0;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            count = mesh.clothing.Size();
            return true;
        }));
        return count;
    }

    // LOD lod의 섹션 section이 메시에서 빠졌는지다.
    bool Removed(int32 lod, int32 section) noexcept {
        bool removed = false;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
                removed = removed ||
                          (entry.lod == lod && entry.section == section && entry.info.disabled);
            }

            return true;
        }));
        return removed;
    }

    bool Undo() noexcept {
        return scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess();
    }

    Scene scene;
    RecordingWindow window;
    ClothEditing editing;
    bool ready = false;
};

// 뿌리 root와 그 자식 tip을 채운다. tip은 z로 10 떨어져 있다.
bool FillBones(Scene& scene, BoneHierarchy& bones) noexcept {
    const StringView labels[] = {"root", "tip"};
    for (int32 index = 0; index < 2; ++index) {
        BoneInfo bone(scene.allocator);
        bone.name = scene.Intern(labels[index]);
        bone.parentIndex = index == 0 ? NoParentBone : 0;
        Transform pose;
        pose.translation.z = 10.0 * index;
        if (!bone.exportName.TryAssign(labels[index]) || !bones.bones.TryPushBack(Move(bone)) ||
            !bones.referencePose.TryPushBack(pose)) {
            return false;
        }
    }

    return true;
}

// 판 하나를 창에 붙인 자리다. 받은 값을 적어 둔다.
struct CreateBench {
    CreateBench() noexcept : app(scene.allocator), name(scene.allocator) {
    }

    ~CreateBench() noexcept {
        app.SetRoot({});
        app.Shutdown();
    }

    bool Show(ClothCreatePanel::Kind kind) noexcept {
        ClothCreatePanel::Args args(scene.allocator);
        args.kind = kind;
        args.ui.shaper = scene.shaper;
        args.ui.fontSize = ui::NormalFontSize;
        args.ui.assets.assets = &scene.assets.session;
        args.onCreate = Delegate<void(const ClothCreatePanel::Choice&)>::CreateLambda(
            [this](const ClothCreatePanel::Choice& chosen) noexcept {
                ++created;
                choice = chosen;
                CHECK(name.TryAssign(chosen.name));
                choice.name = {};
            });
        const bool filled =
            args.name.TryAssign("Body_Clothing").IsOk() &&
            args.targets.TryPushBack({.name = Text::FromValue("Cloak"), .lodCount = 2}).IsOk() &&
            args.targets.TryPushBack({.name = Text::FromValue("Belt"), .lodCount = 1}).IsOk();
        auto made = ClothCreatePanel::Make(scene.allocator, Move(args));
        // 콤보 메뉴는 Overlay 뿌리에 붙는다.
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        if (!scene.ready || !filled || !made || !root || !root.Value()->TryAddChild(made.Value())) {
            return false;
        }

        app.SetClock(clock.Function());
        panel = made.Value();
        app.SetRoot(root.Value());
        Frame();
        return true;
    }

    void Frame() noexcept {
        clock.Advance(0.016);
        app.BeginFrame();
        CHECK(app.PrepareLayout(ui::Geometry::Root(CreatePanelView, {}), SectionTestDpi));
    }

    void Click(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        const Vec2 at = geometry.render.Apply(geometry.size * 0.5f);
        for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            CHECK(app.RoutePointer(
                {.type = type, .position = at, .button = input::MouseButton::Left}));
        }

        Frame();
    }

    // combo를 열어 글이 text인 줄을 실행한다.
    bool Pick(ui::ComboButton& combo, StringView text) noexcept {
        Click(combo);
        ui::MenuRow* entry =
            FindPart<ui::MenuRow>(combo.MenuContent(), [text](const ui::MenuRow& row) noexcept {
                return row.LabelText() == text;
            });
        if (entry != nullptr) {
            entry->Invoke();
        }

        Frame();
        return entry != nullptr;
    }

    static bool ComboShows(ui::ComboButton& combo, StringView text) noexcept {
        return FindText(&combo, text) != nullptr;
    }

    Scene scene;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ClothCreatePanel> panel;
    ClothCreatePanel::Choice choice{};
    String name;
    uint32 created = 0;
};

} // namespace

// 새 천은 이름·LOD 하나·바인딩 없음이고 실행 취소 하나다. Remove from Mesh면 섹션이 빠진다.
// 되돌리면 둘 다 돌아온다.
TEST(MeshClothCreate_Cloth) {
    EditBench bench(false);
    REQUIRE(bench.ready);
    const usize before = bench.UndoCount();
    const Optional<uint32> cloth = bench.editing.CreateCloth(
        {.lod = 0, .section = 1, .name = "Skirt", .removeFromMesh = true});
    REQUIRE(cloth.HasValue());
    CHECK(cloth.Value() == 0u);
    CHECK(bench.UndoCount() == before + 1);
    CHECK(bench.scene.bodyDoc->History().NextUndoTitle() == "Create Clothing Data from Section");
    CHECK(bench.scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
        if (mesh.clothing.Size() != 1) {
            return false;
        }

        CHECK(NameIs(bench.scene, mesh.clothing[0].name, "Skirt"));
        CHECK(mesh.clothing[0].lods.Size() == 1);
        CHECK(mesh.clothing[0].physicsAsset.Handle().IsNull());
        return mesh.sourceLods[0].clothBindings.IsEmpty();
    }));
    CHECK(bench.Removed(0, 1));
    CHECK(!bench.Removed(0, 0));
    CHECK(bench.window.notices == 0u);

    REQUIRE(bench.Undo());
    CHECK(bench.ClothCount() == 0u);
    CHECK(!bench.Removed(0, 1));
}

// 만들지 못하면 메시도 기록도 그대로이고 알림 하나가 뜬다: 없는 LOD, 없는 섹션, 빈 이름.
TEST(MeshClothCreate_FailureLeavesMesh) {
    EditBench bench(false);
    REQUIRE(bench.ready);
    const usize before = bench.UndoCount();
    const ClothEditing::NewCloth refused[] = {
        {.lod = 3, .section = 0, .name = "Skirt", .removeFromMesh = true},
        {.lod = 0, .section = 9, .name = "Skirt", .removeFromMesh = true},
        {.lod = 0, .section = 0, .name = "", .removeFromMesh = true},
    };
    uint32 notices = 0;
    for (const ClothEditing::NewCloth& settings : refused) {
        CHECK(!bench.editing.CreateCloth(settings).HasValue());
        CHECK(bench.window.notices == ++notices);
        CHECK(bench.window.notice.View() ==
              "The clothing data could not be created from the section.");
    }

    CHECK(bench.UndoCount() == before);
    CHECK(bench.ClothCount() == 0u);
    CHECK(!bench.Removed(0, 0));

    // 명령을 놓은 뒤에는 아무것도 하지 않는다.
    bench.editing.Reset();
    CHECK(!bench.editing.CreateCloth({.name = "Skirt"}).HasValue());
    CHECK(bench.ClothCount() == 0u);
}

// 천 LOD는 끝에 더하거나 있는 LOD를 바꾼다. 다른 천과 바인딩은 그대로다.
TEST(MeshClothCreate_ClothLod) {
    EditBench bench(true);
    REQUIRE(bench.ready);
    const usize before = bench.UndoCount();
    const Optional<uint32> added =
        bench.editing.CreateClothLod({.lod = 0, .section = 0, .cloth = Belt, .clothLod = 1});
    REQUIRE(added.HasValue());
    CHECK(added.Value() == 1u);
    CHECK(bench.UndoCount() == before + 1);
    CHECK(bench.scene.bodyDoc->History().NextUndoTitle() == "Create Clothing LOD from Section");
    CHECK(bench.scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
        return mesh.clothing.Size() == 2 && mesh.clothing[Belt].lods.Size() == 2 &&
               mesh.clothing[Cloak].lods.Size() == 2;
    }));

    // 바꾸기는 LOD 수가 그대로다. Cloak LOD 0의 고정 정점 하나는 새 메시에서 사라지지 않고 새
    // 마스크로 다시 센다.
    const Optional<uint32> replaced = bench.editing.CreateClothLod(
        {.lod = 0, .section = 0, .cloth = Cloak, .clothLod = 0, .removeFromMesh = true});
    REQUIRE(replaced.HasValue());
    CHECK(replaced.Value() == 0u);
    CHECK(bench.Removed(0, 0));
    CHECK(bench.scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
        const Array<ClothingLod>& lods = mesh.clothing[Cloak].lods;
        return lods.Size() == 2 && lods[0].weightMaps.Size() == 1 &&
               lods[0].weightMaps[0].target == ClothWeightTarget::MaxDistance;
    }));

    // 건너뛴 번호와 없는 천은 실패다.
    const usize recorded = bench.UndoCount();
    CHECK(!bench.editing.CreateClothLod({.cloth = Belt, .clothLod = 5}).HasValue());
    CHECK(!bench.editing.CreateClothLod({.cloth = 7}).HasValue());
    CHECK(bench.UndoCount() == recorded);
}

// 마스크를 옮기며 바꾸면 앞 LOD의 마스크가 이름까지 온다. 값이 고른 마스크는 그대로다.
TEST(MeshClothCreate_ClothLodRemapsMasks) {
    EditBench bench(true, true);
    REQUIRE(bench.ready);
    const usize before = bench.UndoCount();
    REQUIRE(bench.editing
                .CreateClothLod(
                    {.lod = 0, .section = 0, .cloth = Cloak, .clothLod = 1, .remapMasks = true})
                .HasValue());
    CHECK(bench.UndoCount() == before + 1);
    CHECK(bench.scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
        const Array<ClothWeightMap>& masks = mesh.clothing[Cloak].lods[1].weightMaps;
        return masks.Size() == 3 && NameIs(bench.scene, masks[0].name, "Reach") &&
               masks[0].enabled && masks[0].target == ClothWeightTarget::MaxDistance &&
               math::Abs(masks[0].values[0] - 5.0f) <= 1.0e-3f &&
               NameIs(bench.scene, masks[1].name, "Spare") && !masks[1].enabled;
    }));
}

// 다른 메시의 천을 복사하면 끝에 더해지고 실행 취소 하나다. 이름이 겹치면 번호가 붙는다. 원본에
// 천이 없으면 기록하지 않고 알린다. 같은 메시와 스킨 메시가 아닌 객체는 실패다.
TEST(MeshClothCreate_CopyFromMesh) {
    EditBench bench(true, true);
    REQUIRE(bench.ready);
    const usize before = bench.UndoCount();
    const Optional<uint32> none = bench.editing.CopyClothFrom(bench.scene.rig);
    REQUIRE(none.HasValue());
    CHECK(none.Value() == 0u && bench.UndoCount() == before && bench.ClothCount() == 2u);
    CHECK(bench.window.notices == 1u && !bench.window.logLink);
    CHECK(bench.window.notice.View() == "The selected skeletal mesh has no clothing data.");

    REQUIRE(AddRigCloth(bench.scene, "Cloak") && AddRigCloth(bench.scene, "Hood"));
    // 두 문서는 실행 취소 기록이 하나라 원본을 고친 것도 센다.
    const usize recorded = bench.UndoCount();
    const Optional<uint32> added = bench.editing.CopyClothFrom(bench.scene.rig);
    REQUIRE(added.HasValue());
    CHECK(added.Value() == 2u && bench.window.notices == 1u);
    CHECK(bench.UndoCount() == recorded + 1);
    CHECK(bench.scene.bodyDoc->History().NextUndoTitle() ==
          "Creating clothing asset from another asset.");
    CHECK(bench.scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
        if (mesh.clothing.Size() != 4) {
            return false;
        }

        const ClothingData& cloth = mesh.clothing[2];
        return NameIs(bench.scene, cloth.name, "Cloak_1") &&
               NameIs(bench.scene, mesh.clothing[3].name, "Hood") && cloth.lods.Size() == 1 &&
               cloth.lodMap.Size() == mesh.sourceLods.Size() &&
               cloth.lods[0].weightMaps.Size() == 1 &&
               NameIs(bench.scene, cloth.lods[0].weightMaps[0].name, "Hem") &&
               cloth.lods[0].weightMaps[0].values[0] == 9.0f;
    }));
    REQUIRE(bench.Undo());
    CHECK(bench.ClothCount() == 2u);

    uint32 notices = bench.window.notices;
    for (const ObjectHandle refused : {bench.scene.body, bench.scene.box, ObjectHandle{}}) {
        CHECK(!bench.editing.CopyClothFrom(refused).HasValue());
        CHECK(bench.window.notices == ++notices);
        CHECK(bench.window.notice.View() ==
              "The clothing data could not be copied from the asset.");
    }

    CHECK(bench.ClothCount() == 2u && bench.UndoCount() == recorded);
}

// 정점 수가 프로젝트 예산보다 많으면 만들고 나서 알린다. 예산이 같거나 0이면 알리지 않는다.
TEST(MeshClothCreate_VertexBudget) {
    EditBench bench(false);
    mesh_cloth_paint_window_test::PaintRig rig({});
    REQUIRE(bench.ready && rig.ready);
    bench.editing.Set(*bench.scene.bodyDoc, bench.scene.commands, bench.scene.body, &bench.window,
                      nullptr, rig.config.Get());
    const auto budget = [&rig](StringView value) noexcept {
        return rig.config
                   ->AddAssignment(config::ConfigLayer::Project, "Test",
                                   "Editor.ClothEditing.lodVertexBudget", value)
                   .IsOk() &&
               rig.config->Sync().IsOk();
    };
    REQUIRE(bench.editing.CreateCloth({.lod = 0, .section = 0, .name = "Off"}).HasValue());
    REQUIRE(budget("3"));
    REQUIRE(bench.editing.CreateCloth({.lod = 0, .section = 0, .name = "Fits"}).HasValue());
    CHECK(bench.window.notices == 0u);

    REQUIRE(budget("2"));
    const StringView expected =
        "This cloth LOD has 1 more vertices than what is budgeted on this project (current=3, "
        "budget=2)";
    REQUIRE(bench.editing.CreateCloth({.lod = 0, .section = 0, .name = "Over"}).HasValue());
    CHECK(bench.window.notices == 1u && bench.window.logLink);
    CHECK(bench.window.notice.View() == expected);
    REQUIRE(bench.editing.CreateClothLod({.lod = 0, .section = 0, .cloth = 0, .clothLod = 1})
                .HasValue());
    CHECK(bench.window.notices == 2u);
    CHECK(bench.window.notice.View() == expected);
    CHECK(bench.ClothCount() == 3u);

    // 만들지 못하면 실패 알림만 있다.
    CHECK(!bench.editing.CreateCloth({.lod = 0, .section = 0, .name = ""}).HasValue());
    CHECK(bench.window.notices == 3u);
    bench.editing.Reset();
}

// 본을 빼며 pose를 굽는 LOD의 천은 패키지를 받은 편집만 만든다. 클립은 만들 때 열고 다시 닫는다.
// 패키지가 없거나 클립을 열 수 없으면 알리고 메시를 그대로 둔다. 굽지 않는 LOD는 그때도 된다.
TEST(MeshClothCreate_BakePoseLod) {
    constexpr uint64 SkeletonId = 7391;
    constexpr uint64 ClipId = 7393;
    constexpr uint64 AbsentId = 7399;
    EditBench bench(false);
    REQUIRE(bench.ready);
    Scene& scene = bench.scene;
    EditorPackageSet& packages = scene.assets.session.Packages();
    REQUIRE(scene.Create("/Game/SK_Body", ObjectTypeIdOf<Skeleton>(), SkeletonId) &&
            scene.Create("/Game/A_Pose", ObjectTypeIdOf<AnimationClip>(), ClipId));
    const ObjectHandle skeleton = RepresentativeOf(packages, SkeletonId);
    const ObjectHandle clip = RepresentativeOf(packages, ClipId);
    const auto fillPackages = [&]() noexcept {
        auto skeletonBorrow = scene.Registry().ResolveForWrite<Skeleton>(scene.Access(), skeleton);
        auto clipBorrow = scene.Registry().ResolveForWrite<AnimationClip>(scene.Access(), clip);
        if (!skeletonBorrow || !clipBorrow) {
            return false;
        }

        auto bones = skeletonBorrow.Value().Get();
        auto value = clipBorrow.Value().Get();
        return bones && value && FillBones(scene, bones.Value()->bones) &&
               bones.Value()->retargetModes.TryPushBack(BoneTranslationRetarget::Animation) &&
               bones.Value()->retargetModes.TryPushBack(BoneTranslationRetarget::Animation) &&
               scene.Registry().SetReference(scene.Access(), clip, value.Value()->skeleton,
                                             skeleton);
    };
    REQUIRE(fillPackages());
    // 저장하고 클립을 닫아 둔다. 스켈레톤은 메시가 가리키므로 열어 둔다.
    const auto save = [&](uint64 id) noexcept {
        auto writing = scene.assets.session.BeginWrite();
        return writing && packages.MarkDirty(FixedId(id)) &&
               packages.Save(FixedId(id), writing.Value().Lock(), EditorSaveOptions{});
    };
    REQUIRE(save(SkeletonId) && save(ClipId) && packages.Close(FixedId(ClipId)));
    constexpr StringView Fields[] = {"sourceLods", "bones", "skeleton"};
    const auto useClip = [&](uint64 id) noexcept {
        return scene.EditBody(Fields, [&](SkeletalMesh& mesh) noexcept {
            mesh.bones.bones.Clear();
            mesh.bones.referencePose.Clear();
            CHECK(FillBones(scene, mesh.bones));
            CHECK(
                scene.Registry().SetReference(scene.Access(), scene.body, mesh.skeleton, skeleton));
            SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
            lod.bonesToRemove.Clear();
            CHECK(lod.bonesToRemove.TryPushBack(mesh.bones.bones[1].name) &&
                  lod.bakePose.TryAssign(FixedId(id), ""));
        });
    };
    REQUIRE(useClip(ClipId));
    const usize before = bench.UndoCount();
    const usize open = packages.Count();
    // 패키지를 받지 않았다.
    CHECK(!bench.editing.CreateCloth({.lod = 1, .section = 0, .name = "Closed"}).HasValue());
    CHECK(bench.window.notices == 1u && bench.UndoCount() == before && bench.ClothCount() == 0u);

    bench.editing.Set(*scene.bodyDoc, scene.commands, scene.body, &bench.window, &packages);
    CHECK(bench.editing.CreateCloth({.lod = 1, .section = 0, .name = "Baked"}).HasValue());
    CHECK(bench.window.notices == 1u && bench.ClothCount() == 1u);
    CHECK(packages.Find(FixedId(ClipId)) == nullptr && packages.Count() == open);

    REQUIRE(useClip(AbsentId));
    CHECK(!bench.editing.CreateCloth({.lod = 1, .section = 0, .name = "Absent"}).HasValue());
    CHECK(bench.window.notices == 2u && bench.ClothCount() == 1u);
    CHECK(bench.editing.CreateCloth({.lod = 0, .section = 0, .name = "Full"}).HasValue());
    CHECK(bench.window.notices == 2u && bench.ClothCount() == 2u);
}

// 새 천 판은 처음 이름을 보이고 Create가 켜져 있다. 누르면 칸의 값이 간다.
TEST(MeshClothCreatePanel_Cloth) {
    CreateBench bench;
    REQUIRE(bench.Show(ClothCreatePanel::Kind::Cloth));
    ClothCreatePanel& panel = *bench.panel;
    REQUIRE(panel.NameBox() != nullptr);
    CHECK(panel.NameBox()->Editor().GetText() == "Body_Clothing");
    CHECK(panel.PhysicsAsset() != nullptr);
    CHECK(panel.TargetCombo() == nullptr);
    CHECK(panel.LodCombo() == nullptr);
    CHECK(panel.RemapParameters() == nullptr);
    CHECK(panel.CreateButton()->IsEnabled());
    CHECK(panel.GetDesiredSize().x >= 300.0f);

    REQUIRE(panel.NameBox()->Editor().SetText("Skirt"));
    bench.Click(*panel.RemoveFromMesh());
    bench.Click(*panel.CreateButton());
    CHECK(bench.created == 1u);
    CHECK(bench.name.View() == "Skirt");
    CHECK(bench.choice.removeFromMesh);
    CHECK(bench.choice.physicsAsset.IsNull());
}

// LOD 판은 천과 LOD를 모두 골라야 만들 수 있다. 다른 천을 고르면 LOD가 비워지고, 같은 천이면
// 그대로다.
TEST(MeshClothCreatePanel_Lod) {
    CreateBench bench;
    REQUIRE(bench.Show(ClothCreatePanel::Kind::Lod));
    ClothCreatePanel& panel = *bench.panel;
    REQUIRE(panel.TargetCombo() != nullptr && panel.LodCombo() != nullptr);
    CHECK(panel.NameBox() == nullptr);
    CHECK(panel.PhysicsAsset() == nullptr);
    CHECK(!panel.LodCombo()->IsEnabled());
    CHECK(!panel.CreateButton()->IsEnabled());
    CHECK(CreateBench::ComboShows(*panel.TargetCombo(), "Select target clothing..."));
    CHECK(CreateBench::ComboShows(*panel.LodCombo(), "Select an Asset"));
    panel.SelectTargetLod(0);
    panel.Create();
    CHECK(bench.created == 0u);

    REQUIRE(bench.Pick(*panel.TargetCombo(), "Cloak"));
    CHECK(CreateBench::ComboShows(*panel.TargetCombo(), "Cloak"));
    CHECK(CreateBench::ComboShows(*panel.LodCombo(), "Select a LOD"));
    CHECK(panel.LodCombo()->IsEnabled());
    CHECK(!panel.CanCreate());
    REQUIRE(bench.Pick(*panel.LodCombo(), "Replace LOD 1"));
    CHECK(CreateBench::ComboShows(*panel.LodCombo(), "LOD 1"));
    CHECK(panel.CreateButton()->IsEnabled());
    panel.SelectTarget(Cloak);
    CHECK(panel.CanCreate());

    REQUIRE(bench.Pick(*panel.TargetCombo(), "Belt"));
    CHECK(!panel.CreateButton()->IsEnabled());
    CHECK(CreateBench::ComboShows(*panel.LodCombo(), "Select a LOD"));
    panel.SelectTargetLod(2);
    CHECK(!panel.CanCreate());
    REQUIRE(bench.Pick(*panel.LodCombo(), "Add LOD 1"));
    REQUIRE(panel.RemapParameters() != nullptr);
    CHECK(panel.RemapParameters()->GetState() == ui::CheckState::Unchecked);
    bench.Click(*panel.CreateButton());
    CHECK(bench.created == 1u);
    CHECK(bench.choice.cloth == Belt);
    CHECK(bench.choice.clothLod == 1u);
    CHECK(!bench.choice.removeFromMesh);
    CHECK(!bench.choice.remapMasks);
    bench.Click(*panel.RemapParameters());
    bench.Click(*panel.CreateButton());
    CHECK(bench.created == 2u);
    CHECK(bench.choice.remapMasks && !bench.choice.removeFromMesh);
}

// 셰이퍼나 받을 곳이 없으면 만들지 않는다.
TEST(MeshClothCreatePanel_NeedsArguments) {
    SystemAllocator allocator;
    ClothCreatePanel::Args args(allocator);
    auto made = ClothCreatePanel::Make(allocator, Move(args));
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
}

} // namespace mesh_cloth_create_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
