#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <RenderBase/Tests/RecordingDevice.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <WorldIntegration/Meshes/MeshRenderCache.h>

// 정적 메시 렌더 캐시 시험이다(Docs/Design/Renderer 23.7절 RS0b4a). 쿠킹 StaticMesh 패키지를 쓰고
// 손으로 돌리는 로더 IO·worker 위의 AssetManager로 읽고, Inline 렌더 lane과 기록 장치에 올린다.
// 순서는 모두 시험이 정한다(Settle·lane 표지 대기 — 시간·프레임 수에 기대지 않는다).
using namespace rocks;
using namespace rocks::asset_test;
using rocks::render::testing::RecordingDevice;

namespace mesh_render_cache_tests_file {

// 시험 메시 LOD 덩어리다(정점 4: 위치 48, Byte4Snorm 기저 32, Half4 UV 32, index UInt16 6개 12 —
// 16 byte 정렬, 모두 144 byte).
constexpr uint32 VertexCount = 4;
constexpr uint64 PositionsOffset = 0;
constexpr uint64 BasisOffset = 48;
constexpr uint64 TexCoordOffset = 80;
constexpr uint64 IndicesOffset = 112;
constexpr uint64 IndexBytes = 12;
constexpr uint32 LodBytes = 128;
constexpr uint32 FirstLodMaterial = 2;

// 장면 메시 하나의 정의다.
struct MeshNode {
    uint64 id = 0;
    // 참이면 LOD가 없는 빈 메시다(Empty). skinned면 SkeletalMesh로 만든다.
    bool noLods = false;
    bool skinned = false;
    // 참이면 위치 형식이 Float4다(기술 계약 위반 InvalidArgument — 예약한 handle을 Retire).
    bool badPositions = false;
    // LOD 수다. LOD l의 section 머티리얼 slot은 FirstLodMaterial + l이다.
    uint32 lods = 1;
};

// 정적 메시 키다(Renderer 38.5d절 RS12d2).
RenderMeshKey StaticKey(AssetId mesh, uint32 lod = 0) noexcept {
    return RenderMeshKey{mesh, lod, RenderMeshKind::Static};
}

MeshRenderStream Stream(graphics::VertexFormat format, uint64 offset, uint64 bytes) noexcept {
    MeshRenderStream stream;
    stream.vertexFormat =
        format == graphics::VertexFormat{} ? MeshRenderStreamNone : static_cast<uint32>(format);
    stream.offset = offset;
    stream.byteSize = bytes;
    return stream;
}

// 쿠킹 텍스처 장면·로더·AssetManager·렌더 lane·캐시다. 파괴 순서: 캐시 Shutdown → AssetManager
// Shutdown(늦은 callback이 캐시가 살아 있을 때 온다) → 캐시 → AssetManager → lane Shutdown.
struct MeshRig {
    MeshRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), lodBytes(allocator), io(allocator), worker(allocator),
          device(allocator), lane(allocator, device) {
        ready = RegisterMeshTypes(modules).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        constexpr uint64 SourceContextHigh = 0x5452434143484553ull;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{SourceContextHigh, 1}, options);
        if (made) {
            source = Move(made.Value());
        }

        for (uint32 index = 0; index < LodBytes; ++index) {
            ready = ready && lodBytes.TryPushBack(static_cast<uint8>(index)).IsOk();
        }

