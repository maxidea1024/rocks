// worker의 마무리 단계 시험(Docs/Design/Ignis 14.15.2·14.15.10절): 할당 파일을 언제 다시 만드는지,
// 도중에 멈췄다 이은 결과가 같은지, denoiser에 넘기는 그림, 바뀐 단위 파일과 메모리 상한·취소를
// 본다.
#include "../../IgnisCore/Tests/BakeFileTestScene.h"
#include "../../IgnisCore/Tests/BakeSerialSplitter.h"
#include "../Private/BakeFinisher.h"
#include "BakeRunFolder.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeBudgetAllocator.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Lightmap/BakedAllocationFile.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <IgnisRunner/RunBake.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::finish_bake_tests_file {

namespace {

constexpr uint32 Threads = 4;
constexpr uint32 Samples = 2;
constexpr uint32 PlateCount = 20;
constexpr uint32 VolumeUnits = BakeFileTestScene::VolumeUnits;
// 할당 한 묶음의 가장 작은 상한이다(14.15.2절).
constexpr uint32 FirstBatchAllocations = 16;
constexpr uint64 Budget = uint64{512} << 20;

BakeRunDesc DescOf(const BakeRunFolder& folder) noexcept {
    BakeRunDesc desc;
    desc.scenePath = folder.ScenePath();
    desc.outDirectory = folder.Out();
    desc.threads = Threads;
    desc.memoryBudgetBytes = Budget;
    return desc;
}

bool Prepare(BakeRunFolder& folder, Allocator& allocator) noexcept {
    BakeFileTestScene scene(PlateCount, Samples, allocator);
    return scene.IsReady() && folder.WriteScene(scene.Scene());
}

// 파일의 가운데 byte를 바꾼다.
bool Damage(BakeRunFolder& folder, StringView name, Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    if (!folder.Read(name, bytes) || bytes.IsEmpty()) {
        return false;
    }

    bytes[bytes.Size() / 2] ^= 1;
    return folder.WriteOut(name, bytes.View());
}

// 할당의 texel 상태를 그 할당 파일의 해시로 읽는다.
bool ReadMarks(BakeRunFolder& folder, uint32 allocation, uint32 side, Array<uint8>& out,
               Allocator& allocator) noexcept {
    auto file = TryFormat(allocator, "final/{:08x}.rigl", allocation);
    auto marks = TryFormat(allocator, "final/{:08x}.texels", allocation);
    Array<uint8> bytes(allocator);
    if (!file || !marks || !folder.Read(file.Value().View(), bytes)) {
        return false;
    }

    auto baked = ReadBakedAllocationFile(bytes.View(), 1, allocator);
    return baked && folder.Read(marks.Value().View(), bytes) &&
           ReadLightmapTexelMarkFile(bytes.View(), {baked.Value().hash, side, side}, out);
}

// 부른 그림의 크기를 세고 값은 그대로 두는 denoiser다.
class CountingDenoiser final : public BakeDenoiser {
public:
    StringView Identity() const noexcept override {
        return "counting";
    }

    Result<uint32> PrepareBatch(const BakeDenoiseBatch& batch) noexcept override {
        ++prepares;
        CHECK(!batch.images.IsEmpty());
        CHECK(batch.parallel >= 1);
        preparedTexels = 0;
        for (const BakeImageSize& image : batch.images) {
            preparedTexels = math::Max(preparedTexels, image.TexelCount());
        }

        minCallerBytes = math::Min(minCallerBytes, batch.callerBytes + batch.callerBytesPerImage);
        return prepareError == ErrorCode::None
                   ? Result<uint32>::Success(math::Min(batch.parallel, ready))
                   : Result<uint32>::Failure(prepareError);
    }

    ErrorCode Denoise(const BakeDenoiseImage& image, BakeWorkSplitter&,
                      Allocator&) noexcept override {
        CHECK(image.texels.Size() <= preparedTexels);
        CHECK(image.texels.Size() == static_cast<usize>(image.width) * image.height);
        ++calls;
        texels += image.texels.Size();
        maxWidth = image.width > maxWidth ? image.width : maxWidth;
        if (cancelOnCall != nullptr) {
            (void)cancelOnCall->Cancel();
        }

        return denoiseError;
    }

