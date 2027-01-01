// 구운 뒤 UV가 바뀐 메시를 찾는 것의 시험이다(Docs/Design/Ignis 14.20.10절 IG-V6c).
#include "../Private/Extract/Cache/BakeAssetStamps.h"
#include "../Private/Session/Follow/BakedMeshWatch.h"
#include "LightBakePreviewFixture.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::baked_mesh_watch_tests_file {

namespace {

using namespace rocks::light_bake_preview_test;

constexpr AssetId MissingMesh{Guid{0xffffffffffffffffull, 1}};
constexpr int32 OtherResolution = 128;
constexpr usize AllChecks = 256;

struct WatchScene : PreviewScene {
    explicit WatchScene(const char* tag) noexcept : PreviewScene(tag), baked(env.allocator) {
        BakeExtractOptions options;
        options.buildLevels = Span<const ObjectHandle>(&mainLevel, 1);
        options.packages = &service.Packages();
        options.profile = &profile;
        options.formats = Span<const shader::ShaderFormatFacts>(&facts, 1);
        BakeExtractResult extracted;
        ready = ready && ExtractBakeScene(GetWorld(), options, extracted).IsOk() &&
                extracted.lightmapMeshes.Size() == 1 && extracted.lightmapMeshes[0].mesh == mesh &&
                baked.TryAppend(extracted.lightmapMeshes.View()).IsOk();
    }

    LightmapPreview* AddPreview() noexcept {
        auto created = LightmapPreview::Create(env.allocator, LightmapPreviewDesc(env.allocator));
        if (!created) {
            return nullptr;
        }

        auto begun = Registry()->BeginNextPreview(Move(created.Value()));
        return begun ? begun.Value() : nullptr;
    }

    // 메시를 열었는지다.
    bool Update(usize limit = AllChecks) noexcept {
        return watch.Update(service.Packages(), profile, *Registry(), limit) != 0;
    }

    bool EditUvs(int32 resolution) noexcept {
        return static_cast<bool>(EditAsset<StaticMesh>(
            service.Packages(), mesh, [resolution](StaticMesh& value) noexcept {
                value.sourceLods[0].build.minLightmapResolution = resolution;
            }));
    }

    Array<BakeLightmapMesh> baked;
    bake_session::BakedMeshWatch watch;
};

} // namespace

// 판이 그대로면 열지 않는다. 바뀐 메시는 구운 키가 다른 미리보기에만 알린다. 프레임마다 견주는 수를
// 지킨다.
TEST(BakedMeshWatch_TellsEachPreview) {
    WatchScene scene("BakedMeshWatch");
    REQUIRE(scene.ready);
    LightmapPreview* first = scene.AddPreview();
    REQUIRE(first != nullptr);
    scene.NoteShown();
    const EditorPackageSet& packages = scene.service.Packages();
    REQUIRE(scene.watch.Add(first->Serial(), scene.baked.View(), packages, nullptr));
    CHECK((!scene.Update() && !first->IsChangedMesh(scene.mesh)));
    REQUIRE(scene.EditUvs(OtherResolution));
    CHECK((!scene.Update(0) && !first->IsChangedMesh(scene.mesh)));
    CHECK((scene.Update() && first->IsChangedMesh(scene.mesh)));
    CHECK(!scene.Update());

    // 새 장면은 고친 메시를 구웠다. 앞의 것에서는 그대로 빠져 있다.
    BakeLightmapMesh edited[] = {{scene.mesh, ContentHash{}}, {MissingMesh, ContentHash{}}};
    LightmapPreview* second = scene.AddPreview();
    REQUIRE((second != nullptr && scene.Preview() == first));
    REQUIRE(
        scene.watch.Add(second->Serial(), Span<const BakeLightmapMesh>(edited), packages, nullptr));
    CHECK(!scene.Update());
    CHECK((first->IsChangedMesh(scene.mesh) && !second->IsChangedMesh(scene.mesh)));

    // 추출이 읽은 판을 모르면 열어 본다. 읽을 수 없는 메시는 바뀐 것이다.
    const bake_extract::BakeAssetStamps empty(scene.env.allocator);
    REQUIRE(
        scene.watch.Add(second->Serial(), Span<const BakeLightmapMesh>(edited), packages, &empty));
    // 한 번에 하나만 연다.
    CHECK((scene.Update() && scene.Update() && !scene.Update()));
    CHECK((second->IsChangedMesh(scene.mesh) && second->IsChangedMesh(MissingMesh)));
    CHECK((first->IsChangedMesh(scene.mesh) && !first->IsChangedMesh(MissingMesh)));

    // 화면을 넘겨받으면 앞의 것을 잊는다. 남은 것은 계속 지켜본다.
    scene.Registry()->SwitchPreview();
    CHECK((!scene.Update() && scene.EditUvs(OtherResolution + 1) && scene.Update()));
    scene.Registry()->EndPreview();
    CHECK((scene.EditUvs(OtherResolution) && !scene.Update()));
}

