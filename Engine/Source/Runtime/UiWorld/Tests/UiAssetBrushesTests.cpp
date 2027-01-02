#include <AssetRuntime/Tests/CookedSidecarTestSupport.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <AssetRuntime/Tests/SavedEntriesPreparer.h>
#include <RenderBase/Tests/RecordingDevice.h>
#include <WorldIntegration/Tests/RuntimeMaterialTestSupport.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <MaterialSchema/MaterialCollectionValues.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>
#include <UiWorld/MakeUiMaterialDesc.h>
#include <UiWorld/UiAssetBrushes.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Materials/RuntimeMaterialRenderCache.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Textures/RuntimeRenderTargetStore.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// UI 에셋 해석기 시험이다(Docs/Design/UiToolkit 41.16절 AB3 — UiAssetBrushes). 쿠킹 Texture2D·
// Material 패키지를 손으로 돌리는 로더 위의 AssetManager로 읽고, Inline 렌더 lane과 기록 장치에
// 올린다(TextureRenderCacheTests와 같은 장면). 순서는 모두 시험이 정한다(Settle·lane 표지 대기 —
// 시간에 기대지 않는다).
using namespace rocks;
using namespace rocks::asset_test;
using rocks::render::testing::RecordingDevice;

namespace ui_asset_brushes_tests_file {

// 시험 텍스처(2D RGBA8 4×4, mip 셋 — mip 0 스트리밍, mip 1·2 꼬리 — TextureRenderCacheTests와
// 같은 배치)다.
constexpr uint32 Side = 4;
constexpr uint32 MipCount = 3;
constexpr uint32 ResidentTailMips = 2;
constexpr uint32 Mip0Bytes = Side * Side * 4;
// 꼬리: mip 1(2×2 = 16 byte) 오프셋 0, mip 2(1×1 = 4 byte) 오프셋 16.
constexpr uint32 TailBytes = 20;
constexpr uint64 TailMip2Offset = 16;
// Update 돌기 상한이다(읽기·올리기·통지·머티리얼 칸이 몇 바퀴 안에 끝난다).
constexpr uint32 MaxRounds = 16;

// 거리장 텍스처(AssetSystem 12.18 TP8 — R16Float 한 mip, 그림 2×2·여백 1이라 4×4, 꼬리에 둔다)다.
constexpr uint32 FieldSpread = 1;
constexpr uint32 FieldContentSide = 2;
constexpr uint32 FieldSide = FieldContentSide + 2 * FieldSpread;
constexpr uint32 FieldBytes = FieldSide * FieldSide * 2;

// 에셋 id다(매니페스트는 AssetId 오름차순 — 더하는 순서도 이 순서다).
constexpr uint64 TextureA = 0x21;
constexpr uint64 TextureCpu = 0x22;
constexpr uint64 CubeAsset = 0x23;
constexpr uint64 FieldTexture = 0x24;
constexpr uint64 TextureB = 0x25;
constexpr uint64 TargetAsset = 0x26;
constexpr uint64 CubeTargetAsset = 0x27;
// 여기서부터 넷이다.
constexpr uint64 SingleChannelTextures = 0x28;
constexpr uint64 MaterialGood = 0x31;
constexpr uint64 MaterialBad = 0x32;
constexpr uint64 InstanceGood = 0x33;
constexpr uint64 MissingAsset = 0x40;

// 시험 render target의 크기다(가로와 세로가 다르다).
constexpr uint32 TargetWidth = 8;
constexpr uint32 TargetHeight = 4;

ui::UiAssetKey KeyOf(uint64 id) noexcept {
    return ui::UiAssetKey{FixedId(id).value};
}

// 해석기 Warning을 센다(이 범위 동안 Log::*가 여기로 간다).
struct BrushWarnings {
    BrushWarnings() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Warning;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return sink.brushes;
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.level >= LogLevel::Warning && event.category == "UiWorld.AssetBrushes") {
                ++brushes;
            }

            return Result<void>::Success();
        }

        uint32 brushes = 0;
    };

    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 만든 텍스처·머티리얼 객체다(머티리얼·인스턴스가 참조한다).
struct TextureHandle {
    uint64 id = 0;
    ObjectHandle handle{};
};

