// worker 본체 시험(Docs/Design/Ignis 14.10.12·14.10.13절): 이어 구운 결과가 한 번에 구운 것과
// 같은지, 손상되거나 조건이 다른 단위 파일을 다시 계산하는지, 실패할 때 남기는 진단과 옛 결과
// 처리를 본다.
#include "../../IgnisCore/Tests/BakeFileTestScene.h"
#include "../../IgnisCore/Tests/BakeSerialSplitter.h"
#include "BakeRunFolder.h"

#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeDepthMapUnitFile.h>
#include <IgnisCore/Backend/BakeShadowUnitFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Backend/BakeUnitFileField.h>
#include <IgnisCore/Backend/BakeVolumeUnitFile.h>
#include <IgnisCore/Estimate/BakeSampleCounts.h>
#include <IgnisCore/Lightmap/BakePostProcessVersion.h>
#include <IgnisCore/Lightmap/BakedAllocationFile.h>
#include <IgnisCore/Worker/BakeDiagnosticFile.h>
#include <IgnisCore/Volume/BakeVolumePoint.h>
#include <IgnisCore/Volume/BakeVolumeSelection.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Worker/BakeSampleSource.h>
#include <IgnisCore/Worker/BakeWorkerFailure.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <IgnisCpu/MakeCpuBackend.h>
#include <IgnisRunner/BakeWorkerArguments.h>
#include <IgnisRunner/RunBake.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::run_bake_tests_file {

namespace {

constexpr uint32 Threads = 4;
constexpr uint32 Samples = 4;
// 한 묶음(16)을 넘겨 도중에 멈출 수 있게 한다.
constexpr uint32 UnitCount = 20;
constexpr uint32 VolumeUnits = BakeFileTestScene::VolumeUnits;
constexpr uint32 TotalUnits = UnitCount + VolumeUnits;
constexpr uint32 FirstBatchUnits = 16;
constexpr uint64 Budget = uint64{512} << 20;

BakeRunDesc DescOf(const BakeRunFolder& folder) noexcept {
    BakeRunDesc desc;
    desc.scenePath = folder.ScenePath();
    desc.outDirectory = folder.Out();
    desc.threads = Threads;
    desc.memoryBudgetBytes = Budget;
    return desc;
}

Array<BakeRunDiagnostic> DiagnosticsOf(const BakeRunFolder& folder, Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(folder.Read(BakeDiagnosticFileName, bytes));
    auto read = ReadBakeDiagnosticFile(
        StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), allocator);
    CHECK(read);
    return read ? static_cast<Array<BakeRunDiagnostic>&&>(read.Value())
                : Array<BakeRunDiagnostic>(allocator);
}

// 장면을 쓴 폴더다. 같은 seed의 장면은 byte가 같다.
bool Prepare(BakeRunFolder& folder, uint32 samples, Allocator& allocator) noexcept {
    BakeFileTestScene scene(UnitCount, samples, allocator);
    return scene.IsReady() && folder.WriteScene(scene.Scene());
}

// worker가 진단을 남기도록 투과 층이 넘치는 장면을 쓴다.
bool PrepareLayered(BakeRunFolder& folder, Allocator& allocator) noexcept {
    constexpr uint32 Layers = 9;
    BakeFileTestScene scene(UnitCount, Samples, allocator);
    scene.AddGlassStack(Layers);
    return scene.IsReady() && folder.WriteScene(scene.Scene());
}

// 볼륨의 셀이 작아 볼륨 단위가 여럿인 장면이다.
class VolumeScene {
public:
    static constexpr uint32 Plates = 2;
    static constexpr uint32 CellSize = 8;

    explicit VolumeScene(Allocator& allocator) noexcept : scene_(Plates, 1, allocator) {
        BakeSceneSettings& settings = scene_.Scene().settings;
        settings.volumeLightmapDetailCellSize = CellSize;
        settings.volumeLightmapQualityMultiplier = 1.0f;
    }

    BakeScene& Scene() noexcept {
        return scene_.Scene();
    }

    bool IsReady() const noexcept {
        return scene_.IsReady();
    }

private:
    BakeFileTestScene scene_;
};

uint32 UnitCountOf(const BakeRunFolder& folder, Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(folder.Read(BakeResultFileName, bytes));
    auto result = ReadBakeResultFile(bytes.View(), allocator);
    CHECK(result);
    return result ? result.Value().unitCount : 0;
}

// 폴더의 볼륨 단위들이 가진 표본점을 단위 순서로 이은 것이다.
Array<BakeVolumeAccumulator> VolumePointsOf(const BakeRunFolder& folder, uint32 firstUnit,
                                            Allocator& allocator) noexcept {
    Array<BakeVolumeAccumulator> out(allocator);
    const uint32 units = UnitCountOf(folder, allocator);
    for (uint32 unit = firstUnit; unit < units; ++unit) {
        Array<uint8> bytes(allocator);
        auto name = TryFormat(allocator, "units/{:08x}.rigu", unit);
        CHECK((name && folder.Read(name.Value().View(), bytes)));
        auto file = ReadBakeVolumeUnitFile(bytes.View(), allocator);
        CHECK(file);
        CHECK((file && out.TryAppend(file.Value().data.points.View())));
    }

    return out;
}

bool SameHemisphere(const BakeVolumeHemisphere& left, const BakeVolumeHemisphere& right) noexcept {
    return platform::MemoryCompare(&left, &right, sizeof(BakeVolumeHemisphere)) == 0;
}

// 넘친 광선 수는 단위의 합만 파일에 있어 보지 않는다.
bool SamePoint(const BakeVolumeAccumulator& left, const BakeVolumeAccumulator& right) noexcept {
    return SameHemisphere(left.hemispheres[0], right.hemispheres[0]) &&
           SameHemisphere(left.hemispheres[1], right.hemispheres[1]) &&
           left.shadowSampleCount == right.shadowSampleCount &&
           left.shadowOpenCount == right.shadowOpenCount;
}

