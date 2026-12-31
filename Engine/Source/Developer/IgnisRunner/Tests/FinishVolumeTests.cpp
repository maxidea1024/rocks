// 볼륨 파일(final/volume.rigv)의 시험(Docs/Design/Ignis 14.18.7절): 언제 다시 만드는지, 조각의
// 순서와 고른 Level이 값을 바꾸지 않는지, 바뀐 단위 파일과 메모리 상한·취소·쓰기 실패를 본다.
#include "../../IgnisCore/Tests/BakeFileTestScene.h"
#include "../../IgnisCore/Tests/BakeSerialSplitter.h"
#include "../Private/BakeVolumeFinisher.h"
#include "BakePreviewViewer.h"
#include "BakeRunFolder.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeBudgetAllocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <IgnisCore/Volume/BakeVolumeSelection.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Worker/BakeDiagnosticFile.h>
#include <IgnisCore/Worker/BakeWorkerFailure.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <IgnisCpu/MakeCpuBackend.h>
#include <IgnisRunner/RunBake.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::finish_volume_tests_file {

namespace {

constexpr StringView VolumeName = "final/volume.rigv";
constexpr uint32 Plates = 2;
constexpr uint32 OtherLevel = 1;
constexpr uint32 AnyBricks = NumericLimits<uint32>::Max();

BakeRunDesc DescOf(const BakeRunFolder& folder) noexcept {
    constexpr uint32 Threads = 4;
    BakeRunDesc desc;
    desc.scenePath = folder.ScenePath();
    desc.outDirectory = folder.Out();
    desc.threads = Threads;
    desc.memoryBudgetBytes = uint64{512} << 20;
    return desc;
}

// 볼륨의 셀이 작아 볼륨 단위가 여럿이고, 먼 곳에 다른 Level의 판이 있는 장면이다.
class VolumeScene {
public:
    explicit VolumeScene(Allocator& allocator) noexcept : builder_(Plates, 1, allocator) {
        constexpr float CellSize = 8.0f;
        builder_.AddPlate(Vec3(450.0f, 0.0f, 0.0f), 3.0f, BakeFileTestScene::PlateResolution,
                          false);
        BakeScene& scene = Scene();
        scene.settings.volumeLightmapDetailCellSize = CellSize;
        scene.settings.volumeLightmapQualityMultiplier = 1.0f;
        if (!scene.instances.IsEmpty()) {
            scene.instances[scene.instances.Size() - 1].level = OtherLevel;
        }

        // 빛이 닿지 않으면 부모와 값이 같아 벽돌이 거두어진다. point 광원은 둘레에 주 Level의
        // 벽돌을 만들므로 쓰지 않는다.
        builder_.AddSun();
        // 먼 판의 빛이 자리마다 다르게 한다. 단계마다 표본을 흔드는 폭이 달라 값도 달라진다. 먼
        // 판까지 벽돌을 만들 만큼 밝지는 않다.
        scene.lights[0].attenuationRadius = 5000.0f;
        scene.lights[0].brightness = 10000.0f;
        scene.lights[scene.lights.Size() - 1].brightness = 1.0f;
        isReady_ = scene.bakedLevels.TryPushBack(OtherLevel) && builder_.IsReady();
    }

    BakeScene& Scene() noexcept {
        return builder_.Scene();
    }

    bool IsReady() const noexcept {
        return isReady_;
    }

private:
    BakeFileTestScene builder_;
    bool isReady_ = false;
};

Optional<BakedVolumeFile> VolumeOf(const BakeRunFolder& folder, Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(folder.Read(VolumeName, bytes));
    auto read = ReadBakedVolumeFile(bytes.View(), AnyBricks, allocator);
    CHECK(read);
    return read ? Optional<BakedVolumeFile>(static_cast<BakedVolumeFile&&>(read.Value()))
                : Optional<BakedVolumeFile>();
}

// 정해진 수의 조각 뒤에 취소되는 splitter다.
class CancellingSplitter final : public BakeWorkSplitter {
public:
    explicit CancellingSplitter(usize pieces) noexcept : left_(pieces) {
    }

