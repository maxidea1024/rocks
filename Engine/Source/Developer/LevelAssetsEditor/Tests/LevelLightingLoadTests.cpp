#include "LevelCellLoadTestSupport.h"
#include "LevelLightingTestSupport.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssets/LevelStreamingDriver.h>
#include <Platform/Thread.h>
#include <StaticLighting/LightingPart.h>
#include <StaticLighting/LightingPartPayload.h>
#include <StaticLightingWorld/VolumeLightmapLoad.h>
#include <Task/WorkerScheduler.h>
#include <World/World.h>

// 쿠킹한 스트리밍 레벨에서 조명 몫을 읽는 시험이다(Docs/Design/Ignis 14.17.6·14.17.8절 IG13c): 몫을
// Level에 실어 편입하고, 라이트맵 텍스처를 편입 전에 상주시켜 그 셀이 내려갈 때 놓으며, 읽지
// 못하면 알리고 라이트맵 없이 편입한다. 어느 단계에서 취소하거나 끝내도 남는 것이 없다.
namespace rocks::level_lighting_load_tests_file {

using namespace level_cell_load_test;
using namespace level_lighting_test;

namespace {

// 셋째 셀도 Actor다(시험 World는 배치를 펼치지 않는다).
constexpr LitLevelOptions StreamingLit{true, false};
constexpr LitLevelOptions WholeLit{false, false};

// 셀 하나가 쥐는 lease 수다: 레벨, 몫이 bulk를 읽는 레벨 패키지, 텍스처 둘.
constexpr uint32 LitCellLeases = 4;
constexpr uint32 PlainCellLeases = 1;

constexpr const char* WithoutLightmaps = "the cell is adopted without lightmaps";

CellSceneOptions LitOptions() noexcept {
    CellSceneOptions options;
    options.lighting = &StreamingLit;
    return options;
}

// 셀이 있는 맵을 주 Level로 열 수 있게 달기만 하는 정책이다.
class IdleLightingDriver final : public LevelStreamingDriver {
public:
    void BeforeAdvance(World&, const TickContext&) noexcept override {
    }