// 첫 단위 파일이 생기면 취소를 요청한다.
struct CancelAfterFirstUnit {
    const BakeRunFolder& folder;
    CancelSource& source;
    platform::Atomic<uint32> isFinished{0};

    static void Run(void* context) noexcept {
        auto& self = *static_cast<CancelAfterFirstUnit*>(context);
        while (!self.folder.Has("units/00000000.rigu") &&
               self.isFinished.Load<platform::MemoryOrder::Acquire>() == 0) {
            platform::SleepFor(1);
        }

        (void)self.source.Cancel();
    }
};

} // namespace

TEST(RunBake_ResumedRunMatchesOneRun) {
    SystemAllocator allocator;
    BakeRunFolder once(allocator);
    REQUIRE(PrepareLayered(once, allocator));
    platform::Atomic<uint64> work{0};
    BakeRunDesc desc = DescOf(once);
    desc.workCounter = &work;
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    // 적어도 단위마다 표본점·파일을 센다.
    CHECK(work.Load<platform::MemoryOrder::Relaxed>() >= UnitCount * 2);
    // 아래에서 진단까지 같은지 보므로 비어 있으면 안 된다.
    const Array<BakeRunDiagnostic> found = DiagnosticsOf(once, allocator);
    REQUIRE(!found.IsEmpty());
    CHECK(found[0].code == IgnisDiagnosticCode::TranslucentLayersExceeded);
    CHECK(found[0].detail > 0);
    CHECK((found[0].allocation == 0 &&
           found[0].values[1] == static_cast<uint64>(BakeSampleSource::Lightmap)));
    // 볼륨의 광선은 할당 없이 따로 센다.
    const BakeRunDiagnostic& volume = found[found.Size() - 1];
    CHECK(volume.code == IgnisDiagnosticCode::TranslucentLayersExceeded);
    CHECK(volume.allocation == NoBakeAllocation);
    CHECK(volume.values[1] == static_cast<uint64>(BakeSampleSource::Volume));
    CHECK(volume.detail > 0);

    // 첫 묶음 뒤에 취소하면 그 묶음의 파일만 남고 결과 파일은 없다.
    BakeRunFolder resumed(allocator);
    REQUIRE(PrepareLayered(resumed, allocator));
    desc = DescOf(resumed);
    desc.threads = 1;
    desc.hooks.cancelAfterUnits = 1;
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Cancelled);
    CHECK(resumed.UnitFileCount() == FirstBatchUnits);
    CHECK(!resumed.Has(BakeResultFileName));
    CHECK(DiagnosticsOf(resumed, allocator).IsEmpty());

    // 스레드 수가 달라도 결과가 같다.
    desc.threads = Threads;
    desc.hooks = {};
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(once, resumed, TotalUnits));
    CHECK(BakeRunFolder::SameFile(once, resumed, BakeDiagnosticFileName));

    // 모두 있으면 다시 계산하지 않고 결과 파일만 다시 쓴다.
    desc.hooks.cancelAfterUnits = 1;
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(once, resumed, TotalUnits));
}

// 할당 하나가 여러 단위이고 두 묶음에 걸쳐도, 한 묶음에 다 들어간 때와 같다.
TEST(RunBake_AllocationSpansBatches) {
    constexpr uint32 SmallPlates = 12;
    constexpr uint32 LargeResolution = 130;
    constexpr uint32 LargeUnits = 9;
    constexpr uint32 Units = SmallPlates + LargeUnits;
    // 묶음은 max(16, 스레드 수 × 2)개다.
    constexpr uint32 OneBatchThreads = 11;
    static_assert(OneBatchThreads * 2 >= Units && Units > FirstBatchUnits);

    SystemAllocator allocator;
    BakeFileTestScene scene(SmallPlates, 1, allocator);
    scene.AddPlate(Vec3(0.0f, 40.0f, -20.0f), 25.0f, LargeResolution, false);
    REQUIRE(scene.IsReady());
    BakeRunFolder split(allocator);
    BakeRunFolder whole(allocator);
    REQUIRE(split.WriteScene(scene.Scene()));
    REQUIRE(whole.WriteScene(scene.Scene()));
    REQUIRE(RunBake(DescOf(split), allocator) == BakeWorkerExit::Success);
    BakeRunDesc desc = DescOf(whole);
    desc.threads = OneBatchThreads;
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(split, whole, Units + VolumeUnits));

    Array<uint8> bytes(allocator);
    REQUIRE(split.Read(BakeResultFileName, bytes));
    auto result = ReadBakeResultFile(bytes.View(), allocator);
    REQUIRE(result);
    REQUIRE(result.Value().allocations.Size() == SmallPlates + 1);
    // 여백 말고는 모두 표본이 있다.
    CHECK(result.Value().allocations[SmallPlates].samples.finishedSamples >=
          uint64{LargeResolution - 2} * (LargeResolution - 2));
}

