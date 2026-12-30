#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Clothing/ClothingState.h"
#include "MeshClothTestSupport.h"

#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>
#include <TestSupport/NFailAllocator.h>

// Clothing 탭의 상태와 편집 명령 시험이다(Docs/Design/MeshEditor 12.5·12.7절 MX4c): 고르기 규칙,
// 문서가 바뀐 뒤의 고르기, 명령마다 값·제목·실행 취소, 기록 없는 편집, 실패와 할당 실패, 저장.
namespace mesh_clothing_state_tests_file {

using namespace mesh_cloth_test;
using editor::ClothingState;
using editor::ClothSnapshot;

namespace {

constexpr uint32 Cloak = 0;
constexpr uint32 Belt = 1;
constexpr uint32 Reach = 0;
constexpr uint32 Spare = 1;
constexpr uint32 Loose = 2;

// 천 둘과 마스크가 있는 Body의 상태다.
struct StateBench {
    explicit StateBench(Allocator* sessionAllocator = nullptr) noexcept
        : scene(sessionAllocator), window(scene.allocator, ""), state(scene.allocator) {
        ready = scene.ready && AddCloths(scene, true) &&
                state
                    .Start({.document = scene.bodyDoc,
                            .commands = &scene.commands,
                            .mesh = scene.body,
                            .window = &window})
                    .IsOk();
        if (ready) {
            state.SetOnChanged(Delegate<void()>::CreateLambda([this]() noexcept { ++changes; }));
        }
    }

    ~StateBench() noexcept {
        state.Release();
    }

    editor::TransactionHistory& History() noexcept {
        return scene.bodyDoc->History();
    }

    bool Undo() noexcept {
        return scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess();
    }

    bool Redo() noexcept {
        return scene.commands.Redo(scene.Header(scene.bodyDoc)).IsSuccess();
    }

    // 고른 번호 셋이 이것인지다.
    bool Picked(uint32 cloth, uint32 lod, uint32 mask) const noexcept {
        return state.ClothIndex() == cloth && state.LodIndex() == lod && state.MaskIndex() == mask;
    }

    // 기록이 하나 늘었고 제목이 title인지다. 센 수를 새로 잡는다.
    bool Recorded(StringView title) noexcept {
        const bool added = History().UndoCount() == records + 1;
        records = History().UndoCount();
        return added && History().NextUndoTitle() == title;
    }

    void MarkRecords() noexcept {
        records = History().UndoCount();
    }

    const ClothSnapshot::Mask& Mask(uint32 lod, uint32 mask) const noexcept {
        return state.Snapshot().cloths[Cloak].lods[lod].masks[mask];
    }

