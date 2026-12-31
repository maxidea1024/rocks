// 진행 중 미리보기를 내는 굽기의 시험(Docs/Design/Ignis 14.20.3·14.20.5·14.20.10절): 미리보기를
// 켜거나 순서를 바꾸거나 이어 구워도 결과의 byte가 같은지, 초벌이 모든 할당을 덮는지, 완성한 tile의
// 값이 단위 파일의 값인지, 미리보기의 실패가 굽기를 멈추지 않는지 본다.
#include "../../IgnisCore/Tests/BakeFileTestScene.h"
#include "../../IgnisCore/Tests/BakeSerialSplitter.h"
#include "../Private/BakeDenoiser.h"
#include "../Private/WorkerPreviewLink.h"
#include "BakePreviewViewer.h"
#include "BakeRunFolder.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Lightmap/LightmapEncode.h>
#include <IgnisCore/Lightmap/ResolveLightmapTexel.h>
#include <IgnisCore/Preview/BakePriority.h>
#include <IgnisCore/Preview/EncodeBakePreviewTile.h>
#include <IgnisCore/Worker/BakeDiagnosticFile.h>
#include <IgnisRunner/RunBake.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressTaskHandle.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::run_bake_preview_tests_file {

namespace {

constexpr uint32 Threads = 4;
// 초벌은 2, 구간의 끝은 8, 32, 128이다.
constexpr uint32 Samples = 128;
constexpr uint32 DraftSamples = 2;
constexpr uint32 SmallPlates = 10;
constexpr uint32 LargeResolution = 70;
// 큰 판은 tile 넷(64 + 6)이고 할당 번호가 마지막이다.
constexpr uint32 LightmapUnits = SmallPlates + 4;
// 미리보기의 묶음은 max(8, 스레드 수)개다. 초벌은 묶음 둘이고 다음 파일이 볼륨이다.
constexpr uint32 DraftTileFiles = 2;
constexpr uint32 DraftVolumeFile = DraftTileFiles + 1;
constexpr uint64 Budget = uint64{512} << 20;
constexpr StringView VolumeName = "final/volume.rigv";

// 작은 판들과 큰 판 하나, 볼륨이 있는 장면과 그 작업 단위다.
class PreviewScene {
public:
    explicit PreviewScene(Allocator& allocator, uint32 samples = Samples) noexcept
        : scene_(SmallPlates, samples, allocator), units_(allocator) {
        scene_.AddPlate(Vec3(0.0f, 40.0f, -20.0f), 25.0f, LargeResolution, false);
        Scene().settings.volumeLightmapQualityMultiplier = 1.0f;
        auto units = ListBakeWorkUnits(Scene(), 0, allocator);
        CHECK(units);
        units_ = static_cast<Array<BakeWorkUnit>&&>(units.Value());
        CHECK(units_.Size() == LightmapUnits);
    }

    // tile 하나를 꽉 채우는 판을 더한다. 작업 단위의 목록에는 넣지 않는다.
    void AddFullPlate(float offset) noexcept {
        scene_.AddPlate(Vec3(0.0f, 80.0f + offset * 30.0f, -20.0f), 10.0f, BakeTileSize, false);
    }

    // 판마다 다른 자리가 묻힌다. 묻힌 경계의 texel은 표본점 가운데 일부만 쓸 수 있다. 작업 단위의
    // 목록에는 넣지 않는다.
    void AddHalfBuriedPlate(float offset) noexcept {
        constexpr uint32 Resolution = 21;
        scene_.AddHalfBuriedPlate(Vec3(-60.0f + offset * 50.0f, -60.0f, 40.0f), 12.0f, Resolution,
                                  1.05f - offset * 0.2f);
    }

    // 볼륨 없이 꽉 찬 판 count개를 더하고 미리보기부터 OIDN으로 거르게 한다.
    void FilterFullPlates(uint32 count) noexcept {
        for (uint32 plate = 0; plate < count; ++plate) {
            AddFullPlate(static_cast<float>(plate));
        }

        RemoveVolume();
        Scene().settings.maxBounces = 1;
        Scene().settings.denoise = LightBakeDenoiseMode::DuringInteractivePreview;
        Scene().settings.denoiser = LightBakeDenoiser::Oidn;
    }

    void RemoveVolume() noexcept {
        for (BakeInstance& instance : Scene().instances) {
            instance.flags &= ~BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
        }
    }

    BakeScene& Scene() noexcept {
        return scene_.Scene();
    }