// 그림자 단위도 이어 굽고, 스레드 수와 관계없이 byte가 같고, 손상되면 그 단위만 다시 계산한다. 큰
// 판의 그림자는 한 변이 64 texel을 넘고 거의 압축되지 않는다.
TEST(RunBake_ShadowUnitsResume) {
    constexpr uint32 SmallPlates = 3;
    constexpr uint32 LargeResolution = 130;
    constexpr uint32 LightmapUnits = SmallPlates + 9;
    constexpr uint32 LargeShadow = LightmapUnits + SmallPlates;
    constexpr uint32 DepthMap = LargeShadow + 1;
    constexpr uint32 Units = DepthMap + 1;
    static_assert(LightmapUnits <= FirstBatchUnits);
    SystemAllocator allocator;
    BakeFileTestScene scene(SmallPlates, 1, allocator);
    scene.AddPlate(Vec3(0.0f, 10.0f, -30.0f), 25.0f, LargeResolution, false);
    scene.AddBlocker(10.0f);
    scene.UseStationaryPanel();
    REQUIRE(scene.IsReady());
    BakeRunFolder once(allocator);
    BakeRunFolder resumed(allocator);
    REQUIRE(once.WriteScene(scene.Scene()));
    REQUIRE(resumed.WriteScene(scene.Scene()));
    REQUIRE(RunBake(DescOf(once), allocator) == BakeWorkerExit::Success);

    // 라이트맵 단위를 한 묶음으로 끝낸 뒤 그림자 단위 하나를 쓰고 멈춘다.
    BakeRunDesc desc = DescOf(resumed);
    desc.threads = 1;
    desc.hooks.cancelAfterUnits = LightmapUnits + 1;
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Cancelled);
    CHECK(resumed.UnitFileCount() == LightmapUnits + 1);
    desc.hooks = {};
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(once, resumed, Units + VolumeUnits));

    // 모두 있으면 다시 계산하지 않는다.
    desc.hooks.cancelAfterUnits = 1;
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(DiagnosticsOf(resumed, allocator).IsEmpty());

    Array<uint8> bytes(allocator);
    REQUIRE(once.Read("units/0000000f.rigu", bytes));
    static_assert(LargeShadow == 0xf);
    // texel마다 1 byte보다 크면 거의 압축되지 않은 것이다.
    CHECK(bytes.Size() > usize{LargeResolution} * LargeResolution);
    auto file = ReadBakeShadowUnitFile(bytes.View(), 1, allocator);
    REQUIRE(file);
    CHECK(file.Value().header.targetSamples == BakeShadowSamples(scene.Scene().settings));
    REQUIRE(file.Value().data.lights.Size() == 1);
    CHECK(file.Value().data.lights[0].state == BakeShadowState::AreaShadow);
    uint32 partial = 0;
    for (const float value : file.Value().data.channels[0]) {
        partial += value > 0.0f && value < 1.0f ? 1 : 0;
    }

    CHECK(partial > LargeResolution);

    // 광원의 깊이 맵이 볼륨 바로 앞의 단위다. 광원 아래의 판까지가 가장 가깝다.
    static_assert(DepthMap == 0x10);
    Array<uint8> depthBytes(allocator);
    REQUIRE(once.Read("units/00000010.rigu", depthBytes));
    auto depthMap = ReadBakeDepthMapUnitFile(depthBytes.View(), allocator);
    REQUIRE(depthMap);
    CHECK(depthMap.Value().header.unit.light == 0);
    CHECK(depthMap.Value().data.unit.rect == (BakeTexelRect{0, 0, 200, 200}));
    uint32 blocked = 0;
    for (const uint16 depth : depthMap.Value().data.depths) {
        blocked += depth != Float16::FromFloat(1.0f).bits ? 1 : 0;
    }

    CHECK(blocked > 0);

    // 그림자 단위는 표본 수에 더하지 않는다.
    Array<uint8> resultBytes(allocator);
    REQUIRE(once.Read(BakeResultFileName, resultBytes));
    auto result = ReadBakeResultFile(resultBytes.View(), allocator);
    REQUIRE(result);
    CHECK(result.Value().unitCount == Units + VolumeUnits);
    Array<uint8> lightmapBytes(allocator);
    REQUIRE(once.Read("units/00000000.rigu", lightmapBytes));
    auto lightmap = ReadBakeUnitFile(lightmapBytes.View(), allocator);
    REQUIRE(lightmap);
    CHECK(lightmap.Value().totals == result.Value().allocations[0].samples);

    // 작은 단위의 자리에 놓인 큰 파일은 손상이 아니라 다른 단위의 파일이다.
    static_assert(LightmapUnits == 0xc);
    REQUIRE(resumed.WriteOut("units/0000000c.rigu", bytes.View()));
    bytes[bytes.Size() - 1] ^= 1;
    depthBytes[depthBytes.Size() - 1] ^= 1;
    REQUIRE(resumed.WriteOut("units/0000000f.rigu", bytes.View()));
    REQUIRE(resumed.WriteOut("units/00000010.rigu", depthBytes.View()));
    desc.hooks = {};
    desc.threads = Threads;
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(once, resumed, Units + VolumeUnits));
    const Array<BakeRunDiagnostic> found = DiagnosticsOf(resumed, allocator);
    REQUIRE(found.Size() == 2);
    CHECK(found[0].code == IgnisDiagnosticCode::ResumeNotPossible);
    CHECK(found[0].detail == static_cast<uint64>(BakeUnitFileField::Unit));
    CHECK(found[0].values[0] == 1);
    CHECK(found[1].code == IgnisDiagnosticCode::ResumeNotPossible);
    CHECK(found[1].detail == static_cast<uint64>(BakeUnitFileField::Content));
    CHECK(found[1].values[0] == 2);
}

// 거리장은 tile과 줄을 나눠 계산한다. 스레드 수와 관계없이 같은 파일이다.
TEST(RunBake_DistanceFieldIgnoresThreadCount) {
    constexpr uint32 LargeResolution = 130;
    constexpr uint32 LargeShadow = 9;
    constexpr uint32 Units = LargeShadow + 2;
    SystemAllocator allocator;
    BakeFileTestScene scene(0, 1, allocator);
    scene.AddPlate(Vec3(0.0f, 10.0f, -30.0f), 80.0f, LargeResolution, false);
    scene.AddBlocker(10.0f);
    scene.UseStationaryPanel(false);
    REQUIRE(scene.IsReady());
    BakeRunFolder one(allocator);
    BakeRunFolder many(allocator);
    REQUIRE(one.WriteScene(scene.Scene()));
    REQUIRE(many.WriteScene(scene.Scene()));
    BakeRunDesc desc = DescOf(one);
    desc.threads = 1;
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    desc = DescOf(many);
    desc.threads = 4;
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(one, many, Units + VolumeUnits));

    Array<uint8> bytes(allocator);
    REQUIRE(one.Read("units/00000009.rigu", bytes));
    auto file = ReadBakeShadowUnitFile(bytes.View(), 1, allocator);
    REQUIRE(file);
    REQUIRE(file.Value().data.lights.Size() == 1);
    CHECK(file.Value().data.lights[0].state == BakeShadowState::DistanceField);
    uint32 graded = 0;
    for (const float value : file.Value().data.channels[0]) {
        graded += value > 0.0f && value < 1.0f && value != 0.5f ? 1 : 0;
    }

    CHECK(graded > LargeResolution);
}