    // 시험은 한 스레드로 부른다.
    uint32 calls = 0;
    usize texels = 0;
    uint32 maxWidth = 0;
    uint64 preparedTexels = 0;
    uint32 prepares = 0;
    // PrepareBatch가 돌려줄 함께 도는 수의 상한이다.
    uint32 ready = NumericLimits<uint32>::Max();
    uint64 minCallerBytes = NumericLimits<uint64>::Max();
    ErrorCode prepareError = ErrorCode::None;
    ErrorCode denoiseError = ErrorCode::None;
    CancelSource* cancelOnCall = nullptr;
};

// 단위까지 구운 폴더에서 마무리 단계만 따로 돌린다.
class FinishFixture {
public:
    explicit FinishFixture(LightBakeDenoiseMode mode) noexcept
        : folder(allocator), scene(SmallPlates, 1, allocator), units(allocator), stored(allocator) {
        scene.AddPlate(Vec3(0.0f, 40.0f, -20.0f), 25.0f, LargeResolution, false);
        scene.Scene().settings.denoise = mode;
        auto listed = ListBakeWorkUnits(scene.Scene(), 0, allocator);
        if (!scene.IsReady() || !listed || !folder.WriteScene(scene.Scene()) ||
            RunBake(DescOf(folder), allocator) != BakeWorkerExit::Success) {
            return;
        }

        units = static_cast<Array<BakeWorkUnit>&&>(listed.Value());
        Array<uint8> bytes(allocator);
        for (const BakeWorkUnit& unit : units) {
            auto name = TryFormat(allocator, "units/{:08x}.rigu", unit.index);
            StoredBakeUnit out;
            if (!name || !folder.Read(name.Value().View(), bytes)) {
                return;
            }

            auto hash = ReadBakeUnitFileHash(bytes.View());
            if (!hash) {
                return;
            }

            out.isUsable = true;
            out.hash = hash.Value();
            if (!stored.TryPushBack(out)) {
                return;
            }
        }

        isReady = true;
    }

    // 모든 할당을 끝내거나 처음 실패한 이유를 돌려준다.
    ErrorCode Finish(BakeDenoiser& denoiser, const CancelToken& cancel, Allocator& memory,
                     uint32 threads = 1) noexcept {
        BakeUnitStore store(platform::PhysicalFileSystem(), folder.Out());
        BakeSerialSplitter pool;
        BakeFinisher finisher(BakeFinisher::Input{.scene = scene.Scene(),
                                                  .sceneRevision = revision,
                                                  .units = units.View(),
                                                  .stored = stored.View(),
                                                  .denoiser = denoiser,
                                                  .store = store,
                                                  .cancel = cancel,
                                                  .threads = threads},
                              pool, memory);
        ErrorCode error = finisher.Prepare();
        while (error == ErrorCode::None && !finisher.IsDone()) {
            error = finisher.FinishBatch();
        }

        written = finisher.WrittenCount();
        return error;
    }

    static constexpr uint32 SmallPlates = 3;
    static constexpr uint32 LargeResolution = 130;
    static constexpr uint32 LightmapUnits = SmallPlates + 9;

    SystemAllocator allocator;
    BakeRunFolder folder;
    BakeFileTestScene scene;
    Array<BakeWorkUnit> units;
    Array<StoredBakeUnit> stored;
    ContentHash revision;
    uint32 written = 0;
    bool isReady = false;
};

} // namespace