// 쿠킹 장면·로더·AssetManager·렌더 lane·두 캐시·UI 렌더러·해석기다. 닫는 순서: 해석기 Shutdown →
// 머티리얼 캐시 → 텍스처 캐시 → AssetManager → UI 렌더러 → lane.
struct BrushRig {
    BrushRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), packages(allocator), handles(allocator),
          mip0(allocator), tail(allocator), preparer(allocator), io(allocator), worker(allocator),
          device(allocator), lane(allocator, device), uiLane(allocator) {
        ready = RegisterTextureTypes(modules).IsOk() && RegisterMaterialTypes(modules).IsOk() &&
                names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        constexpr uint64 SourceContextHigh = 0x5541424253524353ull;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{SourceContextHigh, 1}, options);
        if (made) {
            source = Move(made.Value());
        }

        for (uint32 index = 0; index < Mip0Bytes; ++index) {
            ready = ready && mip0.TryPushBack(static_cast<uint8>(index)).IsOk();
        }

        for (uint32 index = 0; index < TailBytes; ++index) {
            ready = ready && tail.TryPushBack(static_cast<uint8>(0x80 + index)).IsOk();
        }

        constexpr uint32 LimitSide = 16384;
        constexpr uint32 LimitLayers = 2048;
        graphics::DeviceCaps& caps = device.MutableCaps();
        caps.limits.textureSize2D = LimitSide;
        caps.limits.textureSize3D = LimitSide;
        caps.limits.textureSizeCube = LimitSide;
        caps.limits.textureArrayLayers = LimitLayers;
        caps.features.textureCubeArray = true;
        device.SetPixelFormatCaps(
            graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::Texture3D |
            graphics::PixelFormatCaps::TextureCube | graphics::PixelFormatCaps::Filterable |
            graphics::PixelFormatCaps::Mipmaps | graphics::PixelFormatCaps::RenderTarget |
            graphics::PixelFormatCaps::Blendable);
        ready = ready && source.Get() != nullptr;
    }

    ~BrushRig() noexcept {
        Close();
        handles.Clear();
        packages.Clear();
        source.Reset();
        CHECK(modules.Unregister());
    }

    // 패키지를 쿠킹 byte로 쓰고 매니페스트·IO에 더한다(패키지는 장면이 끝날 때까지 쥔다 — 다른
    // 패키지가 그 객체를 가리킨다).
    bool Publish(uint64 id, RootRef<Package>&& package, TestBulkSource* bulk) noexcept {
        PackageWriteOptions options = CookedOptions();
        options.bulkSource = bulk;
        auto sidecar = sidecars.TryEmplaceBack(allocator);
        auto optional = optionalSidecars.TryEmplaceBack(allocator);
        if (!sidecar || !optional) {
            return false;
        }

        options.sidecar = &sidecar.Value()->sink;
        options.optionalSidecar = &optional.Value()->sink;
        Array<uint8> file = Write(allocator, *source, package.Handle(), options);
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (!added || !FillLoaderEntry(allocator, *added.Value(), file, id) ||
            !sidecar.Value()->Fill(root, id, *added.Value()) ||
            !optional.Value()->Fill(root, id, *added.Value(), SidecarKind::Optional)) {
            return false;
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        return LoaderPackagePath(path, root, id, added.Value()->packageHash) &&
               copy.TryAssign(path.View()) && paths.TryPushBack(Move(copy)) &&
               files.TryPushBack(Move(file)) && packages.TryPushBack(Move(package));
    }

    // 2D RGBA8 텍스처 패키지다(availability가 CPU면 올리지 않는다 — CpuPlaceholder). placement는
    // 꼬리가 아닌 mip을 두는 곳이다. Optional이면 그 mip이 선택 mip이다.
    bool AddTexture(uint64 id, TextureAvailability availability,
                    PackageBulkPlacement placement = PackageBulkPlacement::Package) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle texture =
            Make<Texture2D>(registry, GeneratedType<Texture2D>::Id(), package.Value().Handle(), "");
        TestBulkSource bulk;
        const BulkDataRef mipRef = bulk.Add(1, mip0.View(), placement);
        const BulkDataRef tailRef = bulk.Add(2, tail.View());
        const bool filled = WithBorrow<Texture2D>(registry, texture, [&](Texture2D& value) {
            value.availability = availability;
            value.compressionSettings = compression;
            TexturePlatformData& data = value.platformData;
            data.dimension = TextureDimension::Texture2D;
            data.pixelFormat =
                static_cast<uint8>(graphics::PixelFormatNumber(graphics::PixelFormat::RGBA8Unorm));
            data.sizeX = Side;
            data.sizeY = Side;
            data.sizeZ = 1;
            data.numSlices = 1;
            data.numMips = MipCount;
            data.residentTailMips = ResidentTailMips;
            data.streaming.numOptionalMips = placement == PackageBulkPlacement::Optional ? 1 : 0;
            data.tailBulk = tailRef;
            const uint32 sides[MipCount] = {Side, Side / 2, Side / 4};
            const uint64 offsets[MipCount] = {0, 0, TailMip2Offset};
            for (uint32 level = 0; level < MipCount; ++level) {
                TextureMipData mip;
                mip.sizeX = sides[level];
                mip.sizeY = sides[level];
                mip.sizeZ = 1;
                mip.byteSize = static_cast<uint64>(sides[level]) * sides[level] * 4;
                mip.tailOffset = offsets[level];
                mip.bulk = level == 0 ? mipRef : BulkDataRef{};
                if (!data.mips.TryPushBack(mip)) {
                    return false;
                }
            }

            return true;
        });
        return filled && handles.TryPushBack({id, texture}).IsOk() &&
               Publish(id, Move(package.Value()), &bulk);
    }

    // 거리장 텍스처 패키지다(R16Float 한 mip을 꼬리에 두고 거리장 메타를 채운다).
    bool AddDistanceFieldTexture(uint64 id) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        Array<uint8> distances(allocator);
        if (!distances.TryResize(FieldBytes)) {
            return false;
        }

        const ObjectHandle texture =
            Make<Texture2D>(registry, GeneratedType<Texture2D>::Id(), package.Value().Handle(), "");
        TestBulkSource bulk;
        const BulkDataRef tailRef = bulk.Add(3, distances.View());
        const bool filled = WithBorrow<Texture2D>(registry, texture, [&](Texture2D& value) {
            value.availability = TextureAvailability::GPU;
            TexturePlatformData& data = value.platformData;
            data.dimension = TextureDimension::Texture2D;
            data.pixelFormat =
                static_cast<uint8>(graphics::PixelFormatNumber(graphics::PixelFormat::R16Float));
            data.sizeX = FieldSide;
            data.sizeY = FieldSide;
            data.sizeZ = 1;
            data.numSlices = 1;
            data.numMips = 1;
            data.residentTailMips = 1;
            data.tailBulk = tailRef;
            data.distanceField = {.spread = FieldSpread,
                                  .contentSizeX = FieldContentSide,
                                  .contentSizeY = FieldContentSide};
            TextureMipData mip;
            mip.sizeX = FieldSide;
            mip.sizeY = FieldSide;
            mip.sizeZ = 1;
            mip.byteSize = FieldBytes;
            return data.mips.TryPushBack(mip).IsOk();
        });
        return filled && handles.TryPushBack({id, texture}).IsOk() &&
               Publish(id, Move(package.Value()), &bulk);
    }

    // cube 텍스처 패키지다(매니페스트 타입만 본다 — 읽지 않는다).
    bool AddCube(uint64 id) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle cube = Make<TextureCube>(registry, GeneratedType<TextureCube>::Id(),
                                                    package.Value().Handle(), "");
        return !cube.IsNull() && Publish(id, Move(package.Value()), nullptr);
    }

    // render target 패키지다(TargetWidth × TargetHeight, RGBA16Float).
    template <class Target>
    bool AddRenderTarget(uint64 id) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle texture =
            Make<Target>(registry, GeneratedType<Target>::Id(), package.Value().Handle(), "");
        const bool filled = WithBorrow<Target>(registry, texture, [&](Target& value) {
            value.sizeX = TargetWidth;
            if constexpr (requires { value.sizeY; }) {
                value.sizeY = TargetHeight;
            }

            value.targetFormat = RenderTargetTextureFormat::RGBA16Float;
            return true;
        });
        return filled && handles.TryPushBack({id, texture}).IsOk() &&
               Publish(id, Move(package.Value()), nullptr);
    }

    // 텍스처 하나의 캐시 값이다.
    TextureRenderInfo InfoOf(const RenderTargetRef& texture) const noexcept {
        TextureRenderInfo info;
        CHECK(textures->Find(texture, info));
        return info;
    }

    ObjectHandle HandleOf(uint64 id) const noexcept {
        for (const TextureHandle& made : handles) {
            if (made.id == id) {
                return made.handle;
            }
        }

        return ObjectHandle{};
    }

    // texture를 참조 텍스처 하나로 가진 머티리얼 패키지다.
    bool AddMaterial(uint64 id, uint64 texture) noexcept {
        const ObjectHandle target = HandleOf(texture);
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (target.IsNull() || !package) {
            return false;
        }

        const ObjectHandle material =
            Make<Material>(registry, GeneratedType<Material>::Id(), package.Value().Handle(), "");
        const bool linked = WithBorrow<Material>(registry, material, [&](Material& value) {
            return registry.AddReference(access, material, value.referencedTextures, target).IsOk();
        });
        return linked && handles.TryPushBack({id, material}).IsOk() &&
               Publish(id, Move(package.Value()), nullptr);
    }

    // parent 머티리얼의 인스턴스 패키지다(override 없음 — 부모 표 그대로).
    bool AddInstance(uint64 id, uint64 parent) noexcept {
        const ObjectHandle target = HandleOf(parent);
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (target.IsNull() || !package) {
            return false;
        }

        const ObjectHandle instance = Make<MaterialInstance>(
            registry, GeneratedType<MaterialInstance>::Id(), package.Value().Handle(), "");
        const bool linked =
            WithBorrow<MaterialInstance>(registry, instance, [&](MaterialInstance& value) {
                return registry.SetReference(access, instance, value.parent, target).IsOk();
            });
        return linked && Publish(id, Move(package.Value()), nullptr);
    }

    // from이 쿠킹한 파일을 IO에, 항목을 준비자에 더한다(from은 이 rig보다 오래 산다 — byte를
    // 빌린다).
    bool AddFiles(const BrushRig& from) noexcept {
        for (usize index = 0; index < from.files.Size(); ++index) {
            if (!io.Add(from.paths[index].View(), from.files[index].View()) ||
                !preparer.Save(from.manifest.entries[index]) ||
                !from.sidecars[index].AddTo(io, streamed) ||
                !from.optionalSidecars[index].AddTo(io, streamed)) {
                return false;
            }
        }

        return true;
    }

    // 디스크의 id가 version의 내용이 되고(version은 시작하지 않은 rig다) 두 캐시가 새 판을 준비해
    // 보이게 한다. 옛 판은 ReleaseRetired까지 남는다. 해석기는 아직 부르지 않는다.
    bool Refresh(const BrushRig& version, uint64 id) noexcept {
        const AssetId assets[] = {FixedId(id)};
        if (!AddFiles(version) || !manager->RefreshAssets(assets) || !manager->Pump()) {
            return false;
        }

        // 요청, 올리기, 통지, 머티리얼 칸이 차례로 끝난다.
        for (uint32 round = 0; round < MaxRounds; ++round) {
            if (!StepCaches()) {
                return false;
            }

            if (textures->HasReadyNext() || materials->HasReadyNext()) {
                break;
            }
        }

        return PublishVersions();
    }

    // 준비된 새 판과 저장하지 않은 기본값을 보이게 한다(장면 연결의 PublishRefreshed 자리).
    bool PublishVersions() noexcept {
        Array<AssetId> changedTextures(allocator);
        Array<AssetId> published(allocator);
        Array<AssetId> refilled(allocator);
        Array<RuntimeRenderTargetId> changedTargets(allocator);
        (void)textures->PublishNext(changedTextures, changedTargets);
        if (!published.TryReserve(materials->Count()) || !refilled.TryReserve(materials->Count())) {
            return false;
        }

        (void)materials->PublishNext(
            changedTextures.View(),
            [](void*, AssetId, const MaterialRenderInfo&) noexcept {
                return MaterialNextVerdict::Publish;
            },
            nullptr, published, refilled);
        return true;
    }

    // 옛 판을 놓고 렌더 lane이 처리하기를 기다린다.
    bool ReleaseRetired() noexcept {
        materials->ReleaseRetired(materials->RetiredCount());
        textures->ReleaseRetired(textures->RetiredCount());
        return lane.DrainRetires().IsOk();
    }

    // 매니페스트를 검증하고 AssetManager·lane·캐시·UI 렌더러·해석기를 시작한다. refreshable이면
    // 준비자가 있는 소스 모드다(Refresh).
    bool Start(bool refreshable = false) noexcept {
        FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator) || !AddFiles(*this)) {
            return false;
        }

        constexpr uint64 ManagerContextHigh = 0x5541424d4752ull;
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
        auto textureCache =
            UniquePtr<TextureRenderCache>::TryMake(allocator, allocator, *manager, lane, device);
        if (!textureCache) {
            return false;
        }

        textures = Move(textureCache.Value());
        auto materialCache =
            UniquePtr<MaterialRenderCache>::TryMake(allocator, allocator, *manager, *textures);
        auto renderer = UniquePtr<ui::LaneUiRenderer>::TryMake(allocator, allocator, lane, uiLane);
        if (!materialCache || !renderer) {
            return false;
        }

        materials = Move(materialCache.Value());
        ui = Move(renderer.Value());
        auto resolver = UniquePtr<ui::UiAssetBrushes>::TryMake(
            allocator, allocator, types, manifest, *textures, *materials, *ui);
        if (!resolver) {
            return false;
        }

        brushes = Move(resolver.Value());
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

    // 캐시의 한 프레임이다(해석기 앞까지).
    bool StepCaches() noexcept {
        if (!Settle()) {
            return false;
        }

        auto marker = lane.PostMarker();
        if (!marker || !lane.WaitMarker(marker.Value())) {
            return false;
        }

        notices.Clear();
        if (!lane.Notices().TakeAll(notices)) {
            return false;
        }

        (void)textures->HandleNotices(notices.View());
        (void)textures->Update();
        (void)materials->Update();
        return true;
    }

    // 호스트 한 프레임이다(41.16절 7항 순서). 아직 읽는 기록이 있으면 참이다.
    bool Frame() noexcept {
        return StepCaches() && brushes->Update();
    }

    // 장면 연결이 없는 호스트의 한 프레임이다(RenderTargetTexture 6.1절). 새 판을 보이게 하고,
    // 해석기가 따라간 뒤에 옛 판을 놓는다.
    bool PublishedFrame() noexcept {
        if (!StepCaches() || !PublishVersions()) {
            return false;
        }

        (void)brushes->Update();
        return ReleaseRetired();
    }

    // 위 프레임을 몇 번 돈다(새 판을 만들고 바꿀 만큼).
    void RunFrames() noexcept {
        for (uint32 round = 0; round < MaxRounds; ++round) {
            CHECK(PublishedFrame());
        }
    }

    // 읽는 기록이 없어질 때까지 프레임을 돈다(상한 MaxRounds).
    bool Run() noexcept {
        for (uint32 round = 0; round < MaxRounds; ++round) {
            if (!Frame()) {
                return true;
            }
        }

        return false;
    }

    // 닫는 순서(위 주석)다. 두 번째 호출은 무동작이다.
    void Close() noexcept {
        if (brushes) {
            brushes->Shutdown();
        }

        if (materials) {
            materials->Shutdown();
        }

        if (textures) {
            textures->Shutdown();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }

        brushes.Reset();
        materials.Reset();
        textures.Reset();
        manager.Reset();
        ui.Reset();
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
    // AddTexture가 만드는 에셋의 압축 설정이다.
    TextureCompressionSettings compression = TextureCompressionSettings::Default;
    Array<Array<uint8>> files;
    Array<String> paths;
    // files와 같은 순서다. sidecar가 없으면 비어 있다.
    Array<CookedSidecar> sidecars{allocator};
    Array<CookedSidecar> optionalSidecars{allocator};
    Array<RootRef<Package>> packages;
    Array<TextureHandle> handles;
    Array<uint8> mip0;
    Array<uint8> tail;
    StringView root = "cooked";
    SavedEntriesPreparer preparer;
    TestPackageIo io;
    GateStreamedIo streamed{allocator};
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    RecordingDevice device;
    render::RenderLane lane;
    bool laneStarted = false;
    ui::UiLaneRenderer uiLane;
    UniquePtr<TextureRenderCache> textures;
    UniquePtr<MaterialRenderCache> materials;
    UniquePtr<ui::LaneUiRenderer> ui;
    UniquePtr<ui::UiAssetBrushes> brushes;
    Array<render::RenderNotice> notices{allocator};
    bool ready = false;
};

