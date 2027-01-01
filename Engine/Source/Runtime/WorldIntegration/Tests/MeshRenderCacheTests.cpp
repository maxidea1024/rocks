#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <AssetRuntime/Tests/SavedEntriesPreparer.h>
#include <RenderBase/Tests/LogErrorCapture.h>
#include <RenderBase/Tests/RecordingDevice.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageWriter.h>
#include <Base/Endian.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <Mesh/Common/MeshUvDensity.h>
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

// 거리장의 자리다(Renderer 37.5b절): 없음, 고운 mip이 sidecar(스트리밍), 모두 패키지 안, 고운 mip의
// 기록 크기가 틀림.
enum class FieldKind : uint8 {
    None,
    Streamed,
    InPackage,
    WrongSize
};

// 거리장 mip 둘의 칸과 byte 수다(mip마다 brick 하나).
constexpr uint32 FineCells = 8;
constexpr uint32 FineFieldBytes = FineCells * 4 + 512;
constexpr uint32 CoarseFieldBytes = 4 + 512;

constexpr uint32 NoCard = NumericLimits<uint32>::Max();

// 장면 메시 하나의 정의다.
struct MeshNode {
    uint64 id = 0;
    // 참이면 LOD가 없는 빈 메시다(Empty). skinned면 SkeletalMesh로 만든다.
    bool noLods = false;
    bool skinned = false;
    // 참이면 위치 형식이 Float4다(기술 계약 위반 InvalidArgument — 예약한 handle을 Retire).
    bool badPositions = false;
    FieldKind field = FieldKind::None;
    // NoCard가 아니면 카드 하나를 이 방향으로 둔다(StaticMeshCardDirections 이상이면 손상).
    uint32 cardDirection = NoCard;
    // Polyte의 스트리밍 page 둘의 자리다. WrongSize는 표의 기록 크기가 틀리다.
    FieldKind polyte = FieldKind::None;
    // LOD 수다. LOD l의 section 머티리얼 slot은 FirstLodMaterial + l이다.
    uint32 lods = 1;
    // 머티리얼 슬롯 수다. 슬롯 s의 UV 0 밀도는 SlotDensity(s)다.
    uint32 slots = 0;
};

float SlotDensity(uint32 slot) noexcept {
    return 8.0f + static_cast<float>(slot);
}