        ready = ready && source.Get() != nullptr;
    }

    ~MeshRig() noexcept {
        Close();
        source.Reset();
        CHECK(modules.Unregister());
    }

    // 메시 패키지 하나를 쿠킹 byte로 쓰고 매니페스트·IO에 더한다.
    bool AddMesh(const MeshNode& node) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(node.id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle mesh =
            node.skinned ? Make<SkeletalMesh>(registry, GeneratedType<SkeletalMesh>::Id(),
                                              package.Value().Handle(), "")
                         : Make<StaticMesh>(registry, GeneratedType<StaticMesh>::Id(),
                                            package.Value().Handle(), "");
        TestBulkSource bulk;
        const BulkDataRef lodRef = bulk.Add(1, lodBytes.View());
        const auto fill = [&](StaticMesh& value) {
            if (node.noLods) {
                return true;
            }

            for (uint32 index = 0; index < node.lods; ++index) {
                auto added = value.renderData.lods.TryEmplaceBack(allocator);
                if (!added) {
                    return false;
                }

                StaticMeshRenderLod& lod = *added.Value();
                lod.vertexCount = VertexCount;
                lod.data = lodRef;
                lod.positions = Stream(node.badPositions ? graphics::VertexFormat::Float4
                                                         : graphics::VertexFormat::Float3,
                                       PositionsOffset, BasisOffset - PositionsOffset);
                lod.tangentBasis = Stream(graphics::VertexFormat::Byte4Snorm, BasisOffset,
                                          TexCoordOffset - BasisOffset);
                lod.indexFormat = static_cast<uint32>(graphics::IndexFormat::UInt16);
                lod.indices = Stream(graphics::VertexFormat{}, IndicesOffset, IndexBytes);
                MeshRenderSection section;
                section.materialIndex = FirstLodMaterial + index;
                section.triangleCount = 2;
                if (!lod.texCoords.TryPushBack(Stream(graphics::VertexFormat::Half4, TexCoordOffset,
                                                      IndicesOffset - TexCoordOffset)) ||
                    !lod.sections.TryPushBack(section)) {
                    return false;
                }
            }

            return true;
        };
        const bool filled = node.skinned || WithBorrow<StaticMesh>(registry, mesh, fill);
        if (!filled) {
            return false;
        }

        PackageWriteOptions options = CookedOptions();
        options.bulkSource = &bulk;
        Array<uint8> file = Write(allocator, registry, package.Value().Handle(), options);
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (!added || !FillLoaderEntry(allocator, *added.Value(), file, node.id)) {
            return false;
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        if (!LoaderPackagePath(path, root, node.id, added.Value()->packageHash) ||
            !copy.TryAssign(path.View()) || !paths.TryPushBack(Move(copy)) ||
            !files.TryPushBack(Move(file))) {
            return false;
        }

        return true;
    }

    // 매니페스트를 검증하고 AssetManager·lane·캐시를 시작한다(매니페스트는 AssetId 오름차순 —
    // AddMesh를 id 오름차순으로 부른다).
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

        constexpr uint64 ManagerContextHigh = 0x5452434d4752ull;
        AssetManagerConfig config;
        config.loader.allocator = &allocator;
        config.loader.types = &types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = root;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{ManagerContextHigh, 1};
        config.registryOptions.names = &names;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        render::RenderLaneConfig laneConfig;
        laneConfig.mode = render::RenderLaneMode::Inline;
        laneConfig.hangTimeoutMs = 0;
        if (!manager->Initialize() || !lane.Start(laneConfig)) {
            return false;
        }

        laneStarted = true;
        auto cacheMade = UniquePtr<MeshRenderCache>::TryMake(allocator, allocator, *manager, lane);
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

    // 상주 단위 수다(lease를 놓고 Settle하면 0이 된다).
    usize ResidentUnits() noexcept {
        AssetManagerSnapshot snapshot(allocator);
        return manager->Describe(snapshot) ? snapshot.units.Size() : 0;
    }

    // 지금까지 게시한 lane 작업을 끝내고 통지를 캐시에 넘긴다. 캐시가 바꾼 항목 수다.
    uint32 DeliverNotices() noexcept {
        auto marker = lane.PostMarker();
        if (!marker || !lane.WaitMarker(marker.Value())) {
            return 0;
        }

        notices.Clear();
        if (!lane.Notices().TakeAll(notices)) {
            return 0;
        }

        return cache->HandleNotices(notices.View());
    }

    uint32 CountOps(RecordingDevice::Op op) const noexcept {
        uint32 count = 0;
        for (const RecordingDevice::Call& call : device.Calls()) {
            count += call.op == op ? 1u : 0u;
        }

        return count;
    }

    MeshRenderInfo InfoOf(uint64 id, uint32 lod = 0) const noexcept {
        MeshRenderInfo info;
        info.state = static_cast<MeshRenderState>(0xff);
        (void)cache->Find(StaticKey(FixedId(id), lod), info);
        return info;
    }

    // 파괴 순서(위 주석)대로 닫는다. 두 번째 호출은 무동작이다.
    void Close() noexcept {
        if (cache) {
            cache->Shutdown();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }

        cache.Reset();
        manager.Reset();
        if (laneStarted) {
            laneStarted = false;
            CHECK(lane.Shutdown());
            CHECK(lane.Handles().Count() == 0 && device.PendingRetireCount() == 0);
        }
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    Array<uint8> lodBytes;
    StringView root = "cooked";
    TestPackageIo io;
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    RecordingDevice device;
    render::RenderLane lane;
    bool laneStarted = false;
    UniquePtr<MeshRenderCache> cache;
    Array<render::RenderNotice> notices{allocator};
    bool ready = false;
};

constexpr uint64 MeshA = 21;
constexpr uint64 MeshB = 22;

// 양성: 로드 → Update(Uploading, 버퍼 handle·기술) → 통지(Ready), 기술이 버퍼 handle을 가리키고
// section 머티리얼 slot을 옮긴다. 사용자 둘, 마지막 Release가 Retire 뒤 lease를 놓는다.
TEST(WorldIntegration_MeshRenderCacheUploadsAndReleases) {
    MeshRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddMesh({MeshA}));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(StaticKey(FixedId(MeshA))));
    REQUIRE(cache.Acquire(StaticKey(FixedId(MeshA))));
    CHECK(cache.Count() == 1 && cache.UsersOf(StaticKey(FixedId(MeshA))) == 2);
    CHECK(rig.InfoOf(MeshA).state == MeshRenderState::Loading);
    CHECK(cache.Update() == 0);
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 1);
    const MeshRenderInfo uploading = rig.InfoOf(MeshA);
    REQUIRE(uploading.state == MeshRenderState::Uploading && !uploading.buffer.IsNull());
    REQUIRE(uploading.desc != nullptr);
    const render::RenderMeshDesc& desc = *uploading.desc;
    CHECK(desc.streams.Size() == 4);
    for (const render::RenderVertexStreamDesc& stream : desc.streams) {
        CHECK(stream.buffer.slot == uploading.buffer.slot);
    }

    CHECK(desc.indices.buffer.slot == uploading.buffer.slot &&
          desc.indices.offset == IndicesOffset);
    CHECK(desc.vertexCount == VertexCount && desc.texCoordCount == 2);
    REQUIRE(desc.sections.Size() == 1 && uploading.sectionMaterialIndices.Size() == 1);
    CHECK(desc.sections[0].indexCount == 6 &&
          uploading.sectionMaterialIndices[0] == FirstLodMaterial);
    CHECK(rig.DeliverNotices() == 1);
    CHECK(rig.InfoOf(MeshA).state == MeshRenderState::Ready);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateBuffer) == 1);
    CHECK(rig.lane.Handles().Buffer(uploading.buffer));
    CHECK(cache.CountIn(MeshRenderState::Ready) == 1);
    REQUIRE(cache.Release(StaticKey(FixedId(MeshA))));
    CHECK(rig.lane.Handles().Count() == 1);
    REQUIRE(cache.Release(StaticKey(FixedId(MeshA))));
    CHECK(cache.Count() == 0);
    auto again = cache.Release(StaticKey(FixedId(MeshA)));
    CHECK(!again && again.Error() == ErrorCode::NotFound);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 0);
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
}