    void AfterAdvance(World&, const TickContext&) noexcept override {
    }
};

// level이 가지고 온 조명 몫이다(없으면 null).
const LightingPartPayload* PartOf(World& world, ObjectHandle level) noexcept {
    auto payload = world.GetLevelLightingPayload(level);
    return payload ? LightingPartPayload::From(payload.Value().Get()) : nullptr;
}

// 준비한 레벨을 편입한다(실패하면 null).
ObjectHandle Adopt(CellLoadScene& scene, PrepareRecord& record) noexcept {
    if (record.calls != 1 || !record.prepared.HasValue()) {
        return {};
    }

    auto adopted = AdoptPreparedLevel(*scene.world, Move(*record.prepared));
    return adopted ? adopted.Value().level : ObjectHandle{};
}

// 칸 x의 셀을 읽어 편입한다(실패하면 null).
ObjectHandle LoadCell(CellLoadScene& scene, int64 x) noexcept {
    PrepareRecord record;
    auto ticket = scene.Request(record, x);
    return ticket && scene.RunUntil(record) ? Adopt(scene, record) : ObjectHandle{};
}

bool Unload(CellLoadScene& scene, ObjectHandle level) noexcept {
    return scene.world->DestroyLevel(level).IsOk() && scene.world->Settle().IsOk() &&
           scene.rig.Settle();
}

// 몫의 lease로 읽은 bulk가 expected인지다.
bool PayloadBulkIs(CellLoadScene& scene, const LightingPartPayload& part, const BulkDataRef& ref,
                   Span<const uint8> expected) noexcept {
    AssetManager& manager = *scene.rig.manager;
    auto streamed = manager.OpenStreamedBulk(part.Package(), ref);
    if (streamed) {
        struct Mark {
            uint32 calls = 0;
            ErrorCode error = ErrorCode::None;
        } mark;
        Array<uint8> bytes(scene.source.env.allocator);
        if (!bytes.TryResize(static_cast<usize>(streamed.Value().Bytes()))) {
            return false;
        }

        auto read = streamed.Value().Read(
            0, Span<uint8>(bytes.Data(), bytes.Size()), BulkReadPriority::Normal,
            [](void* user, const BulkReadResult& result) noexcept {
                auto* done = static_cast<Mark*>(user);
                ++done->calls;
                done->error = result.error;
            },
            &mark);
        return read && scene.rig.Settle() && mark.calls == 1 && mark.error == ErrorCode::None &&
               asset_test::SameBytes(bytes.View(), expected);
    }

    bool same = false;
    (void)manager.With(part.Package(), [&](ObjectHandle) noexcept {
        const Package* package = Pointer<Package>(manager.Registry(), part.Package().Package());
        auto bytes = package != nullptr ? package->BulkBytes(ref)
                                        : Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
        same = bytes && asset_test::SameBytes(bytes.Value(), expected);
    });
    return same;
}

// 렌더 장면처럼 셀 몫의 볼륨을 읽으면 층마다의 byte가 이은 차례로 expected인지다.
bool VolumeLoads(CellLoadScene& scene, const LightingPartPayload& payload,
                 Span<const uint8> expected) noexcept {
    Allocator& allocator = scene.source.env.allocator;
    const LightingPart& part = payload.Part();
    VolumeLightmapFound found;
    found.entry = &part.volumes[0];
    found.lease = &payload.Package();
    found.packed = &part.packedVolume;
    auto load =
        VolumeLightmapLoad::Start(allocator, *scene.rig.manager, found, BulkReadPriority::Low);
    if (!load || !scene.rig.Settle() || load.Value()->Poll() != VolumeLightmapLoad::State::Ready) {
        return false;
    }

    const VolumeLightmapView view = load.Value()->View();
    Array<uint8> bytes(allocator);
    bool isSame = view.indirection.IsEmpty() && load.Value()->SubLevelBrickPositions().Size() ==
                                                    found.entry->data.subLevelBrickPositions.Size();
    const auto add = [&](const VolumeLightmapLayerView& layer, usize index) noexcept {
        const VolumeLightmapLayer& source = PackedVolumeLayer(found.entry->data, index);
        isSame = isSame && layer.format == source.Format() &&
                 layer.texels.Size() == source.data.rawBytes &&
                 bytes.TryAppend(layer.texels).IsOk();
    };
    add(view.ambientVector, 0);
    for (usize index = 0; index < VolumeLightmapShLayerCount; ++index) {
        add(view.shCoefficients[index], 1 + index);
    }

    add(view.skyBentNormal, PackedVolumeLayerCount - 2);
    add(view.directionalLightShadowing, PackedVolumeLayerCount - 1);
    return isSame && asset_test::SameBytes(bytes.View(), expected);
}

// 고운 벽돌이 먼 셀과 물체 없는 셀에 하나씩 있는 볼륨이다. farNumber는 먼 셀의 벽돌이고,
// 그다음이 물체 없는 셀의 벽돌이다(칸 z, y, x 순).
struct BrickVolume {
    explicit BrickVolume(Allocator& allocator) noexcept : source(allocator) {
        source.Add(level_volume_test::TopBrickCells, [](const IntVec3&) noexcept { return true; });
        source.Add(level_volume_test::VolumeBrickSize,
                   [](const IntVec3& cell) noexcept { return cell == IntVec3(8, 0, 0); });
        farNumber = source.bricks.Size();
        source.Add(
            1, [](const IntVec3& cell) noexcept { return cell == FarBrick || cell == LoneBrick; });
    }

    static constexpr IntVec3 FarBrick = IntVec3(10, 0, 0);
    static constexpr IntVec3 LoneBrick = IntVec3(9, 3, 3);
    level_volume_test::VolumeSource source;
    usize farNumber = 0;
};

// 걸린 읽기를 다른 스레드가 끝낸다(기다리는 호출의 시험).
struct ReadReleaser {
    bool Start(asset_test::GateStreamedIo& io) noexcept {
        started = thread.Start(
                      [](void* context) noexcept {
                          static_cast<asset_test::GateStreamedIo*>(context)->Complete();
                      },
                      &io) == platform::ThreadStatus::Success;
        return started;
    }

    ~ReadReleaser() {
        if (started) {
            (void)thread.Join();
        }
    }

