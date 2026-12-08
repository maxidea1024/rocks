#include "GalleryMaterials.h"

#include "../DemoLog.h"

#include <AssetRuntime/CookedManifest.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <HostConfig/HostSettings.h>
#include <Material/EngineMaterialIds.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>

namespace rocks::ui::gallery {

namespace {

// 엔진 폴더에서 갤러리 콘텐츠 쿠킹 폴더까지다(뒤에 실행 프로파일).
constexpr char GalleryContentFromEngine[] = "/../Programs/UiDemo/GalleryContent/Saved/Cooked/";
constexpr usize GalleryPathBytes = 4096;

// 갤러리 머티리얼 경로다(GalleryMaterial 순 — 매니페스트 pathHint).
constexpr StringView GalleryMaterialPaths[] = {"/Game/Materials/M_UiTimeGradient",
                                               "/Game/Materials/M_UiProgress",
                                               "/Game/Materials/M_UiRetainerRipple"};
static_assert(sizeof(GalleryMaterialPaths) / sizeof(GalleryMaterialPaths[0]) ==
                  static_cast<usize>(GalleryMaterial::Count),
              "Every gallery material needs a content path");

constexpr char LoadReason[] = "UiDemoGalleryMaterials";

} // namespace

Result<void> MakeGalleryMaterialDesc(const Material& material, Array<UiTextureId>& textures,
                                     UiMaterialDesc& desc) noexcept {
    textures.Clear();
    if (auto reserved = textures.TryEnsureCapacity(material.referencedTextures.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < material.referencedTextures.Size(); ++index) {
        (void)textures.TryPushBack(NoUiTexture);
    }

    desc = {};
    desc.parameters = material.parameters.View();
    desc.artifacts = material.artifacts.View();
    desc.formatArtifacts = material.formatArtifacts.View();
    desc.referencedTextureCount = static_cast<uint32>(material.referencedTextures.Size());
    desc.parameterCollectionCount = static_cast<uint32>(material.parameterCollections.Size());
    desc.textures = textures.View();
    return Result<void>::Success();
}

GalleryMaterials::GalleryMaterials(Allocator& allocator) noexcept
    : allocator_(allocator), leases_(allocator) {
}

GalleryMaterials::~GalleryMaterials() noexcept {
    Release();
}

void GalleryMaterials::Release() noexcept {
    loaded_ = false;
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
        engine_.Reset();
    }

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
                                    UiRenderer& renderer) noexcept {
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

} // namespace rocks::ui::gallery
