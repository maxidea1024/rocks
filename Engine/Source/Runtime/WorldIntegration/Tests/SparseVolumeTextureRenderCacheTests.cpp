#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GraphicsTypes/SparseVolumeTextureFormat.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Textures/SparseVolumeTextureRenderCache.h>

#include <string.h>

// SVT 렌더 캐시 시험이다(Docs/Design/Renderer 48.9절 10 — SVT3b). 쿠킹 SVT 패키지(streamable
// 바이트는 sidecar)를 손으로 돌리는 로더 IO·worker·gate 범위 IO 위의 AssetManager로 읽는다.
// Acquire → Update(상주 bulk를 푼 desc·RootOnly·소스), StreamedBulk 소스 읽기(그 자리 완료·worker
// 완료· 제출 전 취소·IO 뒤 취소·없는 프레임), 소스 참조(실음·거부·렌더러 놓기), 손상 블록
// CorruptData, Release 뒤 렌더러가 쥔 소스(ShuttingDown), streamable 없는 SVT(소스 없음), 검증
// 실패(Failed)다. 순서는 모두 시험이 정한다(Settle·Drain — 시간에 기대지 않는다).
using namespace rocks;
using namespace rocks::asset_test;

namespace rocks::sparse_volume_texture_render_cache_tests_file {

// tile 하나의 byte 수다(R8 voxel 3개 — occupancy + voxel).
constexpr uint32 TileBytes = graphics::SparseVolumeOccupancyBytesPerPaddedTile + 3;
// 첫 sidecar entry 위치다(머리 64 byte 뒤 쿠킹 정렬 4096 — StreamedBulkTests와 같다).
constexpr usize FirstSidecarEntry = 4096;

constexpr uint64 StreamingSvt = 21;
constexpr uint64 RootOnlySvt = 22;
constexpr uint64 MismatchedSvt = 23;
constexpr uint64 CorruptSvt = 24;
// mip이 둘인 프레임의 상주 byte에서 첫 page 좌표 자리다(머리 u32 여섯, mip마다 u32 둘).
constexpr usize ResidentPageCoordOffset = (6 + 2 * 2) * sizeof(uint32);

struct SvtNode {
    uint64 id = 0;
    // 참이면 mip 둘(root + streaming tile 하나 — streamable은 sidecar), 아니면 mip 하나(root만).
    bool streaming = true;
    // 참이면 에셋 mipCount를 프레임과 다르게 쓴다(검증 실패 CorruptData).
    bool mismatchedMips = false;
    // 참이면 상주 byte의 내용을 망가뜨린다(CorruptData).
    bool corruptResident = false;
};

// 완료 기록이다(read.owner).
struct ReadRecord {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
};

void RecordComplete(render::RenderSparseVolumeTextureStreamRead& read, ErrorCode error) noexcept {
    auto& record = *static_cast<ReadRecord*>(read.owner);
    ++record.calls;
    record.error = error;
}

// 쿠킹 SVT 장면·로더·AssetManager·캐시다. 파괴 순서: 캐시 Shutdown → AssetManager Shutdown → 캐시
// → AssetManager.
struct SvtCacheRig {
    SvtCacheRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), root(allocator), streamable(allocator), io(allocator),
          streamed(allocator), worker(allocator) {
        ready = RegisterTextureTypes(modules).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        constexpr uint64 SourceContextHigh = 0x5356544341434845ull;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{SourceContextHigh, 1}, options);
        if (made) {
            source = Move(made.Value());
        }

        for (uint32 index = 0; index < TileBytes; ++index) {
            ready = ready && root.TryPushBack(static_cast<uint8>(index)).IsOk() &&
                    streamable.TryPushBack(static_cast<uint8>(0xa0 + index)).IsOk();
        }