// 슬롯마다 밀도가 다른 머티리얼 슬롯 count개를 더한다.
bool AddSlots(ObjectRegistry& registry, ObjectHandle mesh, StructRefArray<MeshMaterialSlot>& slots,
              uint32 count) noexcept {
    for (uint32 slot = 0; slot < count; ++slot) {
        auto added = registry.AddElement(registry.OwnerAccess(), mesh, slots);
        if (!added) {
            return false;
        }

        slots[added.Value()].uvDensity.initialized = true;
        slots[added.Value()].uvDensity.localUvDensities[0] = SlotDensity(slot);
    }

    return true;
}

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
          files(allocator), paths(allocator), lodBytes(allocator), fineField(allocator),
          coarseField(allocator), preparer(allocator), io(allocator), worker(allocator),
          streamed(allocator), device(allocator), lane(allocator, device) {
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

        ready = ready && source.Get() != nullptr && FillField(fineField, FineCells) &&
                FillField(coarseField, 1);
    }

    // 첫 칸만 brick이 있는 거리장 mip byte다.
    static bool FillField(Array<uint8>& bytes, uint32 cells) noexcept {
        constexpr uint32 BrickBytes = 512;
        if (!bytes.TryResize(usize{cells} * sizeof(uint32) + BrickBytes)) {
            return false;
        }

        for (uint32 cell = 0; cell < cells; ++cell) {
            StoreLittleEndian<uint32>(bytes.Data() + usize{cell} * sizeof(uint32),
                                      cell == 0 ? 0u : ~0u);
        }

        for (uint32 voxel = 0; voxel < BrickBytes; ++voxel) {
            bytes[usize{cells} * sizeof(uint32) + voxel] = static_cast<uint8>(voxel * 3 + cells);
        }

        return true;
    }

    static bool FillDistanceField(StaticMeshDistanceField& field, FieldKind kind,
                                  const BulkDataRef& fine, const BulkDataRef& coarse) noexcept {
        field.bounds.min = Vec3d(-10.0, -20.0, -30.0);
        field.bounds.max = Vec3d(30.0, 40.0, 50.0);
        field.mostlyTwoSided = true;
        StaticMeshDistanceFieldMip mips[2];
        mips[0].brickCountX = 2;
        mips[0].brickCountY = 2;
        mips[0].brickCountZ = 2;
        mips[0].brickCount = kind == FieldKind::WrongSize ? 2 : 1;
        mips[0].data = fine;
        mips[1].brickCountX = 1;
        mips[1].brickCountY = 1;
        mips[1].brickCountZ = 1;
        mips[1].brickCount = 1;
        mips[1].data = coarse;
        return field.mips.TryPushBack(mips[0]).IsOk() && field.mips.TryPushBack(mips[1]).IsOk();
    }

    // 루트 page 하나와 스트리밍 page 둘이다. byte의 내용은 보지 않는다.
    static bool FillPolyte(MeshPolyte& polyte, FieldKind kind, const BulkDataRef& tables,
                           const BulkDataRef& root, const BulkDataRef& page) noexcept {
        polyte.positionPrecision = -2;
        polyte.fallbackError = 0.75f;
        polyte.normalBits = 9;
        polyte.texCoordChannels = 1;
        polyte.sectionCount = 1;
        polyte.rootPageCount = 1;
        polyte.partCount = 3;
        polyte.groupCount = 3;
        polyte.nodeCount = 1;
        polyte.hierarchyDepth = 1;
        polyte.tables = tables;
        if (kind == FieldKind::WrongSize) {
            polyte.rootPageCount = 4;
        }

        if (!polyte.uvDensities.TryResize(MeshUvDensityChannels)) {
            return false;
        }

        polyte.uvDensities[0] = 32.0f;
        return polyte.pages.TryPushBack(root).IsOk() && polyte.pages.TryPushBack(page).IsOk() &&
               polyte.pages.TryPushBack(page).IsOk();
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
        BulkDataRef fineRef{};
        BulkDataRef coarseRef{};
        if (node.field != FieldKind::None) {
            fineRef = bulk.Add(2, fineField.View(),
                               node.field == FieldKind::InPackage ? PackageBulkPlacement::Package
                                                                  : PackageBulkPlacement::Sidecar);
            coarseRef = bulk.Add(3, coarseField.View());
        }

        BulkDataRef polyteTables{};
        BulkDataRef polyteRoot{};
        BulkDataRef polytePage{};
        if (node.polyte != FieldKind::None) {
            polyteTables = bulk.Add(4, lodBytes.View());
            polyteRoot = bulk.Add(5, coarseField.View());
            polytePage =
                bulk.Add(6, fineField.View(),
                         node.polyte == FieldKind::InPackage ? PackageBulkPlacement::Package
                                                             : PackageBulkPlacement::Sidecar);
        }

        const auto fill = [&](StaticMesh& value) {
            if (node.noLods) {
                return true;
            }

            if (!AddSlots(registry, mesh, value.materialSlots, node.slots)) {
                return false;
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

            if (node.cardDirection != NoCard) {
                StaticMeshCard card;
                card.center = Vec3(0.0f, 0.0f, 45.0f);
                card.halfExtent = Vec3(50.0f, 40.0f, 5.0f);
                card.direction = node.cardDirection;
                value.cards.bounds.min = Vec3d::Splat(-50.0);
                value.cards.bounds.max = Vec3d::Splat(50.0);
                value.cards.mostlyTwoSided = true;
                if (!value.cards.cards.TryPushBack(card)) {
                    return false;
                }
            }

            if (node.field != FieldKind::None &&
                !FillDistanceField(value.distanceField, node.field, fineRef, coarseRef)) {
                return false;
            }

            if (node.polyte != FieldKind::None &&
                !FillPolyte(value.polyte, node.polyte, polyteTables, polyteRoot, polytePage)) {
                return false;
            }

            return true;
        };
        // 본 하나에 묶인 LOD다. 본 번호와 가중치는 tangent stream의 앞을 읽는다(값은 보지 않는다).
        const auto fillSkinned = [&](SkeletalMesh& value) {
            if (node.noLods) {
                return true;
            }

            if (!AddSlots(registry, mesh, value.materialSlots, node.slots)) {
                return false;
            }

            for (uint32 index = 0; index < node.lods; ++index) {
                auto added = value.renderData.lods.TryEmplaceBack(allocator);
                if (!added) {
                    return false;
                }

                SkinnedRenderLod& lod = *added.Value();
                constexpr uint64 InfluenceBytes = uint64{VertexCount} * 4;
                lod.vertexCount = VertexCount;
                lod.data = lodRef;
                lod.positions = Stream(graphics::VertexFormat::Float3, PositionsOffset,
                                       BasisOffset - PositionsOffset);
                lod.tangentBasis = Stream(graphics::VertexFormat::Byte4Snorm, BasisOffset,
                                          TexCoordOffset - BasisOffset);
                lod.indexFormat = static_cast<uint32>(graphics::IndexFormat::UInt16);
                lod.indices = Stream(graphics::VertexFormat{}, IndicesOffset, IndexBytes);
                lod.influencesPerVertex = render::RenderMeshInfluencesLow;
                lod.boneIndices =
                    Stream(graphics::VertexFormat::UByte4, BasisOffset, InfluenceBytes);
                lod.boneWeights =
                    Stream(graphics::VertexFormat::UByte4Unorm, BasisOffset, InfluenceBytes);
                MeshRenderSection section;
                section.materialIndex = FirstLodMaterial + index;
                section.triangleCount = 2;
                if (!lod.texCoords.TryPushBack(Stream(graphics::VertexFormat::Half4, TexCoordOffset,
                                                      IndicesOffset - TexCoordOffset)) ||
                    !lod.sections.TryPushBack(section) || !lod.boneMap.TryPushBack(uint16{0})) {
                    return false;
                }
            }

            value.polyte.boneCount = 1;
            return node.polyte == FieldKind::None ||
                   FillPolyte(value.polyte, node.polyte, polyteTables, polyteRoot, polytePage);
        };
        const bool filled = node.skinned ? WithBorrow<SkeletalMesh>(registry, mesh, fillSkinned)
                                         : WithBorrow<StaticMesh>(registry, mesh, fill);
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
            if (!sidecarPath.TryAppend(root) || !sidecarPath.TryAppendAscii('/') ||
                !AppendCookedSidecarPath(sidecarPath, FixedId(node.id),
                                         added.Value()->sidecarHash) ||
                !io.Add(sidecarPath.View(), streamedBytes.View()) ||
                !streamed.Add(sidecarPath.View(), streamedBytes.View())) {
                return false;
            }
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
    // refreshable이면 준비자가 있는 원천 모드다.
    bool Start(bool refreshable = false) noexcept {
        FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator)) {
            return false;
        }

        for (usize index = 0; index < files.Size(); ++index) {
            if (!io.Add(paths[index].View(), files[index].View()) ||
                !preparer.Save(manifest.entries[index])) {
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
        config.preparer = refreshable ? &preparer : nullptr;
        config.streamedIo = &streamed;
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

    // 범위 IO와 worker를 비울 때까지 내보낸다.
    void DrainStreams() noexcept {
        constexpr uint32 DrainRounds = 64;
        for (uint32 round = 0;
             round < DrainRounds && (!streamed.held.IsEmpty() || !worker.pending.IsEmpty());
             ++round) {
            streamed.Complete();
            worker.RunAll();
        }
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
    Array<uint8> fineField;
    Array<uint8> coarseField;
    StringView root = "cooked";
    SavedEntriesPreparer preparer;
    TestPackageIo io;
    TestLoaderWorker worker;
    GateStreamedIo streamed;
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

// 준비가 실패하면 원인은 이미 남아 있으므로 캐시는 Warning을 남기지 않는다. 읽기가 실패하면 캐시가
// 알린다. 상태는 둘 다 Failed다(AssetSystem 22.11절).
TEST(WorldIntegration_MeshRenderCacheDoesNotRepeatReportedFailures) {
    for (const bool isPrepareFailure : {false, true}) {
        texture_cache_test::LogErrorCapture logs("WorldIntegration.Meshes");
        REQUIRE(logs.started);
        MeshRig rig;
        REQUIRE(rig.ready && rig.AddMesh({MeshA}) && rig.Start(true));
        if (isPrepareFailure) {
            rig.preparer.broken = FixedId(MeshA);
        } else {
            TestPackageIo::File* file = rig.io.FindFile(rig.paths[0].View());
            REQUIRE(file != nullptr);
            file->completeError = ErrorCode::IoError;
        }

        REQUIRE(rig.cache->Acquire(StaticKey(FixedId(MeshA))));
        REQUIRE(rig.Settle());
        (void)rig.cache->Update();
        CHECK(rig.InfoOf(MeshA).state == MeshRenderState::Failed);
        CHECK(logs.Errors() == 0 && logs.Warnings() == (isPrepareFailure ? 0u : 1u));
        REQUIRE(rig.cache->Release(StaticKey(FixedId(MeshA))));
    }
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
    skinned.noLods = true;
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

// 섹션마다 그 머티리얼 슬롯의 UV 밀도를 준다(Docs/Design/TextureStreaming 5.7.4절). 슬롯이 없는
// 섹션은 재지 않은 밀도다. 정적 메시와 skinned 메시가 같다.
TEST(WorldIntegration_MeshRenderCacheSectionUvDensities) {
    MeshRig rig;
    REQUIRE(rig.ready);
    MeshNode still{MeshA};
    still.lods = 2;
    still.slots = FirstLodMaterial + 1;
    MeshNode skinned = still;
    skinned.id = MeshB;
    skinned.skinned = true;
    REQUIRE(rig.AddMesh(still) && rig.AddMesh(skinned));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    const RenderMeshKey keys[] = {StaticKey(FixedId(MeshA)), StaticKey(FixedId(MeshA), 1),
                                  RenderMeshKey{FixedId(MeshB), 0, RenderMeshKind::Skinned},
                                  RenderMeshKey{FixedId(MeshB), 1, RenderMeshKind::Skinned}};
    for (const RenderMeshKey& key : keys) {
        REQUIRE(cache.Acquire(key));
    }

    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 4);
    for (const RenderMeshKey& key : keys) {
        MeshRenderInfo info;
        REQUIRE(cache.Find(key, info) && info.desc != nullptr);
        REQUIRE(info.sectionUvDensities.Size() == info.sectionMaterialIndices.Size());
        const MeshUvDensity& density = info.sectionUvDensities[0];
        CHECK(density.initialized == (key.lod == 0));
        CHECK(density.localUvDensities[0] == (key.lod == 0 ? SlotDensity(FirstLodMaterial) : 0.0f));
    }

    CHECK(rig.DeliverNotices() == 4);
    for (const RenderMeshKey& key : keys) {
        REQUIRE(cache.Release(key));
    }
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

// 완료 기록이다(read.owner).
struct FieldReadRecord {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
};

void RecordFieldRead(render::RenderStreamRead& read, ErrorCode error) noexcept {
    auto& record = *static_cast<FieldReadRecord*>(read.owner);
    ++record.calls;
    record.error = error;
}

// 거리장(Renderer 37.5b절 3.1): 마지막 mip의 byte와 mip 배치가 기술에 실리고, 고운 mip은 소스로
// 읽는다. 추가를 실을 때마다 참조가 늘고 거부는 되돌리며, 렌더러가 쥔 소스는 캐시가 놓은 뒤에도
// 산다.
TEST(WorldIntegration_MeshRenderCacheDistanceField) {
    MeshRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddMesh({.id = MeshA, .field = FieldKind::Streamed}));
    REQUIRE(rig.AddMesh({MeshB}));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    const RenderMeshKey key = StaticKey(FixedId(MeshA));
    REQUIRE(cache.Acquire(key));
    REQUIRE(cache.Acquire(StaticKey(FixedId(MeshB))));
    REQUIRE(rig.Settle());
    REQUIRE(cache.Update() == 2);
    REQUIRE(rig.InfoOf(MeshB).desc != nullptr);
    CHECK(rig.InfoOf(MeshB).desc->distanceField == nullptr);
    CHECK(cache.DistanceFieldSourceOf(StaticKey(FixedId(MeshB))) == nullptr);

    REQUIRE(rig.InfoOf(MeshA).desc != nullptr);
    const render::RenderMeshDistanceFieldDesc* field = rig.InfoOf(MeshA).desc->distanceField;
    REQUIRE(field != nullptr);
    CHECK(field->center == Vec3d(10.0, 10.0, 10.0) && field->extent == Vec3d(20.0, 30.0, 40.0));
    CHECK(field->mostlyTwoSided);
    REQUIRE(field->mips.Size() == 2);
    CHECK(field->mips[0].brickCountX == 2 && field->mips[0].brickCount == 1 &&
          field->mips[0].ByteCount() == FineFieldBytes &&
          field->mips[1].ByteCount() == CoarseFieldBytes);
    // 상자의 끝이 여백 한 voxel 안쪽이다: 가장 긴 축의 −1은 7칸 가운데 1번째 voxel이다.
    const render::RenderMeshDistanceFieldMip& coarse = field->mips[1];
    CHECK(math::Abs(-coarse.volumeToBrickScale.z + coarse.volumeToBrickAdd.z - 1.0f / 7.0f) <
          1.0e-6f);
    CHECK(math::Abs(coarse.volumeToBrickScale.x * 0.5f + coarse.volumeToBrickAdd.x - 6.0f / 7.0f) <
          1.0e-6f);
    CHECK(coarse.maxDistance > field->mips[0].maxDistance);
    REQUIRE(field->coarsestData.Size() == CoarseFieldBytes);
    CHECK(platform::MemoryEquals(field->coarsestData.Data(), rig.coarseField.Data(),
                                 CoarseFieldBytes));

    const StreamedBulkRenderStreamSource* source = cache.DistanceFieldSourceOf(key);
    REQUIRE(source != nullptr && field->source == source);
    CHECK(source->References() == 1);
    cache.NoteAddSent(key);
    CHECK(source->References() == 2);
    cache.NoteAddUnsent(key);
    CHECK(source->References() == 1);
    cache.NoteAddSent(key);

    render::RenderStreamSource& stream = *field->source;
    Array<uint8> buffer(rig.allocator);
    REQUIRE(buffer.TryResize(FineFieldBytes));
    FieldReadRecord record;
    render::RenderStreamRead read;
    read.part = 0;
    read.destination = Span<uint8>(buffer.Data(), buffer.Size());
    read.complete = &RecordFieldRead;
    read.owner = &record;
    REQUIRE(stream.Read(read, render::RenderStreamPriority::Low));
    rig.DrainStreams();
    CHECK(record.calls == 1 && record.error == ErrorCode::None);
    CHECK(platform::MemoryEquals(buffer.Data(), rig.fineField.Data(), FineFieldBytes));

    REQUIRE(cache.Release(key));
    CHECK(source->References() == 1);
    CHECK(stream.Read(read, render::RenderStreamPriority::Low).Error() == ErrorCode::ShuttingDown);
    stream.OnRendererReleased();
}

// 한 판의 LOD들은 거리장 소스와 모양 열쇠가 같다(53.14.6절). LOD 하나가 빠져도 소스는 열려 있고,
// 마지막 LOD가 빠질 때 닫힌다. 다른 에셋은 열쇠가 다르다.
TEST(WorldIntegration_MeshRenderCacheLodsShareTheDistanceField) {
    MeshRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddMesh({.id = MeshA, .field = FieldKind::Streamed, .lods = 2}));
    REQUIRE(rig.AddMesh({.id = MeshB, .field = FieldKind::InPackage, .lods = 2}));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    const RenderMeshKey keys[] = {StaticKey(FixedId(MeshA)), StaticKey(FixedId(MeshA), 1),
                                  StaticKey(FixedId(MeshB)), StaticKey(FixedId(MeshB), 1)};
    MeshRenderInfo infos[4];
    for (const RenderMeshKey& key : keys) {
        REQUIRE(cache.Acquire(key));
    }

    REQUIRE(rig.Settle());
    REQUIRE(cache.Update() == 4);
    for (uint32 index = 0; index < 4; ++index) {
        REQUIRE(cache.Find(keys[index], infos[index]) && infos[index].desc != nullptr);
        CHECK(!infos[index].desc->shapeKey.IsNull());
    }

    CHECK(infos[0].desc->shapeKey == infos[1].desc->shapeKey);
    CHECK(infos[2].desc->shapeKey == infos[3].desc->shapeKey);
    CHECK(!(infos[0].desc->shapeKey == infos[2].desc->shapeKey));
    const StreamedBulkRenderStreamSource* source = cache.DistanceFieldSourceOf(keys[0]);
    REQUIRE(source != nullptr && cache.DistanceFieldSourceOf(keys[1]) == source);
    CHECK(infos[1].desc->distanceField->source == source && source->References() == 1);
    // 열지 못한 판은 모든 LOD가 똑같이 가장 거친 mip만 쓴다.
    for (uint32 index = 2; index < 4; ++index) {
        CHECK(cache.DistanceFieldSourceOf(keys[index]) == nullptr &&
              infos[index].desc->distanceField->mips.Size() == 1);
    }

    cache.NoteAddSent(keys[0]);
    cache.NoteAddSent(keys[1]);
    CHECK(source->References() == 3);
    REQUIRE(cache.Release(keys[0]));
    CHECK(source->References() == 3);

    render::RenderStreamSource& stream = *infos[1].desc->distanceField->source;
    Array<uint8> buffer(rig.allocator);
    REQUIRE(buffer.TryResize(FineFieldBytes));
    FieldReadRecord record;
    render::RenderStreamRead read;
    read.part = 0;
    read.destination = Span<uint8>(buffer.Data(), buffer.Size());
    read.complete = &RecordFieldRead;
    read.owner = &record;
    REQUIRE(stream.Read(read, render::RenderStreamPriority::Low));
    rig.DrainStreams();
    CHECK(record.calls == 1 && record.error == ErrorCode::None);

    REQUIRE(cache.Release(keys[1]));
    CHECK(source->References() == 2);
    CHECK(stream.Read(read, render::RenderStreamPriority::Low).Error() == ErrorCode::ShuttingDown);
    stream.OnRendererReleased();
    stream.OnRendererReleased();
    // 다시 올리면 새로 연다.
    REQUIRE(cache.Acquire(keys[1]));
    REQUIRE(rig.Settle());
    REQUIRE(cache.Update() == 1);
    REQUIRE(cache.DistanceFieldSourceOf(keys[1]) != nullptr);
    CHECK(cache.DistanceFieldSourceOf(keys[1])->References() == 1);
}

// 카드는 거리장이 있을 때만 기술에 실리고, 틀린 카드는 메시를 실패로 만든다(Renderer 37.5f절 3.1).
TEST(WorldIntegration_MeshRenderCacheCards) {
    constexpr uint64 MeshC = MeshB + 1;
    MeshRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddMesh({.id = MeshA, .field = FieldKind::Streamed, .cardDirection = 5u}));
    REQUIRE(rig.AddMesh({.id = MeshB, .field = FieldKind::None, .cardDirection = 5u}));
    REQUIRE(rig.AddMesh(
        {.id = MeshC, .field = FieldKind::Streamed, .cardDirection = StaticMeshCardDirections}));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    for (const uint64 mesh : {MeshA, MeshB, MeshC}) {
        REQUIRE(cache.Acquire(StaticKey(FixedId(mesh))));
    }

    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 3);
    REQUIRE(rig.InfoOf(MeshA).desc != nullptr && rig.InfoOf(MeshB).desc != nullptr);
    const render::RenderMeshCardsDesc* cards = rig.InfoOf(MeshA).desc->cards;
    REQUIRE(cards != nullptr && cards->cards.Size() == 1);
    CHECK(cards->boundsMin == Vec3(-50.0f, -50.0f, -50.0f) &&
          cards->boundsMax == Vec3(50.0f, 50.0f, 50.0f) && cards->mostlyTwoSided);
    CHECK(cards->cards[0].center == Vec3(0.0f, 0.0f, 45.0f) &&
          cards->cards[0].halfExtent == Vec3(50.0f, 40.0f, 5.0f) && cards->cards[0].direction == 5);
    CHECK(rig.InfoOf(MeshB).desc->cards == nullptr);
    const MeshRenderInfo broken = rig.InfoOf(MeshC);
    CHECK(broken.state == MeshRenderState::Failed && broken.error == ErrorCode::CorruptData);
}

// 고운 mip을 스트리밍할 수 없으면 가장 거친 mip만 쓰고, 기록 크기가 틀리면 메시가 실패한다.
TEST(WorldIntegration_MeshRenderCacheDistanceFieldFallback) {
    MeshRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddMesh({.id = MeshA, .field = FieldKind::InPackage}));
    REQUIRE(rig.AddMesh({.id = MeshB, .field = FieldKind::WrongSize}));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(StaticKey(FixedId(MeshA))));
    REQUIRE(cache.Acquire(StaticKey(FixedId(MeshB))));
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 2);
    REQUIRE(rig.InfoOf(MeshA).desc != nullptr);
    const render::RenderMeshDistanceFieldDesc* field = rig.InfoOf(MeshA).desc->distanceField;
    REQUIRE(field != nullptr);
    CHECK(field->mips.Size() == 1 && field->source == nullptr);
    CHECK(field->mips[0].ByteCount() == CoarseFieldBytes &&
          field->coarsestData.Size() == CoarseFieldBytes);
    CHECK(cache.DistanceFieldSourceOf(StaticKey(FixedId(MeshA))) == nullptr);
    // 참조가 없는 메시의 통지는 무동작이다.
    cache.NoteAddSent(StaticKey(FixedId(MeshA)));
    cache.NoteAddUnsent(StaticKey(FixedId(MeshA)));

    const MeshRenderInfo broken = rig.InfoOf(MeshB);
    CHECK(broken.state == MeshRenderState::Failed && broken.error == ErrorCode::CorruptData);
}