    Scene scene;
    RecordingWindow window;
    ClothingState state;
    usize records = 0;
    uint32 changes = 0;
    bool ready = false;
};

// 사본이 메시의 천과 같은지다.
bool SameCloths(const ClothSnapshot& snapshot, const SkeletalMesh& mesh) noexcept {
    if (snapshot.cloths.Size() != mesh.clothing.Size()) {
        return false;
    }

    for (usize cloth = 0; cloth < mesh.clothing.Size(); ++cloth) {
        const ClothingData& data = mesh.clothing[cloth];
        const ClothSnapshot::Cloth& copy = snapshot.cloths[cloth];
        if (copy.name != data.name || copy.lods.Size() != data.lods.Size()) {
            return false;
        }

        for (usize lod = 0; lod < data.lods.Size(); ++lod) {
            const ClothingLod& source = data.lods[lod];
            const ClothSnapshot::Deformer deformer{
                .useMultipleInfluences = source.useMultipleInfluences,
                .skinningKernelRadius = source.skinningKernelRadius,
                .smoothTransition = source.smoothTransition};
            const Array<ClothSnapshot::Mask>& masks = copy.lods[lod].masks;
            if (!(copy.lods[lod].deformer == deformer) ||
                masks.Size() != source.weightMaps.Size()) {
                return false;
            }

            for (usize mask = 0; mask < masks.Size(); ++mask) {
                const ClothWeightMap& map = source.weightMaps[mask];
                if (masks[mask].name != map.name || masks[mask].target != map.target ||
                    masks[mask].enabled != map.enabled) {
                    return false;
                }
            }
        }
    }

    return true;
}

} // namespace

// 천을 고르면 LOD 0·마스크 0, LOD를 고르면 마스크 0이다. 같은 것을 다시 고르면 알리지 않고, 범위
// 밖은 비우기다. 고르기는 기록되지 않는다.
TEST(MeshClothingState_SelectionRules) {
    StateBench bench;
    REQUIRE(bench.ready);
    ClothingState& state = bench.state;
    const usize before = bench.History().UndoCount();
    CHECK(bench.Picked(ClothingState::None, ClothingState::None, ClothingState::None));
    CHECK(state.SelectedCloth() == nullptr && state.SelectedMask() == nullptr);
    REQUIRE(state.Snapshot().cloths.Size() == 2u);

    state.SelectLod(1);
    state.SelectMask(0);
    CHECK(bench.changes == 0u);

    state.SelectCloth(Cloak);
    CHECK(bench.Picked(Cloak, 0, 0));
    CHECK(bench.changes == 1u);
    state.SelectMask(Loose);
    CHECK(bench.Picked(Cloak, 0, Loose));
    state.SelectCloth(Cloak);
    CHECK(bench.Picked(Cloak, 0, Loose));
    CHECK(bench.changes == 2u);

    state.SelectLod(1);
    CHECK(bench.Picked(Cloak, 1, 0));
    CHECK(NameIs(bench.scene, state.SelectedMask()->name, "Air"));
    state.SelectLod(5);
    CHECK(bench.Picked(Cloak, 1, 0));

    // 마스크가 없는 천이다.
    state.SelectCloth(Belt);
    CHECK(bench.Picked(Belt, 0, ClothingState::None));
    CHECK(state.SelectedLod() != nullptr);
    state.SelectCloth(9);
    CHECK(bench.Picked(ClothingState::None, ClothingState::None, ClothingState::None));
    CHECK(bench.History().UndoCount() == before);

    String name(bench.scene.allocator);
    CHECK(state.NameText(Name{}, name).IsOk() && name.View() == "None");
    CHECK(state.NameText(state.Snapshot().cloths[Belt].name, name).IsOk() && name.View() == "Belt");
}

// 천 명령이다: 이름 바꾸기(공백 자르기·겹친 이름 고유화), 마지막 LOD 지우기, 지우기. 묶인 섹션도
// 함께 고치고 실행 취소로 돌아온다. 고르기는 이름이 바뀐 천을 따라간다.
TEST(MeshClothingState_ClothCommands) {
    StateBench bench;
    REQUIRE(bench.ready);
    ClothingState& state = bench.state;
    REQUIRE(bench.scene.EditBody(ClothFields, [](SkeletalMesh& mesh) noexcept {
        CHECK(mesh.sourceLods[0].clothBindings.TryPushBack(
            {.section = 1, .dataIndex = Cloak, .clothLod = 1}));
        CHECK(mesh.sourceLods[1].clothBindings.TryPushBack(
            {.section = 0, .dataIndex = Belt, .clothLod = 0}));
        mesh.clothing[Cloak].lodMap[0] = 1;
        mesh.clothing[Belt].lodMap[1] = 0;
    }));
    bench.MarkRecords();
    state.SelectCloth(Cloak);
    state.SelectLod(1);

    CHECK(state.Editing().RenameCloth(Cloak, "  Cape "));
    CHECK(bench.Recorded("Rename Clothing Data."));
    CHECK(NameIs(bench.scene, state.Snapshot().cloths[Cloak].name, "Cape"));
    CHECK(bench.Picked(Cloak, 1, 0));
    CHECK(state.Editing().RenameCloth(Cloak, "Belt"));
    CHECK(bench.Recorded("Rename Clothing Data."));
    CHECK(!NameIs(bench.scene, state.Snapshot().cloths[Cloak].name, "Belt"));
    CHECK(!(state.Snapshot().cloths[Cloak].name == state.Snapshot().cloths[Belt].name));
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(NameIs(bench.scene, state.Snapshot().cloths[Cloak].name, "Cloak"));
    CHECK(bench.Picked(Cloak, 1, 0));

    // 마지막 LOD를 지우면 그 LOD의 묶음도 없어지고 고른 LOD가 줄어든다.
    bench.MarkRecords();
    CHECK(state.Editing().DeleteLastLod(Cloak));
    CHECK(bench.Recorded("Delete the last Clothing Data LOD."));
    CHECK(state.Snapshot().cloths[Cloak].lods.Size() == 1u);
    CHECK(bench.Picked(Cloak, 0, 0));
    CHECK(bench.scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.sourceLods[0].clothBindings.IsEmpty() &&
               mesh.clothing[Cloak].lodMap[0] == ClothNoLod;
    }));
    REQUIRE(bench.Undo());
    CHECK(state.Snapshot().cloths[Cloak].lods.Size() == 2u);
    CHECK(bench.scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.sourceLods[0].clothBindings.Size() == 1 && mesh.clothing[Cloak].lodMap[0] == 1;
    }));

    // 앞 천을 지우면 뒤 천의 번호와 묶음이 당겨진다. 고른 뒤 천은 이름으로 따라간다.
    state.SelectCloth(Belt);
    bench.MarkRecords();
    CHECK(state.Editing().DeleteCloth(Cloak));
    CHECK(bench.Recorded("Delete Clothing Data."));
    REQUIRE(state.Snapshot().cloths.Size() == 1u);
    CHECK(bench.Picked(0, 0, ClothingState::None));
    CHECK(NameIs(bench.scene, state.SelectedCloth()->name, "Belt"));
    CHECK(bench.scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.sourceLods[0].clothBindings.IsEmpty() &&
               mesh.sourceLods[1].clothBindings.Size() == 1 &&
               mesh.sourceLods[1].clothBindings[0].dataIndex == 0;
    }));
    REQUIRE(bench.Undo());
    CHECK(bench.Picked(Belt, 0, ClothingState::None));

    // 고른 천을 지우면 비운다. 실행 취소는 다시 고르지 않는다.
    CHECK(state.Editing().DeleteCloth(Belt));
    CHECK(bench.Picked(ClothingState::None, ClothingState::None, ClothingState::None));
    REQUIRE(bench.Undo());
    CHECK(state.Snapshot().cloths.Size() == 2u);
    CHECK(state.SelectedCloth() == nullptr);
    CHECK(bench.window.notices == 0u);
}