    ErrorCode RunPieces(usize count, Piece piece, const void* body) noexcept override {
        for (usize index = 0; index < count; ++index) {
            if (left_ == 0) {
                return ErrorCode::Cancelled;
            }

            --left_;
            if (const ErrorCode error = piece(body, index); error != ErrorCode::None) {
                return error;
            }
        }

        return ErrorCode::None;
    }

    void AddProgress(uint64) noexcept override {
    }

    usize Left() const noexcept {
        return left_;
    }

private:
    usize left_;
};

// 다 구운 폴더에서 볼륨 마무리만 따로 돌린다.
class VolumeFixture {
public:
    VolumeFixture() noexcept
        : folder(allocator), scene(allocator), tree(allocator), bricks(allocator), units(allocator),
          stored(allocator) {
        isReady = scene.IsReady() && folder.WriteScene(scene.Scene()) &&
                  RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success && PlanVolume() &&
                  ReadUnits();
    }

    ErrorCode Finish(BakeWorkSplitter& pool, Allocator& memory) noexcept {
        BakeUnitStore store(platform::PhysicalFileSystem(), folder.Out());
        BakeVolumeFinisher finisher(BakeVolumeFinisher::Input{.scene = scene.Scene(),
                                                              .sceneRevision = revision,
                                                              .units = units.View(),
                                                              .stored = stored.View(),
                                                              .tree = tree,
                                                              .bricks = bricks.View(),
                                                              .store = store},
                                    pool, memory);
        const ErrorCode error = finisher.Finish();
        hash = finisher.Volume();
        hasWriteFailed = finisher.HasWriteFailed();
        CHECK(hash.HasValue() == (error == ErrorCode::None));
        return error;
    }

    ErrorCode Finish() noexcept {
        BakeSerialSplitter pool;
        return Finish(pool, allocator);
    }

    SystemAllocator allocator;
    BakeRunFolder folder;
    VolumeScene scene;
    BakeVolumeTree tree;
    Array<uint32> bricks;
    Array<BakeWorkUnit> units;
    Array<StoredBakeUnit> stored;
    ContentHash revision;
    Optional<ContentHash> hash;
    bool hasWriteFailed = false;
    bool isReady = false;

private:
    bool PlanVolume() noexcept {
        WorkerScheduler scheduler(allocator);
        if (!scheduler.Start(WorkerSchedulerConfig{.workerCount = 1})) {
            return false;
        }

        BakeMemoryBudget budget(uint64{512} << 20);
        BakeSerialSplitter splitter;
        auto backend = MakeCpuBackend({.scheduler = &scheduler, .budget = &budget}, allocator);
        auto built = BuildBakeVolumeTree(scene.Scene(), splitter, allocator);
        const bool isBuilt =
            backend && built && backend.Value()->Prepare(scene.Scene(), {}) &&
            TrimBakeVolumeTree(built.Value(), scene.Scene(), *backend.Value(), splitter, {});
        if (backend) {
            backend.Value().Reset();
        }

        (void)scheduler.Shutdown();
        if (!isBuilt) {
            return false;
        }

        tree = static_cast<BakeVolumeTree&&>(built.Value());
        auto selected = SelectBakeVolumeBricks(tree, scene.Scene().bakedLevels.View(), allocator);
        if (!selected) {
            return false;
        }

        bricks = static_cast<Array<uint32>&&>(selected.Value());
        return true;
    }