TEST(RunBake_ResultMatchesUnitFiles) {
    SystemAllocator allocator;
    BakeRunFolder folder(allocator);
    REQUIRE(Prepare(folder, Samples, allocator));
    REQUIRE(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success);
    Array<uint8> bytes(allocator);
    REQUIRE(folder.Read(BakeResultFileName, bytes));
    auto result = ReadBakeResultFile(bytes.View(), allocator);
    REQUIRE(result);
    CHECK(result.Value().unitCount == TotalUnits);
    REQUIRE(result.Value().allocations.Size() == UnitCount);

    CHECK(result.Value().denoiser.View() == "firefly 1");

    ContentHash hashes[TotalUnits];
    ContentHash allocations[UnitCount];
    uint64 finished = 0;
    for (uint32 unit = 0; unit < UnitCount; ++unit) {
        auto name = TryFormat(allocator, "units/{:08x}.rigu", unit);
        REQUIRE(name);
        REQUIRE(folder.Read(name.Value().View(), bytes));
        auto file = ReadBakeUnitFile(bytes.View(), allocator);
        REQUIRE(file);
        CHECK(file.Value().header.targetSamples == Samples);
        hashes[unit] = file.Value().hash;
        finished += file.Value().totals.finishedSamples;
        CHECK(file.Value().totals == result.Value().allocations[unit].samples);
    }

    CHECK(finished > 0);
    // 볼륨 단위가 마지막이고 그 표본 수는 할당에 들지 않는다.
    REQUIRE(folder.Read("units/00000014.rigu", bytes));
    static_assert(UnitCount == 0x14);
    auto volume = ReadBakeVolumeUnitFile(bytes.View(), allocator);
    REQUIRE(volume);
    CHECK(volume.Value().totals.finishedSamples > 0);
    CHECK(volume.Value().totals == result.Value().volumeSamples);
    hashes[UnitCount] = volume.Value().hash;
    for (uint32 allocation = 0; allocation < UnitCount; ++allocation) {
        auto name = TryFormat(allocator, "final/{:08x}.rigl", allocation);
        REQUIRE(name);
        REQUIRE(folder.Read(name.Value().View(), bytes));
        auto file = ReadBakedAllocationFile(bytes.View(), 1, allocator);
        REQUIRE(file);
        // 할당마다 단위가 하나다.
        CHECK(file.Value().baked.key.units ==
              HashBakeUnits(Span<const ContentHash>(hashes + allocation, 1)));
        CHECK(file.Value().baked.key.sceneRevision == result.Value().sceneRevision);
        CHECK(file.Value().baked.coveredTexels ==
              result.Value().allocations[allocation].coveredTexels);
        CHECK(file.Value().baked.layers == result.Value().allocations[allocation].layers);
        CHECK(file.Value().baked.invalidTexels ==
              result.Value().allocations[allocation].invalidTexels);
        auto hash = ReadBakeUnitFileHash(bytes.View());
        REQUIRE(hash);
        allocations[allocation] = hash.Value();
    }

    // 볼륨 파일도 checksum에 든다.
    REQUIRE(folder.Read("final/volume.rigv", bytes));
    auto baked = ReadBakedVolumeFile(bytes.View(), NumericLimits<uint32>::Max(), allocator);
    REQUIRE(baked);
    CHECK(result.Value().volume == Optional<ContentHash>(baked.Value().hash));
    CHECK(baked.Value().baked.key.sceneRevision == result.Value().sceneRevision);
    CHECK(baked.Value().baked.key.postProcessVersion == BakePostProcessVersion);
    CHECK(baked.Value().baked.key.units ==
          HashBakeUnits(Span<const ContentHash>(hashes + UnitCount, VolumeUnits)));
    CHECK(HashBakeResult(Span<const ContentHash>(hashes, TotalUnits),
                         Span<const ContentHash>(allocations, UnitCount),
                         result.Value().volume) == result.Value().checksum);
}