// 마스크 명령이다. 켜면 대상이 같은 다른 마스크가 꺼지고, 대상을 None으로 바꾸면 꺼진다.
TEST(MeshClothingState_MaskCommands) {
    StateBench bench;
    REQUIRE(bench.ready);
    ClothingState& state = bench.state;
    state.SelectCloth(Cloak);
    bench.MarkRecords();

    CHECK(state.Editing().SetMaskEnabled(Cloak, 0, Spare, true));
    CHECK(bench.Recorded("Enable Mask"));
    CHECK(bench.Mask(0, Spare).enabled && !bench.Mask(0, Reach).enabled);
    REQUIRE(bench.Undo());
    CHECK(!bench.Mask(0, Spare).enabled && bench.Mask(0, Reach).enabled);

    bench.MarkRecords();
    CHECK(state.Editing().SetMaskTarget(Cloak, 0, Loose, ClothWeightTarget::Drag));
    CHECK(bench.Recorded("Set clothing parameter mask target."));
    CHECK(bench.Mask(0, Loose).target == ClothWeightTarget::Drag);
    CHECK(state.Editing().SetMaskTarget(Cloak, 0, Reach, ClothWeightTarget::None));
    CHECK(bench.Recorded("Set clothing parameter mask target."));
    CHECK(bench.Mask(0, Reach).target == ClothWeightTarget::None && !bench.Mask(0, Reach).enabled);
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(bench.Mask(0, Reach).target == ClothWeightTarget::MaxDistance);
    CHECK(bench.Mask(0, Reach).enabled);

    // 마스크 이름은 자르지 않고 겹쳐도 된다.
    bench.MarkRecords();
    CHECK(state.Editing().RenameMask(Cloak, 0, Loose, " Reach"));
    CHECK(bench.Recorded("Rename Mask"));
    CHECK(NameIs(bench.scene, bench.Mask(0, Loose).name, " Reach"));

    const auto valueOf = [&bench](uint32 mask) noexcept {
        float value = -1.0f;
        CHECK(bench.scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            value = mesh.clothing[Cloak].lods[0].weightMaps[mask].values[2];
            return true;
        }));
        return value;
    };
    CHECK(state.Editing().CopyMask(Cloak, 0, Spare, Loose));
    CHECK(bench.Recorded("Copy Mask."));
    CHECK(valueOf(Loose) == 7.0f);
    REQUIRE(bench.Undo());
    CHECK(valueOf(Loose) == 0.0f);

    bench.MarkRecords();
    const Optional<uint32> added = state.Editing().AddMask(Cloak, 0);
    REQUIRE(added);
    CHECK(*added == 3u);
    CHECK(bench.Recorded("Add a Mask"));
    CHECK(NameIs(bench.scene, bench.Mask(0, 3).name, "New Mask"));
    CHECK(bench.Mask(0, 3).target == ClothWeightTarget::None && !bench.Mask(0, 3).enabled);
    CHECK(valueOf(3) == 0.0f);

    // 끝 마스크를 고른 채 지우면 남은 끝을 고른다.
    state.SelectMask(3);
    CHECK(state.Editing().DeleteMask(Cloak, 0, 3));
    CHECK(bench.Recorded("Delete clothing parameter mask."));
    CHECK(bench.Picked(Cloak, 0, Loose));

    CHECK(state.Editing().SetDeformer(
        Cloak, 1,
        {.useMultipleInfluences = true, .skinningKernelRadius = 25.0f, .smoothTransition = true}));
    CHECK(bench.Recorded("Set Mesh Proxy Deformer"));
    CHECK(bench.scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        const Array<ClothingLod>& lods = mesh.clothing[Cloak].lods;
        return lods[1].useMultipleInfluences && lods[1].skinningKernelRadius == 25.0f &&
               lods[1].smoothTransition && !lods[0].useMultipleInfluences;
    }));
    REQUIRE(bench.Undo());
    CHECK(!state.Snapshot().cloths[Cloak].lods[1].deformer.useMultipleInfluences);
    REQUIRE(bench.Redo());
    CHECK(state.Snapshot().cloths[Cloak].lods[1].deformer.skinningKernelRadius == 25.0f);
    CHECK(bench.window.notices == 0u);
}