// 없거나 상한 할당 파일만 다시 만든다. 단위를 다시 계산해도 값이 같으면 그 할당은 그대로다.
TEST(FinishBake_RemakesOnlyMissingAllocations) {
    SystemAllocator allocator;
    BakeRunFolder once(allocator);
    BakeRunFolder folder(allocator);
    REQUIRE((Prepare(once, allocator) && Prepare(folder, allocator)));
    REQUIRE(RunBake(DescOf(once), allocator) == BakeWorkerExit::Success);
    REQUIRE(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success);
    CHECK(folder.AllocationFileCount() == PlateCount);

    // 정확히 둘을 쓰면 끝까지 가고, 둘에서 멈추게 하면 멈춘다.
    BakeRunDesc desc = DescOf(folder);
    for (const uint32 limit : {3u, 2u}) {
        REQUIRE(folder.Remove("final/00000003.rigl"));
        REQUIRE(Damage(folder, "final/00000004.rigl", allocator));
        desc.hooks.cancelAfterAllocations = limit;
        CHECK(RunBake(desc, allocator) ==
              (limit == 3 ? BakeWorkerExit::Success : BakeWorkerExit::Cancelled));
        CHECK(folder.Has(BakeResultFileName) == (limit == 3));
        CHECK((limit != 3 || BakeRunFolder::SameResults(once, folder, PlateCount + VolumeUnits)));
    }

    // 단위 하나를 지워도 같은 값으로 다시 계산되므로 할당 파일은 하나도 쓰지 않는다.
    REQUIRE(folder.Remove("units/00000005.rigu"));
    desc.hooks.cancelAfterAllocations = 1;
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(once, folder, PlateCount + VolumeUnits));

    // 장면에 없는 번호와 쓰다 만 임시 파일은 지우고, 모르는 파일은 남긴다.
    const uint8 garbage[] = {1, 2, 3};
    REQUIRE(folder.WriteOut("final/00000100.rigl", Span<const uint8>(garbage)));
    REQUIRE(folder.WriteOut("final/00000004.rigl.1.tmp", Span<const uint8>(garbage)));
    REQUIRE(folder.WriteOut("final/volume.rigv.1.tmp", Span<const uint8>(garbage)));
    REQUIRE(folder.WriteOut("final/notes.txt", Span<const uint8>(garbage)));
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(folder.AllocationFileCount() == PlateCount);
    CHECK(!folder.Has("final/volume.rigv.1.tmp"));
    CHECK(folder.Has("final/notes.txt"));
}

// 값을 쓸 수 없는 texel, 표면이 없는 texel, 여백을 갈라 적는다. 라이트맵 값이나 결과 파일로는 셋을
// 가를 수 없다.
TEST(FinishBake_WritesTexelMarks) {
    constexpr uint32 Side = 16;
    constexpr uint32 Buried = 1;
    SystemAllocator allocator;
    BakeRunFolder folder(allocator);
    BakeFileTestScene scene(1, Samples, allocator);
    scene.AddHalfBuriedPlate(Vec3(0.0f, 40.0f, -20.0f), 20.0f, Side);
    REQUIRE((scene.IsReady() && folder.WriteScene(scene.Scene())));
    REQUIRE(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success);
    Array<uint8> marks(allocator);
    REQUIRE(ReadMarks(folder, Buried, Side, marks, allocator));
    // 상자의 벽과 UV의 끝이 지나는 줄은 표본의 자리에 따라 갈린다.
    constexpr uint32 LastValidColumn = 5;
    constexpr uint32 FirstInvalidColumn = 8;
    constexpr uint32 LastCoveredRow = 6;
    constexpr uint32 FirstEmptyRow = 9;
    for (uint32 y = 0; y < Side; ++y) {
        for (uint32 x = 0; x < Side; ++x) {
            const auto mark = static_cast<LightmapTexelMark>(marks[y * Side + x]);
            if (x == 0 || y == 0 || x == Side - 1 || y == Side - 1) {
                CHECK(mark == LightmapTexelMark::Border);
            } else if (y >= FirstEmptyRow) {
                CHECK(mark == LightmapTexelMark::Empty);
            } else if (y <= LastCoveredRow && x <= LastValidColumn) {
                CHECK(mark == LightmapTexelMark::Valid);
            } else if (y <= LastCoveredRow && x >= FirstInvalidColumn) {
                CHECK(mark == LightmapTexelMark::Invalid);
            }
        }
    }
}