// 런타임 머티리얼과 그 캐시다. 부모는 파라미터가 있는 가짜이고, 값으로 넣는 텍스처는 BrushRig의
// 에셋이다. 해석기가 캐시를 빌리므로 BrushRig보다 먼저 만든다.
struct RuntimePaint {
    RuntimePaint() noexcept : parent(allocator), store(allocator), cache(allocator, resources) {
        parent.Install(resources);
        // 부모의 칸 0은 렌더 lane에 직접 만든 텍스처라 UI가 쓸 수 없다.
        auto& entry = resources.Ensure(test::runtime_material_test_support::ParentAsset);
        entry.state = MaterialRenderState::Ready;
        entry.textures = Span<const AssetId>(&parentTexture, 1);
        for (const uint64 texture : {TextureA, TextureB}) {
            auto& made = resources.Ensure(FixedId(texture));
            made.textureState = TextureRenderState::Ready;
            made.dimension = graphics::TextureDimension::Texture2D;
        }

        auto made = store.Create(test::runtime_material_test_support::ParentAsset);
        ready = parent.ready && made && cache.AttachStore(store, &parent.names).IsOk();
        if (made) {
            id = made.Value();
        }
    }

    bool SetTexture(StringView name, const RuntimeMaterialTexture& texture) noexcept {
        auto interned = parent.names.TryIntern(name);
        return interned && store.SetTexture(id, interned.Value(), texture).IsOk();
    }

    SystemAllocator allocator;
    test::runtime_material_test_support::ParentMaterial parent;
    test::render_scene_test_support::FakeResources resources;
    RuntimeMaterialStore store;
    RuntimeMaterialRenderCache cache;
    AssetId parentTexture;
    RuntimeMaterialId id;
    bool ready = false;
};

// 텍스처 에셋: Loading → Ready(UI id가 캐시 handle을 잇고 논리 크기), Revision이 오른다. 마지막
// lease가 UI id와 캐시 사용을 놓는다.
TEST(UiWorld_AssetBrushesTexture) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.Start());
    auto lease = rig.brushes->Acquire(KeyOf(TextureA));
    REQUIRE(lease);
    CHECK(rig.brushes->Find(KeyOf(TextureA)).status == ui::UiAssetStatus::Loading);
    const uint64 before = rig.brushes->Revision();
    REQUIRE(rig.Run());

    const ui::UiAssetState state = rig.brushes->Find(KeyOf(TextureA));
    REQUIRE(state.status == ui::UiAssetStatus::Ready);
    CHECK(state.kind == ui::UiAssetKind::Texture);
    CHECK(state.size.x == static_cast<float>(Side) && state.size.y == static_cast<float>(Side));
    TextureRenderInfo info;
    REQUIRE(rig.textures->Find(FixedId(TextureA), info));
    CHECK(rig.ui->HandleOf(state.texture) == info.handle);
    CHECK(rig.brushes->Revision() > before);

    // 텍스처에는 동적 머티리얼이 없다.
    auto dynamic = rig.brushes->CreateDynamicMaterial(KeyOf(TextureA));
    REQUIRE(!dynamic);
    CHECK(dynamic.Error() == ErrorCode::InvalidArgument);

    lease.Value().Release();
    CHECK(rig.brushes->RecordCount() == 0);
    CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 0);
    CHECK(rig.ui->HandleOf(state.texture).IsNull());
}

// 한 채널 텍스처는 압축 설정에 맞는 방식으로 잇는다. 그대로 읽으면 빨갛게 보인다. 설정을 바꿔 다시
// 저장하면 같은 id의 방식이 바뀐다.
TEST(UiWorld_AssetBrushesSingleChannelTextures) {
    struct Case {
        TextureCompressionSettings compression;
        ui::UiTextureSampling sampling;
    };
    constexpr Case Cases[] = {
        {TextureCompressionSettings::Default, ui::UiTextureSampling::Image},
        {TextureCompressionSettings::Grayscale, ui::UiTextureSampling::Grayscale},
        {TextureCompressionSettings::Alpha, ui::UiTextureSampling::Mask},
        {TextureCompressionSettings::DistanceFieldFont, ui::UiTextureSampling::Mask},
    };
    BrushRig rig;
    REQUIRE(rig.ready);
    for (uint64 index = 0; index < 4; ++index) {
        rig.compression = Cases[index].compression;
        REQUIRE(rig.AddTexture(SingleChannelTextures + index, TextureAvailability::GPU));
    }

    BrushRig version;
    REQUIRE(version.ready);
    version.compression = TextureCompressionSettings::Alpha;
    REQUIRE(version.AddTexture(SingleChannelTextures, TextureAvailability::GPU));
    REQUIRE(rig.Start(true));
    Array<ui::UiAssetLease> leases(rig.allocator);
    for (uint64 index = 0; index < 4; ++index) {
        auto lease = rig.brushes->Acquire(KeyOf(SingleChannelTextures + index));
        REQUIRE(lease && leases.TryPushBack(Move(lease.Value())));
    }

    REQUIRE(rig.Run());
    for (uint64 index = 0; index < 4; ++index) {
        const ui::UiAssetState state = rig.brushes->Find(KeyOf(SingleChannelTextures + index));
        REQUIRE(state.status == ui::UiAssetStatus::Ready);
        CHECK(rig.ui->DescribeTexture(state.texture).Value().sampling == Cases[index].sampling);
    }

    const ui::UiTextureId id = rig.brushes->Find(KeyOf(SingleChannelTextures)).texture;
    REQUIRE(rig.Refresh(version, SingleChannelTextures));
    (void)rig.brushes->Update();
    CHECK(rig.ui->DescribeTexture(id).Value().sampling == ui::UiTextureSampling::Mask);
    REQUIRE(rig.ReleaseRetired());
    leases.Clear();
}

