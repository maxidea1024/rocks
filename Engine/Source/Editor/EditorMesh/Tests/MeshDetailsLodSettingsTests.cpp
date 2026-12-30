#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/SkeletalMeshLodSettingsKind.h"
#include "MeshDetailsSkeletalLodTestSupport.h"

#include <Base/InitializerList.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.h>
#include <UiCore/ThemeColors.h>

// 스킨 메시의 LOD 설정 에셋 시험이다(Docs/Design/MeshAnimationAssets 6.9.5절): 지정과 지우기, 잠긴
// 행, 에셋 편집 따라가기, 열 때 낡은 값, 새 에셋, LOD 수와 지우기, 떨어진 천, 에셋 종류. Body
// 메시의 LOD는 MeshDetailsSkeletalLodTests.cpp에 있다.
namespace mesh_details_lod_settings_tests_file {

using namespace mesh_details_test;

namespace {

constexpr uint64 SharedId = 7401;
constexpr StringView SharedPath = "/Game/SharedLods";
constexpr StringView AssetRow = "LODSettingsAsset";
constexpr StringView GenerateText = "Generate Asset...";

// LOD 하나의 preset 값이다.
struct PresetValues {
    float percentTriangles = 1.0f;
    float screenSize = 1.0f;
    int32 baseLod = 0;
};

// 열린 LOD 설정 에셋이다.
struct SharedLods {
    SharedLods(Scene& scene, Span<const PresetValues> presets) noexcept : scene(scene) {
        if (!scene.ready ||
            !scene.Create(SharedPath, ObjectTypeIdOf<SkeletalMeshLodSettings>(), SharedId)) {
            return;
        }

        auto opened = scene.editing->OpenDocument(FixedId(SharedId));
        asset = RepresentativeOf(scene.assets.session.Packages(), SharedId);
        if (!opened || asset.IsNull()) {
            return;
        }

        document = opened.Value();
        ready = SetPresets(presets, 1);
    }

    // 에셋의 LOD와 최소 LOD를 편집 한 번으로 바꾼다.
    bool SetPresets(Span<const PresetValues> presets, int32 minLod) noexcept {
        const StringView fields[] = {"lods", "minLod"};
        bool made = true;
        return scene.EditMesh<SkeletalMeshLodSettings>(
                   document, asset, fields,
                   [&](SkeletalMeshLodSettings& settings) noexcept {
                       settings.lods.Clear();
                       settings.minLod.defaultValue = minLod;
                       for (const PresetValues& values : presets) {
                           SkeletalMeshLodPreset preset(settings.lods.GetAllocator());
                           preset.screenSize.defaultValue = values.screenSize;
                           preset.reduction.percentTriangles = values.percentTriangles;
                           preset.reduction.baseLod = values.baseLod;
                           made = made && settings.lods.TryPushBack(Move(preset)).IsOk();
                       }
                   }) &&
               made;
    }

    // 편집기 밖에서 메시에 참조만 쓴다. 값은 그대로라 메시가 낡는다.
    bool AssignOnly() noexcept {
        const StringView fields[] = {"lodSettings"};
        bool set = false;
        return scene.EditBody(fields, [&](SkeletalMesh& mesh) noexcept {
            set = scene.Registry()
                      .SetReference(scene.Access(), scene.body, mesh.lodSettings, asset)
                      .IsOk();
        }) && set;
    }

    Scene& scene;
    AssetDocument* document = nullptr;
    ObjectHandle asset;
    bool ready = false;
};

// LOD 0은 그대로 두고 LOD 1은 제 원본을 4분의 1로 줄인다.
constexpr PresetValues TwoLods[] = {{1.0f, 1.0f, 0}, {0.25f, 0.4f, 1}};

struct Stored {
    float percentTriangles = 0;
    float screenSize = 0;
    int32 minLod = 0;

    bool operator==(const Stored&) const noexcept = default;
};

// LOD lod의 저장된 값이다.
Stored StoredOf(Scene& scene, usize lod) noexcept {
    Stored stored;
    CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
        if (lod >= mesh.sourceLods.Size()) {
            return false;
        }

        stored = {.percentTriangles = mesh.sourceLods[lod].reduction.percentTriangles,
                  .screenSize = mesh.sourceLods[lod].screenSize.defaultValue,
                  .minLod = mesh.minLod.defaultValue};
        return true;
    }));
    return stored;
}