    Span<const BakeWorkUnit> Units() const noexcept {
        return units_.View();
    }

private:
    BakeFileTestScene scene_;
    Array<BakeWorkUnit> units_;
};

BakeRunDesc DescOf(const BakeRunFolder& folder, BakePreviewLink* preview) noexcept {
    BakeRunDesc desc;
    desc.scenePath = folder.ScenePath();
    desc.outDirectory = folder.Out();
    desc.threads = Threads;
    desc.memoryBudgetBytes = Budget;
    desc.preview = preview;
    return desc;
}

uint32 UnitCountOf(const BakeRunFolder& folder, Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(folder.Read(BakeResultFileName, bytes));
    auto result = ReadBakeResultFile(bytes.View(), allocator);
    CHECK(result);
    return result ? result.Value().unitCount : 0;
}

// 미리보기 없이 구운 결과다. 다른 굽기와 견준다.
class PlainBake {
public:
    PlainBake(const BakeScene& scene, Allocator& allocator) noexcept
        : allocator_(allocator), folder_(allocator) {
        CHECK(folder_.WriteScene(scene));
        CHECK(RunBake(DescOf(folder_, nullptr), allocator) == BakeWorkerExit::Success);
        CHECK(!folder_.Has("preview/00000001.tiles"));
    }

    bool Matches(const BakeRunFolder& other) const noexcept {
        return BakeRunFolder::SameResults(folder_, other, UnitCountOf(folder_, allocator_));
    }

    bool HasSame(const BakeRunFolder& other, StringView name) const noexcept {
        return BakeRunFolder::SameFile(folder_, other, name);
    }

private:
    Allocator& allocator_;
    BakeRunFolder folder_;
};

// 미리보기를 멈춘 진단 하나다. 없거나 여럿이면 비어 있다.
Optional<BakeRunDiagnostic> StopOf(const BakeRunFolder& folder, Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(folder.Read(BakeDiagnosticFileName, bytes));
    auto read = ReadBakeDiagnosticFile(
        StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), allocator);
    CHECK(read);
    Optional<BakeRunDiagnostic> out;
    if (read) {
        for (const BakeRunDiagnostic& diagnostic : read.Value()) {
            if (diagnostic.code == IgnisDiagnosticCode::PreviewStopped) {
                CHECK(!out.HasValue());
                out = diagnostic;
            }
        }
    }

    return out;
}

template <class T>
bool SameBytes(const Array<T>& left, const Array<T>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() ||
            platform::MemoryCompare(left.Data(), right.Data(), left.Size() * sizeof(T)) == 0);
}

// 단위마다 마지막에 온 tile이 단위 파일에서 직접 만든 것과 같은지다. denoiser가 있으면 그것을 거친
// 값과 견준다.
void CheckFinalTiles(const BakePreviewViewer& viewer, PreviewScene& scene,
                     const BakeRunFolder& folder, BakeDenoiser* denoiser,
                     Allocator& allocator) noexcept {
    BakeSerialSplitter splitter;
    for (const BakeWorkUnit& unit : scene.Units()) {
        Array<uint8> bytes(allocator);
        auto name = TryFormat(allocator, "units/{:08x}.rigu", unit.index);
        REQUIRE((name && folder.Read(name.Value().View(), bytes)));
        auto file = ReadBakeUnitFile(bytes.View(), allocator);
        REQUIRE(file);
        const uint32 hemispheres = file.Value().header.hemispheres;
        Array<LightmapTexelValue> texels(allocator);
        REQUIRE(texels.TryResize(unit.rect.TexelCount()));
        for (usize texel = 0; texel < texels.Size(); ++texel) {
            texels[texel] = ConvertLightmapTexel(ResolveLightmapTexel(
                file.Value().texels.View().Slice(texel * hemispheres, hemispheres)));
        }

        if (denoiser != nullptr) {
            const BakeImageSize size{unit.rect.width, unit.rect.height};
            BakeDenoiseBatch batch;
            batch.images = Span<const BakeImageSize>(&size, 1);
            REQUIRE(denoiser->PrepareBatch(batch));
            REQUIRE(denoiser->Denoise(BakeDenoiseImage{texels, size.width, size.height, {}},
                                      splitter, allocator) == ErrorCode::None);
        }

        BakePreviewTile expected(allocator);
        expected.rect = unit.rect;
        REQUIRE(EncodeBakePreviewTile(texels.View(), false, splitter, expected) == ErrorCode::None);
        const BakePreviewViewer::Seen* seen = viewer.Find(unit, false);
        REQUIRE(seen != nullptr);
        CHECK(seen->tile.sampleCount == Samples);
        CHECK(SameBytes(seen->tile.color, expected.color));
        CHECK(SameBytes(seen->tile.direction, expected.direction));
        CHECK(seen->tile.skyOcclusion.IsEmpty());
    }
}

} // namespace