// 거리장 텍스처는 캐시 정보의 메타를 UI 상태로 옮긴다(크기는 여백을 더한 값, 43.8절 16). 보통
// 텍스처의 메타는 비어 있다.
TEST(UiWorld_AssetBrushesDistanceFieldTexture) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.AddDistanceFieldTexture(FieldTexture));
    REQUIRE(rig.Start());
    auto plain = rig.brushes->Acquire(KeyOf(TextureA));
    auto field = rig.brushes->Acquire(KeyOf(FieldTexture));
    REQUIRE(plain);
    REQUIRE(field);
    REQUIRE(rig.Run());

    const ui::UiAssetState plainState = rig.brushes->Find(KeyOf(TextureA));
    REQUIRE(plainState.status == ui::UiAssetStatus::Ready);
    CHECK(!plainState.distanceField.IsDistanceField());
    const ui::UiAssetState fieldState = rig.brushes->Find(KeyOf(FieldTexture));
    REQUIRE(fieldState.status == ui::UiAssetStatus::Ready);
    CHECK(fieldState.kind == ui::UiAssetKind::Texture);
    const Vec2 fieldSize{static_cast<float>(FieldSide), static_cast<float>(FieldSide)};
    const Vec2 contentSize{static_cast<float>(FieldContentSide),
                           static_cast<float>(FieldContentSide)};
    CHECK(fieldState.size == fieldSize);
    CHECK(fieldState.distanceField.spread == FieldSpread);
    CHECK(fieldState.distanceField.contentSize == contentSize);
    TextureRenderInfo info;
    REQUIRE(rig.textures->Find(FixedId(FieldTexture), info));
    CHECK(info.format == graphics::PixelFormat::R16Float);
    CHECK(info.distanceField.spread == FieldSpread);
    CHECK(rig.ui->HandleOf(fieldState.texture) == info.handle);
}

// 머티리얼 에셋: 칸 텍스처 기록을 Image 키와 나누고, 칸이 모두 Ready일 때 Ready다. 동적 인스턴스를
// 만든다. 머티리얼 lease를 놓아도 텍스처 lease가 있으면 텍스처 기록은 남는다.
TEST(UiWorld_AssetBrushesMaterial) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.AddMaterial(MaterialGood, TextureA));
    REQUIRE(rig.Start());
    auto material = rig.brushes->Acquire(KeyOf(MaterialGood));
    auto texture = rig.brushes->Acquire(KeyOf(TextureA));
    REQUIRE(material && texture);
    auto early = rig.brushes->CreateDynamicMaterial(KeyOf(MaterialGood));
    REQUIRE(!early);
    CHECK(early.Error() == ErrorCode::NotReady);
    REQUIRE(rig.Run());

    const ui::UiAssetState state = rig.brushes->Find(KeyOf(MaterialGood));
    REQUIRE(state.status == ui::UiAssetStatus::Ready);
    CHECK(state.kind == ui::UiAssetKind::Material);
    CHECK(!state.material.IsNull());
    CHECK(state.size.x == 0 && state.size.y == 0);
    CHECK(rig.brushes->RecordCount() == 2);
    CHECK(rig.ui->LiveMaterials() == 1);

    auto dynamic = rig.brushes->CreateDynamicMaterial(KeyOf(MaterialGood));
    REQUIRE(dynamic);
    CHECK(dynamic.Value()->Textures().Size() == 1);
    CHECK(dynamic.Value()->Textures()[0] == rig.brushes->Find(KeyOf(TextureA)).texture);
    dynamic.Value().Reset();

    material.Value().Release();
    CHECK(rig.brushes->RecordCount() == 1);
    CHECK(rig.ui->LiveMaterials() == 0);
    CHECK(rig.brushes->Find(KeyOf(TextureA)).status == ui::UiAssetStatus::Ready);
    texture.Value().Release();
    CHECK(rig.brushes->RecordCount() == 0);
    CHECK(rig.materials->UsersOf(FixedId(MaterialGood)) == 0);
}

// 실패: 매니페스트에 없음 NotFound, cube InvalidArgument, CPU 텍스처 Unsupported, 실패한 칸
// 텍스처의 머티리얼은 그 오류다. Warning은 키마다 한 번이다(공유 텍스처 기록도 한 번).
TEST(UiWorld_AssetBrushesFailures) {
    BrushWarnings warnings;
    REQUIRE(warnings.started);
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureCpu, TextureAvailability::CPU));
    REQUIRE(rig.AddCube(CubeAsset));
    REQUIRE(rig.AddMaterial(MaterialBad, TextureCpu));
    REQUIRE(rig.Start());
    auto missing = rig.brushes->Acquire(KeyOf(MissingAsset));
    auto cube = rig.brushes->Acquire(KeyOf(CubeAsset));
    auto cpu = rig.brushes->Acquire(KeyOf(TextureCpu));
    auto material = rig.brushes->Acquire(KeyOf(MaterialBad));
    REQUIRE(missing && cube && cpu && material);
    CHECK(rig.brushes->Find(KeyOf(MissingAsset)).error == ErrorCode::NotFound);
    CHECK(rig.brushes->Find(KeyOf(CubeAsset)).error == ErrorCode::InvalidArgument);
    REQUIRE(rig.Run());

    const ui::UiAssetState cpuState = rig.brushes->Find(KeyOf(TextureCpu));
    CHECK(cpuState.status == ui::UiAssetStatus::Failed);
    CHECK(cpuState.error == ErrorCode::Unsupported);
    const ui::UiAssetState materialState = rig.brushes->Find(KeyOf(MaterialBad));
    CHECK(materialState.status == ui::UiAssetStatus::Failed);
    CHECK(materialState.error == ErrorCode::Unsupported);
    CHECK(warnings.Count() == 4);

    // 다시 돌아도 다시 읽지 않고 알리지 않는다.
    (void)rig.Frame();
    CHECK(warnings.Count() == 4);
    CHECK(rig.ui->LiveMaterials() == 0);

    // lease 없는 키는 NotFound다.
    CHECK(rig.brushes->Find(KeyOf(TextureA)).error == ErrorCode::NotFound);
}

// Shutdown: 표지를 먼저 놓아 남은 lease가 무동작이고, 상태는 Destroyed, 이후 Acquire도 Destroyed다.
// 캐시 사용과 UI id를 놓는다.
TEST(UiWorld_AssetBrushesShutdown) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.AddMaterial(MaterialGood, TextureA));
    REQUIRE(rig.Start());
    auto material = rig.brushes->Acquire(KeyOf(MaterialGood));
    REQUIRE(material);
    REQUIRE(rig.Run());
    REQUIRE(rig.brushes->Find(KeyOf(MaterialGood)).status == ui::UiAssetStatus::Ready);

    rig.brushes->Shutdown();
    CHECK(rig.brushes->Find(KeyOf(MaterialGood)).error == ErrorCode::Destroyed);
    CHECK(rig.brushes->RecordCount() == 0);
    CHECK(rig.ui->LiveMaterials() == 0);
    CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 0);
    CHECK(rig.materials->UsersOf(FixedId(MaterialGood)) == 0);
    auto late = rig.brushes->Acquire(KeyOf(TextureA));
    REQUIRE(!late);
    CHECK(late.Error() == ErrorCode::Destroyed);
    CHECK(!rig.brushes->Update());
    material.Value().Release();
}

// 머티리얼만 lease: 칸 텍스처 기록은 의존 전용이다(Find는 NotFound). Revision은 Update 한 번에
// 많아야 하나 오른다. Image가 나중에 그 텍스처를 lease하면 곧바로 Ready다. 머티리얼을 놓으면
// 의존 기록까지 놓이고(UI id·캐시 사용 0) 텍스처 lease가 있으면 남는다.
TEST(UiWorld_AssetBrushesMaterialOnlyLease) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.AddMaterial(MaterialGood, TextureA));
    REQUIRE(rig.Start());
    auto material = rig.brushes->Acquire(KeyOf(MaterialGood));
    REQUIRE(material);
    bool loading = true;
    for (uint32 round = 0; round < MaxRounds && loading; ++round) {
        const uint64 before = rig.brushes->Revision();
        loading = rig.Frame();
        CHECK(rig.brushes->Revision() - before <= 1);
    }

    REQUIRE(!loading);
    REQUIRE(rig.brushes->Find(KeyOf(MaterialGood)).status == ui::UiAssetStatus::Ready);
    CHECK(rig.brushes->RecordCount() == 2);
    CHECK(rig.brushes->Find(KeyOf(TextureA)).error == ErrorCode::NotFound);
    CHECK(rig.ui->LiveTextures() == 1);

    // 의존 기록을 Image가 lease하면 곧바로 Ready다(다시 읽지 않는다).
    auto texture = rig.brushes->Acquire(KeyOf(TextureA));
    REQUIRE(texture);
    const ui::UiAssetState shared = rig.brushes->Find(KeyOf(TextureA));
    CHECK(shared.status == ui::UiAssetStatus::Ready);
    texture.Value().Release();
    CHECK(rig.brushes->RecordCount() == 2);

    // 머티리얼을 놓으면 의존 기록도 놓인다(UI id를 캐시 사용보다 먼저 — 시험은 결과를 본다).
    material.Value().Release();
    CHECK(rig.brushes->RecordCount() == 0);
    CHECK(rig.ui->HandleOf(shared.texture).IsNull());
    CHECK(rig.ui->LiveTextures() == 0);
    CHECK(rig.ui->LiveMaterials() == 0);
    CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 0);
    CHECK(rig.materials->UsersOf(FixedId(MaterialGood)) == 0);
}