TEST(RunBake_RecomputesDamagedAndForeignUnits) {
    SystemAllocator allocator;
    BakeRunFolder once(allocator);
    REQUIRE(Prepare(once, Samples, allocator));
    REQUIRE(RunBake(DescOf(once), allocator) == BakeWorkerExit::Success);
    BakeRunFolder other(allocator);
    REQUIRE(Prepare(other, Samples + 1, allocator));
    REQUIRE(RunBake(DescOf(other), allocator) == BakeWorkerExit::Success);

    BakeRunFolder folder(allocator);
    REQUIRE(Prepare(folder, Samples, allocator));
    REQUIRE(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success);

    // 단위 0은 내용이 상했고, 단위 1은 다른 장면의 것이고, 단위 2는 다른 단위의 파일이다. 장면에
    // 없는 번호와 쓰다 만 임시 파일은 지우고, 모르는 파일은 남긴다.
    Array<uint8> bytes(allocator);
    REQUIRE(folder.Read("units/00000000.rigu", bytes));
    bytes[bytes.Size() - 1] ^= 1;
    REQUIRE(folder.WriteOut("units/00000000.rigu", bytes.View()));
    REQUIRE(other.Read("units/00000001.rigu", bytes));
    REQUIRE(folder.WriteOut("units/00000001.rigu", bytes.View()));
    REQUIRE(folder.Read("units/00000003.rigu", bytes));
    REQUIRE(folder.WriteOut("units/00000002.rigu", bytes.View()));
    REQUIRE(folder.WriteOut("units/00000100.rigu", bytes.View()));
    REQUIRE(folder.WriteOut("units/00000004.rigu.1.tmp", bytes.View()));
    REQUIRE(folder.WriteOut("units/notes.txt", bytes.View()));
    REQUIRE(folder.WriteOut("result.rigr.1.tmp", bytes.View()));
    REQUIRE(folder.WriteOut("notes.tmp", bytes.View()));
    REQUIRE(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success);
    CHECK(folder.Has("units/notes.txt"));
    CHECK(!folder.Has("result.rigr.1.tmp"));
    CHECK(folder.Has("notes.tmp"));
    CHECK(folder.UnitFileCount() == TotalUnits + 1);
    CHECK(BakeRunFolder::SameFile(once, folder, "result.rigr"));

    const Array<BakeRunDiagnostic> found = DiagnosticsOf(folder, allocator);
    REQUIRE(found.Size() == 3);
    const BakeUnitFileField fields[] = {BakeUnitFileField::SceneRevision, BakeUnitFileField::Unit,
                                        BakeUnitFileField::Content};
    for (usize index = 0; index < 3; ++index) {
        CHECK(found[index].code == IgnisDiagnosticCode::ResumeNotPossible);
        CHECK(found[index].detail == static_cast<uint64>(fields[index]));
        CHECK(found[index].values[0] == 1);
        CHECK(found[index].severity == (fields[index] == BakeUnitFileField::Content
                                            ? IgnisDiagnosticSeverity::Warning
                                            : IgnisDiagnosticSeverity::Info));
    }
}

TEST(RunBake_FailureLeavesNoOldResult) {
    SystemAllocator allocator;
    BakeRunFolder folder(allocator);
    REQUIRE(Prepare(folder, Samples, allocator));
    REQUIRE(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success);
    REQUIRE(folder.Has(BakeResultFileName));

    // 장면 파일이 상하면 옛 result.rigr을 남기지 않고 이유를 적는다.
    const uint8 garbage[] = {1, 2, 3};
    BakeRunDesc desc = DescOf(folder);
    REQUIRE(folder.WriteOut("broken.bin", Span<const uint8>(garbage, 3)));
    auto broken = TryFormat(allocator, "{}/broken.bin", folder.Out());
    REQUIRE(broken);
    desc.scenePath = broken.Value().View();
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::BadInput);
    CHECK(!folder.Has(BakeResultFileName));
    Array<BakeRunDiagnostic> found = DiagnosticsOf(folder, allocator);
    REQUIRE(found.Size() == 1);
    CHECK(found[0].code == IgnisDiagnosticCode::WorkerFailed);
    CHECK(found[0].severity == IgnisDiagnosticSeverity::Error);
    CHECK(found[0].detail == static_cast<uint64>(BakeWorkerFailure::SceneUnreadable));

    desc.scenePath = "no-such-folder/scene.bin";
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::BadInput);
}

// 단위 파일은 썼지만 할당 파일을 쓰지 못한다.
TEST(RunBake_ReportsAllocationWriteFailure) {
    SystemAllocator allocator;
    BakeRunFolder folder(allocator);
    REQUIRE(Prepare(folder, Samples, allocator));
    // 할당 파일의 자리에 폴더가 있다.
    const uint8 garbage[] = {1, 2, 3};
    REQUIRE(folder.WriteOut("final/00000000.rigl/x", Span<const uint8>(garbage)));
    CHECK(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Failed);
    CHECK(!folder.Has(BakeResultFileName));
    const Array<BakeRunDiagnostic> found = DiagnosticsOf(folder, allocator);
    REQUIRE(found.Size() == 1);
    CHECK(found[0].code == IgnisDiagnosticCode::WorkerFailed);
    CHECK(found[0].detail == static_cast<uint64>(BakeWorkerFailure::WriteFailed));
}

// 거의 모든 texel이 다른 면의 뒤에 붙어 있으면 알린다. 앞이 트인 판은 알리지 않는다.
TEST(RunBake_ReportsBuriedAllocation) {
    constexpr uint32 OpenPlates = 1;
    constexpr float BuriedHeight = -30.0f;
    SystemAllocator allocator;
    BakeFileTestScene scene(OpenPlates, Samples, allocator);
    scene.AddPlate(Vec3(0.0f, 0.0f, BuriedHeight), 5.0f, 16, false);
    scene.AddBlocker(BuriedHeight + 0.25f);
    REQUIRE(scene.IsReady());
    BakeRunFolder folder(allocator);
    REQUIRE(folder.WriteScene(scene.Scene()));
    REQUIRE(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success);
    const Array<BakeRunDiagnostic> found = DiagnosticsOf(folder, allocator);
    REQUIRE(found.Size() == 1);
    CHECK(found[0].code == IgnisDiagnosticCode::ManyInvalidTexels);
    CHECK(found[0].severity == IgnisDiagnosticSeverity::Warning);
    CHECK(found[0].allocation == OpenPlates);
    CHECK((found[0].detail > 0 && found[0].detail <= found[0].values[0]));
}