bool IsBodyDirty(Scene& scene) noexcept {
    const EditorPackageInfo* info = scene.assets.session.Packages().Find(FixedId(BodyId));
    return info != nullptr && info->dirty;
}

// 새 에셋의 경로를 묻는 자리를 대신한다.
struct PathQuestion {
    PathQuestion(Scene& scene, Details& details) noexcept
        : folder(scene.allocator), name(scene.allocator), layout(details.layout) {
        layout->SetLodSettingsPathHook(
            MeshDetailsLayout::LodSettingsPathHook::CreateRaw(this, &PathQuestion::Ask));
    }

    ~PathQuestion() noexcept {
        layout->SetLodSettingsPathHook({});
    }

    void Ask(StringView askedFolder, StringView askedName,
             MeshDetailsLayout::LodSettingsPathReply&& reply) noexcept {
        ++asked;
        CHECK(folder.TryAssign(askedFolder) && name.TryAssign(askedName));
        pending = Move(reply);
    }

    void Answer(StringView path) noexcept {
        MeshDetailsLayout::LodSettingsPathReply call = Move(pending);
        pending = {};
        call.ExecuteIfBound(path);
    }

    String folder;
    String name;
    SharedPtr<MeshDetailsLayout> layout;
    MeshDetailsLayout::LodSettingsPathReply pending{};
    uint32 asked = 0;
};

} // namespace