// MaterialInstance 키도 머티리얼이다(매니페스트 타입 IsA MaterialBase — 부모 표를 그대로 쓴다).
// 의존 기록이 남은 채 Shutdown하면 모두 놓인다.
TEST(UiWorld_AssetBrushesMaterialInstance) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.AddMaterial(MaterialGood, TextureA));
    REQUIRE(rig.AddInstance(InstanceGood, MaterialGood));
    REQUIRE(rig.Start());
    auto instance = rig.brushes->Acquire(KeyOf(InstanceGood));
    REQUIRE(instance);
    REQUIRE(rig.Run());

    const ui::UiAssetState state = rig.brushes->Find(KeyOf(InstanceGood));
    REQUIRE(state.status == ui::UiAssetStatus::Ready);
    CHECK(state.kind == ui::UiAssetKind::Material);
    auto dynamic = rig.brushes->CreateDynamicMaterial(KeyOf(InstanceGood));
    REQUIRE(dynamic);
    REQUIRE(dynamic.Value()->Textures().Size() == 1);
    CHECK(!dynamic.Value()->Textures()[0].IsNull());
    dynamic.Value().Reset();

    rig.brushes->Shutdown();
    CHECK(rig.brushes->RecordCount() == 0);
    CHECK(rig.ui->LiveTextures() == 0);
    CHECK(rig.ui->LiveMaterials() == 0);
    CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 0);
    CHECK(rig.materials->UsersOf(FixedId(InstanceGood)) == 0);
    instance.Value().Release();
}

// 텍스처가 다시 저장되면 UI id는 그대로고 새 판의 handle을 읽는다. 그 텍스처를 쓰는 머티리얼과 이미
// 만든 동적 인스턴스도 같은 id로 따라간다. 옛 handle은 Update 뒤에 놓아도 된다.
TEST(UiWorld_AssetBrushesFollowsTextureVersion) {
    BrushRig version;
    REQUIRE(version.ready);
    version.mip0[0] = 0xEE;
    REQUIRE(version.AddTexture(TextureA, TextureAvailability::GPU));
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.AddMaterial(MaterialGood, TextureA));
    REQUIRE(rig.Start(true));
    auto texture = rig.brushes->Acquire(KeyOf(TextureA));
    auto material = rig.brushes->Acquire(KeyOf(MaterialGood));
    REQUIRE(texture && material);
    REQUIRE(rig.Run());
    const ui::UiTextureId id = rig.brushes->Find(KeyOf(TextureA)).texture;
    const render::RenderHandle old = rig.ui->HandleOf(id);
    auto dynamic = rig.brushes->CreateDynamicMaterial(KeyOf(MaterialGood));
    REQUIRE(dynamic);

    // 판이 그대로면 아무것도 바뀌지 않는다.
    const uint64 before = rig.brushes->Revision();
    CHECK(!rig.Frame());
    CHECK(rig.brushes->Revision() == before);

    REQUIRE(rig.Refresh(version, TextureA));
    CHECK(rig.ui->HandleOf(id) == old);
    (void)rig.brushes->Update();
    CHECK(rig.brushes->Revision() == before + 1);
    TextureRenderInfo info;
    REQUIRE(rig.textures->Find(FixedId(TextureA), info));
    CHECK(!(info.handle == old));
    const ui::UiAssetState state = rig.brushes->Find(KeyOf(TextureA));
    CHECK(state.status == ui::UiAssetStatus::Ready && state.texture == id);
    CHECK(rig.ui->HandleOf(id) == info.handle);
    CHECK(rig.ui->LiveTextures() == 1);
    CHECK(rig.brushes->Find(KeyOf(MaterialGood)).status == ui::UiAssetStatus::Ready);
    CHECK(dynamic.Value()->Textures()[0] == id);

    REQUIRE(rig.ReleaseRetired());
    REQUIRE(rig.Run());
    CHECK(rig.ui->HandleOf(id) == info.handle);
    dynamic.Value().Reset();
    material.Value().Release();
    texture.Value().Release();
    CHECK(rig.brushes->RecordCount() == 0);
    CHECK(rig.ui->LiveTextures() == 0 && rig.ui->LiveMaterials() == 0);
}

// mip을 읽지 못해 Failed가 된 텍스처가 다시 해서 올라오면, handle이 그대로여도 Ready가 된다.
TEST(UiWorld_AssetBrushesTextureRecoversWithTheSameHandle) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU, PackageBulkPlacement::Sidecar));
    REQUIRE(rig.Start());
    REQUIRE(rig.streamed.files.Size() == 1);
    String path(rig.allocator);
    REQUIRE(path.TryAssign(rig.streamed.files[0].path.View()));
    REQUIRE(rig.streamed.files[0].path.TryAssign("elsewhere"));
    auto texture = rig.brushes->Acquire(KeyOf(TextureA));
    REQUIRE(texture);
    REQUIRE(rig.Run());
    CHECK(rig.brushes->Find(KeyOf(TextureA)).status == ui::UiAssetStatus::Failed);
    TextureRenderInfo failed;
    REQUIRE(rig.textures->Find(FixedId(TextureA), failed));
    CHECK(failed.state == TextureRenderState::Failed && !failed.handle.IsNull());

    REQUIRE(rig.streamed.files[0].path.TryAssign(path.View()));
    rig.textures->Streamer().SetEnabled(true);
    rig.textures->Streamer().SetEnabled(false);
    for (uint32 round = 0; round < MaxRounds; ++round) {
        REQUIRE(rig.StepCaches());
        REQUIRE(rig.PublishVersions());
        (void)rig.brushes->Update();
    }

    TextureRenderInfo info;
    REQUIRE(rig.textures->Find(FixedId(TextureA), info));
    CHECK(info.state == TextureRenderState::Ready && info.handle == failed.handle);
    const ui::UiAssetState state = rig.brushes->Find(KeyOf(TextureA));
    CHECK(state.status == ui::UiAssetStatus::Ready);
    CHECK(rig.ui->HandleOf(state.texture) == info.handle);
    texture.Value().Release();
}

// 읽지 못했던 선택 mip이 다시 해서 올라오면 id와 handle은 그대로고, 그 텍스처를 그리는 창과 그것을
// 읽는 머티리얼에 다시 그리라고 알린다. 바뀐 것이 없으면 알리지 않는다.
TEST(UiWorld_AssetBrushesRedrawsWhenOptionalMipsArrive) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU, PackageBulkPlacement::Optional));
    REQUIRE(rig.AddMaterial(MaterialGood, TextureA));
    REQUIRE(rig.Start());
    REQUIRE(rig.streamed.files.Size() == 1);
    String path(rig.allocator);
    REQUIRE(path.TryAssign(rig.streamed.files[0].path.View()));
    REQUIRE(rig.streamed.files[0].path.TryAssign("elsewhere"));
    auto texture = rig.brushes->Acquire(KeyOf(TextureA));
    auto material = rig.brushes->Acquire(KeyOf(MaterialGood));
    REQUIRE(texture && material);
    REQUIRE(rig.Run());
    const ui::UiAssetState before = rig.brushes->Find(KeyOf(TextureA));
    REQUIRE(before.status == ui::UiAssetStatus::Ready);
    const ui::UiAssetState drawn = rig.brushes->Find(KeyOf(MaterialGood));
    REQUIRE(drawn.status == ui::UiAssetStatus::Ready);
    TextureRenderInfo blurred;
    REQUIRE(rig.textures->Find(FixedId(TextureA), blurred));
    CHECK(blurred.baseMip == 1);

    const uint64 revision = rig.brushes->Revision();
    const uint64 content = rig.ui->TextureContentRevision(before.texture);
    for (uint32 round = 0; round < MaxRounds; ++round) {
        CHECK(!rig.Frame());
    }

    CHECK(rig.brushes->Revision() == revision);
    CHECK(rig.ui->TextureContentRevision(before.texture) == content);
    CHECK(!rig.ui->HasPendingMaterialUpdates());

    REQUIRE(rig.streamed.files[0].path.TryAssign(path.View()));
    rig.textures->Streamer().ClearFailures();
    for (uint32 round = 0; round < MaxRounds; ++round) {
        REQUIRE(rig.StepCaches());
        REQUIRE(rig.PublishVersions());
        (void)rig.brushes->Update();
    }

    TextureRenderInfo sharp;
    REQUIRE(rig.textures->Find(FixedId(TextureA), sharp));
    CHECK(sharp.state == TextureRenderState::Ready && sharp.baseMip == 0);
    CHECK(sharp.handle == blurred.handle);
    const ui::UiAssetState after = rig.brushes->Find(KeyOf(TextureA));
    CHECK(after.status == ui::UiAssetStatus::Ready && after.texture == before.texture);
    CHECK(rig.brushes->Revision() == revision + 1);
    CHECK(rig.ui->TextureContentRevision(before.texture) > content);
    CHECK(rig.ui->HasPendingMaterialUpdates());
    CHECK(rig.brushes->Find(KeyOf(MaterialGood)).material == drawn.material);
    texture.Value().Release();
    material.Value().Release();
    CHECK(rig.brushes->RecordCount() == 0);
}

