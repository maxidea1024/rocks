#pragma once

#include "../../AssetRuntime/Tests/CookedSidecarTestSupport.h"
#include "../../AssetRuntime/Tests/GateStreamedIoTestSupport.h"
#include "../../AssetRuntime/Tests/LoaderTestSupport.h"
#include "../../AssetRuntime/Tests/SavedEntriesPreparer.h"
#include "../../RenderBase/Tests/RecordingDevice.h"
#include "TextureRenderCacheTestSupport.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

namespace rocks::texture_cache_test {

// 장치의 프레임 하나를 끝내는 렌더 lane 작업이다.
struct FrameEnd {};

} // namespace rocks::texture_cache_test

ROCKS_LANE_TRANSFERABLE(rocks::texture_cache_test::FrameEnd);

namespace rocks::texture_cache_test {

// 쿠킹 텍스처 장면·로더·AssetManager·렌더 lane·캐시다. 파괴 순서: 캐시 Shutdown → AssetManager
// Shutdown(늦은 callback이 캐시가 살아 있을 때 온다) → 캐시 → AssetManager → lane Shutdown.
struct TextureRenderCacheRig {
    TextureRenderCacheRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), payload(allocator), preparer(allocator),
          io(allocator), streamed(allocator), worker(allocator), device(allocator),
          lane(allocator, device) {
        ready = RegisterTextureTypes(modules).IsOk() && names.Initialize().IsOk();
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

        EnableTextureUploads(device);
        ready = ready && payload.Fill();
        ready = ready && source.Get() != nullptr;
    }

    ~TextureRenderCacheRig() noexcept {
        Close();
        source.Reset();
        CHECK(modules.Unregister());
    }

    // 텍스처 패키지 하나를 쿠킹 byte로 쓰고 매니페스트·IO에 더한다.
    bool AddTexture(const TextureNode& node) noexcept {
        asset_test::TestBulkSource bulk;
        const auto fill = [&](Texture2D& value) { return FillTexture(value, node, payload, bulk); };
        return AddAsset<Texture2D>(node.id, bulk, fill, node.optionalInstalled);
    }

    // 2D render target 패키지 하나를 더한다.
    bool AddRenderTarget(const RenderTargetNode& node) noexcept {
        asset_test::TestBulkSource bulk;
        return AddAsset<RenderTargetTexture2D>(node.id, bulk, [&](RenderTargetTexture2D& value) {
            FillRenderTarget(value, node);
            return true;
        });
    }

    // T를 fill(value)로 채운 패키지 하나를 쿠킹 byte로 쓰고 매니페스트·IO에 더한다. 선택 mip의
    // 파일은 optionalInstalled일 때만 있다.
    template <class T, class Fill>
    bool AddAsset(uint64 id, asset_test::TestBulkSource& bulk, Fill&& fill,
                  bool optionalInstalled = false) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package =
            rocks::NewPackage(registry, access, asset_test::FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle asset =
            asset_test::Make<T>(registry, GeneratedType<T>::Id(), package.Value().Handle(), "");
        if (!asset_test::WithBorrow<T>(registry, asset, fill)) {
            return false;
        }

        PackageWriteOptions options = asset_test::CookedOptions();
        options.bulkSource = &bulk;
        auto sidecar = sidecars.TryEmplaceBack(allocator);
        auto optional = optionalSidecars.TryEmplaceBack(allocator);
        if (!sidecar || !optional) {
            return false;
        }

        options.sidecar = &sidecar.Value()->sink;
        options.optionalSidecar = &optional.Value()->sink;
        Array<uint8> file =
            asset_test::Write(allocator, registry, package.Value().Handle(), options);
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (!added || !asset_test::FillLoaderEntry(allocator, *added.Value(), file, id)) {
            return false;
        }

        if (!sidecars.Last().Fill(root, id, *added.Value()) ||
            !optionalSidecars.Last().Fill(root, id, *added.Value(), SidecarKind::Optional)) {
            return false;
        }

        if (!optionalInstalled) {
            optionalSidecars.Last().bytes.Clear();
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        if (!asset_test::LoaderPackagePath(path, root, id, added.Value()->packageHash) ||
            !copy.TryAssign(path.View()) || !paths.TryPushBack(Move(copy)) ||
            !files.TryPushBack(Move(file))) {
            return false;
        }

        return true;
    }

    // from이 쿠킹한 파일을 IO에, 항목을 준비자에 더한다(from은 이 rig보다 오래 산다 — byte를
    // 빌린다).
    bool AddFiles(const TextureRenderCacheRig& from) noexcept {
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

    // 디스크의 id들이 version의 내용이 되고(version은 시작하지 않은 rig다 — 같은 id의 패키지를 다시
    // 만들려면 Registry가 따로 있어야 한다) AssetManager가 새 판으로 바꾼다.
    bool Save(const TextureRenderCacheRig& version, std::initializer_list<uint64> ids) noexcept {
        if (!AddFiles(version)) {
            return false;
        }

        Array<AssetId> assets(allocator);
        for (const uint64 id : ids) {
            if (!assets.TryPushBack(asset_test::FixedId(id))) {
                return false;
            }
        }

        return manager->RefreshAssets(assets.View()).IsOk() && manager->Pump().IsOk() &&
               manager->PendingRefreshes() == 0;
    }

    // 매니페스트를 검증하고 AssetManager·lane·캐시를 시작한다(매니페스트는 AssetId 오름차순 —
    // AddTexture를 id 오름차순으로 부른다). refreshable이면 준비자가 있는 원천
    // 모드다(Save·Refresh). processor는 렌더 lane의 처리기다(없어도 된다 — lane보다 오래 산다).
    bool Start(bool refreshable = false,
               render::RenderLaneProcessor* processor = nullptr) noexcept {
        asset_test::FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator)) {
            return false;
        }

        if (!AddFiles(*this)) {
            return false;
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
        laneConfig.processor = processor;
        if (!manager->Initialize() || !lane.Start(laneConfig)) {
            return false;
        }

        laneStarted = true;
        auto cacheMade =
            UniquePtr<TextureRenderCache>::TryMake(allocator, allocator, *manager, lane, device);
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

    // 읽기·올리기·통지를 끝까지 한 번씩 돌린다.
    bool RunFrame() noexcept {
        if (!Settle()) {
            return false;
        }

        (void)cache->Update();
        (void)DeliverNotices();
        return true;
    }

    // 스트리밍을 count 프레임 진행한다. 쌓인 읽기를 내보내지는 않는다.
    void Stream(uint32 count = 1) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            (void)cache->Update(input);
            (void)DeliverNotices();
            // 실제 장치처럼 프레임이 지나면 업로드를 내고 다 쓴 staging을 되찾는다.
            CHECK(lane.PostResource(FrameEnd{}, &EndFrameOnLane));
            (void)DeliverNotices();
        }
    }