// Polyte(Docs/Design/Polyte 4.1절): 표와 루트 page는 기술에 실리고 나머지 page는 page 번호로
// 소스에서 읽는다. 소스의 참조는 거리장과 같이 센다. LOD 0만 갖는다.
TEST(WorldIntegration_MeshRenderCachePolyte) {
    MeshRig rig;
    REQUIRE(rig.ready);
    MeshNode node{.id = MeshA, .field = FieldKind::Streamed};
    node.polyte = FieldKind::Streamed;
    node.lods = 2;
    REQUIRE(rig.AddMesh(node));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    const RenderMeshKey key = StaticKey(FixedId(MeshA));
    const RenderMeshKey second = StaticKey(FixedId(MeshA), 1);
    REQUIRE(cache.Acquire(key) && cache.Acquire(second));
    REQUIRE(rig.Settle());
    REQUIRE(cache.Update() == 2);
    MeshRenderInfo info;
    REQUIRE(cache.Find(second, info) && info.desc != nullptr);
    CHECK(info.desc->polyte == nullptr && cache.PolyteSourceOf(second) == nullptr);

    REQUIRE(rig.InfoOf(MeshA).desc != nullptr);
    const render::RenderMeshPolyteDesc* polyte = rig.InfoOf(MeshA).desc->polyte;
    REQUIRE(polyte != nullptr);
    CHECK(polyte->counts.pages == 3 && polyte->counts.rootPages == 1 && polyte->counts.parts == 3);
    CHECK(polyte->positionPrecision == -2 && polyte->normalBits == 9 &&
          polyte->texCoordChannels == 1 && polyte->sectionCount == 1 && !polyte->colors &&
          polyte->fallbackError == 0.75f);
    REQUIRE(polyte->pageBytes.Size() == 3);
    REQUIRE(polyte->uvDensities.Size() == MeshUvDensityChannels);
    CHECK(polyte->uvDensities[0] == 32.0f && polyte->uvDensities[1] == 0.0f);
    CHECK(polyte->pageBytes[0] == CoarseFieldBytes && polyte->pageBytes[2] == FineFieldBytes);
    REQUIRE(polyte->tables.Size() == LodBytes && polyte->rootPages.Size() == CoarseFieldBytes);
    CHECK(platform::MemoryEquals(polyte->tables.Data(), rig.lodBytes.Data(), LodBytes));
    CHECK(
        platform::MemoryEquals(polyte->rootPages.Data(), rig.coarseField.Data(), CoarseFieldBytes));

    const StreamedBulkRenderStreamSource* source = cache.PolyteSourceOf(key);
    REQUIRE(source != nullptr && polyte->source == source &&
            source != cache.DistanceFieldSourceOf(key));
    cache.NoteAddSent(key);
    CHECK(source->References() == 2 && cache.DistanceFieldSourceOf(key)->References() == 2);
    cache.NoteAddUnsent(key);
    CHECK(source->References() == 1 && cache.DistanceFieldSourceOf(key)->References() == 1);

    Array<uint8> buffer(rig.allocator);
    REQUIRE(buffer.TryResize(FineFieldBytes));
    FieldReadRecord record;
    render::RenderStreamRead read;
    read.part = 0;
    read.destination = Span<uint8>(buffer.Data(), buffer.Size());
    read.complete = &RecordFieldRead;
    read.owner = &record;
    // 루트 page는 소스에 없다.
    CHECK(polyte->source->Read(read, render::RenderStreamPriority::Low).Error() ==
          ErrorCode::InvalidArgument);
    read.part = 2;
    REQUIRE(polyte->source->Read(read, render::RenderStreamPriority::Low));
    rig.DrainStreams();
    CHECK(record.calls == 1 && record.error == ErrorCode::None);
    CHECK(platform::MemoryEquals(buffer.Data(), rig.fineField.Data(), FineFieldBytes));
}