TEST(RunBake_MemoryLimitIsReported) {
    SystemAllocator allocator;
    BakeRunFolder folder(allocator);
    REQUIRE(Prepare(folder, Samples, allocator));
    // 장면은 읽지만 BVH를 만들 수 없는 크기와, 장면도 읽을 수 없는 크기다.
    const uint64 limits[] = {uint64{256} << 10, uint64{4} << 10};
    for (const uint64 limit : limits) {
        BakeRunDesc desc = DescOf(folder);
        desc.memoryBudgetBytes = limit;
        CHECK(RunBake(desc, allocator) == BakeWorkerExit::Failed);
        CHECK(!folder.Has(BakeResultFileName));
        const Array<BakeRunDiagnostic> found = DiagnosticsOf(folder, allocator);
        REQUIRE(found.Size() == 1);
        CHECK(found[0].code == IgnisDiagnosticCode::CpuMemoryBudgetExceeded);
        CHECK(found[0].detail + found[0].values[0] > limit);
        CHECK(found[0].values[1] == limit);
    }
}

TEST(RunBake_CancelBeforeStart) {
    SystemAllocator allocator;
    BakeRunFolder folder(allocator);
    REQUIRE(Prepare(folder, Samples, allocator));
    auto source = CancelSource::Create(allocator);
    REQUIRE(source);
    (void)source.Value().Cancel();
    BakeRunDesc desc = DescOf(folder);
    desc.cancel = source.Value().Token();
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Cancelled);
    CHECK(folder.UnitFileCount() == 0);
    CHECK(!folder.Has(BakeResultFileName));
}

TEST(RunBake_CancelWhileComputing) {
    SystemAllocator allocator;
    BakeRunFolder folder(allocator);
    REQUIRE(Prepare(folder, Samples, allocator));
    auto source = CancelSource::Create(allocator);
    REQUIRE(source);
    BakeRunDesc desc = DescOf(folder);
    desc.cancel = source.Value().Token();
    // 첫 묶음 뒤에 취소를 기다리므로 다 굽고 끝나는 일이 없다.
    desc.hooks.waitForCancelAfterUnits = 1;
    CancelAfterFirstUnit cancel{folder, source.Value()};
    platform::Thread thread;
    REQUIRE(thread.Start(&CancelAfterFirstUnit::Run, &cancel) == platform::ThreadStatus::Success);
    const BakeWorkerExit exit = RunBake(desc, allocator);
    cancel.isFinished.Store<platform::MemoryOrder::Release>(1u);
    CHECK(thread.Join() == platform::ThreadStatus::Success);
    CHECK(exit == BakeWorkerExit::Cancelled);
    // 요청은 첫 파일이 생긴 뒤 첫 묶음을 쓰는 동안이나 그 뒤에 온다.
    CHECK(folder.UnitFileCount() >= 1);
    CHECK(folder.UnitFileCount() <= FirstBatchUnits);
    CHECK(!folder.Has(BakeResultFileName));
    CHECK(folder.Has(BakeDiagnosticFileName));
}

// 볼륨 단위도 이어 굽고, 스레드 수와 관계없이 byte가 같고, 손상되거나 나무가 다르면 그 단위만 다시
// 계산한다.
TEST(RunBake_VolumeUnitsResume) {
    constexpr uint32 FirstVolumeBatch = 4;
    SystemAllocator allocator;
    VolumeScene scene(allocator);
    REQUIRE(scene.IsReady());
    BakeRunFolder once(allocator);
    BakeRunFolder resumed(allocator);
    REQUIRE((once.WriteScene(scene.Scene()) && resumed.WriteScene(scene.Scene())));
    REQUIRE(RunBake(DescOf(once), allocator) == BakeWorkerExit::Success);
    CHECK(DiagnosticsOf(once, allocator).IsEmpty());
    const uint32 units = UnitCountOf(once, allocator);
    REQUIRE(units > VolumeScene::Plates + FirstVolumeBatch);

    // 라이트맵 단위 한 묶음 뒤의 볼륨 단위 한 묶음에서 멈춘다.
    BakeRunDesc desc = DescOf(resumed);
    desc.threads = 1;
    desc.hooks.cancelAfterUnits = VolumeScene::Plates + 1;
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Cancelled);
    CHECK(resumed.UnitFileCount() == VolumeScene::Plates + FirstVolumeBatch);
    desc.hooks = {};
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(once, resumed, units));

    // 모두 있으면 다시 계산하지 않는다.
    desc.hooks.cancelAfterUnits = 1;
    CHECK(RunBake(desc, allocator) == BakeWorkerExit::Success);
    desc.hooks = {};

    // 하나는 상했고 하나는 다른 나무에서 나왔다.
    static_assert(VolumeScene::Plates == 2);
    Array<uint8> bytes(allocator);
    REQUIRE(resumed.Read("units/00000002.rigu", bytes));
    bytes[bytes.Size() - 1] ^= 1;
    REQUIRE(resumed.WriteOut("units/00000002.rigu", bytes.View()));
    REQUIRE(resumed.Read("units/00000003.rigu", bytes));
    auto file = ReadBakeVolumeUnitFile(bytes.View(), allocator);
    REQUIRE(file);
    CHECK(file.Value().header.targetSamples == BakeVolumeSamples(scene.Scene().settings));
    file.Value().header.volumeTree.bytes[0] ^= 1;
    REQUIRE(WriteBakeVolumeUnitFile(file.Value().header, file.Value().data, bytes));
    REQUIRE(resumed.WriteOut("units/00000003.rigu", bytes.View()));
    REQUIRE(RunBake(desc, allocator) == BakeWorkerExit::Success);
    CHECK(BakeRunFolder::SameResults(once, resumed, units));
    const Array<BakeRunDiagnostic> found = DiagnosticsOf(resumed, allocator);
    REQUIRE(found.Size() == 2);
    const BakeUnitFileField fields[] = {BakeUnitFileField::Content, BakeUnitFileField::VolumeTree};
    for (usize index = 0; index < 2; ++index) {
        CHECK(found[index].code == IgnisDiagnosticCode::ResumeNotPossible);
        CHECK(found[index].detail == static_cast<uint64>(fields[index]));
        CHECK(found[index].values[0] == 1);
    }
}