// 미리보기를 켜도 결과와 진단의 byte가 같다. 초벌은 모든 단위를 덮고, 그 뒤로 구간마다 온다.
TEST(RunBakePreview_KeepsResultAndCoversEverything) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    const PlainBake plain(scene.Scene(), allocator);
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    BakePreviewViewer viewer(folder, scene.Scene(), allocator);
    REQUIRE(RunBake(DescOf(folder, &viewer), allocator) == BakeWorkerExit::Success);
    CHECK(plain.Matches(folder));
    CHECK(plain.HasSame(folder, BakeDiagnosticFileName));

    CHECK(viewer.isDraftDone);
    CHECK(!viewer.isStopped);
    CHECK(viewer.DraftCovers(scene.Units()));
    CHECK(viewer.CountOf(DraftSamples) == LightmapUnits);
    const uint32 ends[] = {8, 32, Samples};
    for (const uint32 end : ends) {
        CHECK(viewer.CountOf(end) == LightmapUnits);
    }

    // 초벌은 tile 다음에 볼륨이고, 완성한 볼륨은 결과 파일과 같다.
    REQUIRE(viewer.events.Size() > DraftVolumeFile + 1);
    CHECK(viewer.events[DraftTileFiles] ==
          (BakePreviewEvent{BakePreviewEventKind::Volume, DraftVolumeFile}));
    CHECK(viewer.events[DraftVolumeFile] == (BakePreviewEvent{BakePreviewEventKind::Initial, 1}));
    CHECK(viewer.volumeCount == 2);
    Array<uint8> volume(allocator);
    REQUIRE(folder.Read(VolumeName, volume));
    constexpr uint32 AnyBricks = 100000;
    auto finished = ReadBakedVolumeFile(volume.View(), AnyBricks, allocator);
    REQUIRE(finished);
    CHECK(viewer.volumeHash == finished.Value().hash);
    CheckFinalTiles(viewer, scene, folder, nullptr, allocator);
}

// 순서를 묶음마다 바꾸고 스레드 수를 달리해도 결과가 같다.
TEST(RunBakePreview_ShuffledPriorityKeepsResult) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    const PlainBake plain(scene.Scene(), allocator);
    const uint32 threadCounts[] = {1, 9};
    for (const uint32 threads : threadCounts) {
        BakeRunFolder folder(allocator);
        REQUIRE(folder.WriteScene(scene.Scene()));
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        viewer.shufflesPriority = true;
        BakeRunDesc desc = DescOf(folder, &viewer);
        desc.threads = threads;
        REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
        CHECK(plain.Matches(folder));
        CHECK(viewer.DraftCovers(scene.Units()));
        CheckFinalTiles(viewer, scene, folder, nullptr, allocator);
    }
}

// 도는 중에 온 목록을 다음 묶음부터 따른다. 고리는 목록이 올 때까지 기다린다.
TEST(RunBakePreview_FollowsPriorityFromTheNextBatch) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    BakePreviewViewer viewer(folder, scene.Scene(), allocator);
    // 초벌이 끝난 뒤 첫 본 계산 묶음을 꺼내기 전에 기다린다.
    constexpr uint32 LongWait = 50;
    viewer.priorityAtRead = LongWait;
    const uint32 priority[] = {SmallPlates, 5};
    REQUIRE(viewer.priority.TryAppend(Span<const uint32>(priority)));
    BakeRunDesc desc = DescOf(folder, &viewer);
    desc.hooks.waitForPriorityAfterPreviews = DraftVolumeFile;
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(viewer.priorityReads >= LongWait);
    REQUIRE(viewer.priorityFromFile == DraftVolumeFile + 1);

    // 목록 뒤 첫 파일은 큰 판의 tile 넷, 판 5, 나머지는 번호 순서다.
    const uint32 expected[] = {SmallPlates, SmallPlates, SmallPlates, SmallPlates, 5, 0, 1, 2};
    usize next = 0;
    for (const BakePreviewViewer::Seen& seen : viewer.tiles) {
        if (seen.file == viewer.priorityFromFile) {
            REQUIRE(next < 8);
            CHECK(seen.tile.allocation == expected[next]);
            ++next;
        }
    }

    CHECK(next == 8);
}