// page를 스트리밍할 수 없으면 대체 메시로 그리고, 기록이 틀리면 메시가 실패한다.
TEST(WorldIntegration_MeshRenderCachePolyteFallback) {
    MeshRig rig;
    REQUIRE(rig.ready);
    MeshNode inPackage{MeshA};
    inPackage.polyte = FieldKind::InPackage;
    MeshNode wrong{MeshB};
    wrong.polyte = FieldKind::WrongSize;
    REQUIRE(rig.AddMesh(inPackage) && rig.AddMesh(wrong));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(StaticKey(FixedId(MeshA))));
    REQUIRE(cache.Acquire(StaticKey(FixedId(MeshB))));
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 2);
    const MeshRenderInfo fallback = rig.InfoOf(MeshA);
    REQUIRE(fallback.desc != nullptr);
    CHECK(fallback.state != MeshRenderState::Failed && fallback.desc->polyte == nullptr);
    CHECK(cache.PolyteSourceOf(StaticKey(FixedId(MeshA))) == nullptr);
    const MeshRenderInfo broken = rig.InfoOf(MeshB);
    CHECK(broken.state == MeshRenderState::Failed && broken.error == ErrorCode::CorruptData);
}

// 스킨 메시(Docs/Design/Polyte 8.1절): LOD 0의 기술에 본 수가 같은 Polyte가 붙고 다른 LOD에는
// 없다. page를 스트리밍할 수 없으면 보통 메시로만 그리고, 기록이 틀리면 메시가 실패한다.
TEST(WorldIntegration_MeshRenderCacheSkinnedPolyte) {
    MeshRig rig;
    REQUIRE(rig.ready);
    constexpr uint64 MeshC = MeshB + 1;
    MeshNode streamed{.id = MeshA, .skinned = true};
    streamed.polyte = FieldKind::Streamed;
    streamed.lods = 2;
    MeshNode inPackage{.id = MeshB, .skinned = true};
    inPackage.polyte = FieldKind::InPackage;
    MeshNode wrong{.id = MeshC, .skinned = true};
    wrong.polyte = FieldKind::WrongSize;
    REQUIRE(rig.AddMesh(streamed) && rig.AddMesh(inPackage) && rig.AddMesh(wrong));
    REQUIRE(rig.Start());
    MeshRenderCache& cache = *rig.cache;
    const RenderMeshKey keys[] = {{FixedId(MeshA), 0, RenderMeshKind::Skinned},
                                  {FixedId(MeshA), 1, RenderMeshKind::Skinned},
                                  {FixedId(MeshB), 0, RenderMeshKind::Skinned},
                                  {FixedId(MeshC), 0, RenderMeshKind::Skinned}};
    for (const RenderMeshKey& key : keys) {
        REQUIRE(cache.Acquire(key));
    }

    REQUIRE(rig.Settle());
    REQUIRE(cache.Update() == 4);
    MeshRenderInfo info;
    REQUIRE(cache.Find(keys[0], info) && info.desc != nullptr);
    REQUIRE(info.desc->polyte != nullptr);
    CHECK(info.desc->boneCount == 1 && info.desc->polyte->counts.bones == 1 &&
          info.desc->polyte->counts.pages == 3);
    const StreamedBulkRenderStreamSource* source = cache.PolyteSourceOf(keys[0]);
    REQUIRE(source != nullptr && info.desc->polyte->source == source);
    cache.NoteAddSent(keys[0]);
    CHECK(source->References() == 2);
    cache.NoteAddUnsent(keys[0]);
    CHECK(source->References() == 1);

    REQUIRE(cache.Find(keys[1], info) && info.desc != nullptr);
    CHECK(info.desc->polyte == nullptr && cache.PolyteSourceOf(keys[1]) == nullptr);
    REQUIRE(cache.Find(keys[2], info) && info.desc != nullptr);
    CHECK(info.state != MeshRenderState::Failed && info.desc->polyte == nullptr &&
          cache.PolyteSourceOf(keys[2]) == nullptr);
    REQUIRE(cache.Find(keys[3], info));
    CHECK(info.state == MeshRenderState::Failed && info.error == ErrorCode::CorruptData);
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