// 값이 그대로면 기록이 없다. 할 수 없는 편집은 메시를 두고 Warning과 알림 하나다.
TEST(MeshClothingState_UnchangedAndFailures) {
    StateBench bench;
    REQUIRE(bench.ready);
    editor::ClothEditing& editing = bench.state.Editing();
    const usize before = bench.History().UndoCount();
    CHECK(editing.RenameCloth(Cloak, " Cloak "));
    CHECK(editing.RenameMask(Cloak, 0, Reach, "Reach"));
    CHECK(editing.SetMaskEnabled(Cloak, 0, Reach, true));
    CHECK(editing.SetMaskTarget(Cloak, 0, Reach, ClothWeightTarget::MaxDistance));
    CHECK(editing.SetDeformer(Cloak, 0, bench.state.Snapshot().cloths[Cloak].lods[0].deformer));
    CHECK(bench.History().UndoCount() == before);
    CHECK(bench.window.notices == 0u);
    // 값이 이미 같은 마스크를 베끼면 기록이 없다.
    CHECK(editing.CopyMask(Cloak, 0, Spare, Loose));
    CHECK(bench.History().UndoCount() == before + 1);
    CHECK(editing.CopyMask(Cloak, 0, Spare, Loose));
    CHECK(bench.History().UndoCount() == before + 1);
    REQUIRE(bench.Undo());

    WarningCapture warnings;
    uint32 failures = 0;
    const auto fails = [&](bool edited) noexcept {
        ++failures;
        return !edited && warnings.Take() == 1u && bench.window.notices == failures &&
               bench.window.logLink && bench.History().UndoCount() == before;
    };
    CHECK(fails(editing.RenameCloth(Cloak, "  ")));
    CHECK(fails(editing.RenameCloth(Cloak, "None")));
    CHECK(fails(editing.RenameMask(Cloak, 0, Reach, "")));
    CHECK(fails(editing.RenameMask(Cloak, 0, Reach, "None")));
    CHECK(fails(editing.SetMaskEnabled(Cloak, 0, Loose, true)));
    CHECK(fails(editing.DeleteLastLod(Belt)));
    CHECK(fails(editing.DeleteCloth(5)));
    CHECK(fails(editing.AddMask(Cloak, 2).HasValue()));
    CHECK(fails(editing.CopyMask(Cloak, 0, 0, 9)));
    CHECK(fails(editing.SetDeformer(Belt, 1, {})));
    CHECK(bench.window.notice.View() == "The clothing data could not be changed.");

    bench.scene.bodyDoc->SetReadOnly(true);
    CHECK(!bench.state.CanEdit());
    CHECK(fails(editing.DeleteCloth(Cloak)));
    CHECK(bench.state.Snapshot().cloths.Size() == 2u);
    bench.scene.bodyDoc->SetReadOnly(false);

    // 놓은 뒤에는 아무것도 하지 않는다.
    bench.state.Release();
    CHECK(!bench.state.CanEdit());
    CHECK(!editing.DeleteCloth(Cloak));
    CHECK(bench.state.Snapshot().cloths.IsEmpty());
    CHECK(bench.History().UndoCount() == before);
}