// 도중에 끊고 이어 구우면 끝난 단위는 파일의 값으로 초벌에 나온다. 결과는 한 번에 구운 것과 같다.
TEST(RunBakePreview_ResumeCoversFinishedUnits) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    const PlainBake plain(scene.Scene(), allocator);
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    constexpr uint32 FirstBatch = 8;
    {
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        // 지우지 않은 파일은 다음 굽기가 지운다.
        viewer.deletesFiles = false;
        viewer.shufflesPriority = true;
        BakeRunDesc desc = DescOf(folder, &viewer);
        desc.hooks.cancelAfterUnits = 1;
        CHECK(RunBake(desc, allocator) == BakeWorkerExit::Cancelled);
        CHECK(folder.UnitFileCount() == FirstBatch);
        CHECK(folder.Has("preview/00000001.tiles"));
    }

    // 쓰다 만 임시 파일도 지운다. 다른 이름은 건드리지 않는다.
    const uint8 garbage[] = {1, 2, 3};
    REQUIRE(folder.WriteOut("preview/00000077.volume.12.tmp", Span<const uint8>(garbage)));
    REQUIRE(folder.WriteOut("preview/notes.txt", Span<const uint8>(garbage)));
    {
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        REQUIRE(RunBake(DescOf(folder, &viewer), allocator) == BakeWorkerExit::Success);
        CHECK(plain.Matches(folder));
        CHECK(viewer.DraftCovers(scene.Units()));
        // 초벌에 완성 값으로 나온 것은 다시 나오지 않는다.
        CHECK(viewer.CountOf(DraftSamples) == LightmapUnits - FirstBatch);
        CHECK(viewer.CountOf(Samples) == LightmapUnits);
        CHECK(viewer.volumeCount == 2);
    }

    CHECK(!folder.Has("preview/00000001.tiles"));
    CHECK(!folder.Has("preview/00000077.volume.12.tmp"));
    CHECK(folder.Has("preview/notes.txt"));

    // 모두 끝나 있어도 초벌은 온다. 완성한 볼륨을 두 번 보내지 않는다.
    BakePreviewViewer viewer(folder, scene.Scene(), allocator);
    REQUIRE(RunBake(DescOf(folder, &viewer), allocator) == BakeWorkerExit::Success);
    CHECK(plain.Matches(folder));
    CHECK(viewer.DraftCovers(scene.Units()));
    CHECK(viewer.CountOf(Samples) == LightmapUnits);
    CHECK(viewer.tiles.Size() == LightmapUnits);
    CHECK(viewer.events.Size() == DraftVolumeFile + 1);
    CHECK(viewer.volumeCount == 1);
}

// 볼륨을 만들 물체가 없는 장면도 초벌이 끝난다. 미리보기를 끈 굽기도 옛 파일을 지운다.
TEST(RunBakePreview_SceneWithoutVolume) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    scene.RemoveVolume();
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    BakePreviewViewer viewer(folder, scene.Scene(), allocator);
    viewer.deletesFiles = false;
    REQUIRE(RunBake(DescOf(folder, &viewer), allocator) == BakeWorkerExit::Success);
    CHECK(viewer.DraftCovers(scene.Units()));
    REQUIRE(viewer.events.Size() > DraftTileFiles);
    CHECK(viewer.events[DraftTileFiles] == (BakePreviewEvent{BakePreviewEventKind::Initial, 0}));
    CHECK(viewer.volumeCount == 0);
    CHECK(!folder.Has(VolumeName));
    CHECK(folder.Has("preview/00000001.tiles"));

    REQUIRE(RunBake(DescOf(folder, nullptr), allocator) == BakeWorkerExit::Success);
    CHECK(!folder.Has("preview/00000001.tiles"));
}

// 보는 쪽이 읽지 못하면 가운데 구간만 내지 않는다. 초벌과 완성 값은 모두 온다.
TEST(RunBakePreview_SkipsMiddleWhenViewerFallsBehind) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    BakePreviewViewer viewer(folder, scene.Scene(), allocator);
    viewer.deletesFiles = false;
    REQUIRE(RunBake(DescOf(folder, &viewer), allocator) == BakeWorkerExit::Success);
    CHECK(viewer.DraftCovers(scene.Units()));
    CHECK(viewer.CountOf(Samples) == LightmapUnits);
    // 초벌의 파일 셋 뒤로 둘까지 낸다. 그 뒤로는 다섯 개가 남아 있다.
    constexpr uint32 FirstBatch = 8;
    CHECK(viewer.CountOf(8) == FirstBatch);
    CHECK(viewer.CountOf(32) == FirstBatch);
    CHECK(viewer.volumeCount == 2);
}