    bool ReadUnits() noexcept {
        auto listed =
            ListBakeWorkUnits(scene.Scene(), static_cast<uint32>(bricks.Size()), allocator);
        Array<uint8> bytes(allocator);
        if (!listed || !WriteBakeScene(scene.Scene(), bytes)) {
            return false;
        }

        auto read = ReadBakeSceneRevision(bytes.View());
        if (!read) {
            return false;
        }

        revision = read.Value();
        units = static_cast<Array<BakeWorkUnit>&&>(listed.Value());
        for (const BakeWorkUnit& unit : units) {
            auto name = TryFormat(allocator, "units/{:08x}.rigu", unit.index);
            if (!name || !folder.Read(name.Value().View(), bytes)) {
                return false;
            }

            auto unitHash = ReadBakeUnitFileHash(bytes.View());
            StoredBakeUnit out;
            out.isUsable = true;
            if (!unitHash) {
                return false;
            }

            out.hash = unitHash.Value();
            if (!stored.TryPushBack(out)) {
                return false;
            }
        }

        return true;
    }
};

// left의 brick이 right에도 같은 texel로 있는지다.
bool HasSameBrick(const BakedVolume& left, usize brick, const BakedVolume& right) noexcept {
    for (usize other = 0; other < right.bricks.Size(); ++other) {
        if (right.bricks[other].step != left.bricks[brick].step ||
            right.bricks[other].cell != left.bricks[brick].cell) {
            continue;
        }

        for (usize texel = 0; texel < BakedVolumeBrickTexels; ++texel) {
            if (left.texels[brick * BakedVolumeBrickTexels + texel] !=
                right.texels[other * BakedVolumeBrickTexels + texel]) {
                return false;
            }
        }

        return true;
    }

    return false;
}

// published가 고르는 벽돌이 두 결과에서 같은지다. 수를 count에 돌려준다.
template <typename Published>
bool SamePublished(const BakedVolume& whole, const BakedVolume& part, const Published& published,
                   uint32& count) noexcept {
    uint32 wholeCount = 0;
    for (usize brick = 0; brick < whole.bricks.Size(); ++brick) {
        if (published(whole.bricks[brick])) {
            ++wholeCount;
            if (!HasSameBrick(whole, brick, part)) {
                return false;
            }
        }
    }

    count = 0;
    for (const BakeVolumeBrick& brick : part.bricks) {
        count += published(brick) ? 1 : 0;
    }

    return count == wholeCount;
}

} // namespace

// 없거나 상했거나 조건이 다른 파일만 다시 만든다. 조각의 순서는 값을 바꾸지 않는다.
TEST(FinishVolume_RemakesOnlyWhenNeeded) {
    VolumeFixture fixture;
    REQUIRE(fixture.isReady);
    REQUIRE(fixture.units[fixture.units.Size() - 2].kind == BakeWorkUnitKind::VolumeBricks);
    const uint64 work = BakeVolumeFinisher::WorkOf(fixture.bricks.Size());
    Array<uint8> original(fixture.allocator);
    REQUIRE(fixture.folder.Read(VolumeName, original));
    auto file = ReadBakedVolumeFile(original.View(), AnyBricks, fixture.allocator);
    REQUIRE(file);

    // 조건이 같으면 있는 파일을 그대로 쓴다. 통계만 바꾼 파일로 알아본다.
    ++file.Value().baked.trimmedBricks;
    Array<uint8> marked(fixture.allocator);
    auto markedHash = WriteBakedVolumeFile(file.Value().baked, marked);
    REQUIRE(markedHash);
    REQUIRE(fixture.folder.WriteOut(VolumeName, marked.View()));
    BakeSerialSplitter reused;
    REQUIRE(fixture.Finish(reused, fixture.allocator) == ErrorCode::None);
    CHECK(fixture.hash == Optional<ContentHash>(markedHash.Value()));
    CHECK(reused.Work() == work);

    Array<uint8> damaged(fixture.allocator);
    REQUIRE(damaged.TryAppend(marked.View()));
    damaged[damaged.Size() / 2] ^= 1;
    ++file.Value().baked.key.postProcessVersion;
    Array<uint8> outdated(fixture.allocator);
    REQUIRE(WriteBakedVolumeFile(file.Value().baked, outdated));
    const Span<const uint8> unusable[] = {damaged.View(), outdated.View(), {}};
    for (const Span<const uint8> bytes : unusable) {
        REQUIRE((bytes.IsEmpty() ? fixture.folder.Remove(VolumeName)
                                 : fixture.folder.WriteOut(VolumeName, bytes)));
        BakeSerialSplitter pool(bytes.IsEmpty());
        REQUIRE(fixture.Finish(pool, fixture.allocator) == ErrorCode::None);
        CHECK(fixture.hash == Optional<ContentHash>(file.Value().hash));
        CHECK(pool.Work() == work);
        Array<uint8> remade(fixture.allocator);
        REQUIRE(fixture.folder.Read(VolumeName, remade));
        CHECK(remade == original);
    }
}