// 고른 Level에 벽돌이 없으면 거친 벽돌만 굽는다. 그림자를 드리우는 물체가 없으면 볼륨이 없다.
TEST(RunBake_VolumeFollowsTheBuildSet) {
    SystemAllocator allocator;
    VolumeScene scene(allocator);
    REQUIRE(scene.IsReady());
    BakeRunFolder whole(allocator);
    REQUIRE(whole.WriteScene(scene.Scene()));
    REQUIRE(RunBake(DescOf(whole), allocator) == BakeWorkerExit::Success);

    BakeSerialSplitter splitter;
    auto tree = BuildBakeVolumeTree(scene.Scene(), splitter, allocator);
    REQUIRE(tree);
    uint32 coarse = 0;
    for (const BakeVolumeBrick& brick : tree.Value().bricks) {
        coarse += brick.step != 0 ? 1 : 0;
    }

    scene.Scene().bakedLevels[0] = 1;
    BakeRunFolder other(allocator);
    REQUIRE(other.WriteScene(scene.Scene()));
    REQUIRE(RunBake(DescOf(other), allocator) == BakeWorkerExit::Success);
    CHECK(UnitCountOf(other, allocator) ==
          VolumeScene::Plates + (coarse + BakeBricksPerUnit - 1) / BakeBricksPerUnit);
    CHECK(UnitCountOf(other, allocator) < UnitCountOf(whole, allocator));

    for (BakeInstance& instance : scene.Scene().instances) {
        instance.flags &= ~BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
    }

    // 전에 구운 폴더면 옛 볼륨 파일을 지운다.
    REQUIRE(whole.Has("final/volume.rigv"));
    REQUIRE(whole.WriteScene(scene.Scene()));
    REQUIRE(RunBake(DescOf(whole), allocator) == BakeWorkerExit::Success);
    CHECK(UnitCountOf(whole, allocator) == VolumeScene::Plates);
    CHECK(!whole.Has("final/volume.rigv"));
    Array<uint8> bytes(allocator);
    REQUIRE(whole.Read(BakeResultFileName, bytes));
    auto result = ReadBakeResultFile(bytes.View(), allocator);
    REQUIRE(result);
    CHECK(!result.Value().volume.HasValue());
}

// Level 하나만 골라 구우면 그 벽돌과 곁의 벽돌만 굽고, 그 값은 전체를 구운 것과 같다. 값은 벽돌의
// 자리에서 바로 표본한 것이기도 하다.
TEST(RunBake_VolumePointsBelongToTheirBricks) {
    SystemAllocator allocator;
    BakeFileTestScene builder(1, 1, allocator);
    // 방에서 여섯 칸보다 먼 곳에 다른 Level의 판을 놓는다.
    constexpr uint32 OtherLevel = 1;
    builder.AddPlate(Vec3(450.0f, 0.0f, 0.0f), 3.0f, BakeFileTestScene::PlateResolution, false);
    BakeScene& scene = builder.Scene();
    scene.settings.volumeLightmapDetailCellSize = VolumeScene::CellSize;
    scene.settings.volumeLightmapQualityMultiplier = 1.0f;
    scene.instances[scene.instances.Size() - 1].level = OtherLevel;
    REQUIRE((builder.IsReady() && scene.bakedLevels.TryPushBack(OtherLevel)));
    const auto allocations = static_cast<uint32>(scene.allocations.Size());

    WorkerScheduler scheduler(allocator);
    REQUIRE(scheduler.Start(WorkerSchedulerConfig{.workerCount = 1}));
    BakeMemoryBudget budget(Budget);
    auto backend = MakeCpuBackend({.scheduler = &scheduler, .budget = &budget}, allocator);
    REQUIRE(backend);
    REQUIRE(backend.Value()->Prepare(scene, {}));
    BakeSerialSplitter splitter;
    auto tree = BuildBakeVolumeTree(scene, splitter, allocator);
    REQUIRE(tree);
    REQUIRE(TrimBakeVolumeTree(tree.Value(), scene, *backend.Value(), splitter, {}));
    const BakeVolumeTree& bricks = tree.Value();

    BakeRunFolder whole(allocator);
    REQUIRE(whole.WriteScene(scene));
    REQUIRE(RunBake(DescOf(whole), allocator) == BakeWorkerExit::Success);
    const Array<BakeVolumeAccumulator> all = VolumePointsOf(whole, allocations, allocator);
    REQUIRE(all.Size() == bricks.bricks.Size() * BakeVolumeBrickPoints);

    REQUIRE(scene.bakedLevels.TryRemoveAt(0));
    BakeRunFolder one(allocator);
    REQUIRE(one.WriteScene(scene));
    REQUIRE(RunBake(DescOf(one), allocator) == BakeWorkerExit::Success);
    auto selected = SelectBakeVolumeBricks(bricks, scene.bakedLevels.View(), allocator);
    REQUIRE(selected);
    const Array<BakeVolumeAccumulator> part = VolumePointsOf(one, allocations, allocator);
    REQUIRE(part.Size() == selected.Value().Size() * BakeVolumeBrickPoints);
    const usize last = selected.Value().Size() - 1;
    // 고른 벽돌의 자리와 나무의 번호가 다르다.
    REQUIRE((bricks.bricks[selected.Value()[last]].step == 0 && selected.Value()[last] != last));

    const uint32 samples = BakeVolumeSamples(scene.settings);
    for (usize slot = 0; slot < selected.Value().Size(); ++slot) {
        const uint32 brick = selected.Value()[slot];
        bool isSame = true;
        for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
            isSame = isSame && SamePoint(part[slot * BakeVolumeBrickPoints + point],
                                         all[brick * BakeVolumeBrickPoints + point]);
        }

        CHECK(isSame);
        const uint32 probe = static_cast<uint32>(slot % BakeVolumeBrickPoints);
        const BakeVolumePoint point = BakeVolumePointOf(bricks.grid, bricks.bricks[brick], probe);
        BakeVolumeAccumulator expected;
        REQUIRE(backend.Value()->AccumulateVolume(Span<const BakeVolumePoint>(&point, 1), 0,
                                                  samples,
                                                  Span<BakeVolumeAccumulator>(&expected, 1), {}));
        CHECK(SamePoint(part[slot * BakeVolumeBrickPoints + probe], expected));
    }

    backend.Value().Reset();
    (void)scheduler.Shutdown();
}