// 쓰기가 실패하면 미리보기만 멈춘다. 사건은 멈췄다는 것이 마지막이고 결과는 같다.
TEST(RunBakePreview_WriteFailureStopsOnlyThePreview) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    const PlainBake plain(scene.Scene(), allocator);
    // 초벌의 첫 파일, 초벌의 둘째 파일, 본 계산의 첫 파일이다.
    const uint32 failures[] = {1, DraftTileFiles, DraftVolumeFile + 1};
    for (const uint32 failure : failures) {
        BakeRunFolder folder(allocator);
        REQUIRE(folder.WriteScene(scene.Scene()));
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        BakeRunDesc desc = DescOf(folder, &viewer);
        desc.hooks.failPreviewWrite = failure;
        REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
        CHECK(plain.Matches(folder));
        CHECK(viewer.isStopped);
        CHECK(viewer.isDraftDone == (failure > DraftVolumeFile));
        CHECK(viewer.lastFile == failure - 1);
        CHECK(viewer.events[viewer.events.Size() - 1].kind == BakePreviewEventKind::Stopped);
        const Optional<BakeRunDiagnostic> stop = StopOf(folder, allocator);
        REQUIRE(stop.HasValue());
        CHECK(stop.Value().severity == IgnisDiagnosticSeverity::Warning);
        CHECK(stop.Value().detail == static_cast<uint64>(ErrorCode::IoError));
        CHECK(stop.Value().values[0] == 0);
    }
}

// 볼륨만 실패하면 초벌의 끝을 볼륨 없음으로 알리고 tile은 끝까지 온다.
TEST(RunBakePreview_VolumeFailureKeepsTiles) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    const PlainBake plain(scene.Scene(), allocator);
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    BakePreviewViewer viewer(folder, scene.Scene(), allocator);
    BakeRunDesc desc = DescOf(folder, &viewer);
    desc.hooks.failPreviewWrite = DraftVolumeFile;
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(plain.Matches(folder));
    CHECK((viewer.isDraftDone && !viewer.isStopped));
    CHECK(viewer.volumeCount == 0);
    CHECK(viewer.CountOf(Samples) == LightmapUnits);
    const Optional<BakeRunDiagnostic> stop = StopOf(folder, allocator);
    REQUIRE(stop.HasValue());
    CHECK(stop.Value().values[0] == 1);
}

// 폴더를 비울 수 없으면 처음부터 미리보기 없이 굽는다.
TEST(RunBakePreview_LockedFolderStopsPreview) {
    SystemAllocator allocator;
    PreviewScene scene(allocator, 1);
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    // 폴더의 자리에 파일이 있다.
    const uint8 garbage[] = {1};
    REQUIRE(folder.WriteOut("preview", Span<const uint8>(garbage)));
    BakePreviewViewer viewer(folder, scene.Scene(), allocator);
    REQUIRE(RunBake(DescOf(folder, &viewer), allocator) == BakeWorkerExit::Success);
    CHECK(viewer.isStopped);
    CHECK(viewer.tiles.IsEmpty());
    CHECK(StopOf(folder, allocator).HasValue());
    // 미리보기를 끈 굽기는 상관하지 않는다.
    REQUIRE(RunBake(DescOf(folder, nullptr), allocator) == BakeWorkerExit::Success);
    CHECK(!StopOf(folder, allocator).HasValue());
}

// DuringInteractivePreview면 완성한 tile은 denoise한 값이다.
TEST(RunBakePreview_DenoisesFinishedTiles) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    scene.Scene().settings.denoise = LightBakeDenoiseMode::DuringInteractivePreview;
    const PlainBake plain(scene.Scene(), allocator);
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    BakePreviewViewer viewer(folder, scene.Scene(), allocator);
    REQUIRE(RunBake(DescOf(folder, &viewer), allocator) == BakeWorkerExit::Success);
    CHECK(plain.Matches(folder));
    BakeMemoryBudget budget(Budget);
    auto denoiser = MakeBakeDenoiser(scene.Scene().settings, budget, allocator);
    REQUIRE(denoiser);
    CheckFinalTiles(viewer, scene, folder, denoiser.Value().Get(), allocator);
}