// 상태 파일은 결과에 들지 않는다. 없거나 상해도 할당을 다시 만들지 않고, 할당을 다시 만들면 상태도
// 같은 byte로 다시 쓴다.
TEST(FinishBake_KeepsTexelMarksOutOfResult) {
    constexpr StringView First = "final/00000003.texels";
    SystemAllocator allocator;
    BakeRunFolder once(allocator);
    BakeRunFolder folder(allocator);
    REQUIRE((Prepare(once, allocator) && Prepare(folder, allocator)));
    REQUIRE(RunBake(DescOf(once), allocator) == BakeWorkerExit::Success);
    REQUIRE(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success);
    REQUIRE(BakeRunFolder::SameFile(once, folder, First));

    // 할당 파일을 하나라도 쓰면 멈춘다.
    BakeRunDesc desc = DescOf(folder);
    desc.hooks.cancelAfterAllocations = 1;
    REQUIRE(folder.Remove(First));
    REQUIRE(Damage(folder, "final/00000004.texels", allocator));
    const uint8 garbage[] = {1, 2, 3};
    REQUIRE(folder.WriteOut("final/00000100.texels", Span<const uint8>(garbage)));
    REQUIRE(folder.WriteOut("final/00000004.texels.1.tmp", Span<const uint8>(garbage)));
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(once, folder, PlateCount + VolumeUnits));
    CHECK(!folder.Has(First));
    CHECK((!folder.Has("final/00000100.texels") && !folder.Has("final/00000004.texels.1.tmp")));

    desc.hooks.cancelAfterAllocations = 2;
    REQUIRE(folder.Remove("final/00000003.rigl"));
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameFile(once, folder, First));
}

TEST(FinishBake_ResumesAfterCancel) {
    SystemAllocator allocator;
    BakeRunFolder once(allocator);
    BakeRunFolder folder(allocator);
    REQUIRE((Prepare(once, allocator) && Prepare(folder, allocator)));
    REQUIRE(RunBake(DescOf(once), allocator) == BakeWorkerExit::Success);

    BakeRunDesc desc = DescOf(folder);
    desc.threads = 1;
    desc.hooks.cancelAfterAllocations = 1;
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Cancelled);
    CHECK(folder.UnitFileCount() == PlateCount + VolumeUnits);
    CHECK(folder.AllocationFileCount() == FirstBatchAllocations);
    CHECK(!folder.Has(BakeResultFileName));

    // 남은 것만 쓴다.
    desc.threads = Threads;
    desc.hooks.cancelAfterAllocations = PlateCount - FirstBatchAllocations + 1;
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(once, folder, PlateCount + VolumeUnits));
}

// 큰 할당은 안쪽을 나누고 작은 할당은 여럿을 함께 처리한다. 스레드 수와 관계없이 같은 파일이다.
TEST(FinishBake_IgnoresThreadCount) {
    // 이보다 크면 하나씩 처리한다.
    constexpr uint32 LargeTexels = 65536;
    constexpr uint32 LargeResolution = 260;
    constexpr uint32 LargeUnits = 25;
    constexpr uint32 SmallPlates = 5;
    static_assert(LargeResolution * LargeResolution > LargeTexels);
    struct Case {
        LightBakeDenoiseMode mode;
        LightBakeDenoiser denoiser;
        StringView identity;
    };

    constexpr auto Firefly = LightBakeDenoiser::FireflyRemover;
    constexpr auto Oidn = LightBakeDenoiser::Oidn;
    for (const Case& test :
         {Case{LightBakeDenoiseMode::None, Oidn, "none"},
          Case{LightBakeDenoiseMode::OnCompletion, Firefly, "firefly 1"},
          Case{LightBakeDenoiseMode::DuringInteractivePreview, Firefly, "firefly 1"},
          Case{LightBakeDenoiseMode::OnCompletion, Oidn, "oidn 2.5.1"},
          Case{LightBakeDenoiseMode::DuringInteractivePreview, Oidn, "oidn 2.5.1"}}) {
        SystemAllocator allocator;
        BakeFileTestScene scene(SmallPlates, 1, allocator);
        scene.AddPlate(Vec3(0.0f, 40.0f, -20.0f), 25.0f, LargeResolution, false);
        scene.Scene().settings.denoise = test.mode;
        scene.Scene().settings.denoiser = test.denoiser;
        REQUIRE(scene.IsReady());
        BakeRunFolder one(allocator);
        BakeRunFolder many(allocator);
        REQUIRE((one.WriteScene(scene.Scene()) && many.WriteScene(scene.Scene())));
        BakeRunDesc desc = DescOf(one);
        desc.threads = 1;
        REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
        REQUIRE(RunBake(DescOf(many), allocator) == BakeWorkerExit::Success);
        CHECK(BakeRunFolder::SameResults(one, many, SmallPlates + LargeUnits + VolumeUnits));

        Array<uint8> bytes(allocator);
        REQUIRE(one.Read(BakeResultFileName, bytes));
        auto result = ReadBakeResultFile(bytes.View(), allocator);
        REQUIRE(result);
        CHECK(result.Value().denoiser.View().StartsWith(test.identity));
        REQUIRE(one.Read("final/00000005.rigl", bytes));
        auto baked = ReadBakedAllocationFile(bytes.View(), 1, allocator);
        REQUIRE(baked);
        CHECK(baked.Value().baked.key.width == LargeResolution);
        CHECK(baked.Value().baked.layers == (BakedHighQualityLayer | BakedLowQualityLayer));
        REQUIRE(baked.Value().baked.relevantStaticLights.Size() == 1);
        // 여백까지 채워 덮이지 않은 texel이 없다.
        uint32 empty = 0;
        for (const uint8 coverage : baked.Value().baked.coverage) {
            empty += coverage == 0 ? 1 : 0;
        }

        CHECK(empty == 0);
    }
}