    platform::Thread thread;
    bool started = false;
};

} // namespace

// 셀을 준비하면 그 셀의 몫과 텍스처가 함께 오고, 셀이 내려가면 텍스처까지 놓는다. 몫이 sidecar에
// 있든 패키지 안에 있든, worker에서 풀든 같다.
TEST(LevelLightingLoad_CellBringsPartAndTextures) {
    const struct {
        bool sidecar;
        CookBulkCodec codec;
        bool worker;
    } shapes[] = {{true, CookBulkCodec::None, false},
                  {true, CookBulkCodec::Zstd, false},
                  {false, CookBulkCodec::None, false},
                  {true, CookBulkCodec::Zstd, true}};
    for (const auto& shape : shapes) {
        CellSceneOptions options = LitOptions();
        options.cook.sidecar = shape.sidecar;
        options.cook.codec = shape.codec;
        options.workerValidation = shape.worker;
        CellLoadScene scene("level-lighting-load", options);
        REQUIRE(scene.ready);
        const usize levels = scene.LevelCount();
        const uint32 leases = scene.Leases();
        PrepareRecord record;
        auto ticket = scene.Request(record, FarCellX);
        REQUIRE(ticket);
        // worker 검증은 끝나기를 기다린 뒤 결과가 온다.
        REQUIRE(scene.loader->FinishRequest(ticket.Value()));
        REQUIRE((record.calls == 1 && record.error == ErrorCode::None));
        CHECK((scene.rig.IsLoaded(FarHqId) && scene.rig.IsLoaded(FarShadowId)));
        CHECK((!scene.rig.IsLoaded(NearHqId) && !scene.rig.IsLoaded(MainHqId)));

        const ObjectHandle level = Adopt(scene, record);
        REQUIRE(!level.IsNull());
        CHECK(scene.Leases() == leases + LitCellLeases);
        const LightingPartPayload* part = PartOf(*scene.world, level);
        REQUIRE(part != nullptr);
        REQUIRE((part->Part().instances.Size() == 1 && part->Part().atlases.Size() == 1));
        CHECK(part->Part().instances[0].key == FarKey);
        CHECK(part->Part().atlases[0].hqCoefficients == FixedId(FarHqId));
        CHECK(part->Part().atlases[0].staticShadow == FixedId(FarShadowId));
        CHECK(part->Package().Asset() == FixedId(MainId));
        auto data = scene.world->GetLevelLightingData(level);
        CHECK((data && data.Value().IsNull()));
        CHECK(scene.world->SetLevelLightingData(level, FixedId(LightingId)).Error() ==
              ErrorCode::InvalidArgument);

        REQUIRE(Unload(scene, level));
        CHECK(!scene.rig.IsLoaded(FarHqId));
        CHECK(scene.Clean(levels, leases));
    }
}

// 두 셀이 나눠 쓰는 텍스처는 마지막 셀이 내려갈 때 놓는다.
TEST(LevelLightingLoad_SharedTextureLeavesWithLastCell) {
    CellLoadScene scene("level-lighting-shared", LitOptions());
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    const ObjectHandle farLevel = LoadCell(scene, FarCellX);
    const ObjectHandle third = LoadCell(scene, PlacedCellX);
    REQUIRE((!farLevel.IsNull() && !third.IsNull()));
    CHECK(scene.Leases() == leases + 2 * LitCellLeases);
    REQUIRE(Unload(scene, farLevel));
    CHECK((scene.rig.IsLoaded(FarHqId) && scene.rig.IsLoaded(FarShadowId)));
    REQUIRE(PartOf(*scene.world, third) != nullptr);
    CHECK(PartOf(*scene.world, third)->Part().instances[0].key == PlacedKey);
    REQUIRE(Unload(scene, third));
    CHECK((!scene.rig.IsLoaded(FarHqId) && !scene.rig.IsLoaded(FarShadowId)));
    CHECK(scene.Clean(levels, leases));
}

// 주 Level의 몫은 광원과 볼륨을 갖고, 그 byte는 몫의 lease로 읽으면 구운 값과 같다.
TEST(LevelLightingLoad_MainPartReadsBulk) {
    for (const bool sidecar : {true, false}) {
        CellSceneOptions options = LitOptions();
        options.cook.sidecar = sidecar;
        IdleLightingDriver driver;
        CellLoadScene scene("level-lighting-main", options);
        REQUIRE(scene.ready);
        REQUIRE(scene.loader->SetStreamingDriver(&driver));
        const uint32 leases = scene.Leases();
        LevelLoadOptions load;
        load.main = true;
        PrepareRecord record;
        auto ticket = scene.loader->RequestPreparedLevel(
            scene.Map(), load, RecordPrepared(scene.source.env.allocator, record));
        REQUIRE(ticket);
        REQUIRE(scene.RunUntil(record));
        REQUIRE(record.error == ErrorCode::None);
        const ObjectHandle level = Adopt(scene, record);
        REQUIRE(!level.IsNull());
        // 주 몫의 텍스처는 하나다.
        CHECK(scene.Leases() == leases + LitCellLeases - 1);
        const LightingPartPayload* part = PartOf(*scene.world, level);
        REQUIRE(part != nullptr);
        REQUIRE((part->Part().lights.Size() == 2 && part->Part().volumes.Size() == 1));
        CHECK(
            PayloadBulkIs(scene, *part, part->Part().lights[0].depthMap.depthSamples, DepthBytes));
        CHECK(PayloadBulkIs(scene, *part, part->Part().volumes[0].data.indirection.data,
                            IndirectionBytes));
        REQUIRE(Unload(scene, level));
        CHECK(scene.Leases() == leases);
    }
}

// 고운 벽돌이 든 셀은 라이트맵과 벽돌을 함께 가져오고, 벽돌만 든 셀은 벽돌만 가져온다. 이은 byte는
// 몫의 lease로 읽는다. 벽돌이 없는 셀에는 볼륨이 없다.
TEST(LevelLightingLoad_CellBringsBricks) {
    namespace volumes = level_volume_test;
    constexpr int64 LoneCellX = 4;
    SystemAllocator allocator;
    const BrickVolume volume(allocator);
    for (const bool sidecar : {true, false}) {
        CellSceneOptions options = LitOptions();
        options.cook.sidecar = sidecar;
        options.cook.codec = sidecar ? CookBulkCodec::Zstd : CookBulkCodec::None;
        options.volume = &volume.source;
        CellLoadScene scene("level-lighting-bricks", options);
        REQUIRE(scene.ready);
        const usize levels = scene.LevelCount();
        const uint32 leases = scene.Leases();
        const struct {
            int64 x;
            IntVec3 brick;
            usize number;
            usize instances;
        } cells[] = {{FarCellX, BrickVolume::FarBrick, volume.farNumber, 1},
                     {LoneCellX, BrickVolume::LoneBrick, volume.farNumber + 1, 0}};
        for (const auto& cell : cells) {
            const ObjectHandle level = LoadCell(scene, cell.x);
            REQUIRE(!level.IsNull());
            CHECK(ActorCount(*scene.world, level) == cell.instances);
            // 벽돌만 든 셀에는 텍스처가 없다.
            CHECK(scene.Leases() == leases + LitCellLeases - (cell.instances == 0 ? 2 : 0));
            const LightingPartPayload* payload = PartOf(*scene.world, level);
            REQUIRE(payload != nullptr);
            const LightingPart& part = payload->Part();
            CHECK((part.instances.Size() == cell.instances && part.lights.IsEmpty()));
            REQUIRE(part.volumes.Size() == 1);
            const VolumeLightmapData& data = part.volumes[0].data;
            CHECK(data.indirection.IsEmpty());
            REQUIRE(data.subLevelBrickPositions.Size() == 1);
            CHECK(data.subLevelBrickPositions[0] == cell.brick);
            const Array<uint8> expected = volumes::PackedBrickBytes(volume.source, cell.number);
            CHECK(PayloadBulkIs(scene, *payload, part.packedVolume, expected.View()));
            CHECK(VolumeLoads(scene, *payload, expected.View()));
            REQUIRE(Unload(scene, level));
            CHECK(scene.Clean(levels, leases));
        }

        const ObjectHandle bare = LoadCell(scene, PlacedCellX);
        REQUIRE(!bare.IsNull());
        const LightingPartPayload* payload = PartOf(*scene.world, bare);
        REQUIRE(payload != nullptr);
        CHECK((payload->Part().volumes.IsEmpty() && payload->Part().packedVolume.IsEmpty()));
        REQUIRE(Unload(scene, bare));
        CHECK(scene.Clean(levels, leases));
    }
}

// 텍스처 하나를 읽지 못하면 한 번 알리고 라이트맵 없이 편입하며 다른 텍스처도 놓는다. 다른 셀은
// 그대로다.
TEST(LevelLightingLoad_MissingTextureDropsPart) {
    CellSceneOptions options = LitOptions();
    options.missingTexture = FarShadowId;
    CellLoadScene scene("level-lighting-missing-texture", options);
    REQUIRE(scene.ready);
    DescriptorLogs logs(WithoutLightmaps);
    REQUIRE(logs.started);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    const ObjectHandle farLevel = LoadCell(scene, FarCellX);
    REQUIRE(!farLevel.IsNull());
    CHECK(PartOf(*scene.world, farLevel) == nullptr);
    CHECK(ActorCount(*scene.world, farLevel) == 1);
    CHECK(scene.Leases() == leases + PlainCellLeases);
    logs.Pump();
    CHECK(logs.counter.warnings == 1);

    // 동기 준비도 같다.
    LevelLoadOptions load;
    load.streamingCell = scene.CellAt(FarCellX);
    {
        auto prepared = scene.loader->PrepareLevelNow(scene.Map(), load);
        REQUIRE(prepared);
        logs.Pump();
        CHECK(logs.counter.warnings == 2);
    }

    const ObjectHandle nearLevel = LoadCell(scene, 0);
    REQUIRE(!nearLevel.IsNull());
    CHECK(PartOf(*scene.world, nearLevel) != nullptr);
    REQUIRE((Unload(scene, farLevel) && Unload(scene, nearLevel)));
    CHECK(scene.Clean(levels, leases));
}

// 텍스처를 읽지 못해도 셀의 고운 벽돌은 남는다. 라이트맵 항목은 버리고 한 번 알린다.
TEST(LevelLightingLoad_MissingTextureKeepsBricks) {
    SystemAllocator allocator;
    const BrickVolume volume(allocator);
    CellSceneOptions options = LitOptions();
    options.missingTexture = FarShadowId;
    options.volume = &volume.source;
    CellLoadScene scene("level-lighting-keep-bricks", options);
    REQUIRE(scene.ready);
    DescriptorLogs logs(WithoutLightmaps);
    REQUIRE(logs.started);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    const ObjectHandle level = LoadCell(scene, FarCellX);
    REQUIRE(!level.IsNull());
    CHECK(ActorCount(*scene.world, level) == 1);
    // 텍스처는 놓고 레벨 패키지는 쥔다.
    CHECK(scene.Leases() == leases + LitCellLeases - 2);
    CHECK(!scene.rig.IsLoaded(FarHqId));
    logs.Pump();
    CHECK(logs.counter.warnings == 1);
    const LightingPartPayload* payload = PartOf(*scene.world, level);
    REQUIRE(payload != nullptr);
    const LightingPart& part = payload->Part();
    CHECK((part.instances.IsEmpty() && part.atlases.IsEmpty()));
    REQUIRE((part.volumes.Size() == 1 && !part.packedVolume.IsEmpty()));
    const Array<uint8> expected =
        level_volume_test::PackedBrickBytes(volume.source, volume.farNumber);
    CHECK(VolumeLoads(scene, *payload, expected.View()));
    REQUIRE(Unload(scene, level));
    CHECK(scene.Clean(levels, leases));
}

// 주 몫은 텍스처를 읽지 못하면 볼륨까지 버린다. 볼륨만 남기면 광원을 굽지 않은 것으로 그리는
// 장면에서 빛이 겹친다.
TEST(LevelLightingLoad_MissingTextureDropsMainVolume) {
    CellSceneOptions options = LitOptions();
    options.missingTexture = MainHqId;
    IdleLightingDriver driver;
    CellLoadScene scene("level-lighting-main-texture", options);
    REQUIRE(scene.ready);
    REQUIRE(scene.loader->SetStreamingDriver(&driver));
    LevelLoadOptions load;
    load.main = true;
    PrepareRecord record;
    auto ticket = scene.loader->RequestPreparedLevel(
        scene.Map(), load, RecordPrepared(scene.source.env.allocator, record));
    REQUIRE((ticket && scene.RunUntil(record) && record.error == ErrorCode::None));
    const ObjectHandle level = Adopt(scene, record);
    REQUIRE(!level.IsNull());
    CHECK(PartOf(*scene.world, level) == nullptr);
    REQUIRE(Unload(scene, level));
}

// 셀은 조명 몫과 본문만 읽고 편입한다. 벽돌의 byte는 읽지 않는다.
TEST(LevelLightingLoad_BricksDoNotDelayTheCell) {
    SystemAllocator allocator;
    const BrickVolume volume(allocator);
    CellSceneOptions options = LitOptions();
    options.volume = &volume.source;
    CellLoadScene scene("level-lighting-brick-reads", options);
    REQUIRE(scene.ready);
    PrepareRecord record;
    auto ticket = scene.Request(record, FarCellX);
    REQUIRE(ticket);
    scene.io.hold = true;
    constexpr usize CellReads = 2;
    for (uint32 round = 0; round < LoadRounds && scene.io.held.Size() < CellReads; ++round) {
        REQUIRE(scene.Run());
    }

    REQUIRE(scene.io.held.Size() == CellReads);
    scene.io.CompleteFirst();
    scene.io.CompleteFirst();
    REQUIRE((scene.RunUntil(record) && record.error == ErrorCode::None));
    CHECK(scene.io.held.IsEmpty());
    const ObjectHandle level = Adopt(scene, record);
    REQUIRE(!level.IsNull());
    const LightingPartPayload* payload = PartOf(*scene.world, level);
    REQUIRE(payload != nullptr);
    CHECK(!payload->Part().packedVolume.IsEmpty());
    CHECK(scene.io.held.IsEmpty());
    REQUIRE(Unload(scene, level));
}

// 몫을 읽지 못하거나 byte가 손상되면 알리고 라이트맵 없이 편입한다.
TEST(LevelLightingLoad_UnreadablePartIsDropped) {
    for (const bool damaged : {false, true}) {
        CellLoadScene scene("level-lighting-unread", LitOptions());
        REQUIRE(scene.ready);
        DescriptorLogs logs(WithoutLightmaps);
        REQUIRE(logs.started);
        const usize levels = scene.LevelCount();
        const uint32 leases = scene.Leases();
        PrepareRecord record;
        auto ticket = scene.Request(record, FarCellX);
        REQUIRE(ticket);
        scene.io.hold = true;
        // 셀은 조명 몫과 본문을 함께 읽는다. 먼저 건 것이 조명 몫이다.
        constexpr usize CellReads = 2;
        for (uint32 round = 0; round < LoadRounds && scene.io.held.Size() < CellReads; ++round) {
            REQUIRE(scene.Run());
        }

        REQUIRE(scene.io.held.Size() == CellReads);
        if (damaged) {
            // 본문이 같은 검증 블록에 있을 수 있어, 조명 몫을 읽는 동안만 손상한다.
            const asset_test::GateStreamedIo::Held first = scene.io.held[0];
            uint8& damagedByte = first.file->bytes[static_cast<usize>(first.read->offset)];
            damagedByte ^= 0xffu;
            scene.io.CompleteFirst();
            damagedByte ^= 0xffu;
        } else {
            scene.io.FailFirst(ErrorCode::IoError);
        }

        scene.io.hold = false;
        scene.io.Complete();
        REQUIRE(scene.RunUntil(record));
        REQUIRE(record.error == ErrorCode::None);
        const ObjectHandle level = Adopt(scene, record);
        REQUIRE(!level.IsNull());
        CHECK(PartOf(*scene.world, level) == nullptr);
        CHECK(ActorCount(*scene.world, level) == 1);
        CHECK(scene.Leases() == leases + PlainCellLeases);
        logs.Pump();
        CHECK(logs.counter.warnings == 1);
        REQUIRE(Unload(scene, level));
        CHECK(scene.Clean(levels, leases));
    }
}

// 어느 단계(레벨 에셋·텍스처·읽기)에서 티켓을 놓아도 결과가 없고 텍스처 lease가 남지 않는다.
TEST(LevelLightingLoad_CancelEveryStage) {
    CellLoadScene scene("level-lighting-cancel", LitOptions());
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    PrepareRecord record;
    for (uint32 rounds = 0; rounds < 3; ++rounds) {
        scene.io.hold = true;
        auto ticket = scene.Request(record, FarCellX);
        REQUIRE(ticket);
        for (uint32 round = 0; round < rounds; ++round) {
            REQUIRE(scene.Run());
        }

        ticket.Value().Release();
        scene.io.Complete();
        scene.io.hold = false;
        REQUIRE((scene.Run() && scene.Run()));
        CHECK(record.calls == 0);
        CHECK(scene.Clean(levels, leases));
        CHECK(!scene.rig.IsLoaded(FarHqId));
    }

    CHECK((scene.loader->Stats().cancelled == 3 && scene.loader->Stats().failed == 0));
}

// 다 읽은 몫이 worker에서 풀리기를 기다리는 동안 취소한다(worker 하나를 다른 일이 붙잡는다).
TEST(LevelLightingLoad_CancelBeforeDecoding) {
    CellSceneOptions options = LitOptions();
    options.workerValidation = true;
    CellLoadScene scene("level-lighting-cancel-decoding", options);
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    auto blocker = Function<void(WorkerTaskContext&)>::TryCreate(
        scene.source.env.allocator, [](WorkerTaskContext& context) noexcept {
            while (!context.IsCancellationRequested()) {
            }
        });
    REQUIRE(blocker);
    auto held = scene.scheduler.Submit(Move(blocker.Value()));
    REQUIRE(held);
    PrepareRecord record;
    auto ticket = scene.Request(record, FarCellX);
    REQUIRE(ticket);
    for (uint32 round = 0; round < LoadRounds; ++round) {
        REQUIRE(scene.Run());
    }

    CHECK((record.calls == 0 && scene.loader->Stats().live == 1));
    ticket.Value().Release();
    scene.StopScheduler();
    scene.loader->Advance();
    CHECK((record.calls == 0 && scene.Clean(levels, leases)));
}

// 어느 단계에서 World가 끝나도 결과는 한 번이고 lease가 남지 않는다.
TEST(LevelLightingLoad_WorldShutdownAtEachStage) {
    for (uint32 rounds = 0; rounds < 3; ++rounds) {
        CellLoadScene scene("level-lighting-shutdown", LitOptions());
        REQUIRE(scene.ready);
        const uint32 leases = scene.Leases();
        scene.io.hold = true;
        scene.io.completeOnCancel = true;
        PrepareRecord record;
        auto ticket = scene.Request(record, FarCellX);
        REQUIRE(ticket);
        for (uint32 round = 0; round < rounds; ++round) {
            REQUIRE(scene.Run());
        }

        REQUIRE(scene.world->Shutdown());
        scene.io.JoinCancelled();
        CHECK((record.calls == 1 && record.error == ErrorCode::ShuttingDown));
        CHECK((scene.io.held.IsEmpty() && scene.Leases() == leases));
        ticket.Value().Release();
    }
}

// 단계마다 우선순위를 바꾸고 그 자리에서 끝내도 몫이 온다. 처음부터 막고 읽어도 같다.
TEST(LevelLightingLoad_FinishRequestAtEachStage) {
    CellLoadScene scene("level-lighting-finish", LitOptions());
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    for (uint32 rounds = 0; rounds < 3; ++rounds) {
        scene.io.hold = rounds == 2;
        PrepareRecord record;
        auto ticket = scene.Request(record, FarCellX);
        REQUIRE(ticket);
        for (uint32 round = 0; round < rounds; ++round) {
            REQUIRE(scene.Run());
        }

        REQUIRE(record.calls == 0);
        CHECK(scene.loader->SetPriority(ticket.Value(), LoadPriority::High));
        {
            ReadReleaser releaser;
            if (scene.io.hold) {
                REQUIRE(!scene.io.held.IsEmpty());
                REQUIRE(releaser.Start(scene.io));
            }

            REQUIRE(scene.loader->FinishRequest(ticket.Value()));
        }

        const ObjectHandle level = Adopt(scene, record);
        REQUIRE(!level.IsNull());
        CHECK(PartOf(*scene.world, level) != nullptr);
        CHECK(scene.Leases() == leases + LitCellLeases);
        REQUIRE(Unload(scene, level));
        CHECK(scene.Clean(levels, leases));
    }

    // 막고 읽는 동안에는 붙잡은 읽기를 풀어 줄 것이 없다.
    scene.io.hold = false;
    LevelLoadOptions load;
    load.streamingCell = scene.CellAt(FarCellX);
    auto prepared = scene.loader->PrepareLevelNow(scene.Map(), load);
    REQUIRE(prepared);
    auto adopted = AdoptPreparedLevel(*scene.world, Move(prepared.Value()));
    REQUIRE(adopted);
    CHECK(PartOf(*scene.world, adopted.Value().level) != nullptr);
    REQUIRE(Unload(scene, adopted.Value().level));
    CHECK(scene.Clean(levels, leases));
}

// 조명을 끄면(전용 서버) 셀과 주 Level의 몫도, 스트리밍하지 않는 레벨의 자료도 읽지 않는다.
TEST(LevelLightingLoad_DisabledReadsNothing) {
    {
        IdleLightingDriver driver;
        CellLoadScene scene("level-lighting-off", LitOptions());
        REQUIRE(scene.ready);
        REQUIRE(scene.loader->SetStreamingDriver(&driver));
        CHECK(scene.loader->LoadsLighting());
        scene.loader->SetLoadLighting(false);
        CHECK(!scene.loader->LoadsLighting());
        const uint32 leases = scene.Leases();
        const ObjectHandle farLevel = LoadCell(scene, FarCellX);
        REQUIRE(!farLevel.IsNull());
        CHECK(PartOf(*scene.world, farLevel) == nullptr);
        LevelLoadOptions load;
        load.main = true;
        PrepareRecord record;
        auto ticket = scene.loader->RequestPreparedLevel(
            scene.Map(), load, RecordPrepared(scene.source.env.allocator, record));
        REQUIRE(ticket);
        REQUIRE(scene.RunUntil(record));
        const ObjectHandle main = Adopt(scene, record);
        REQUIRE(!main.IsNull());
        CHECK(PartOf(*scene.world, main) == nullptr);
        CHECK(scene.Leases() == leases + 2 * PlainCellLeases);
        for (const uint64 texture : TextureIds) {
            CHECK(!scene.rig.IsLoaded(texture));
        }
    }

    CellSceneOptions options;
    options.lighting = &WholeLit;
    CellLoadScene scene("level-lighting-off-whole", options);
    REQUIRE(scene.ready);
    scene.loader->SetLoadLighting(false);
    PrepareRecord record;
    auto ticket = scene.loader->RequestPreparedLevel(
        scene.Map(), {}, RecordPrepared(scene.source.env.allocator, record));
    REQUIRE(ticket);
    REQUIRE(scene.RunUntil(record));
    const ObjectHandle level = Adopt(scene, record);
    REQUIRE(!level.IsNull());
    auto data = scene.world->GetLevelLightingData(level);
    CHECK((data && data.Value().IsNull()));
}

// 셀을 되풀이해 올리고 내려도 lease와 Level이 늘지 않는다.
TEST(LevelLightingLoad_RepeatedLoadsLeakNothing) {
    constexpr uint32 Rounds = 10;
    CellLoadScene scene("level-lighting-repeat", LitOptions());
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    for (uint32 round = 0; round < Rounds; ++round) {
        const ObjectHandle nearLevel = LoadCell(scene, 0);
        const ObjectHandle farLevel = LoadCell(scene, FarCellX);
        REQUIRE((!nearLevel.IsNull() && !farLevel.IsNull()));
        CHECK(scene.Leases() == leases + 2 * LitCellLeases);
        REQUIRE((Unload(scene, nearLevel) && Unload(scene, farLevel)));
        CHECK(scene.Clean(levels, leases));
    }
}

} // namespace rocks::level_lighting_load_tests_file