// 미리보기 없이 되는 메모리 상한이면 미리보기를 켜도 굽기가 끝난다. OIDN은 큰 메모리를 쓰는데,
// 최종에서는 BVH를 놓은 뒤에 돌고 미리보기에서는 쥔 채 돌아 미리보기만 모자란다.
TEST(RunBakePreview_MemoryLimitDoesNotFailTheBake) {
    SystemAllocator allocator;
    constexpr uint32 FewSamples = 8;
    constexpr uint32 FullPlates = 4;
    PreviewScene scene(allocator, FewSamples);
    // 미리보기는 꽉 찬 tile 넷의 누적 값을 쥔 채 거르고, 최종은 할당 하나만 쥔다.
    scene.FilterFullPlates(FullPlates);
    const auto bakes = [&](uint64 limit, BakePreviewViewer* viewer, BakeRunFolder& folder) {
        BakeRunDesc desc = DescOf(folder, viewer);
        // 스레드가 하나면 쓰는 메모리가 늘 같다.
        desc.threads = 1;
        desc.memoryBudgetBytes = limit;
        return RunBake(desc, allocator) == BakeWorkerExit::Success;
    };

    // 미리보기 없이 끝나는 가장 작은 상한을 찾는다.
    uint64 tooSmall = 0;
    uint64 enough = uint64{64} << 20;
    constexpr uint64 Precision = uint64{1} << 20;
    while (enough - tooSmall > Precision) {
        const uint64 middle = (tooSmall + enough) / 2;
        BakeRunFolder folder(allocator);
        REQUIRE(folder.WriteScene(scene.Scene()));
        (bakes(middle, nullptr, folder) ? enough : tooSmall) = middle;
    }

    {
        BakeRunFolder folder(allocator);
        REQUIRE(folder.WriteScene(scene.Scene()));
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        REQUIRE(bakes(enough, &viewer, folder));
        const Optional<BakeRunDiagnostic> stop = StopOf(folder, allocator);
        REQUIRE(stop.HasValue());
        CHECK(stop.Value().detail == static_cast<uint64>(ErrorCode::OutOfMemory));
        CHECK(stop.Value().values[0] == 0);
        CHECK(viewer.isStopped);
    }

    // 넉넉하면 멈추지 않는다.
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    BakePreviewViewer viewer(folder, scene.Scene(), allocator);
    REQUIRE(bakes(Budget, &viewer, folder));
    CHECK(!StopOf(folder, allocator).HasValue());
    CHECK(!viewer.isStopped);
}

// OIDN의 필터를 묶음마다 놓았다 다시 만들어도 결과는 같다. 이어 구우면 끝난 단위를 파일에서 읽어
// 거르는데, 필터가 남은 상한을 다 쓰면 읽을 자리가 없으므로 그 몫을 빼고 필터의 수를 정해야 한다.
TEST(RunBakePreview_LeavesRoomToReadFinishedUnits) {
    SystemAllocator allocator;
    constexpr uint32 FewSamples = 8;
    constexpr uint32 FullPlates = 8;
    PreviewScene scene(allocator, FewSamples);
    scene.FilterFullPlates(FullPlates);
    const PlainBake plain(scene.Scene(), allocator);
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    {
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        REQUIRE(RunBake(DescOf(folder, &viewer), allocator) == BakeWorkerExit::Success);
        CHECK(!viewer.isStopped);
        CHECK(plain.Matches(folder));
    }

    // 상한을 바꿔 가며 어디서도 멈추지 않는지 본다. 필터 한 벌이 겨우 드는 데서 시작한다.
    constexpr uint64 FirstLimit = uint64{60} << 20;
    constexpr uint64 LimitStep = uint64{4} << 20;
    constexpr uint32 LimitCount = 10;
    for (uint32 index = 0; index < LimitCount; ++index) {
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        BakeRunDesc desc = DescOf(folder, &viewer);
        desc.memoryBudgetBytes = FirstLimit + LimitStep * index;
        CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
        CHECK(!viewer.isStopped);
        CHECK(viewer.CountOf(FewSamples) == LightmapUnits + FullPlates);
    }
}