        ready = ready && source.Get() != nullptr;
    }

    ~SvtCacheRig() noexcept {
        Close();
        source.Reset();
        CHECK(modules.Unregister());
    }

    // 프레임 하나를 채운다(streaming이면 32×16×16 — mip 둘, 아니면 16³ — mip 하나).
    bool FillFrame(SparseVolumeTextureFrameData& frame, bool streaming) noexcept {
        const IntVec3 extent = streaming ? IntVec3(32, 16, 16) : IntVec3(16, 16, 16);
        frame.header =
            MakeSparseVolumeTextureHeader(IntVec3(0, 0, 0), extent, graphics::PixelFormat::R8Unorm,
                                          graphics::PixelFormat::Unknown, Vec4(), Vec4());
        const uint32 mips = streaming ? 2u : 1u;
        frame.mipCount = static_cast<int32>(mips);
        SparseVolumeTexturePageTopology& topology = frame.topology;
        SparseVolumeTextureTileStreaming& tiles = frame.streaming;
        bool filled = topology.mips.TryResize(mips).IsOk();
        // page는 맨 위 mip(root)부터다: page 0 = root(tile 0), page 1 = mip 0의 (1, 0, 0)(tile 1).
        filled = filled && topology.pageCoords.TryPushBack(0u).IsOk() &&
                 topology.tileIndices.TryPushBack(0u).IsOk() &&
                 topology.parentIndices.TryPushBack(graphics::SparseVolumeNoParent).IsOk() &&
                 tiles.tileDataOffsets.TryPushBack(0u).IsOk() &&
                 tiles.tileDataOffsets.TryPushBack(TileBytes).IsOk() &&
                 tiles.voxelCountsA.TryPushBack(uint16(3)).IsOk();
        if (!filled) {
            return false;
        }

        topology.mips[mips - 1].pageOffset = 0;
        topology.mips[mips - 1].pageCount = 1;
        tiles.firstStreamingTile = 1;
        frame.streamableBytes = 0;
        if (streaming) {
            topology.mips[0].pageOffset = 1;
            topology.mips[0].pageCount = 1;
            filled = topology.pageCoords
                         .TryPushBack(graphics::PackSparseVolumePageCoord(IntVec3(1, 0, 0)))
                         .IsOk() &&
                     topology.tileIndices.TryPushBack(1u).IsOk() &&
                     topology.parentIndices.TryPushBack(0u).IsOk() &&
                     tiles.tileDataOffsets.TryPushBack(TileBytes * 2).IsOk() &&
                     tiles.voxelCountsA.TryPushBack(uint16(3)).IsOk();
            frame.streamableBytes = TileBytes;
        }

        return filled && frame.rootData.TryAppend(root.View()).IsOk();
    }

    // SVT 패키지 하나를 쿠킹 byte(+ sidecar)로 쓰고 매니페스트·IO에 더한다(id 오름차순으로 부른다).
    bool AddSvt(const SvtNode& node) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(node.id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle svt = Make<StaticSparseVolumeTexture>(
            registry, GeneratedType<StaticSparseVolumeTexture>::Id(), package.Value().Handle(), "");
        SparseVolumeTextureFrameData data(allocator);
        Array<uint8> resident(allocator);
        if (!FillFrame(data, node.streaming) || !EncodeSparseVolumeTextureFrame(data, resident)) {
            return false;
        }

        // 판은 맞고 내용만 틀린 상주 byte다(첫 page 좌표를 page table 밖으로).
        if (node.corruptResident) {
            resident[ResidentPageCoordOffset] = 0xff;
        }

        TestBulkSource bulk;
        const BulkDataRef streamRef = bulk.Add(1, streamable.View(), PackageBulkPlacement::Sidecar);
        const BulkDataRef residentRef = bulk.Add(2, resident.View());
        const bool filled = WithBorrow<StaticSparseVolumeTexture>(
            registry, svt, [&](StaticSparseVolumeTexture& value) {
                value.volumeResolution = node.streaming ? IntVec3(32, 16, 16) : IntVec3(16, 16, 16);
                value.mipCount = (node.streaming ? 2 : 1) + (node.mismatchedMips ? 1 : 0);
                value.formatA =
                    static_cast<uint8>(graphics::PixelFormatNumber(graphics::PixelFormat::R8Unorm));
                value.fallbackA = Vec4(0.25f, 0.0f, 0.0f, 0.0f);
                value.streamingPoolSizeFactor = 2.0f;
                value.prefetchFrameCount = 2;
                SparseVolumeTextureFrame frame;
                frame.header = data.header;
                frame.transform.translation = Vec3d(1.0, 2.0, 3.0);
                frame.resident = residentRef;
                frame.streamableMips = node.streaming ? streamRef : BulkDataRef{};
                return value.frames.TryPushBack(frame).IsOk();
            });
        if (!filled) {
            return false;
        }

        PackageWriteOptions options = CookedOptions();
        MemoryPackageSink sidecar(allocator);
        options.bulkSource = &bulk;
        options.sidecar = &sidecar;
        Array<uint8> file = Write(allocator, registry, package.Value().Handle(), options);
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (!added || !FillLoaderEntry(allocator, *added.Value(), file, node.id)) {
            return false;
        }

        Array<uint8> streamedBytes = sidecar.Take();
        if (!streamedBytes.IsEmpty()) {
            added.Value()->sidecarBytes = streamedBytes.Size();
            added.Value()->sidecarHash = ContentHasher::Hash(streamedBytes.View());
            StringBuilder<128> sidecarPath(allocator);
            if (!sidecarPath.TryAppend(rootDirectory) || !sidecarPath.TryAppendAscii('/') ||
                !AppendCookedSidecarPath(sidecarPath, FixedId(node.id),
                                         added.Value()->sidecarHash) ||
                !io.Add(sidecarPath.View(), streamedBytes.View()) ||
                !streamed.Add(sidecarPath.View(), streamedBytes.View())) {
                return false;
            }
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        return LoaderPackagePath(path, rootDirectory, node.id, added.Value()->packageHash) &&
               copy.TryAssign(path.View()) && paths.TryPushBack(Move(copy)) &&
               files.TryPushBack(Move(file));
    }

    // 매니페스트를 검증하고 AssetManager·캐시를 시작한다.
    bool Start() noexcept {
        FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator)) {
            return false;
        }

        for (usize index = 0; index < files.Size(); ++index) {
            if (!io.Add(paths[index].View(), files[index].View())) {
                return false;
            }
        }

        constexpr uint64 ManagerContextHigh = 0x5356544d4752ull;
        AssetManagerConfig config;
        config.loader.allocator = &allocator;
        config.loader.types = &types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = rootDirectory;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{ManagerContextHigh, 1};
        config.registryOptions.names = &names;
        config.streamedIo = &streamed;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        if (!manager->Initialize()) {
            return false;
        }

        auto cacheMade =
            UniquePtr<SparseVolumeTextureRenderCache>::TryMake(allocator, allocator, *manager);
        if (!cacheMade) {
            return false;
        }

        cache = Move(cacheMade.Value());
        return true;
    }

    // 로더 IO·worker를 내보내며 Pump를 로더 단위가 없어질 때까지 되풀이한다(횟수 상한).
    bool Settle() noexcept {
        constexpr uint32 SettleRounds = 1000;
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(allocator);
            if (!manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    // 범위 IO와 worker를 비울 때까지 내보낸다.
    void Drain() noexcept {
        for (uint32 round = 0;
             round < 64 && (!streamed.held.IsEmpty() || !worker.pending.IsEmpty()); ++round) {
            streamed.Complete();
            worker.RunAll();
        }
    }

    SparseVolumeTextureRenderInfo InfoOf(uint64 id) const noexcept {
        SparseVolumeTextureRenderInfo info;
        info.state = static_cast<SparseVolumeTextureRenderState>(0xff);
        (void)cache->Find(FixedId(id), info);
        return info;
    }

    void Close() noexcept {
        if (cache) {
            cache->Shutdown();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }

        cache.Reset();
        manager.Reset();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    // root tile과 streaming tile 내용이다.
    Array<uint8> root;
    Array<uint8> streamable;
    StringView rootDirectory = "cooked";
    TestPackageIo io;
    GateStreamedIo streamed;
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    UniquePtr<SparseVolumeTextureRenderCache> cache;
    bool ready = false;
};

// rig에 SVT들을 쿠킹하고 시작한다.
bool StartScene(SvtCacheRig& rig) noexcept {
    return rig.ready && rig.AddSvt({StreamingSvt, true, false}) &&
           rig.AddSvt({RootOnlySvt, false, false}) && rig.AddSvt({MismatchedSvt, true, true}) &&
           rig.AddSvt({CorruptSvt, true, false, true}) && rig.Start();
}

bool SameCacheBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() && memcmp(left.Data(), right.Data(), left.Size()) == 0;
}

} // namespace rocks::sparse_volume_texture_render_cache_tests_file