// 다른 화면이 문서를 바꾼 뒤의 고르기다: 자리가 바뀐 천은 이름으로, 이름만 바뀐 천은 번호로 찾고,
// 이름과 수가 함께 바뀌면 비운다. LOD와 마스크는 남은 수로 줄인다.
TEST(MeshClothingState_OutsideChanges) {
    StateBench bench;
    REQUIRE(bench.ready);
    ClothingState& state = bench.state;
    Scene& scene = bench.scene;
    state.SelectCloth(Belt);
    const uint64 generation = state.Generation();
    REQUIRE(scene.EditBody(ClothFields, [&](SkeletalMesh& mesh) noexcept {
        const Name first = mesh.clothing[Cloak].name;
        mesh.clothing[Cloak].name = mesh.clothing[Belt].name;
        mesh.clothing[Belt].name = first;
    }));
    CHECK(state.Generation() > generation);
    CHECK(bench.Picked(Cloak, 0, ClothingState::None));
    CHECK(NameIs(scene, state.SelectedCloth()->name, "Belt"));

    REQUIRE(scene.EditBody(ClothFields, [&](SkeletalMesh& mesh) noexcept {
        mesh.clothing[Cloak].name = scene.Intern("Sash");
    }));
    CHECK(bench.Picked(Cloak, 0, ClothingState::None));
    CHECK(NameIs(scene, state.SelectedCloth()->name, "Sash"));

    state.SelectLod(1);
    REQUIRE(scene.EditBody(ClothFields, [&](SkeletalMesh& mesh) noexcept {
        CHECK(mesh.clothing[Cloak].lods.TryPopBack());
    }));
    CHECK(bench.Picked(Cloak, 0, 0));
    state.SelectMask(Loose);
    REQUIRE(scene.EditBody(ClothFields, [&](SkeletalMesh& mesh) noexcept {
        CHECK(mesh.clothing[Cloak].lods[0].weightMaps.TryPopBack());
    }));
    CHECK(bench.Picked(Cloak, 0, Spare));

    REQUIRE(scene.EditBody(ClothFields, [&](SkeletalMesh& mesh) noexcept {
        mesh.clothing[Cloak].name = scene.Intern("Scarf");
        CHECK(scene.Registry().AddElement(scene.Access(), scene.body, mesh.clothing));
        mesh.clothing[2].name = scene.Intern("Hood");
        CHECK(mesh.clothing[2].lods.TryPushBack(MakeClothLod(scene.allocator, 0)));
    }));
    CHECK(bench.Picked(ClothingState::None, ClothingState::None, ClothingState::None));
    CHECK(state.Snapshot().cloths.Size() == 3u);
}

// 저장하고 다시 열어도 고친 값 그대로다.
TEST(MeshClothingState_SaveAndReload) {
    StateBench bench;
    REQUIRE(bench.ready);
    editor::ClothEditing& editing = bench.state.Editing();
    REQUIRE(editing.RenameCloth(Cloak, "Cape"));
    REQUIRE(editing.SetMaskTarget(Cloak, 0, Loose, ClothWeightTarget::Lift));
    REQUIRE(editing.SetMaskEnabled(Cloak, 0, Loose, true));
    REQUIRE(editing.AddMask(Belt, 0));
    REQUIRE(editing.DeleteLastLod(Cloak));
    REQUIRE(editing.SetDeformer(Belt, 0,
                                {.useMultipleInfluences = true, .skinningKernelRadius = 12.0f}));
    bench.state.Release();

    Scene& scene = bench.scene;
    {
        auto scope = scene.assets.session.BeginWrite();
        REQUIRE(scope);
        REQUIRE(scene.editing->Save(FixedId(BodyId), scope.Value().Lock()));
    }

    REQUIRE(scene.editing->CloseDocument(*scene.bodyDoc));
    REQUIRE(scene.editing->ClosePackage(FixedId(BodyId), false));
    REQUIRE(scene.assets.session.Packages().Open(FixedId(BodyId)));
    scene.body = RepresentativeOf(scene.assets.session.Packages(), BodyId);
    CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
        if (mesh.clothing.Size() != 2 || mesh.clothing[Cloak].lods.Size() != 1 ||
            mesh.clothing[Belt].lods[0].weightMaps.Size() != 1) {
            return false;
        }

        const Array<ClothWeightMap>& masks = mesh.clothing[Cloak].lods[0].weightMaps;
        const ClothingLod& belt = mesh.clothing[Belt].lods[0];
        return NameIs(scene, mesh.clothing[Cloak].name, "Cape") && masks.Size() == 3 &&
               masks[Loose].target == ClothWeightTarget::Lift && masks[Loose].enabled &&
               masks[Spare].values[1] == 7.0f && belt.useMultipleInfluences &&
               belt.skinningKernelRadius == 12.0f && belt.weightMaps[0].values.Size() == 3;
    }));
}