// 끝난 뒤의 denoise는 할당마다 한 번, 미리보기와 맞추는 denoise는 tile마다 한 번이다.
TEST(FinishBake_DenoisesAllocationsOrTiles) {
    constexpr uint32 TileSize = 64;
    for (const bool isTiled : {false, true}) {
        FinishFixture fixture(isTiled ? LightBakeDenoiseMode::DuringInteractivePreview
                                      : LightBakeDenoiseMode::OnCompletion);
        REQUIRE(fixture.isReady);
        CountingDenoiser denoiser;
        CHECK(fixture.Finish(denoiser, {}, fixture.allocator) == ErrorCode::None);
        CHECK(fixture.written == FinishFixture::SmallPlates + 1);
        CHECK(denoiser.calls ==
              (isTiled ? FinishFixture::LightmapUnits : FinishFixture::SmallPlates + 1));
        CHECK(denoiser.maxWidth == (isTiled ? TileSize : FinishFixture::LargeResolution));
        constexpr usize SmallTexels =
            usize{BakeFileTestScene::PlateResolution} * BakeFileTestScene::PlateResolution;
        CHECK(denoiser.texels ==
              FinishFixture::SmallPlates * SmallTexels +
                  usize{FinishFixture::LargeResolution} * FinishFixture::LargeResolution);

        // 어떤 묶음에서든 할당 전체의 texel 값을 센다.
        CHECK(denoiser.minCallerBytes > SmallTexels * sizeof(LightmapTexelValue));

        // 조건이 같으면 다시 하지 않고, 거를 준비도 하지 않는다.
        denoiser.prepares = 0;
        CHECK(fixture.Finish(denoiser, {}, fixture.allocator) == ErrorCode::None);
        CHECK(fixture.written == 0);
        CHECK(denoiser.prepares == 0);
    }
}

// 함께 거를 수가 스레드보다 적으면 그만큼씩 나눠 처리한다.
TEST(FinishBake_LimitsBatchToReadyFilters) {
    constexpr uint32 ThreadCount = 4;
    constexpr uint32 Allocations = FinishFixture::SmallPlates + 1;
    struct Case {
        uint32 ready;
        uint32 prepares;
    };

    // 할당이 모두 작으므로 막지 않으면 묶음은 하나다.
    for (const Case& test : {Case{1, Allocations}, Case{2, 2}, Case{ThreadCount, 1}}) {
        FinishFixture fixture(LightBakeDenoiseMode::OnCompletion);
        REQUIRE(fixture.isReady);
        CountingDenoiser denoiser;
        denoiser.ready = test.ready;
        CHECK(fixture.Finish(denoiser, {}, fixture.allocator, ThreadCount) == ErrorCode::None);
        CHECK(denoiser.prepares == test.prepares);
        CHECK(denoiser.calls == Allocations);
        CHECK(fixture.written == Allocations);
    }
}

