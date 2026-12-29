#include "GalleryMaterials.h"

#include "../DemoLog.h"

#include <AssetRuntime/CookedManifest.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Font/Font.generated.h>
#include <HostConfig/HostSettings.h>
#include <Material/EngineMaterialIds.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UiWorld/MakeUiMaterialDesc.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWorld/UiAssetBrushes.h>
#include <UiWorld/UiAssetFonts.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

namespace rocks::ui::gallery {

namespace {

// 엔진 폴더에서 갤러리 콘텐츠 쿠킹 폴더까지다(뒤에 실행 프로파일).
constexpr char GalleryContentFromEngine[] = "/../Programs/UiDemo/GalleryContent/Saved/Cooked/";
constexpr usize GalleryPathBytes = 4096;

// 갤러리 머티리얼 경로다(GalleryMaterial 순 — 매니페스트 pathHint).
constexpr StringView GalleryMaterialPaths[] = {
    "/Game/Materials/M_UiTimeGradient", "/Game/Materials/M_UiProgress",
    "/Game/Materials/M_UiRetainerRipple", "/Game/Materials/M_UiNoise"};
static_assert(sizeof(GalleryMaterialPaths) / sizeof(GalleryMaterialPaths[0]) ==
                  static_cast<usize>(GalleryMaterial::Count),
              "Every gallery material needs a content path");

// 갤러리 에셋 경로다(GalleryAsset 순 — 41.16절 10항).
constexpr StringView GalleryAssetPaths[] = {
    "/Game/Textures/T_UiSample", "/Game/Materials/M_UiProgress", "/Game/Textures/T_UiGlassDrop",
    "/Game/Fonts/GalleryFont"};
static_assert(sizeof(GalleryAssetPaths) / sizeof(GalleryAssetPaths[0]) ==
                  static_cast<usize>(GalleryAsset::Count),
              "Every gallery asset needs a content path");

constexpr char LoadReason[] = "UiDemoGalleryMaterials";
// SettleAssets가 Tick을 되풀이하는 상한이다(미리 상주시킨 에셋은 Pump·업로드·통지 몇 걸음이면
// 끝난다 — 41.16절 10항).
constexpr uint32 MaxSettleTicks = 64;

AssetId FindByPath(const CookedManifest& manifest, StringView path) noexcept {
    for (const CookedManifestEntry& entry : manifest.entries) {
        if (entry.pathHint.View() == path) {
            return entry.asset;
        }
    }

    return AssetId{};
}

} // namespace

Result<void> MakeGalleryMaterialDesc(const Material& material, Array<UiTextureId>& textures,
                                     UiMaterialDesc& desc) noexcept {
    // 참조 텍스처 칸은 모두 NoUiTexture다(이 경로는 쿠킹 텍스처를 잇지 않는다 — 에셋 brush는
    // UiAssetBrushes가 잇는다, 41.16절 6항).
    textures.Clear();
    if (auto sized = textures.TryResize(material.referencedTextures.Size()); !sized) {
        return sized;
    }

    return MakeUiMaterialDesc(material, textures.View(), desc);
}

GalleryMaterials::GalleryMaterials(Allocator& allocator) noexcept
    : allocator_(allocator), leases_(allocator), notices_(allocator), changedTextures_(allocator),
      changedTargets_(allocator), settledWaits_(allocator) {
}

GalleryMaterials::~GalleryMaterials() noexcept {
    Release();
}

void GalleryMaterials::Release() noexcept {
    loaded_ = false;
    // 에셋 brush를 먼저 닫는다: 해석기(UI id) → 머티리얼 캐시 → 텍스처 캐시(handle Retire)이고,
    // 캐시 lease는 엔진 종료 전에 놓는다(41.16절 7항). 객체는 엔진 Shutdown 뒤에 부순다 — 읽던
    // 요청의 늦은 OnReady(Cancelled·ShuttingDown)가 캐시를 부른다(TextureRenderCache.h·
    // MaterialRenderCache.h 수명 계약). 해석기에 붙은 Application이 남았으면 해석기 소멸이
    // Fatal이다 (호스트가 먼저 뗀다).
    settledWaits_.Clear();
    // 글꼴도 엔진 종료 전에 놓는다. FontText에 붙은 채면 소스 소멸이 Fatal이다(호스트가 먼저 뗀다).
    if (fonts_) {
        fonts_->Shutdown();
    }

    if (assetBrushes_) {
        assetBrushes_->Shutdown();
    }

    if (materialCache_) {
        materialCache_->Shutdown();
    }

    if (textureCache_) {
        textureCache_->Shutdown();
    }

    lane_ = nullptr;
    for (AssetId& asset : assets_) {
        asset = AssetId{};
    }

    for (const Material*& material : materials_) {
        material = nullptr;
    }

    if (renderer_ != nullptr && !defaultMaterial_.IsNull()) {
        (void)renderer_->SetDefaultMaterial(NoUiMaterial);
        renderer_->ReleaseMaterial(defaultMaterial_);
    }

    renderer_ = nullptr;
    defaultMaterial_ = NoUiMaterial;
    leases_.Clear();
    if (engine_) {
        (void)engine_->Shutdown();
    }

    fonts_.Reset();
    assetBrushes_.Reset();
    materialCache_.Reset();
    textureCache_.Reset();
    engine_.Reset();

    host_.Reset();
    RestoreRunPhase();
}

void GalleryMaterials::RestoreRunPhase() const noexcept {
    if (hostPhaseSaved_) {
        platform::SetRunPhase(hostPhase_, hostStage_);
    }
}

bool GalleryMaterials::FindCookedRoot(StringView override, String& root) noexcept {
    root.Clear();
    if (!override.IsEmpty()) {
        if (!root.TryAppend(override)) {
            return false;
        }
    } else {
        char engine[GalleryPathBytes];
        auto found = FindEngineDirectory(Span<char>(engine));
        if (!found || !root.TryAppend(StringView(engine, found.Value())) ||
            !root.TryAppend(GalleryContentFromEngine) ||
            !root.TryAppend(ResolveRuntimeProfile(StringView()))) {
            return false;
        }
    }

    String manifest(root.GetAllocator());
    if (!manifest.TryAppend(root.View()) || !manifest.TryAppend("/") ||
        !manifest.TryAppend(CookedManifestFileName)) {
        return false;
    }

    bool exists = false;
    return platform::PhysicalFileSystem().FileExists(manifest.CStr(), manifest.View().ByteCount(),
                                                     exists) &&
           exists;
}

Result<void> GalleryMaterials::Load(ModuleLoader& modules, StringView root,
                                    LaneUiRenderer& renderer, render::RenderLane& lane,
                                    const graphics::Device& device) noexcept {
    auto fail = [this](StringView step, ErrorCode error) noexcept {
        Log::Error(LogUiDemo,
                   "Gallery UI materials could not load ({Step}: {Error}); re-cook "
                   "Programs/UiDemo/GalleryContent",
                   step, ErrorCodeName(error));
        Release();
        return Result<void>::Failure(error);
    };

    // 두 번째 Load는 계약 위반이다(읽은 머티리얼·기본 머티리얼을 그대로 둔다).
    if (engine_) {
        Log::Error(LogUiDemo, "Gallery UI materials are already loaded");
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 쿠킹 루트 설정(셰이더 lane이 연 루트와 같은 값 — 41.15절 개정 22 4항)으로 엔진 문맥을 띄운다.
    auto host = UniquePtr<HostSettings>::TryMake(allocator_, allocator_);
    auto engine = UniquePtr<Engine>::TryMake(allocator_, allocator_);
    String assignment(allocator_);
    if (!host || !engine || !assignment.TryAppend("--set=asset.cooked_root=") ||
        !assignment.TryAppend(root)) {
        return fail("allocate", ErrorCode::OutOfMemory);
    }

    host_ = Move(host.Value());
    engine_ = Move(engine.Value());
    HostSettingsOptions boot;
    boot.modules = &modules;
    char engineDir[GalleryPathBytes] = {};
    if (auto found = FindEngineDirectory(Span<char>(engineDir)); found) {
        boot.engineDir = StringView(engineDir, found.Value());
    }

    const StringView arguments[] = {assignment.View()};
    if (auto initialized = host_->Initialize(boot); !initialized) {
        return fail("settings", initialized.Error());
    }

    if (auto applied = host_->ApplyCommandLine(Span<const StringView>(arguments)); !applied) {
        return fail("settings", applied.Error());
    }

    if (auto completed = host_->CompleteStartup(); !completed) {
        return fail("settings", completed.Error());
    }

    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    EngineConfig config;
    config.modules = &modules;
    config.maxFrames = 1;
    config.settings = &host_->Context();
    config.subsystems = Span<const EngineSubsystemType>(subsystems);
    hostPhase_ = platform::CurrentRunPhase();
    hostStage_ = platform::CurrentRunStage();
    hostPhaseSaved_ = true;
    auto started = engine_->Initialize(config);
    // 엔진이 Running "Engine.Ready"(실패면 Shutdown)로 바꾼 단계를 호스트 값으로 되돌린다 —
    // 갤러리 엔진은 UiDemo 실행 단계 안의 부속이다.
    RestoreRunPhase();
    if (!started) {
        return fail("engine", started.Error());
    }

    EngineAssetsSubsystem* assets = engine_->GetSubsystem<EngineAssetsSubsystem>();
    if (assets == nullptr) {
        return fail("assets", ErrorCode::NotFound);
    }

    if (auto reserved = leases_.TryEnsureCapacity(static_cast<usize>(GalleryMaterial::Count) + 1);
        !reserved) {
        return fail("allocate", reserved.Error());
    }

    // 머티리얼은 매니페스트 경로로 찾는다(Sandbox 시험 머티리얼과 같다).
    const CookedManifest& manifest = assets->Manifest();
    for (usize index = 0; index < static_cast<usize>(GalleryMaterial::Count); ++index) {
        AssetId id{};
        for (const CookedManifestEntry& entry : manifest.entries) {
            if (entry.pathHint.View() == GalleryMaterialPaths[index]) {
                id = entry.asset;
            }
        }

        if (id.IsNull()) {
            Log::Error(LogUiDemo, "Gallery material {Path} is not in the cook",
                       GalleryMaterialPaths[index]);
            return fail("manifest", ErrorCode::NotFound);
        }

        auto loaded = LoadMaterial(id);
        if (!loaded) {
            Log::Error(LogUiDemo, "Gallery material {Path} could not load",
                       GalleryMaterialPaths[index]);
            return fail("material", loaded.Error());
        }

        materials_[index] = loaded.Value();
    }

    // 엔진 기본 머티리얼(UI 번역 포함)을 렌더러의 대체 머티리얼로 둔다(b3 결정 — UiDemo 몫).
    auto fallback = LoadMaterial(EngineDefaultSurfaceMaterialId);
    if (!fallback) {
        return fail("default material", fallback.Error());
    }

    Array<UiTextureId> textures(allocator_);
    UiMaterialDesc desc;
    if (auto made = MakeGalleryMaterialDesc(*fallback.Value(), textures, desc); !made) {
        return fail("default material", made.Error());
    }

    auto id = renderer.CreateMaterial(desc);
    if (!id) {
        return fail("default material", id.Error());
    }

    renderer_ = &renderer;
    defaultMaterial_ = id.Value();
    if (auto set = renderer.SetDefaultMaterial(defaultMaterial_); !set) {
        return fail("default material", set.Error());
    }

    if (auto started = StartAssetBrushes(renderer, lane, device); !started) {
        return fail("asset brushes", started.Error());
    }

    loaded_ = true;
    return Result<void>::Success();
}

Result<const Material*> GalleryMaterials::LoadMaterial(AssetId id) noexcept {
    EngineAssetsSubsystem* assets = engine_->GetSubsystem<EngineAssetsSubsystem>();
    AssetManager& manager = assets->Manager();
    AssetRequest request;
    request.id = id;
    request.expectedType = GeneratedType<Material>::Id();
    auto lease = manager.LoadBlocking(request, LoadReason);
    if (!lease) {
        return Result<const Material*>::Failure(lease.Error());
    }

    if (auto kept = leases_.TryPushBack(Move(lease.Value())); !kept) {
        return Result<const Material*>::Failure(kept.Error());
    }

    const Material* found = nullptr;
    (void)manager.With(leases_.Last(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager.Registry();
        auto resolved = registry.Resolve<Material>(registry.OwnerAccess(), object);
        if (resolved) {
            auto value = resolved.Value().Get();
            found = value ? value.Value() : nullptr;
        }
    });
    return found != nullptr ? Result<const Material*>::Success(found)
                            : Result<const Material*>::Failure(ErrorCode::NotFound);
}

Result<SharedPtr<MaterialBrush>> GalleryMaterials::MakeBrush(GalleryMaterial which) noexcept {
    const Material* material = materials_[static_cast<uint32>(which)];
    if (!loaded_ || material == nullptr) {
        return Result<SharedPtr<MaterialBrush>>::Failure(ErrorCode::NotReady);
    }

    Array<UiTextureId> textures(allocator_);
    UiMaterialDesc desc;
    if (auto made = MakeGalleryMaterialDesc(*material, textures, desc); !made) {
        return Result<SharedPtr<MaterialBrush>>::Failure(made.Error());
    }

    return MaterialBrush::TryCreate(*renderer_, desc, allocator_);
}

const Material* GalleryMaterials::Find(GalleryMaterial which) const noexcept {
    return loaded_ && which < GalleryMaterial::Count ? materials_[static_cast<uint32>(which)]
                                                     : nullptr;
}

NamePool* GalleryMaterials::Names() noexcept {
    return loaded_ ? &engine_->Names() : nullptr;
}

Result<void> GalleryMaterials::KeepResident(GalleryAsset asset, TypeId type) noexcept {
    const uint32 index = static_cast<uint32>(asset);
    AssetRequest request;
    request.id = assets_[index];
    request.expectedType = type;
    auto lease =
        engine_->GetSubsystem<EngineAssetsSubsystem>()->Manager().LoadBlocking(request, LoadReason);
    if (!lease) {
        Log::Error(LogUiDemo, "Gallery asset {Path} could not load ({Error})",
                   GalleryAssetPaths[index], ErrorCodeName(lease.Error()));
        return Result<void>::Failure(lease.Error());
    }

    return leases_.TryPushBack(Move(lease.Value()));
}

Result<void> GalleryMaterials::StartAssetBrushes(LaneUiRenderer& renderer, render::RenderLane& lane,
                                                 const graphics::Device& device) noexcept {
    EngineAssetsSubsystem* assets = engine_->GetSubsystem<EngineAssetsSubsystem>();
    AssetManager& manager = assets->Manager();
    const CookedManifest& manifest = assets->Manifest();
    for (usize index = 0; index < static_cast<usize>(GalleryAsset::Count); ++index) {
        assets_[index] = FindByPath(manifest, GalleryAssetPaths[index]);
        if (assets_[index].IsNull()) {
            Log::Error(LogUiDemo, "Gallery asset {Path} is not in the cook",
                       GalleryAssetPaths[index]);
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    // 텍스처와 글꼴을 미리 상주시킨다 — 뒤의 요청이 상주 revive가 되어 IO를 시간으로 기다리지
    // 않는다(41.16절 10항, 머티리얼 M_UiProgress는 위에서 이미 쥐었다).
    if (auto kept = KeepResident(GalleryAsset::SampleTexture, GeneratedType<Texture2D>::Id());
        !kept) {
        return kept;
    }

    if (auto kept = KeepResident(GalleryAsset::GlassDropTexture, GeneratedType<Texture2D>::Id());
        !kept) {
        return kept;
    }

    if (auto kept = KeepResident(GalleryAsset::Font, GeneratedType<Font>::Id()); !kept) {
        return kept;
    }

    auto fonts = UniquePtr<UiAssetFonts>::TryMake(allocator_, allocator_, manager);
    if (!fonts) {
        return Result<void>::Failure(fonts.Error());
    }

    fonts_ = Move(fonts.Value());

    auto textures =
        UniquePtr<TextureRenderCache>::TryMake(allocator_, allocator_, manager, lane, device);
    if (!textures) {
        return Result<void>::Failure(textures.Error());
    }

    textureCache_ = Move(textures.Value());
    auto materials =
        UniquePtr<MaterialRenderCache>::TryMake(allocator_, allocator_, manager, *textureCache_);
    if (!materials) {
        return Result<void>::Failure(materials.Error());
    }

    materialCache_ = Move(materials.Value());
    auto brushes =
        UniquePtr<UiAssetBrushes>::TryMake(allocator_, allocator_, manager.Registry().Types(),
                                           manifest, *textureCache_, *materialCache_, renderer);
    if (!brushes) {
        return Result<void>::Failure(brushes.Error());
    }

    assetBrushes_ = Move(brushes.Value());
    lane_ = &lane;
    return Result<void>::Success();
}

UiAssetResolver* GalleryMaterials::AssetResolver() noexcept {
    return loaded_ ? assetBrushes_.Get() : nullptr;
}

UiAssetKey GalleryMaterials::AssetKey(GalleryAsset which) const noexcept {
    return loaded_ && which < GalleryAsset::Count
               ? UiAssetKey{assets_[static_cast<uint32>(which)].value}
               : UiAssetKey{};
}

Result<void> GalleryMaterials::AttachFonts(FontText& text) noexcept {
    if (!loaded_ || !fonts_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (fontText_ != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto added = text.AddFontSource(*fonts_);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    fontText_ = &text;
    fontSource_ = added.Value();
    return Result<void>::Success();
}

void GalleryMaterials::DetachFonts() noexcept {
    if (fontText_ != nullptr) {
        fontText_->RemoveFontSource(fontSource_);
    }

    fontText_ = nullptr;
    fontSource_ = UiFontSourceId::None;
}

bool GalleryMaterials::Tick(GalleryAssetWait wait) noexcept {
    if (!loaded_ || !assetBrushes_ || lane_ == nullptr) {
        return false;
    }

    // 41.16절 7·10항 순서다. 실패는 원인을 남기고 이번 걸음의 나머지를 계속한다(다음 Tick이 다시
    // 본다).
    AssetManager& manager = engine_->GetSubsystem<EngineAssetsSubsystem>()->Manager();
    if (auto pumped = manager.Pump(); !pumped) {
        Log::Error(LogUiDemo, "Gallery asset pump failed: {Error}", ErrorCodeName(pumped.Error()));
    }

    const bool loadingFonts = fonts_->Update();

    // 업로드 기다림은 결정적으로 끝내야 하는 SettleAssets만 한다. 배경 갱신은 기다리지 않는다 — UI
    // 스레드가 매 걸음 렌더 lane과 직렬화되지 않게, 늦은 통지는 다음 걸음이 받는다.
    if (wait == GalleryAssetWait::Uploads) {
        auto marker = lane_->PostMarker();
        auto reached =
            marker ? lane_->WaitMarker(marker.Value()) : Result<void>::Failure(marker.Error());
        if (!reached) {
            Log::Error(LogUiDemo, "Gallery asset uploads could not be waited for: {Error}",
                       ErrorCodeName(reached.Error()));
        }
    }

    // UI lane 통지의 유일한 소비자다(다른 소비자를 두면 통지를 나눠 받을 길이 먼저 있어야 한다).
    notices_.Clear();
    if (auto taken = lane_->Notices().TakeAll(notices_); !taken) {
        Log::Error(LogUiDemo, "Gallery render notices could not be taken: {Error}",
                   ErrorCodeName(taken.Error()));
    }

    (void)textureCache_->HandleNotices(notices_.View());
    (void)textureCache_->Update();
    // 장면 연결이 없어 새 판을 직접 바꾼다(Docs/Design/RenderTargetTexture 6.1절). 브러시가 새
    // 텍스처를 이은 뒤에 옛 것을 놓는다 — 두 일이 lane의 줄에 이 순서로 서고, 옛 것을 실은 프레임은
    // 그 앞에 있다.
    changedTextures_.Clear();
    changedTargets_.Clear();
    const uint32 replaced = textureCache_->PublishNext(changedTextures_, changedTargets_);
    (void)materialCache_->Update();
    const bool loading = assetBrushes_->Update();
    textureCache_->ReleaseRetired(replaced);
    RunSettledWaits();
    // 만들고 있는 새 판이 있으면 쉬지 않는다(통지를 받아야 바꾼다).
    return loading || loadingFonts || textureCache_->NextCount() != 0;
}

Result<void> GalleryMaterials::SettleAssets() noexcept {
    if (!loaded_) {
        return Result<void>::Success();
    }

    for (uint32 tick = 0; tick < MaxSettleTicks; ++tick) {
        if (!Tick(GalleryAssetWait::Uploads)) {
            return Result<void>::Success();
        }
    }

    Log::Error(LogUiDemo, "Gallery assets are still loading after {Ticks} ticks", MaxSettleTicks);
    return Result<void>::Failure(ErrorCode::NotReady);
}

Result<uint64> GalleryMaterials::WhenAssetSettled(UiAssetKey key, Delegate<void()>&& run) noexcept {
    if (!loaded_ || !assetBrushes_) {
        return Result<uint64>::Failure(ErrorCode::NotReady);
    }

    if (!run.IsBound() || key.IsNull()) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    SettledWait wait;
    wait.token = nextSettledToken_++;
    wait.key = key;
    wait.run = Move(run);
    const uint64 token = wait.token;
    if (auto added = settledWaits_.TryPushBack(Move(wait)); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    return Result<uint64>::Success(token);
}

void GalleryMaterials::CancelWhenAssetSettled(uint64 token) noexcept {
    for (usize index = 0; index < settledWaits_.Size(); ++index) {
        if (settledWaits_[index].token == token) {
            (void)settledWaits_.TryRemoveAt(index);
            return;
        }
    }
}

void GalleryMaterials::RunSettledWaits() noexcept {
    if (settledWaits_.IsEmpty()) {
        return;
    }

    // 준비된 것을 먼저 모두 떼어 낸 뒤 부른다(callback이 다시 등록·취소해도 순회가 깨지지 않고,
    // 이번 걸음에 다시 등록한 것은 다음 Tick에 본다).
    Array<Delegate<void()>> ready(allocator_);
    usize index = 0;
    while (index < settledWaits_.Size()) {
        const UiAssetState state = assetBrushes_->Find(settledWaits_[index].key);
        // lease 없는 키(NotFound — 아직 화면에 없음)는 기다린다.
        const bool settled =
            state.status == UiAssetStatus::Ready ||
            (state.status == UiAssetStatus::Failed && state.error != ErrorCode::NotFound);
        if (!settled) {
            ++index;
            continue;
        }

        if (auto kept = ready.TryPushBack(Move(settledWaits_[index].run)); !kept) {
            // 이것부터는 남겨 두고 다음 Tick에 다시 본다(run은 옮겨지지 않았다). 이미 떼어 낸 것은
            // 아래에서 부른다.
            Log::Error(LogUiDemo, "Gallery asset callbacks could not be queued: {Error}",
                       ErrorCodeName(kept.Error()));
            break;
        }

        (void)settledWaits_.TryRemoveAt(index);
    }

    for (const Delegate<void()>& run : ready) {
        run.Execute();
    }
}

} // namespace rocks::ui::gallery