// 편집하는 동안의 할당이 하나씩 실패하면 메시는 그대로이고 기록도 없다. 성공하면 기록이 하나이고
// 실행 취소로 돌아온다. 어느 때나 상태의 사본은 메시와 같고 고른 것이 남는다.
TEST(MeshClothingState_AllocationFailures) {
    using ClothEdit = bool (*)(editor::ClothEditing&) noexcept;
    const ClothEdit edits[] = {
        [](editor::ClothEditing& editing) noexcept { return editing.AddMask(Cloak, 0).HasValue(); },
        [](editor::ClothEditing& editing) noexcept { return editing.DeleteMask(Cloak, 0, Reach); },
        [](editor::ClothEditing& editing) noexcept {
            return editing.RenameMask(Cloak, 0, Loose, "Hem");
        },
        [](editor::ClothEditing& editing) noexcept {
            return editing.SetMaskTarget(Cloak, 0, Loose, ClothWeightTarget::Lift);
        },
        [](editor::ClothEditing& editing) noexcept {
            return editing.SetMaskEnabled(Cloak, 0, Spare, true);
        },
        [](editor::ClothEditing& editing) noexcept {
            return editing.CopyMask(Cloak, 0, Spare, Loose);
        },
        [](editor::ClothEditing& editing) noexcept { return editing.RenameCloth(Cloak, "Cape"); },
        [](editor::ClothEditing& editing) noexcept { return editing.DeleteLastLod(Cloak); },
        [](editor::ClothEditing& editing) noexcept { return editing.DeleteCloth(Belt); },
        [](editor::ClothEditing& editing) noexcept {
            return editing.SetDeformer(Cloak, 0, {.skinningKernelRadius = 12.0f});
        },
    };
    SystemAllocator system;
    test::NFailAllocator failing(system);
    StateBench bench(&failing);
    REQUIRE(bench.ready);
    ClothingState& state = bench.state;
    state.SelectCloth(Cloak);
    ClothSnapshot before(bench.scene.allocator);
    REQUIRE(state.Editing().Read(before));
    // 사본에 없는 마스크 값은 베끼기의 대상으로 본다.
    const auto meshIs = [&bench](const ClothSnapshot& expected, float loose) noexcept {
        return bench.scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            return SameCloths(expected, mesh) &&
                   mesh.clothing[Cloak].lods[0].weightMaps[Loose].values[0] == loose;
        });
    };
    WarningCapture warnings;
    for (const ClothEdit edit : edits) {
        bool done = false;
        uint32 failed = 0;
        for (uint64 attempt = 1; !done && attempt < 400; ++attempt) {
            const usize records = bench.History().UndoCount();
            failing.FailOnAttempt(attempt);
            done = edit(state.Editing());
            failing.DisableFailure();
            CHECK(bench.History().UndoCount() == records + (done ? 1 : 0));
            CHECK(bench.scene.ReadBody([&state](const SkeletalMesh& mesh) noexcept {
                return SameCloths(state.Snapshot(), mesh);
            }));
            CHECK(state.ClothIndex() == Cloak && state.LodIndex() == 0u);
            if (done) {
                REQUIRE(bench.Undo());
            } else {
                ++failed;
            }

            CHECK(meshIs(before, 0.0f));
        }

        CHECK(done);
        CHECK(failed != 0u);
    }
}

} // namespace mesh_clothing_state_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