// 지정은 참조와 값을 함께 쓰고 실행 취소 하나다. 지우면 값이 남는다. 같은 값은 기록하지 않는다.
TEST(MeshDetailsLodSettings_AssignAndClear) {
    Scene scene;
    SharedLods shared(scene, TwoLods);
    REQUIRE(shared.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    const Stored before = StoredOf(scene, 1);
    const Stored last = StoredOf(scene, 2);
    const Stored applied{.percentTriangles = 0.25f, .screenSize = 0.4f, .minLod = 1};
    const usize undos = details.History().UndoCount();
    details.layout->SetLodSettings(shared.asset);
    CHECK(details.layout->LodSettingsAsset() == shared.asset);
    CHECK(StoredOf(scene, 1) == applied);
    // 에셋에 없는 LOD는 그대로다(minLod는 메시 하나에 하나다).
    CHECK(StoredOf(scene, 2).percentTriangles == last.percentTriangles &&
          StoredOf(scene, 2).screenSize == last.screenSize);
    CHECK(details.History().UndoCount() == undos + 1 &&
          details.History().NextUndoTitle() == StringView("Set LOD Settings"));
    details.layout->SetLodSettings(shared.asset);
    CHECK(details.History().UndoCount() == undos + 1);

    REQUIRE(details.Undo());
    CHECK(details.layout->LodSettingsAsset().IsNull() && StoredOf(scene, 1) == before);
    REQUIRE(details.Redo());
    CHECK(details.layout->LodSettingsAsset() == shared.asset && StoredOf(scene, 1) == applied);

    details.layout->SetLodSettings(ObjectHandle{});
    CHECK(details.layout->LodSettingsAsset().IsNull() && StoredOf(scene, 1) == applied);
    CHECK(details.History().UndoCount() == undos + 2);

    WarningCapture logs;
    scene.bodyDoc->SetReadOnly(true);
    CHECK(!details.RowEnabled(details.SettingsKey(AssetRow)));
    details.layout->SetLodSettings(shared.asset);
    CHECK(details.layout->LodSettingsAsset().IsNull() && logs.Take() == 1u);
    scene.bodyDoc->SetReadOnly(false);
}

// 에셋이 정하는 LOD의 행은 꺼지고 모으기도 거절한다. bakePoseOverride와 에셋에 없는 LOD는 고칠 수
// 있다. 에셋의 LOD 수가 바뀌면 꺼짐도 바뀌고, 잠긴 LOD에 모아 둔 값은 버린다.
TEST(MeshDetailsLodSettings_LocksRows) {
    Scene scene;
    SharedLods shared(scene, TwoLods);
    REQUIRE(shared.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    CHECK(details.RowEnabled(details.KeyOf(1, "LODInfo/ScreenSize")) &&
          details.RowEnabled(details.SettingsKey("MinLOD")));
    details.layout->SetLodSettings(shared.asset);
    details.view->FlushPending();
    for (const StringView row :
         {"ScreenSize", "LodHysteresis", "BonesToPrioritize", "SectionsToPrioritize",
          "WeightOfPrioritization", "BakePose", "BonesToRemove"}) {
        StringBuilder<> path(scene.allocator);
        REQUIRE(path.TryAppendFormat("LODInfo/{}", row));
        CHECK(!details.RowEnabled(details.KeyOf(1, path.View())));
        CHECK(details.RowEnabled(details.KeyOf(2, path.View())));
    }

    CHECK(details.RowEnabled(details.KeyOf(1, "LODInfo/BakePoseOverride")));
    CHECK(!details.RowEnabled(details.ReductionKey(1, "percentTriangles")) &&
          details.RowEnabled(details.ReductionKey(2, "percentTriangles")));
    CHECK(!details.RowEnabled(details.SettingsKey("MinLOD")) &&
          details.RowEnabled(details.SettingsKey(AssetRow)));

    WarningCapture logs;
    CHECK(!details.StagePercent(1, 0.1f) && logs.Take() == 1u);
    REQUIRE(details.StagePercent(2, 0.1f));
    const PresetValues three[] = {TwoLods[0], TwoLods[1], {0.125f, 0.2f, 0}};
    REQUIRE(shared.SetPresets(three, 0));
    details.view->FlushPending();
    CHECK(!details.layout->IsReductionStaged(2) && logs.Take() == 1u);
    CHECK(!details.RowEnabled(details.ReductionKey(2, "percentTriangles")));
    CHECK(StoredOf(scene, 2).percentTriangles == 0.125f && StoredOf(scene, 2).minLod == 0);

    // LOD를 빼면 값은 남고 다시 고칠 수 있다.
    REQUIRE(shared.SetPresets(TwoLods, 0));
    details.view->FlushPending();
    CHECK(details.RowEnabled(details.ReductionKey(2, "percentTriangles")));
    CHECK(StoredOf(scene, 2).percentTriangles == 0.125f);
    CHECK(details.StagePercent(2, 0.1f) && logs.Take() == 0u);
}

// 메시의 값과 같은 preset이 더해져 잠긴 LOD도 모아 둔 값을 버린다.
TEST(MeshDetailsLodSettings_DropsStagedWithoutMeshChange) {
    Scene scene;
    const PresetValues three[] = {TwoLods[0], TwoLods[1], {0.125f, 0.2f, 0}};
    SharedLods shared(scene, three);
    REQUIRE(shared.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    details.layout->SetLodSettings(shared.asset);
    REQUIRE(shared.SetPresets(TwoLods, 1));
    REQUIRE(details.StagePercent(2, 0.1f));
    WarningCapture logs;
    REQUIRE(shared.SetPresets(three, 1));
    CHECK(!details.layout->IsReductionStaged(2) && logs.Take() == 1u);
    CHECK(!details.layout->IsApplyNeeded());
}

// 에셋을 고치거나 실행 취소하면 메시가 따라간다. 메시의 기록은 늘지 않고 다시 실행도 남는다.
TEST(MeshDetailsLodSettings_FollowsAsset) {
    Scene scene;
    SharedLods shared(scene, TwoLods);
    REQUIRE(shared.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    details.layout->SetLodSettings(shared.asset);
    const usize undos = details.History().UndoCount();
    const PresetValues changed[] = {TwoLods[0], {0.125f, 0.3f, 1}};
    REQUIRE(shared.SetPresets(changed, 2));
    const Stored after{.percentTriangles = 0.125f, .screenSize = 0.3f, .minLod = 2};
    CHECK(StoredOf(scene, 1) == after && IsBodyDirty(scene));
    CHECK(details.History().UndoCount() == undos + 1);

    REQUIRE(details.Undo());
    const Stored before{.percentTriangles = 0.25f, .screenSize = 0.4f, .minLod = 1};
    CHECK(StoredOf(scene, 1) == before);
    REQUIRE(details.Redo());
    CHECK(StoredOf(scene, 1) == after);

    // 메시의 값을 직접 고쳐도 에셋의 값으로 돌아간다.
    REQUIRE(scene.EditBody(SkeletalLodFields, [](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[1].screenSize.defaultValue = 0.9f;
    }));
    CHECK(StoredOf(scene, 1) == after);

    // 지운 뒤에는 따라가지 않는다.
    details.layout->SetLodSettings(ObjectHandle{});
    REQUIRE(shared.SetPresets(TwoLods, 1));
    CHECK(StoredOf(scene, 1) == after);
}

// 열 때 메시가 낡았으면 기록 없이 맞춘다. 읽기 전용이면 그대로 둔다.
TEST(MeshDetailsLodSettings_StaleAtOpen) {
    Scene scene;
    SharedLods shared(scene, TwoLods);
    REQUIRE(shared.ready && shared.AssignOnly());
    const Stored before = StoredOf(scene, 1);
    CHECK(before.percentTriangles == 0.5f);
    const usize undos = scene.bodyDoc->History().UndoCount();
    scene.bodyDoc->SetReadOnly(true);
    {
        SkeletalLods details(scene);
        REQUIRE(details.ready);
        CHECK(StoredOf(scene, 1) == before);
    }

    scene.bodyDoc->SetReadOnly(false);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    CHECK(StoredOf(scene, 1).percentTriangles == 0.25f);
    CHECK(!details.RowEnabled(details.ReductionKey(1, "percentTriangles")));
    CHECK(details.History().UndoCount() == undos);
}

// Generate Asset...: 메시의 값으로 에셋을 만들어 지정한다. 메시의 값은 그대로다. 이미 쓰는 경로면
// 아무것도 만들지 않는다.
TEST(MeshDetailsLodSettings_GeneratesAsset) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    PathQuestion question(scene, details);
    SharedPtr<ui::Element> cell = details.Cell(details.SettingsKey(AssetRow));
    ui::Button* const generate = FindButton(cell, GenerateText);
    REQUIRE(generate != nullptr && generate->IsEnabled());
    CHECK(TipShows(generate, "Save the current LOD settings to a new asset and use it"));
    const Stored before = StoredOf(scene, 2);
    Press(*generate);
    REQUIRE(question.asked == 1u);
    CHECK(question.folder.View() == "/Game" && question.name.View() == "Body_LODSettings");
    question.Answer("/Game/Body_LODSettings");
    const ObjectHandle made = details.layout->LodSettingsAsset();
    REQUIRE(!made.IsNull());
    CHECK(scene.ReadMesh<SkeletalMeshLodSettings>(
        made, [&before](const SkeletalMeshLodSettings& settings) noexcept {
            return settings.lods.Size() == 3 &&
                   settings.lods[2].reduction.percentTriangles == before.percentTriangles &&
                   settings.minLod.defaultValue == before.minLod;
        }));
    CHECK(StoredOf(scene, 2) == before);

    WarningCapture logs;
    details.layout->GenerateLodSettings();
    REQUIRE(question.asked == 2u);
    question.Answer("/Game/Body_LODSettings");
    CHECK(details.layout->LodSettingsAsset() == made && logs.Take() == 1u);

    // 읽기 전용이면 묻지 않는다.
    scene.bodyDoc->SetReadOnly(true);
    details.layout->GenerateLodSettings();
    CHECK(question.asked == 2u && logs.Take() == 1u);
    scene.bodyDoc->SetReadOnly(false);
}

// LOD를 더하면 새 LOD도 에셋의 값을 받는다.
TEST(MeshDetailsLodSettings_AddedLodTakesPreset) {
    Scene scene;
    const PresetValues four[] = {TwoLods[0], TwoLods[1], {0.125f, 0.2f, 0}, {0.03f, 0.05f, 0}};
    SharedLods shared(scene, four);
    REQUIRE(shared.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    details.layout->SetLodSettings(shared.asset);
    REQUIRE(details.layout->StageLodCount(4) && details.layout->ApplyChanges());
    REQUIRE(details.LodsInMesh() == 4u);
    // 앞 LOD의 값에서 정한 것(0.0625, 0.1)이 아니다.
    CHECK(StoredOf(scene, 3).percentTriangles == 0.03f && StoredOf(scene, 3).screenSize == 0.05f);
    REQUIRE(details.Undo());
    CHECK(details.LodsInMesh() == 3u);
}

// 에셋이 정하는 LOD를 지우면 뒤 LOD가 그 번호의 값을 받으므로 물음이 그것을 알린다.
TEST(MeshDetailsLodSettings_RemovalQuestion) {
    Scene scene;
    SharedLods shared(scene, TwoLods);
    REQUIRE(shared.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    details.layout->SetLodSettings(shared.asset);
    RemoveQuestion question(details);
    details.layout->RemoveLod(2);
    CHECK(ShowsAs(question.shown, "Are you sure you want to remove LOD 2 from Body?"));
    question.Answer(false);
    details.layout->RemoveLod(1);
    REQUIRE(question.asked == 2u);
    CHECK(ShowsAs(question.shown,
                  "The LOD settings asset 'SharedLods' sets the values of the LODs after LOD 1. "
                  "When LOD 1 is removed, they get new numbers and new values from the asset, and "
                  "are built again. To keep their values, clear the LOD settings asset first.\n\n"
                  "Are you sure you want to remove LOD 1 from Body?"));
    question.Answer(true);
    REQUIRE(details.LodsInMesh() == 2u);
    CHECK(StoredOf(scene, 1).percentTriangles == 0.25f && StoredOf(scene, 1).screenSize == 0.4f);
    REQUIRE(details.Undo());
    CHECK(details.LodsInMesh() == 3u && StoredOf(scene, 1).percentTriangles == 0.25f);
}

// 에셋이 LOD의 원본을 바꿔 묶음이 없어지면 천을 떼고 Warning으로 알린다. 에셋 편집을 되돌리면 천도
// 돌아온다.
TEST(MeshDetailsLodSettings_LostClothIsWarned) {
    Scene scene;
    SharedLods shared(scene, TwoLods);
    REQUIRE(shared.ready);
    const StringView fields[] = {"sourceLods", "clothing"};
    bool made = true;
    REQUIRE(scene.EditBody(fields, [&](SkeletalMesh& mesh) noexcept {
        made = scene.Registry().AddElement(scene.Access(), scene.body, mesh.clothing).IsOk();
        mesh.clothing[0].name = scene.Intern("Cloak");
        made = made && mesh.clothing[0].lods.TryPushBack(ClothingLod(scene.allocator)).IsOk();
        for (const int32 lod : {ClothNoLod, 0, ClothNoLod}) {
            made = made && mesh.clothing[0].lodMap.TryPushBack(lod).IsOk();
        }

        SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
        lod.source.topology.bulkId = 7801;
        lod.source.polygonGroupCount = 3;
        SkeletalMeshClothBinding binding;
        binding.section = 2;
        made = made && lod.clothBindings.TryPushBack(binding).IsOk();
    }) && made);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    details.layout->SetLodSettings(shared.asset);
    // 섹션의 바인딩과 천의 lodMap은 늘 짝이 맞는다.
    const auto isBound = [&scene]() noexcept {
        bool bound = false;
        CHECK(scene.ReadBody([&bound](const SkeletalMesh& mesh) noexcept {
            bound = mesh.sourceLods[1].clothBindings.Size() == 1u;
            return bound == (mesh.clothing[0].lodMap[1] != ClothNoLod);
        }));
        return bound;
    };
    CHECK(isBound());

    // LOD 1이 LOD 0을 줄이면 세 번째 묶음이 없다.
    WarningCapture logs;
    const PresetValues fromBase[] = {TwoLods[0], {0.25f, 0.4f, 0}};
    REQUIRE(shared.SetPresets(fromBase, 1));
    CHECK(!isBound() && logs.Take() == 1u);
    REQUIRE(details.Undo());
    CHECK(isBound() && details.Stored(1).baseLod == 1);
    REQUIRE(details.Redo());
    CHECK(!isBound() && details.Stored(1).baseLod == 0);
    REQUIRE(details.Undo());
    // 천 알림은 다시 나오지 않는다. 읽을 수 없는 LOD 1의 원본으로 돌아온 두 번만 그것을 알린다.
    CHECK(isBound() && logs.Take() == 2u);
}

// 축소 설정이 바뀐 LOD는 baked 원본을 버린다. 에셋 편집을 되돌리면 돌아온다. 창을 열 때 낡아 있던
// 값은 기록 없이 옮기므로 되돌릴 수 없다고 알린다.
TEST(MeshDetailsLodSettings_DroppedBakeUndo) {
    Scene scene;
    SharedLods shared(scene, TwoLods);
    REQUIRE(shared.ready);
    const auto bake = [&scene]() noexcept {
        bool made = false;
        return scene.EditBody(SkeletalLodFields, [&made](SkeletalMesh& mesh) noexcept {
            SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
            lod.hasBakedSource = true;
            lod.bakedSource.vertexCount = lod.source.vertexCount;
            lod.bakedSource.cornerCount = lod.source.cornerCount;
            lod.bakedSource.edgeCount = lod.source.edgeCount;
            lod.bakedSource.polygonCount = lod.source.polygonCount;
            lod.bakedSource.triangleCount = lod.source.triangleCount;
            lod.bakedSource.polygonGroupCount = lod.source.polygonGroupCount;
            lod.bakedSource.topology = lod.source.topology;
            lod.bakedSource.attributes.Clear();
            made = lod.bakedSource.attributes.TryAppend(lod.source.attributes.View()).IsOk();
        }) && made;
    };
    const auto isBaked = [&scene]() noexcept {
        bool baked = false;
        CHECK(scene.ReadBody([&baked](const SkeletalMesh& mesh) noexcept {
            const SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
            baked = lod.hasBakedSource &&
                    lod.bakedSource.topology.SameContent(lod.source.topology) &&
                    lod.bakedSource.attributes.Size() == lod.source.attributes.Size();
            return true;
        }));
        return baked;
    };
    const PresetValues smaller[] = {TwoLods[0], {0.125f, 0.4f, 1}};
    {
        SkeletalLods details(scene);
        REQUIRE(details.ready);
        details.layout->SetLodSettings(shared.asset);
        REQUIRE(bake() && isBaked());
        WarningCapture logs;
        REQUIRE(shared.SetPresets(smaller, 1));
        CHECK(!isBaked() && StoredOf(scene, 1).percentTriangles == 0.125f);
        REQUIRE(details.Undo());
        CHECK(isBaked() && StoredOf(scene, 1).percentTriangles == 0.25f);
        CHECK(logs.Take() == 0u);
    }

    REQUIRE(shared.SetPresets(smaller, 1) && isBaked());
    WarningCapture logs;
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    CHECK(!isBaked() && logs.Take() == 1u);
}

// 에셋 종류: Animation 묶음에 있고, 새 에셋은 LOD 넷의 기본값을 가진다. 세션이 없으면 만들지
// 않는다.
TEST(SkeletalMeshLodSettingsKind_CreatesDefaults) {
    Scene scene;
    REQUIRE(scene.ready);
    editor::ShellExtensions extensions(scene.allocator);
    editor::AssetKindRegistry kinds(scene.allocator, nullptr);
    const TypeId type = ObjectTypeIdOf<SkeletalMeshLodSettings>();
    auto token = editor::RegisterSkeletalMeshLodSettingsKind(scene.allocator, extensions, kinds,
                                                             nullptr, {});
    REQUIRE(token);
    const editor::AssetKindDesc* const kind = kinds.FindExact(type);
    REQUIRE(kind != nullptr && kind->create.IsBound());
    CHECK(kind->displayName.SourcePattern() == "Skeletal Mesh LOD Settings");
    CHECK(kind->categories == editor::AssetCategoryBit(editor::AssetCategory::Animation));
    CHECK(kind->tint == ui::ThemeSlot::AccentPink && !kind->open.IsBound());
    const editor::AssetCreateArgs args{.path = "/Game/NewLods", .type = type};
    CHECK(kind->create.Execute(args).Error() == ErrorCode::NotReady);

    extensions.AttachAssetSession(&scene.assets.session);
    const auto created = kind->create.Execute(args);
    REQUIRE(created);
    REQUIRE(scene.assets.session.Packages().Open(created.Value()));
    const EditorPackageInfo* const info = scene.assets.session.Packages().Find(created.Value());
    REQUIRE(info != nullptr);
    auto asset = scene.Registry().FindChild(scene.Access(), info->package, "");
    REQUIRE(asset);
    CHECK(scene.ReadMesh<SkeletalMeshLodSettings>(
        asset.Value(), [](const SkeletalMeshLodSettings& settings) noexcept {
            return settings.lods.Size() == 4 && settings.lods[0].screenSize.defaultValue == 1.0f &&
                   settings.lods[3].reduction.percentTriangles == 0.06f;
        }));
    extensions.AttachAssetSession(nullptr);
    token.Value().Reset();
    CHECK(kinds.FindExact(type) == nullptr);
}

} // namespace mesh_details_lod_settings_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