// 실패: 기술 계약 위반은 Failed(InvalidArgument — 예약한 handle을 Retire), 장치 생성 실패는 통지로
// Failed다. null·모르는 id는 항목을 만들지 않는다.
TEST(WorldIntegration_MeshRenderCacheFailures) {
    MeshRig rig;
    REQUIRE(rig.ready);
    MeshNode bad{MeshB};
    bad.badPositions = true;
    REQUIRE(rig.AddMesh(bad));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    auto null = cache.Acquire(RenderMeshKey{});
    CHECK(!null && null.Error() == ErrorCode::InvalidArgument);
    constexpr uint64 UnknownMesh = 99;
    auto unknown = cache.Acquire(StaticKey(FixedId(UnknownMesh)));
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
    REQUIRE(cache.Acquire(StaticKey(FixedId(MeshB))));
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 1);
    const MeshRenderInfo invalid = rig.InfoOf(MeshB);
    CHECK(invalid.state == MeshRenderState::Failed && invalid.error == ErrorCode::InvalidArgument &&
          invalid.buffer.IsNull());
    CHECK(rig.CountOps(RecordingDevice::Op::CreateBuffer) == 0);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 0);
    REQUIRE(cache.Release(StaticKey(FixedId(MeshB))));
}

// LOD가 하나도 없는 빈 메시(MeshAnimationAssets 5.5.2절 5)는 정적·skinned 모두 Empty다: 오류도
// 버퍼도 없고 다시 처리하지 않으며, 적재 중으로 세지 않는다. LOD 번호는 상관없다.
TEST(WorldIntegration_MeshRenderCacheEmptyMesh) {
    MeshRig rig;
    REQUIRE(rig.ready);
    MeshNode still{MeshA};
    still.noLods = true;
    MeshNode skinned{MeshB};
    skinned.skinned = true;
    REQUIRE(rig.AddMesh(still));
    REQUIRE(rig.AddMesh(skinned));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    const RenderMeshKey keys[] = {StaticKey(FixedId(MeshA)), StaticKey(FixedId(MeshA), 1),
                                  RenderMeshKey{FixedId(MeshB), 0, RenderMeshKind::Skinned}};
    for (const RenderMeshKey& key : keys) {
        REQUIRE(cache.Acquire(key));
    }

    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 3 && cache.Update() == 0);
    CHECK(cache.CountIn(MeshRenderState::Empty) == 3);
    for (const RenderMeshKey& key : keys) {
        MeshRenderInfo info;
        REQUIRE(cache.Find(key, info));
        CHECK(info.error == ErrorCode::None && info.buffer.IsNull() && info.desc == nullptr);
    }

    CHECK(StringView(MeshRenderStateName(MeshRenderState::Empty)) == StringView("Empty"));
    CHECK(rig.CountOps(RecordingDevice::Op::CreateBuffer) == 0 && rig.lane.Handles().Count() == 0);
    for (const RenderMeshKey& key : keys) {
        REQUIRE(cache.Release(key));
    }

    CHECK(cache.Count() == 0);
}