// 추출이 읽은 뒤에 고친 메시도 놓치지 않는다. 파일의 판은 저장한 뒤에도 이어진다.
TEST(BakedMeshWatch_ComparesWithExtractedStamp) {
    WatchScene scene("BakedMeshWatchStamp");
    REQUIRE(scene.ready);
    const EditorPackageSet& packages = scene.service.Packages();
    bake_extract::BakeAssetStamps stamps(scene.env.allocator);
    bake_extract::AssetChanges changes(scene.env.allocator);
    REQUIRE((stamps.Begin(packages, changes) && stamps.NoteReference(packages, MissingMesh) &&
             stamps.NoteContent(packages, scene.mesh)));
    CHECK((stamps.FindContent(packages, scene.mesh).HasValue() &&
           !stamps.FindContent(packages, MissingMesh).HasValue()));
    REQUIRE(scene.EditUvs(OtherResolution));
    LightmapPreview* preview = scene.AddPreview();
    REQUIRE((preview != nullptr &&
             scene.watch.Add(preview->Serial(), scene.baked.View(), packages, &stamps)));
    CHECK((scene.Update() && preview->IsChangedMesh(scene.mesh)));
}

// 다른 프로그램이 파일을 쥔 동안에는 앞선 답을 두고, 조금 뒤에 다시 읽는다.
TEST(BakedMeshWatch_RetriesBusyMesh) {
    WatchScene scene("BakedMeshWatchBusy");
    REQUIRE(scene.ready);
    EditorPackageSet& packages = scene.service.Packages();
    REQUIRE((packages.Save(scene.mesh, scene.project.lock, EditorSaveOptions{}) &&
             packages.Close(scene.mesh)));
    LightmapPreview* preview = scene.AddPreview();
    REQUIRE(preview != nullptr);
    // 구운 때와 다른 메시다. 판을 몰라 열어 보아야 안다.
    const BakeLightmapMesh other[] = {{scene.mesh, ContentHash{}}};
    const bake_extract::BakeAssetStamps empty(scene.env.allocator);
    REQUIRE(
        scene.watch.Add(preview->Serial(), Span<const BakeLightmapMesh>(other), packages, &empty));
    MemoryFaults& faults = scene.project.files.faults;
    faults.openRead = MemoryBusy;
    faults.readSuffix = ".rasset";
    CHECK((scene.Update() && !preview->IsChangedMesh(scene.mesh)));
    faults.openRead = platform::FileStatus{};
    faults.readSuffix = nullptr;
    for (uint32 wait = 1; wait < bake_session::BakedMeshWatch::RetryUpdates; ++wait) {
        CHECK(!scene.Update());
    }

    CHECK((scene.Update() && preview->IsChangedMesh(scene.mesh)));
    // 읽느라 연 패키지는 닫혀 있다.
    CHECK(packages.Find(scene.mesh) == nullptr);
}

} // namespace rocks::baked_mesh_watch_tests_file

#endif