    // 텍스처와 새 판을 읽고, 더 올리거나 내릴 mip이 없을 때까지 돈다.
    bool SettleStreaming() noexcept {
        constexpr uint32 StreamingRounds = 400;
        for (uint32 round = 0; round < StreamingRounds; ++round) {
            if (!Settle()) {
                return false;
            }

            Stream();
            // 새 판의 요청과 업로드는 streamer가 아직 모른다.
            const bool loaded = cache->CountIn(TextureRenderState::Loading) == 0 &&
                                (cache->NextCount() == 0 || cache->HasReadyNext());
            if (loaded && cache->Streamer().IsSettled()) {
                return true;
            }
        }

        return false;
    }

    // id의 장치 텍스처에 있는 mip 수다. 없으면 0이다.
    uint32 DeviceMips(uint64 id) noexcept {
        auto texture = lane.Handles().Texture(InfoOf(id).handle);
        const graphics::TextureDesc* desc =
            texture ? device.TextureDescOf(texture.Value()) : nullptr;
        return desc != nullptr ? desc->mipLevels : 0;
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

    // 준비가 끝난 새 판을 옮긴다(TextureRenderCache::PublishNext). 바뀐 실행 중 render target은
    // changedTargets에 남는다.
    uint32 PublishNext(Array<AssetId>& changed) noexcept {
        changedTargets.Clear();
        return cache->PublishNext(changed, changedTargets);
    }

    uint32 CountOps(render::testing::RecordingDevice::Op op) const noexcept {
        uint32 count = 0;
        for (const render::testing::RecordingDevice::Call& call : device.Calls()) {
            count += call.op == op ? 1u : 0u;
        }

        return count;
    }

    TextureRenderInfo InfoOf(uint64 id,
                             TextureUserKind kind = TextureUserKind::Full) const noexcept {
        TextureRenderInfo info;
        info.state = static_cast<TextureRenderState>(0xff);
        (void)cache->Find(asset_test::FixedId(id), info, kind);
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

    static void EndFrameOnLane(render::RenderLaneContext& context, FrameEnd&) noexcept {
        CHECK(context.Device().SubmitUploads());
        CHECK(context.Device().WaitIdle());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    // files와 같은 순서다. 파일이 없으면 비어 있다.
    Array<asset_test::CookedSidecar> sidecars{allocator};
    Array<asset_test::CookedSidecar> optionalSidecars{allocator};
    TexturePayload payload;
    asset_test::SavedEntriesPreparer preparer;
    StringView root = "cooked";
    asset_test::TestPackageIo io;
    asset_test::GateStreamedIo streamed;
    asset_test::TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    render::testing::RecordingDevice device;
    render::RenderLane lane;
    bool laneStarted = false;
    UniquePtr<TextureRenderCache> cache;
    TextureStreamerInput input;
    Array<render::RenderNotice> notices{allocator};
    Array<RuntimeRenderTargetId> changedTargets{allocator};
    bool ready = false;
};

} // namespace rocks::texture_cache_test