// 계산한 뒤에 바뀐 단위 파일로는 결과를 만들지 않는다.
TEST(FinishBake_FindsChangedUnitFile) {
    FinishFixture fixture(LightBakeDenoiseMode::OnCompletion);
    REQUIRE(fixture.isReady);
    CountingDenoiser denoiser;
    Array<uint8> original(fixture.allocator);
    REQUIRE(fixture.folder.Read("units/00000001.rigu", original));
    REQUIRE(Damage(fixture.folder, "units/00000001.rigu", fixture.allocator));
    CHECK(fixture.Finish(denoiser, {}, fixture.allocator) == ErrorCode::CorruptData);

    // 온전하지만 다른 단위의 파일이다.
    Array<uint8> other(fixture.allocator);
    REQUIRE(fixture.folder.Read("units/00000002.rigu", other));
    REQUIRE(fixture.folder.WriteOut("units/00000001.rigu", other.View()));
    CHECK(fixture.Finish(denoiser, {}, fixture.allocator) == ErrorCode::CorruptData);

    REQUIRE(fixture.folder.Remove("units/00000001.rigu"));
    CHECK(fixture.Finish(denoiser, {}, fixture.allocator) == ErrorCode::CorruptData);

    REQUIRE(fixture.folder.WriteOut("units/00000001.rigu", original.View()));
    CHECK(fixture.Finish(denoiser, {}, fixture.allocator) == ErrorCode::None);
}

TEST(FinishBake_StopsAtMemoryLimit) {
    FinishFixture fixture(LightBakeDenoiseMode::OnCompletion);
    REQUIRE(fixture.isReady);
    CountingDenoiser denoiser;
    // 작은 할당은 되지만 큰 할당의 texel 값은 담지 못한다.
    constexpr uint64 Limit = uint64{256} << 10;
    static_assert(Limit < sizeof(LightmapTexelValue) * FinishFixture::LargeResolution *
                              FinishFixture::LargeResolution);
    BakeMemoryBudget budget(Limit);
    {
        BakeBudgetAllocator memory(fixture.allocator, budget);
        CHECK(fixture.Finish(denoiser, {}, memory) == ErrorCode::OutOfMemory);
    }

    CHECK(budget.WasRefused());
    CHECK(budget.UsedBytes() == 0);
}

// denoiser가 실패하면 원래 값으로 넘어가지 않고 굽기를 그만둔다.
TEST(FinishBake_FailsWithDenoiser) {
    FinishFixture fixture(LightBakeDenoiseMode::OnCompletion);
    REQUIRE(fixture.isReady);
    REQUIRE(fixture.folder.Remove("final/00000000.rigl"));
    CountingDenoiser denoiser;
    denoiser.prepareError = ErrorCode::DependencyFailed;
    CHECK(fixture.Finish(denoiser, {}, fixture.allocator) == ErrorCode::DependencyFailed);
    CHECK(denoiser.calls == 0);
    denoiser.prepareError = ErrorCode::None;
    denoiser.denoiseError = ErrorCode::DependencyFailed;
    CHECK(fixture.Finish(denoiser, {}, fixture.allocator) == ErrorCode::DependencyFailed);
    CHECK(denoiser.calls == 1);
    CHECK(fixture.written == 0);
    CHECK(!fixture.folder.Has("final/00000000.rigl"));
}

TEST(FinishBake_CancelsInsideAllocation) {
    FinishFixture fixture(LightBakeDenoiseMode::OnCompletion);
    REQUIRE(fixture.isReady);
    auto source = CancelSource::Create(fixture.allocator);
    REQUIRE(source);
    CountingDenoiser denoiser;
    denoiser.cancelOnCall = &source.Value();
    CHECK(fixture.Finish(denoiser, source.Value().Token(), fixture.allocator) ==
          ErrorCode::Cancelled);
    CHECK(denoiser.calls == 1);
    CHECK(fixture.written == 0);
}

} // namespace rocks::ignis::test::finish_bake_tests_file