// 정적 메시 LOD마다 항목이 따로고 그 LOD의 데이터를 올린다. LOD 수를 벗어난 번호는 다른 LOD로
// 바꾸지 않고 Failed(CorruptData)다(MeshEditor 13.3절 MXR17).
TEST(WorldIntegration_MeshRenderCacheUploadsStaticLod) {
    MeshRig rig;
    REQUIRE(rig.ready);
    MeshNode node{MeshA};
    node.lods = 2;
    REQUIRE(rig.AddMesh(node));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    for (uint32 lod = 0; lod <= node.lods; ++lod) {
        REQUIRE(cache.Acquire(StaticKey(FixedId(MeshA), lod)));
    }

    CHECK(cache.Count() == 3);
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 3);
    for (uint32 lod = 0; lod < node.lods; ++lod) {
        const MeshRenderInfo info = rig.InfoOf(MeshA, lod);
        REQUIRE(info.state == MeshRenderState::Uploading && info.desc != nullptr &&
                info.sectionMaterialIndices.Size() == 1);
        CHECK(info.sectionMaterialIndices[0] == FirstLodMaterial + lod);
    }

    const MeshRenderInfo outside = rig.InfoOf(MeshA, node.lods);
    CHECK(outside.state == MeshRenderState::Failed && outside.error == ErrorCode::CorruptData &&
          outside.buffer.IsNull());
    CHECK(rig.DeliverNotices() == 2);
    for (uint32 lod = 0; lod <= node.lods; ++lod) {
        REQUIRE(cache.Release(StaticKey(FixedId(MeshA), lod)));
    }

    CHECK(cache.Count() == 0);
}

TEST(WorldIntegration_MeshRenderCacheDeviceFailureAndShutdown) {
    MeshRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddMesh({MeshA}));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    rig.device.SetCreateBufferError(ErrorCode::OutOfMemory);
    REQUIRE(cache.Acquire(StaticKey(FixedId(MeshA))));
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 1);
    CHECK(rig.DeliverNotices() == 1);
    const MeshRenderInfo failed = rig.InfoOf(MeshA);
    CHECK(failed.state == MeshRenderState::Failed && failed.error == ErrorCode::OutOfMemory);
    // handle은 남는다(마지막 Release·Shutdown이 Retire한다).
    CHECK(!failed.buffer.IsNull());
    cache.Shutdown();
    CHECK(cache.IsShutDown() && cache.Count() == 0);
    auto late = cache.Acquire(StaticKey(FixedId(MeshA)));
    CHECK(!late && late.Error() == ErrorCode::ShuttingDown);
    CHECK(cache.Update() == 0);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 0);
}

// 컴포넌트가 쥔 lease로 잡으면 그 객체를 올리고 에셋을 다시 요청하지 않는다: 키의 판이 lease의
// 객체와 다르면 InvalidArgument, 판이 다른 항목은 따로 산다. 항목은 lease 사본을 쥐어 원래 lease를
// 놓아도 산다.
TEST(WorldIntegration_MeshRenderCacheHeldVersion) {
    MeshRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddMesh({MeshA}));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    const RenderMeshKey plain = StaticKey(FixedId(MeshA));
    REQUIRE(cache.Acquire(plain));
    REQUIRE(rig.Settle());
    auto held = rig.manager->AcquireResidentLease(FixedId(MeshA));
    REQUIRE(held);
    RenderMeshKey key = plain;
    key.version = held.Value().Object();
    REQUIRE(!key.version.IsNull());
    CHECK(cache.Acquire(plain, &held.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.Acquire(key).Error() == ErrorCode::InvalidArgument);

    REQUIRE(cache.Acquire(key, &held.Value()));
    CHECK(cache.Count() == 2 && cache.UsersOf(plain) == 1 && cache.UsersOf(key) == 1);
    // 로드를 기다리지 않는다(이미 쥔 객체다).
    CHECK(cache.Update() == 2);
    held.Value() = AssetLease{};
    REQUIRE(cache.Release(plain));
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 1);
    CHECK(rig.DeliverNotices() == 1);
    MeshRenderInfo info;
    REQUIRE(cache.Find(key, info));
    CHECK(info.state == MeshRenderState::Ready && info.desc != nullptr);
    REQUIRE(cache.Release(key));
    CHECK(cache.Count() == 0);
    REQUIRE(rig.lane.DrainRetires());
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
}

} // namespace mesh_render_cache_tests_file