// 계산한 뒤에 단위 파일이 바뀌면 그 값으로 만들지 않는다.
TEST(FinishVolume_RejectsChangedUnitFile) {
    VolumeFixture fixture;
    REQUIRE(fixture.isReady);
    REQUIRE(fixture.folder.Remove(VolumeName));
    auto name = TryFormat(fixture.allocator, "units/{:08x}.rigu", fixture.units.Size() - 1);
    auto otherName = TryFormat(fixture.allocator, "units/{:08x}.rigu", fixture.units.Size() - 2);
    REQUIRE((name && otherName));
    Array<uint8> original(fixture.allocator);
    Array<uint8> changed(fixture.allocator);
    REQUIRE(fixture.folder.Read(name.Value().View(), original));
    REQUIRE(changed.TryAppend(original.View()));
    changed[changed.Size() / 2] ^= 1;
    REQUIRE(fixture.folder.WriteOut(name.Value().View(), changed.View()));
    CHECK(fixture.Finish() == ErrorCode::CorruptData);

    // 온전하지만 다른 단위의 파일이다.
    REQUIRE(fixture.folder.Read(otherName.Value().View(), changed));
    REQUIRE(fixture.folder.WriteOut(name.Value().View(), changed.View()));
    CHECK(fixture.Finish() == ErrorCode::CorruptData);

    REQUIRE(fixture.folder.Remove(name.Value().View()));
    CHECK(fixture.Finish() == ErrorCode::CorruptData);
    CHECK(!fixture.folder.Has(VolumeName));
    CHECK(!fixture.hasWriteFailed);

    REQUIRE(fixture.folder.WriteOut(name.Value().View(), original.View()));
    CHECK(fixture.Finish() == ErrorCode::None);
}

TEST(FinishVolume_StopsAtCancelAndMemoryLimit) {
    VolumeFixture fixture;
    REQUIRE(fixture.isReady);
    REQUIRE(fixture.folder.Remove(VolumeName));

    // 모두 몇 조각인지 센 뒤 처음과 가운데와 마지막 조각 앞에서 멈춘다.
    constexpr usize Plenty = usize{1} << 40;
    CancellingSplitter whole(Plenty);
    REQUIRE(fixture.Finish(whole, fixture.allocator) == ErrorCode::None);
    const usize pieces = Plenty - whole.Left();
    REQUIRE(fixture.folder.Remove(VolumeName));
    for (const usize count : {usize{0}, pieces / 2, pieces - 1}) {
        CancellingSplitter pool(count);
        CHECK(fixture.Finish(pool, fixture.allocator) == ErrorCode::Cancelled);
        CHECK(!fixture.folder.Has(VolumeName));
    }

    // 표본 값도 담지 못한다.
    BakeMemoryBudget budget(uint64{64} << 10);
    {
        BakeBudgetAllocator memory(fixture.allocator, budget);
        BakeSerialSplitter pool;
        CHECK(fixture.Finish(pool, memory) == ErrorCode::OutOfMemory);
    }

    CHECK(budget.WasRefused());
    CHECK(budget.UsedBytes() == 0);
    CHECK(!fixture.folder.Has(VolumeName));
}