using namespace rocks::sparse_volume_texture_render_cache_tests_file;

// 양성: Acquire → Update가 RootOnly desc(배열은 캐시 사본)와 StreamedBulk 소스를 만든다. 같은 id
// 두 번 Acquire는 사용자 둘·요청 하나. 소스 읽기는 sidecar byte를 주고(그 자리 완료·worker 완료),
// 없는 프레임은 InvalidArgument다. streamable이 없는 SVT는 소스가 없고, 프레임과 다른 mip 수와
// 내용이 틀린 상주 bulk는 Failed(CorruptData)다.
TEST(WorldIntegration_SparseVolumeTextureRenderCacheBuildsDesc) {
    SvtCacheRig rig;
    REQUIRE(StartScene(rig));
    REQUIRE(rig.cache->Acquire(FixedId(StreamingSvt)));
    REQUIRE(rig.cache->Acquire(FixedId(StreamingSvt)));
    REQUIRE(rig.cache->Acquire(FixedId(RootOnlySvt)));
    REQUIRE(rig.cache->Acquire(FixedId(MismatchedSvt)));
    REQUIRE(rig.cache->Acquire(FixedId(CorruptSvt)));
    CHECK(rig.cache->Acquire(AssetId{}).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.cache->UsersOf(FixedId(StreamingSvt)) == 2 && rig.cache->Count() == 4);
    CHECK(rig.InfoOf(StreamingSvt).state == SparseVolumeTextureRenderState::Loading);
    REQUIRE(rig.Settle());
    CHECK(rig.cache->Update() == 4);
    CHECK(rig.cache->Update() == 0);

    const SparseVolumeTextureRenderInfo info = rig.InfoOf(StreamingSvt);
    REQUIRE(info.state == SparseVolumeTextureRenderState::Ready && info.desc != nullptr);
    const render::RenderSparseVolumeTextureDesc& desc = *info.desc;
    CHECK(desc.residency == render::RenderSparseVolumeTextureResidency::RootOnly);
    CHECK(desc.formatA == graphics::PixelFormat::R8Unorm);
    CHECK(desc.formatB == graphics::PixelFormat::Unknown);
    CHECK(desc.volumeResolution == IntVec3(32, 16, 16));
    CHECK(desc.fallbackA.x == 0.25f && desc.streamingPoolSizeFactor == 2.0f);
    CHECK(desc.prefetchFrameCount == 2 && desc.prefetchPercentageStepSize == 20.0f);
    REQUIRE(desc.frames.Size() == 1);
    REQUIRE(info.placements.Size() == 1);
    CHECK(info.placements[0].volumeResolution == IntVec3(32, 16, 16));
    CHECK(info.placements[0].transform.translation.x == 1.0f &&
          info.placements[0].transform.translation.z == 3.0f);
    const render::RenderSparseVolumeTextureFrameDesc& frame = desc.frames[0];
    CHECK(frame.pageTableResolution == IntVec3(2, 1, 1));
    REQUIRE(frame.mips.Size() == 2);
    CHECK(frame.mips[0].pageOffset == 1 && frame.mips[0].pageCount == 1);
    CHECK(frame.mips[1].pageOffset == 0 && frame.mips[1].pageCount == 1);
    REQUIRE(frame.pageCoords.Size() == 2 && frame.parentIndices.Size() == 2);
    CHECK(frame.pageCoords[1] == graphics::PackSparseVolumePageCoord(IntVec3(1, 0, 0)));
    CHECK(frame.parentIndices[0] == graphics::SparseVolumeNoParent && frame.parentIndices[1] == 0);
    REQUIRE(frame.tileIndices.Size() == 2 && frame.tileDataOffsets.Size() == 3);
    CHECK(frame.tileIndices[1] == 1 && frame.tileDataOffsets[2] == TileBytes * 2);
    CHECK(frame.voxelCountsA.Size() == 2 && frame.firstStreamingTile == 1);
    CHECK(SameCacheBytes(frame.rootData, rig.root.View()));
    CHECK(frame.streamableBytes == TileBytes && frame.streamable.IsEmpty());
    REQUIRE(desc.streamSource != nullptr);
    const StreamedBulkSparseVolumeTextureStreamSource* owned =
        rig.cache->SourceOf(FixedId(StreamingSvt));
    REQUIRE(owned != nullptr);
    CHECK(owned->References() == 1);

    // 읽기: worker·IO가 그 자리에서 끝내면 Read 안에서 complete다.
    Array<uint8> buffer(rig.allocator);
    REQUIRE(buffer.TryResize(TileBytes));
    ReadRecord record;
    render::RenderSparseVolumeTextureStreamRead read;
    read.frame = 0;
    read.offset = 0;
    read.destination = buffer.View();
    read.complete = &RecordComplete;
    read.owner = &record;
    REQUIRE(desc.streamSource->Read(read, false));
    CHECK(record.calls == 1 && record.error == ErrorCode::None);
    CHECK(SameCacheBytes(buffer.View(), rig.streamable.View()));
    CHECK(owned->PendingReads() == 0);
    // complete 뒤 Cancel은 무동작이다.
    desc.streamSource->Cancel(read);
    CHECK(record.calls == 1);

    // worker가 쥐면 Drain이 끝낸다(blocking 읽기 — Critical, 범위 일부).
    rig.worker.hold = true;
    ReadRecord held;
    render::RenderSparseVolumeTextureStreamRead part = read;
    part.offset = 10;
    part.destination = buffer.View().Slice(0, 20);
    part.owner = &held;
    REQUIRE(desc.streamSource->Read(part, true));
    CHECK(held.calls == 0 && owned->PendingReads() == 1);
    rig.Drain();
    CHECK(held.calls == 1 && held.error == ErrorCode::None);
    CHECK(SameCacheBytes(buffer.View().Slice(0, 20), rig.streamable.View().Slice(10, 20)));
    CHECK(owned->PendingReads() == 0);
    rig.worker.hold = false;

    // 없는 프레임은 즉시 실패이고 complete가 없다.
    ReadRecord rejected;
    render::RenderSparseVolumeTextureStreamRead missing = read;
    missing.frame = 1;
    missing.owner = &rejected;
    CHECK(desc.streamSource->Read(missing, false).Error() == ErrorCode::InvalidArgument);
    CHECK(rejected.calls == 0);

    // streamable이 없으면 소스가 없다. 프레임과 다른 mip 수는 Failed다.
    const SparseVolumeTextureRenderInfo rootOnly = rig.InfoOf(RootOnlySvt);
    REQUIRE(rootOnly.state == SparseVolumeTextureRenderState::Ready && rootOnly.desc != nullptr);
    CHECK(rootOnly.desc->streamSource == nullptr &&
          rig.cache->SourceOf(FixedId(RootOnlySvt)) == nullptr);
    CHECK(rootOnly.desc->frames.Size() == 1 && rootOnly.desc->frames[0].streamableBytes == 0);
    const SparseVolumeTextureRenderInfo mismatched = rig.InfoOf(MismatchedSvt);
    CHECK(mismatched.state == SparseVolumeTextureRenderState::Failed);
    CHECK(mismatched.error == ErrorCode::CorruptData && mismatched.desc == nullptr);
    const SparseVolumeTextureRenderInfo corrupt = rig.InfoOf(CorruptSvt);
    CHECK(corrupt.state == SparseVolumeTextureRenderState::Failed);
    CHECK(corrupt.error == ErrorCode::CorruptData && corrupt.desc == nullptr);

    // Release: 첫 Release 뒤에도 Ready, 마지막 Release가 항목을 지운다.
    REQUIRE(rig.cache->Release(FixedId(StreamingSvt)));
    CHECK(rig.InfoOf(StreamingSvt).state == SparseVolumeTextureRenderState::Ready);
    REQUIRE(rig.cache->Release(FixedId(StreamingSvt)));
    CHECK(rig.cache->Count() == 3 && rig.cache->UsersOf(FixedId(StreamingSvt)) == 0);
    CHECK(rig.cache->Release(FixedId(StreamingSvt)).Error() == ErrorCode::NotFound);
}