// 미리보기를 켠 굽기의 묶음이 메모리로 실패하면 미리보기를 멈추고 그 묶음을 다시 한다. 결과와
// 진행률의 끝은 같다. 끈 굽기는 그대로 실패한다.
TEST(RunBakePreview_RetriesTheBatchWithoutThePreview) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    const PlainBake plain(scene.Scene(), allocator);
    REQUIRE(ProgressHub::Get().Initialize(allocator, {}));
    uint64 usualTotal = 0;
    // 0이면 실패하지 않는다.
    for (const uint32 batch : {0u, 1u, 2u}) {
        BakeRunFolder folder(allocator);
        CHECK(folder.WriteScene(scene.Scene()));
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        Text title = Text::FromValue("Bake");
        ProgressTaskDesc taskDesc;
        taskDesc.title = &title;
        auto task = ProgressHub::Get().Begin(taskDesc);
        CHECK(task);
        BakeRunDesc desc = DescOf(folder, &viewer);
        desc.task = &task.Value();
        desc.hooks.failBatchMemory = batch;
        CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
        CHECK(plain.Matches(folder));
        CHECK(viewer.isDraftDone);
        CHECK(viewer.isStopped == (batch != 0));
        const Optional<BakeRunDiagnostic> stop = StopOf(folder, allocator);
        CHECK(stop.HasValue() == (batch != 0));
        CHECK((!stop.HasValue() ||
               stop.Value().detail == static_cast<uint64>(ErrorCode::OutOfMemory)));
        ProgressSnapshot snapshot(allocator);
        uint64 cursor = 0;
        CHECK(ProgressHub::Get().Snapshot(snapshot, cursor));
        CHECK(snapshot.tasks.Size() == 1);
        if (!snapshot.tasks.IsEmpty()) {
            CHECK(snapshot.tasks[0].done == snapshot.tasks[0].total);
            // 다시 한 묶음의 일이 총량에 더해진다.
            usualTotal = batch == 0 ? snapshot.tasks[0].total : usualTotal;
            CHECK((snapshot.tasks[0].total > usualTotal) == (batch != 0));
        }

        (void)task.Value().Finish(ProgressOutcome::Succeeded);
    }

    ProgressHub::Get().Shutdown();
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    BakeRunDesc desc = DescOf(folder, nullptr);
    desc.hooks.failBatchMemory = 1;
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Failed);
}

// 초벌이 고른 표본점을 본 계산이 이어받아도 결과가 같다. 판마다 묻힌 자리가 달라, 표본점이 다른
// 단위로 가면 값이 달라진다.
TEST(RunBakePreview_KeepsResultOfHalfBuriedPlates) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    for (const float offset : {0.0f, 1.0f, 2.0f}) {
        scene.AddHalfBuriedPlate(offset);
    }

    const PlainBake plain(scene.Scene(), allocator);
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    BakePreviewViewer viewer(folder, scene.Scene(), allocator);
    viewer.shufflesPriority = true;
    REQUIRE(RunBake(DescOf(folder, &viewer), allocator) == BakeWorkerExit::Success);
    CHECK(!viewer.isStopped);
    CHECK(plain.Matches(folder));
}

// 라이트맵이 하나도 없는 장면, 그림자 단위가 섞인 장면, 하늘 가림을 두는 장면도 결과가 같다.
TEST(RunBakePreview_KeepsResultOfOtherScenes) {
    constexpr uint32 FewSamples = 32;
    constexpr uint32 Plates = 9;
    SystemAllocator allocator;
    BakeFileTestScene empty(0, FewSamples, allocator);
    BakeFileTestScene shadowed(Plates, FewSamples, allocator);
    shadowed.UseStationaryPanel();
    BakeFileTestScene open(Plates, FewSamples, allocator);
    open.SetStationarySky();
    BakeFileTestScene* const scenes[] = {&empty, &shadowed, &open};
    for (BakeFileTestScene* scene : scenes) {
        REQUIRE(scene->IsReady());
        const PlainBake plain(scene->Scene(), allocator);
        BakeRunFolder folder(allocator);
        REQUIRE(folder.WriteScene(scene->Scene()));
        BakePreviewViewer viewer(folder, scene->Scene(), allocator);
        REQUIRE(RunBake(DescOf(folder, &viewer), allocator) == BakeWorkerExit::Success);
        // Matches는 할당 파일이 하나도 없으면 같다고 하지 않는다.
        CHECK((plain.HasSame(folder, BakeResultFileName) && plain.HasSame(folder, VolumeName)));
        CHECK((scene == &empty || plain.Matches(folder)));
        CHECK((viewer.isDraftDone && !viewer.isStopped));
        CHECK(viewer.volumeCount == 2);
        const usize units = scene == &empty ? 0 : Plates;
        CHECK(viewer.CountOf(FewSamples) == units);
        for (const BakePreviewViewer::Seen& seen : viewer.tiles) {
            CHECK(seen.tile.skyOcclusion.IsEmpty() == (scene != &open));
        }
    }
}