// 머티리얼이 다시 저장되면 새 id로 만들고 새 칸 텍스처를 쓴다. 옛 판이 놓인 뒤에도 동적 인스턴스를
// 새 판의 기술로 만들고, 앞 판으로 만든 인스턴스의 칸 텍스처는 lease까지 산다.
TEST(UiWorld_AssetBrushesFollowsMaterialVersion) {
    BrushRig version;
    REQUIRE(version.ready);
    // 머티리얼 캐시는 꼬리만 올라오면 새 판을 낸다. UI는 큰 mip까지 기다린다.
    REQUIRE(version.AddTexture(TextureB, TextureAvailability::GPU, PackageBulkPlacement::Sidecar));
    REQUIRE(version.AddMaterial(MaterialGood, TextureB));
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.AddTexture(TextureB, TextureAvailability::GPU));
    REQUIRE(rig.AddMaterial(MaterialGood, TextureA));
    REQUIRE(rig.Start(true));
    auto material = rig.brushes->Acquire(KeyOf(MaterialGood));
    REQUIRE(material);
    REQUIRE(rig.Run());
    const ui::UiAssetState old = rig.brushes->Find(KeyOf(MaterialGood));
    REQUIRE(old.status == ui::UiAssetStatus::Ready);
    auto first = rig.brushes->CreateDynamicMaterial(KeyOf(MaterialGood));
    REQUIRE(first);
    const ui::UiTextureId firstTexture = first.Value()->Textures()[0];

    // 예산이 거의 없으면 머티리얼만 쓰는 텍스처는 꼬리에 머문다.
    streaming::ResidencySettings settings;
    settings.poolBytes = 1;
    REQUIRE(rig.textures->Streamer().SetSettings(settings));
    rig.textures->Streamer().SetEnabled(true);
    REQUIRE(rig.Refresh(version, MaterialGood));
    // 캐시는 바뀌었고 해석기는 아직 옛 칸을 쥐고 있다.
    auto between = rig.brushes->CreateDynamicMaterial(KeyOf(MaterialGood));
    CHECK(!between && between.Error() == ErrorCode::NotReady);
    CHECK(rig.brushes->Find(KeyOf(MaterialGood)).material == old.material);

    // 새 칸 텍스처가 올라가는 동안은 옛 판을 보인다.
    const uint64 before = rig.brushes->Revision();
    CHECK(rig.brushes->Update());
    CHECK(rig.brushes->Revision() == before);
    CHECK(rig.brushes->Find(KeyOf(MaterialGood)).status == ui::UiAssetStatus::Ready);
    CHECK(rig.brushes->Find(KeyOf(MaterialGood)).material == old.material);
    REQUIRE(rig.Run());
    CHECK(rig.brushes->Revision() == before + 1);
    const ui::UiAssetState fresh = rig.brushes->Find(KeyOf(MaterialGood));
    CHECK(fresh.status == ui::UiAssetStatus::Ready);
    CHECK(!(fresh.material == old.material) && !fresh.material.IsNull());
    REQUIRE(rig.ReleaseRetired());
    REQUIRE(rig.Settle());

    auto second = rig.brushes->CreateDynamicMaterial(KeyOf(MaterialGood));
    REQUIRE(second);
    const ui::UiTextureId secondTexture = second.Value()->Textures()[0];
    CHECK(!(secondTexture == firstTexture));
    TextureRenderInfo info;
    REQUIRE(rig.textures->Find(FixedId(TextureB), info));
    CHECK(rig.ui->HandleOf(secondTexture) == info.handle);
    REQUIRE(rig.textures->Find(FixedId(TextureA), info));
    CHECK(rig.ui->HandleOf(firstTexture) == info.handle);

    first.Value().Reset();
    second.Value().Reset();
    CHECK(rig.ui->LiveMaterials() == 1);
    material.Value().Release();
    CHECK(rig.brushes->RecordCount() == 0);
    CHECK(rig.ui->LiveTextures() == 0 && rig.ui->LiveMaterials() == 0);
    CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 0);
    CHECK(rig.textures->UsersOf(FixedId(TextureB)) == 0);
}

// UI가 그릴 수 없는 새 판이면 텍스처와 그것을 쓰는 머티리얼이 Failed가 되고 옛 id를 놓는다. 고쳐서
// 다시 저장하면 둘 다 다시 Ready다.
TEST(UiWorld_AssetBrushesRecoversFromFailedVersion) {
    BrushRig broken;
    REQUIRE(broken.ready);
    REQUIRE(broken.AddTexture(TextureA, TextureAvailability::CPU));
    BrushRig repaired;
    REQUIRE(repaired.ready);
    repaired.mip0[0] = 0xEE;
    REQUIRE(repaired.AddTexture(TextureA, TextureAvailability::GPU));
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.AddMaterial(MaterialGood, TextureA));
    REQUIRE(rig.Start(true));
    auto texture = rig.brushes->Acquire(KeyOf(TextureA));
    auto material = rig.brushes->Acquire(KeyOf(MaterialGood));
    REQUIRE(texture && material);
    REQUIRE(rig.Run());
    REQUIRE(rig.brushes->Find(KeyOf(MaterialGood)).status == ui::UiAssetStatus::Ready);

    REQUIRE(rig.Refresh(broken, TextureA));
    (void)rig.brushes->Update();
    CHECK(rig.brushes->Find(KeyOf(TextureA)).error == ErrorCode::Unsupported);
    CHECK(rig.brushes->Find(KeyOf(MaterialGood)).error == ErrorCode::Unsupported);
    CHECK(rig.ui->LiveTextures() == 0 && rig.ui->LiveMaterials() == 0);
    REQUIRE(rig.ReleaseRetired());
    REQUIRE(rig.Run());

    REQUIRE(rig.Refresh(repaired, TextureA));
    (void)rig.brushes->Update();
    REQUIRE(rig.Run());
    CHECK(rig.brushes->Find(KeyOf(TextureA)).status == ui::UiAssetStatus::Ready);
    CHECK(rig.brushes->Find(KeyOf(MaterialGood)).status == ui::UiAssetStatus::Ready);
    CHECK(rig.ui->LiveTextures() == 1 && rig.ui->LiveMaterials() == 1);
    REQUIRE(rig.ReleaseRetired());
    material.Value().Release();
    texture.Value().Release();
    CHECK(rig.brushes->RecordCount() == 0);
}

// 캐시가 요청하지 못한 칸(텍스처 캐시가 닫힌 뒤 머티리얼을 풀었다)은 조용히 빈 칸으로 그리지 않고
// 머티리얼을 그 오류로 Failed로 둔다(41.16절 6항).
TEST(UiWorld_AssetBrushesRequestFailedSlot) {
    BrushWarnings warnings;
    REQUIRE(warnings.started);
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.AddMaterial(MaterialGood, TextureA));
    REQUIRE(rig.Start());
    auto material = rig.brushes->Acquire(KeyOf(MaterialGood));
    REQUIRE(material);
    REQUIRE(rig.Settle());
    rig.textures->Shutdown();
    for (uint32 round = 0; round < MaxRounds; ++round) {
        (void)rig.materials->Update();
        if (!rig.brushes->Update()) {
            break;
        }
    }

    const ui::UiAssetState state = rig.brushes->Find(KeyOf(MaterialGood));
    CHECK(state.status == ui::UiAssetStatus::Failed);
    CHECK(state.error == ErrorCode::ShuttingDown);
    CHECK(rig.ui->LiveMaterials() == 0);
    CHECK(warnings.Count() == 1);
    material.Value().Release();
}

// 크기를 바꾼 render target의 모양이다.
RenderTargetShape
TargetShape(uint32 width, uint32 height,
            RenderTargetTextureFormat format = RenderTargetTextureFormat::RGBA16Float) noexcept {
    RenderTargetShape shape;
    shape.sizeX = width;
    shape.sizeY = height;
    shape.format = format;
    return shape;
}