// 소스 참조와 취소·손상: 실음은 참조를 더하고 거부는 되돌린다. 렌더러가 쥔 소스는 마지막 Release
// 뒤에도 살아 Read가 ShuttingDown이고, 렌더러가 놓으면 사라진다. 제출 전·IO 뒤 Cancel은 Cancelled
// complete 한 번이다. sidecar 블록의 byte 하나를 바꾸면 그 읽기는 CorruptData다.
TEST(WorldIntegration_SparseVolumeTextureRenderCacheSourceLifetime) {
    SvtCacheRig rig;
    REQUIRE(StartScene(rig));
    REQUIRE(rig.cache->Acquire(FixedId(StreamingSvt)));
    REQUIRE(rig.Settle());
    REQUIRE(rig.cache->Update() == 1);
    const SparseVolumeTextureRenderInfo info = rig.InfoOf(StreamingSvt);
    REQUIRE(info.desc != nullptr && info.desc->streamSource != nullptr);
    render::RenderSparseVolumeTextureStreamSource& source = *info.desc->streamSource;
    const StreamedBulkSparseVolumeTextureStreamSource* owned =
        rig.cache->SourceOf(FixedId(StreamingSvt));
    REQUIRE(owned != nullptr);

    rig.cache->NoteAddSent(FixedId(StreamingSvt));
    CHECK(owned->References() == 2);
    rig.cache->NoteAddUnsent(FixedId(StreamingSvt));
    CHECK(owned->References() == 1);
    rig.cache->NoteAddSent(FixedId(StreamingSvt));
    CHECK(owned->References() == 2);

    Array<uint8> buffer(rig.allocator);
    REQUIRE(buffer.TryResize(TileBytes));
    render::RenderSparseVolumeTextureStreamRead read;
    read.destination = buffer.View();
    read.complete = &RecordComplete;

    // 제출 전 취소(worker가 파일 열기를 쥐고 있다): Drain이 Cancelled를 한 번 낸다.
    rig.worker.hold = true;
    ReadRecord cancelled;
    read.owner = &cancelled;
    REQUIRE(source.Read(read, false));
    CHECK(owned->PendingReads() == 1);
    source.Cancel(read);
    rig.Drain();
    CHECK(cancelled.calls == 1 && cancelled.error == ErrorCode::Cancelled);
    CHECK(owned->PendingReads() == 0);

    rig.worker.hold = false;

    // IO를 낸 뒤 취소(범위 IO가 쥐고 있다): IO 취소 → Cancelled complete 한 번.
    rig.streamed.hold = true;
    ReadRecord submitted;
    read.owner = &submitted;
    REQUIRE(source.Read(read, false));
    CHECK(submitted.calls == 0 && owned->PendingReads() == 1);
    source.Cancel(read);
    rig.Drain();
    CHECK(submitted.calls == 1 && submitted.error == ErrorCode::Cancelled);
    CHECK(owned->PendingReads() == 0);
    rig.streamed.hold = false;

    // 손상 블록: 첫 entry의 byte 하나를 바꾼다.
    GateStreamedIo::File& file = rig.streamed.files[0];
    REQUIRE(file.bytes.Size() > FirstSidecarEntry + 10);
    file.bytes[FirstSidecarEntry + 10] ^= 1;
    ReadRecord corrupt;
    read.owner = &corrupt;
    REQUIRE(source.Read(read, false));
    rig.Drain();
    CHECK(corrupt.calls == 1 && corrupt.error == ErrorCode::CorruptData);
    file.bytes[FirstSidecarEntry + 10] ^= 1;

    // 마지막 Release: 렌더러 참조가 남아 소스는 살고 Read는 ShuttingDown이다.
    REQUIRE(rig.cache->Release(FixedId(StreamingSvt)));
    CHECK(owned->References() == 1);
    ReadRecord late;
    read.owner = &late;
    CHECK(source.Read(read, false).Error() == ErrorCode::ShuttingDown);
    CHECK(late.calls == 0);
    // 렌더러가 놓는다(마지막 참조 — 소스가 사라진다).
    source.OnRendererReleased();
}