// 메모리 상한 때문에 거둔 벽돌(IGN024)과 키운 셀(IGN042)을 알린다.
TEST(RunBake_ReportsVolumeLimits) {
    SystemAllocator allocator;
    VolumeScene scene(allocator);
    REQUIRE(scene.IsReady());
    BakeScene& input = scene.Scene();
    BakeSerialSplitter splitter;
    auto tree = BuildBakeVolumeTree(input, splitter, allocator);
    REQUIRE(tree);
    uint32 coarse = 0;
    for (const BakeVolumeBrick& brick : tree.Value().bricks) {
        coarse += brick.step != 0 ? 1 : 0;
    }

    constexpr double BytesPerMiB = 1024.0 * 1024.0;
    const uint32 limits[] = {coarse + 5, coarse - 1};
    for (const uint32 limit : limits) {
        const float mib =
            static_cast<float>((limit + 0.5) * BakeVolumeBrickBytes(input) / BytesPerMiB);
        input.settings.volumeLightmapMaximumBrickMemoryMiB = mib;
        REQUIRE(BakeVolumeBrickLimit(input) == limit);
        BakeRunFolder folder(allocator);
        REQUIRE(folder.WriteScene(input));
        REQUIRE(RunBake(DescOf(folder), allocator) == BakeWorkerExit::Success);
        const Array<BakeRunDiagnostic> found = DiagnosticsOf(folder, allocator);
        REQUIRE(!found.IsEmpty());
        CHECK(found[0].severity == IgnisDiagnosticSeverity::Warning);
        CHECK(found[0].allocation == NoBakeAllocation);
        if (limit > coarse) {
            CHECK(found[0].code == IgnisDiagnosticCode::VolumeBricksDropped);
            CHECK((found[0].detail > 0 && found[0].values[0] == limit));
            CHECK(found[0].values[1] == static_cast<uint64>(double{mib} * BytesPerMiB));
        } else {
            CHECK(found[0].code == IgnisDiagnosticCode::VolumeCellSizeIncreased);
            CHECK(found[0].detail == static_cast<uint64>(BakeVolumeGrowth::Memory));
            CHECK(found[0].values[0] == VolumeScene::CellSize * 1000);
            CHECK(found[0].values[1] == VolumeScene::CellSize * 2000);
        }
    }
}

TEST(BakeWorkerArguments_Parse) {
    const StringView good[] = {
        "--scene=a b.bin",          "--out=o",          "--backend=Cpu",   "--threads=3",
        "--memory-budget-mib=2048", "--progress=jsonl", "--parent-control"};
    BakeWorkerArguments parsed;
    REQUIRE(ParseBakeWorkerArguments(Span<const StringView>(good), parsed));
    CHECK(parsed.scenePath == "a b.bin");
    CHECK(parsed.outDirectory == "o");
    CHECK(parsed.threads == 3);
    CHECK(parsed.memoryBudgetMiB == 2048);
    CHECK(parsed.progress.mode == CommandProgressMode::Jsonl);
    CHECK(parsed.progress.parentControl);
    CHECK(!parsed.showsPreview);
    CHECK(parsed.hooks.exitAfterUnits == NoBakeRunHook);

    const StringView wrong[] = {"--scene=",
                                "--backend=Gpu",
                                "--threads=x",
                                "--threads=",
                                "--unknown",
                                "--memory-budget-mib=99999999999999",
                                "--test-exit-after=1",
                                "--test-wait-cancel-after=1",
                                "--test-fail-preview-write=1",
                                "--preview=1",
                                "--progress=xml"};
    for (const StringView argument : wrong) {
        const StringView arguments[] = {"--scene=a", "--out=o", argument};
        BakeWorkerArguments out;
        CHECK(!ParseBakeWorkerArguments(Span<const StringView>(arguments), out));
    }

    const StringView version[] = {"--print-version", "--denoiser=FireflyRemover"};
    BakeWorkerArguments printed;
    REQUIRE(ParseBakeWorkerArguments(Span<const StringView>(version), printed));
    CHECK((printed.printsVersion && printed.denoiser == LightBakeDenoiser::FireflyRemover));
    const StringView badDenoiser[] = {"--print-version", "--denoiser=Best"};
    CHECK(!ParseBakeWorkerArguments(Span<const StringView>(badDenoiser), printed));

    const StringView missing[] = {"--scene=a"};
    BakeWorkerArguments out;
    CHECK(!ParseBakeWorkerArguments(Span<const StringView>(missing), out));

    const StringView hooks[] = {"--scene=a",
                                "--out=o",
                                "--test-exit-after=1",
                                "--test-hooks",
                                "--preview",
                                "--test-wait-priority-after-previews=2",
                                "--test-fail-preview-write=3"};
    BakeWorkerArguments hooked;
    REQUIRE(ParseBakeWorkerArguments(Span<const StringView>(hooks), hooked));
    CHECK(hooked.hooks.exitAfterUnits == 1);
    CHECK(hooked.showsPreview);
    CHECK(hooked.hooks.waitForPriorityAfterPreviews == 2);
    CHECK(hooked.hooks.failPreviewWrite == 3);
}

} // namespace rocks::ignis::test::run_bake_tests_file