// render target 에셋: 텍스처처럼 Ready가 된다. 크기를 바꾸면 UI id는 그대로이고 새 handle과 크기를
// 보인다. 머티리얼 칸도 따라간다. 모양이 바뀔 때마다 Revision이 한 번 오른다.
TEST(UiWorld_AssetBrushesFollowRenderTargetSize) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddRenderTarget<RenderTargetTexture2D>(TargetAsset));
    REQUIRE(rig.AddMaterial(MaterialGood, TargetAsset));
    REQUIRE(rig.Start());
    auto lease = rig.brushes->Acquire(KeyOf(TargetAsset));
    auto material = rig.brushes->Acquire(KeyOf(MaterialGood));
    REQUIRE(lease && material);
    REQUIRE(rig.Run());
    const ui::UiAssetState before = rig.brushes->Find(KeyOf(TargetAsset));
    REQUIRE(before.status == ui::UiAssetStatus::Ready);
    CHECK(before.kind == ui::UiAssetKind::Texture);
    CHECK(before.size == Vec2(TargetWidth, TargetHeight));
    const render::RenderHandle oldHandle = rig.ui->HandleOf(before.texture);
    CHECK(oldHandle == rig.InfoOf(FixedId(TargetAsset)).handle);
    const ui::UiMaterialId materialId = rig.brushes->Find(KeyOf(MaterialGood)).material;
    REQUIRE(!materialId.IsNull());

    const uint64 revision = rig.brushes->Revision();
    rig.RunFrames();
    CHECK(rig.brushes->Revision() == revision);
    REQUIRE(rig.textures->ReshapeRenderTarget(FixedId(TargetAsset), TargetShape(16, 32)));
    rig.RunFrames();
    const ui::UiAssetState after = rig.brushes->Find(KeyOf(TargetAsset));
    REQUIRE(after.status == ui::UiAssetStatus::Ready);
    CHECK(after.texture == before.texture);
    CHECK(after.size == Vec2(16.0f, 32.0f));
    CHECK(rig.brushes->Revision() == revision + 1);
    const render::RenderHandle newHandle = rig.InfoOf(FixedId(TargetAsset)).handle;
    CHECK(newHandle != oldHandle && rig.ui->HandleOf(after.texture) == newHandle);
    CHECK(!rig.lane.Handles().Texture(oldHandle));

    CHECK(rig.brushes->Find(KeyOf(MaterialGood)).material == materialId);
    const ui::UiMaterialRow* row = rig.uiLane.Materials().Find(materialId);
    REQUIRE(row != nullptr && row->textures.Size() == 1);
    CHECK(row->textures[0].kind == ui::UiMaterialTextureKind::Live);
    CHECK(row->textures[0].handle == newHandle);
    CHECK(row->textures[0].extent.x == 16 && row->textures[0].extent.y == 32);

    // 형식만 바꿔도 새 판이다.
    REQUIRE(rig.textures->ReshapeRenderTarget(
        FixedId(TargetAsset), TargetShape(16, 32, RenderTargetTextureFormat::RGBA8)));
    rig.RunFrames();
    CHECK(rig.brushes->Revision() == revision + 2);
    CHECK(rig.ui->HandleOf(after.texture) == rig.InfoOf(FixedId(TargetAsset)).handle);
    CHECK(rig.ui->HandleOf(after.texture) != newHandle);
}

// 내용만 바뀌면 텍스처의 내용 번호가 오르고 Revision은 그대로다. 바뀌지 않은 프레임에는 오르지
// 않는다.
TEST(UiWorld_AssetBrushesFollowRenderTargetContent) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddRenderTarget<RenderTargetTexture2D>(TargetAsset));
    REQUIRE(rig.Start());
    auto lease = rig.brushes->Acquire(KeyOf(TargetAsset));
    REQUIRE(lease);
    REQUIRE(rig.Run());
    const ui::UiTextureId texture = rig.brushes->Find(KeyOf(TargetAsset)).texture;
    REQUIRE(!texture.IsNull());
    const uint64 revision = rig.brushes->Revision();
    const uint64 content = rig.ui->TextureContentRevision(texture);
    rig.RunFrames();
    CHECK(rig.ui->TextureContentRevision(texture) == content);

    REQUIRE(rig.textures->WriteTarget(FixedId(TargetAsset)));
    REQUIRE(rig.textures->FinishRenderTargetWrite(FixedId(TargetAsset)));
    CHECK(rig.PublishedFrame());
    const uint64 written = rig.ui->TextureContentRevision(texture);
    CHECK(written > content);
    rig.RunFrames();
    CHECK(rig.ui->TextureContentRevision(texture) == written);
    CHECK(rig.brushes->Revision() == revision);
}

// 정수 형식으로 바꾸면 그릴 수 없다. 브러시와 그 텍스처를 읽는 머티리얼이 실패로 바뀌고 저마다 한
// 번 알린다. 읽을 수 있는 형식으로 돌리면 둘 다 돌아온다. cube render target은 처음부터 받지
// 않는다.
TEST(UiWorld_AssetBrushesRejectUndrawableRenderTargets) {
    BrushWarnings warnings;
    REQUIRE(warnings.started);
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddRenderTarget<RenderTargetTexture2D>(TargetAsset));
    REQUIRE(rig.AddRenderTarget<RenderTargetTextureCube>(CubeTargetAsset));
    REQUIRE(rig.AddMaterial(MaterialGood, TargetAsset));
    REQUIRE(rig.Start());
    auto lease = rig.brushes->Acquire(KeyOf(TargetAsset));
    auto material = rig.brushes->Acquire(KeyOf(MaterialGood));
    auto cube = rig.brushes->Acquire(KeyOf(CubeTargetAsset));
    REQUIRE(lease && material && cube);
    CHECK(rig.brushes->Find(KeyOf(CubeTargetAsset)).error == ErrorCode::InvalidArgument);
    REQUIRE(rig.Run());
    CHECK(warnings.Count() == 1);
    const ui::UiAssetState before = rig.brushes->Find(KeyOf(TargetAsset));
    REQUIRE(before.status == ui::UiAssetStatus::Ready);
    REQUIRE(rig.ui->LiveMaterials() == 1);
    const uint64 revision = rig.brushes->Revision();

    REQUIRE(rig.textures->ReshapeRenderTarget(
        FixedId(TargetAsset),
        TargetShape(TargetWidth, TargetHeight, RenderTargetTextureFormat::R32Uint)));
    rig.RunFrames();
    const ui::UiAssetState after = rig.brushes->Find(KeyOf(TargetAsset));
    CHECK(after.status == ui::UiAssetStatus::Failed);
    CHECK(after.error == ErrorCode::InvalidArgument && after.texture.IsNull());
    CHECK(rig.ui->HandleOf(before.texture).IsNull());
    const ui::UiAssetState failed = rig.brushes->Find(KeyOf(MaterialGood));
    CHECK(failed.status == ui::UiAssetStatus::Failed && failed.material.IsNull());
    CHECK(failed.error == ErrorCode::InvalidArgument);
    CHECK(rig.ui->LiveMaterials() == 0);
    CHECK(rig.brushes->Revision() == revision + 1);
    CHECK(warnings.Count() == 3);

    REQUIRE(rig.textures->ReshapeRenderTarget(FixedId(TargetAsset),
                                              TargetShape(TargetWidth, TargetHeight)));
    rig.RunFrames();
    const ui::UiAssetState restored = rig.brushes->Find(KeyOf(TargetAsset));
    REQUIRE(restored.status == ui::UiAssetStatus::Ready && restored.error == ErrorCode::None);
    const render::RenderHandle handle = rig.InfoOf(FixedId(TargetAsset)).handle;
    CHECK(rig.ui->HandleOf(restored.texture) == handle);
    const ui::UiAssetState remade = rig.brushes->Find(KeyOf(MaterialGood));
    REQUIRE(remade.status == ui::UiAssetStatus::Ready && remade.error == ErrorCode::None);
    const ui::UiMaterialRow* row = rig.uiLane.Materials().Find(remade.material);
    REQUIRE(row != nullptr && row->textures.Size() == 1);
    CHECK(row->textures[0].handle == handle);
    CHECK(rig.brushes->Revision() == revision + 2);
    CHECK(warnings.Count() == 3);
    lease.Value().Release();
    material.Value().Release();
    cube.Value().Release();
    CHECK(rig.brushes->RecordCount() == 0);
    CHECK(rig.textures->UsersOf(FixedId(TargetAsset)) == 0);
}

// render target을 머티리얼만 읽으면 텍스처 기록에 lease가 없다. 내용과 크기가 바뀌면 Revision은
// 그대로이고(배치에 영향이 없다) 머티리얼의 내용 번호가 올라 창과 보관 표면이 다시 그린다.
TEST(UiWorld_AssetBrushesMaterialContentFollowsRenderTarget) {
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddRenderTarget<RenderTargetTexture2D>(TargetAsset));
    REQUIRE(rig.AddMaterial(MaterialGood, TargetAsset));
    REQUIRE(rig.Start());
    auto lease = rig.brushes->Acquire(KeyOf(MaterialGood));
    REQUIRE(lease);
    REQUIRE(rig.Run());
    const ui::UiMaterialId material = rig.brushes->Find(KeyOf(MaterialGood)).material;
    REQUIRE(!material.IsNull());
    const uint64 revision = rig.brushes->Revision();
    const uint64 content = rig.ui->MaterialContentRevision(material);
    rig.RunFrames();
    CHECK(rig.ui->MaterialContentRevision(material) == content);

    REQUIRE(rig.textures->WriteTarget(FixedId(TargetAsset)));
    REQUIRE(rig.textures->FinishRenderTargetWrite(FixedId(TargetAsset)));
    rig.RunFrames();
    const uint64 written = rig.ui->MaterialContentRevision(material);
    CHECK(written > content && written == rig.ui->TextureContentRevision());

    REQUIRE(rig.textures->ReshapeRenderTarget(FixedId(TargetAsset), TargetShape(16, 32)));
    rig.RunFrames();
    CHECK(rig.ui->MaterialContentRevision(material) > written);
    CHECK(rig.brushes->Find(KeyOf(MaterialGood)).material == material);
    CHECK(rig.brushes->Revision() == revision);
}