TEST(FinishVolume_ReportsWriteFailure) {
    SystemAllocator allocator;
    VolumeScene scene(allocator);
    BakeRunFolder folder(allocator);
    REQUIRE((scene.IsReady() && folder.WriteScene(scene.Scene())));
    // 볼륨 파일의 자리에 폴더가 있다.
    const uint8 garbage[] = {1, 2, 3};
    REQUIRE(folder.WriteOut("final/volume.rigv/x", Span<const uint8>(garbage)));
    CHECK(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Failed);
    CHECK(!folder.Has(BakeResultFileName));
    Array<uint8> bytes(allocator);
    REQUIRE(folder.Read(BakeDiagnosticFileName, bytes));
    auto found = ReadBakeDiagnosticFile(
        StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), allocator);
    REQUIRE(found);
    REQUIRE(found.Value().Size() == 1);
    CHECK(found.Value()[0].code == IgnisDiagnosticCode::WorkerFailed);
    CHECK(found.Value()[0].detail == static_cast<uint64>(BakeWorkerFailure::WriteFailed));
}

// 볼륨이 없어졌는데 옛 파일을 지우지 못해도 실패다. 지우지 못한 파일이 새 결과처럼 보이면 안 된다.
TEST(FinishVolume_ReportsDeleteFailure) {
    SystemAllocator allocator;
    VolumeScene scene(allocator);
    REQUIRE(scene.IsReady());
    for (BakeInstance& instance : scene.Scene().instances) {
        instance.flags &= ~BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
    }

    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    const uint8 garbage[] = {1, 2, 3};
    REQUIRE(folder.WriteOut("final/volume.rigv/x", Span<const uint8>(garbage)));
    CHECK(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Failed);
    CHECK(!folder.Has(BakeResultFileName));
}

// Level 하나만 골라 구워도 그 Level이 게시할 벽돌은 전체를 구운 것과 byte가 같다(14.18.8절). 주
// Level은 거친 벽돌도 게시한다.
TEST(FinishVolume_ChosenLevelMatchesWholeBake) {
    SystemAllocator allocator;
    VolumeScene scene(allocator);
    BakeRunFolder wholeFolder(allocator);
    REQUIRE((scene.IsReady() && wholeFolder.WriteScene(scene.Scene())));
    REQUIRE(RunBake(DescOf(wholeFolder), allocator) == BakeWorkerExit::Success);
    const Optional<BakedVolumeFile> whole = VolumeOf(wholeFolder, allocator);
    REQUIRE(whole.HasValue());

    Array<uint32>& levels = scene.Scene().bakedLevels;
    REQUIRE((levels.Size() == 2 && levels.TryResize(1)));
    for (const uint32 level : {0u, OtherLevel}) {
        levels[0] = level;
        BakeRunFolder folder(allocator);
        REQUIRE(folder.WriteScene(scene.Scene()));
        REQUIRE(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success);
        const Optional<BakedVolumeFile> part = VolumeOf(folder, allocator);
        REQUIRE(part.HasValue());
        CHECK(part.Value().baked.bricks.Size() < whole.Value().baked.bricks.Size());
        uint32 count = 0;
        CHECK(SamePublished(
            whole.Value().baked, part.Value().baked,
            [level](const BakeVolumeBrick& brick) noexcept {
                return brick.step == 0 ? brick.level == level : level == 0;
            },
            count));
        CHECK(count > 0);

        // 미리 보는 볼륨도 고른 Level의 벽돌만 담는다.
        BakeRunFolder shown(allocator);
        REQUIRE(shown.WriteScene(scene.Scene()));
        BakePreviewViewer viewer(shown, scene.Scene(), allocator);
        BakeRunDesc desc = DescOf(shown);
        desc.preview = &viewer;
        REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
        CHECK(BakeRunFolder::SameFile(folder, shown, VolumeName));
        REQUIRE(viewer.volumeBricks.Size() == 2);
        for (const usize bricks : viewer.volumeBricks) {
            CHECK(bricks == part.Value().baked.bricks.Size());
        }
    }
}

} // namespace rocks::ignis::test::finish_volume_tests_file