// 진행률은 초벌까지 세어 끝에 총량과 같다. 미리보기가 멈춰도 같다.
TEST(RunBakePreview_ProgressReachesTheTotal) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    REQUIRE(ProgressHub::Get().Initialize(allocator, {}));
    const uint32 failures[] = {NoBakeRunHook, 1, DraftVolumeFile};
    for (const uint32 failure : failures) {
        BakeRunFolder folder(allocator);
        CHECK(folder.WriteScene(scene.Scene()));
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        Text title = Text::FromValue("Bake");
        ProgressTaskDesc taskDesc;
        taskDesc.title = &title;
        auto task = ProgressHub::Get().Begin(taskDesc);
        CHECK(task);
        BakeRunDesc desc = DescOf(folder, &viewer);
        desc.task = &task.Value();
        desc.hooks.failPreviewWrite = failure;
        CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
        ProgressSnapshot snapshot(allocator);
        uint64 cursor = 0;
        CHECK(ProgressHub::Get().Snapshot(snapshot, cursor));
        CHECK(snapshot.tasks.Size() == 1);
        if (!snapshot.tasks.IsEmpty()) {
            CHECK(snapshot.tasks[0].total > 0);
            CHECK(snapshot.tasks[0].done == snapshot.tasks[0].total);
        }

        (void)task.Value().Finish(ProgressOutcome::Succeeded);
    }

    ProgressHub::Get().Shutdown();
}

// 초벌과 본 계산 도중의 취소는 미리보기의 실패가 아니다.
TEST(RunBakePreview_CancelIsNotAFailure) {
    SystemAllocator allocator;
    PreviewScene scene(allocator);
    const uint32 waits[] = {1, DraftVolumeFile, DraftVolumeFile + 1};
    for (const uint32 wait : waits) {
        BakeRunFolder folder(allocator);
        REQUIRE(folder.WriteScene(scene.Scene()));
        auto source = CancelSource::Create(allocator);
        REQUIRE(source);
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        // 고리가 새 목록을 기다리는 동안 취소한다.
        viewer.cancelAtFile = wait;
        viewer.cancel = &source.Value();
        BakeRunDesc desc = DescOf(folder, &viewer);
        desc.cancel = source.Value().Token();
        desc.hooks.waitForPriorityAfterPreviews = wait;
        CHECK(RunBake(desc, allocator) == BakeWorkerExit::Cancelled);
        CHECK(viewer.lastFile == wait);
        CHECK(!viewer.isStopped);
        CHECK(!StopOf(folder, allocator).HasValue());
        CHECK(!folder.Has(BakeResultFileName));
    }

    // 초벌의 tile, 초벌의 볼륨, 본 계산의 tile을 만드는 도중이다.
    const uint32 writes[] = {DraftTileFiles, DraftVolumeFile, DraftVolumeFile + 1};
    for (const uint32 write : writes) {
        BakeRunFolder folder(allocator);
        REQUIRE(folder.WriteScene(scene.Scene()));
        BakePreviewViewer viewer(folder, scene.Scene(), allocator);
        BakeRunDesc desc = DescOf(folder, &viewer);
        desc.hooks.cancelPreviewWrite = write;
        CHECK(RunBake(desc, allocator) == BakeWorkerExit::Cancelled);
        CHECK(viewer.lastFile == write - 1);
        CHECK(!viewer.isStopped);
        CHECK(!StopOf(folder, allocator).HasValue());
    }
}

// 부모의 명령은 마지막 것 하나가 남고, 모르는 명령과 잘못된 목록은 버린다.
TEST(RunBakePreview_WorkerLinkKeepsLastPriority) {
    SystemAllocator allocator;
    WorkerPreviewLink link(allocator);
    Array<uint32> priority(allocator);
    CHECK(!link.TakePriority(priority));
    WorkerPreviewLink::HandleCommand(&link, BakePriorityCommandName, "3 1");
    WorkerPreviewLink::HandleCommand(&link, BakePriorityCommandName, "7 2 5");
    WorkerPreviewLink::HandleCommand(&link, BakePriorityCommandName, "7,2");
    WorkerPreviewLink::HandleCommand(&link, "ignis.other", "9");
    REQUIRE(link.TakePriority(priority));
    REQUIRE(priority.Size() == 3);
    CHECK((priority[0] == 7 && priority[1] == 2 && priority[2] == 5));
    CHECK(!link.TakePriority(priority));
    CHECK(priority.Size() == 3);
    // 빈 목록은 번호 순서로 돌아가라는 뜻이다.
    WorkerPreviewLink::HandleCommand(&link, BakePriorityCommandName, "");
    REQUIRE(link.TakePriority(priority));
    CHECK(priority.IsEmpty());
}

} // namespace rocks::ignis::test::run_bake_preview_tests_file