// 실행 중 render target: 키가 번호를 그대로 담고, 에셋처럼 그리고 크기를 따라간다. 없는 번호는
// 실패다.
TEST(UiWorld_AssetBrushesRuntimeRenderTarget) {
    CHECK(ui::UiAssetKeyOf(RuntimeRenderTargetId{}).IsNull());
    CHECK(ui::RuntimeRenderTargetOf(KeyOf(TextureA)).IsNull());
    RuntimeRenderTargetId made;
    made.slot = SlotHandle{0xfffffffeu, 0x80000001u};
    made.store = 0x80000003u;
    CHECK(ui::RuntimeRenderTargetOf(ui::UiAssetKeyOf(made)) == made);

    BrushWarnings warnings;
    REQUIRE(warnings.started);
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.Start());
    RuntimeRenderTargetStore store(rig.allocator);
    REQUIRE(rig.textures->AttachStore(store));
    RenderTargetTextureDesc desc;
    desc.sizeX = TargetWidth;
    desc.sizeY = TargetHeight;
    auto target = store.Create(desc);
    REQUIRE(target);
    const ui::UiAssetKey key = ui::UiAssetKeyOf(target.Value());
    auto lease = rig.brushes->Acquire(key);
    auto missing = rig.brushes->Acquire(ui::UiAssetKeyOf(made));
    REQUIRE(lease && missing);
    REQUIRE(rig.Run());
    CHECK(rig.brushes->Find(ui::UiAssetKeyOf(made)).status == ui::UiAssetStatus::Failed);
    CHECK(warnings.Count() == 1);
    const ui::UiAssetState before = rig.brushes->Find(key);
    REQUIRE(before.status == ui::UiAssetStatus::Ready);
    CHECK(before.size == Vec2(TargetWidth, TargetHeight));

    REQUIRE(store.Reshape(target.Value(), TargetShape(16, 32)));
    rig.RunFrames();
    const ui::UiAssetState after = rig.brushes->Find(key);
    REQUIRE(after.status == ui::UiAssetStatus::Ready);
    CHECK(after.texture == before.texture && after.size == Vec2(16.0f, 32.0f));
    CHECK(rig.ui->HandleOf(after.texture) == rig.InfoOf(target.Value()).handle);

    // 저장소에서 지워도 브러시가 놓을 때까지 마지막 내용을 그린다.
    REQUIRE(store.Release(target.Value()));
    rig.RunFrames();
    CHECK(rig.brushes->Find(key).status == ui::UiAssetStatus::Ready);
    lease.Value().Release();
    missing.Value().Release();
    CHECK(rig.brushes->RecordCount() == 0);
    rig.textures->DetachStore(store);
    rig.Close();
}

// 런타임 머티리얼: 키가 번호를 담고, 값만 바꾸면 UI 머티리얼의 번호가 그대로다. 쓰지 않게 된
// 텍스처는 놓는다. 쓸 수 없는 텍스처는 통째로 실패하고 값을 고치면 살아난다. 잇지 않은 호스트는
// Unsupported다.
TEST(UiWorld_AssetBrushesRuntimeMaterial) {
    CHECK(ui::UiAssetKeyOf(RuntimeMaterialId{}).IsNull());
    CHECK(ui::RuntimeMaterialOf(KeyOf(TextureA)).IsNull());
    BrushWarnings warnings;
    REQUIRE(warnings.started);
    RuntimePaint paint;
    REQUIRE(paint.ready);
    const ui::UiAssetKey key = ui::UiAssetKeyOf(paint.id);
    CHECK(ui::RuntimeMaterialOf(key) == paint.id && ui::RuntimeRenderTargetOf(key).IsNull());
    BrushRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture(TextureA, TextureAvailability::GPU));
    REQUIRE(rig.AddTexture(TextureB, TextureAvailability::GPU));
    REQUIRE(rig.Start());
    auto lease = rig.brushes->Acquire(key);
    REQUIRE(lease);
    CHECK(rig.brushes->Find(key).error == ErrorCode::Unsupported);

    // 부모의 칸을 읽는 동안은 lane 텍스처라 그리지 못한다.
    rig.brushes->AttachRuntimeMaterials(&paint.cache);
    CHECK(rig.brushes->Find(key).status == ui::UiAssetStatus::Loading);
    REQUIRE(rig.Run());
    CHECK(rig.brushes->Find(key).status == ui::UiAssetStatus::Failed);
    CHECK(rig.brushes->Find(key).error == ErrorCode::Unsupported);
    const uint32 reported = warnings.Count();

    REQUIRE((paint.SetTexture("Weights", RuntimeMaterialTexture(FixedId(TextureA))) &&
             paint.SetTexture("Detail", RuntimeMaterialTexture(FixedId(TextureB)))));
    rig.RunFrames();
    const ui::UiAssetState state = rig.brushes->Find(key);
    REQUIRE(state.status == ui::UiAssetStatus::Ready);
    CHECK(state.kind == ui::UiAssetKind::Material && !state.material.IsNull());
    CHECK(rig.brushes->RecordCount() == 3 && warnings.Count() == reported);
    CHECK(rig.brushes->CreateDynamicMaterial(key).Error() == ErrorCode::InvalidArgument);

    const uint64 revision = rig.brushes->Revision();
    auto wetness = paint.parent.names.TryIntern("Wetness");
    REQUIRE((wetness && paint.store.SetScalar(paint.id, wetness.Value(), 0.5f)));
    REQUIRE((paint.SetTexture("Detail", RuntimeMaterialTexture(FixedId(TextureA)))));
    rig.ui->FlushMaterialUpdates();
    (void)rig.brushes->Update();
    CHECK(rig.ui->HasPendingMaterialUpdates());
    CHECK(rig.brushes->Find(key).material == state.material);
    CHECK(rig.brushes->Revision() == revision && rig.brushes->RecordCount() == 2);

    // 같은 까닭의 실패는 원본마다 한 번 알린다.
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(paint.SetTexture("Detail",
                                 RuntimeMaterialTexture(render::RenderHandle{{70, 3}},
                                                        render::RenderTextureExtent{8, 8, 1})));
        rig.RunFrames();
        CHECK(rig.brushes->Find(key).error == ErrorCode::Unsupported);
        REQUIRE(paint.SetTexture("Detail", RuntimeMaterialTexture(FixedId(TextureB))));
        rig.RunFrames();
        CHECK(rig.brushes->Find(key).status == ui::UiAssetStatus::Ready);
    }

    CHECK(warnings.Count() == reported);

    // 저장소에서 지워도 그리던 것은 남는다.
    REQUIRE(paint.store.Release(paint.id));
    rig.RunFrames();
    CHECK(rig.brushes->Find(key).status == ui::UiAssetStatus::Ready);
    rig.brushes->AttachRuntimeMaterials(nullptr);
    CHECK(rig.brushes->Find(key).error == ErrorCode::Unsupported);
    CHECK(rig.brushes->RecordCount() == 1 && rig.ui->LiveMaterials() == 0);
    lease.Value().Release();
    CHECK(rig.brushes->RecordCount() == 0 && paint.cache.Count() == 0);
}

// MakeUiMaterialDesc: 칸 수가 다르면 InvalidArgument, 같으면 필드를 옮긴다.
TEST(UiWorld_MakeUiMaterialDescChecksSlots) {
    render::RenderMaterialDesc source;
    source.referencedTextureCount = 2;
    source.parameterCollectionCount = 1;
    const material::MaterialCollectionValues collection;
    source.parameterCollections = Span<const material::MaterialCollectionValues>(&collection, 1);
    source.referencedSparseVolumeTextureCount = 3;
    const ui::UiTextureId one[] = {ui::NoUiTexture};
    ui::UiMaterialDesc out;
    auto wrong = ui::MakeUiMaterialDesc(source, Span<const ui::UiTextureId>(one), out);
    REQUIRE(!wrong);
    CHECK(wrong.Error() == ErrorCode::InvalidArgument);

    const ui::UiTextureId two[] = {ui::NoUiTexture, ui::UiTextureId{3, 1}};
    REQUIRE(ui::MakeUiMaterialDesc(source, Span<const ui::UiTextureId>(two), out));
    CHECK(out.referencedTextureCount == 2 && out.parameterCollectionCount == 1);
    CHECK(out.parameterCollections.Size() == 1 && out.parameterCollections.Data() == &collection);
    CHECK(out.referencedSparseVolumeTextureCount == 3);
    CHECK(out.textures.Size() == 2 && out.textures[1] == two[1]);
}

} // namespace ui_asset_brushes_tests_file
