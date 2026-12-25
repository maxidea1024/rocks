#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <RenderBase/Tests/RecordingDevice.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// 렌더 머티리얼 캐시 시험이다(Docs/Design/Renderer 32.6.12절 RS9b1b4a — subsurface profile 표).
// 쿠킹 SubsurfaceProfile·Material·MaterialInstance 패키지를 손으로 돌리는 로더 위의 AssetManager로
// 읽고 캐시가 Ready로 만든 정보를 본다. 순서는 시험이 정한다(Settle — 시간에 기대지 않는다).
using namespace rocks;
using namespace rocks::asset_test;
using rocks::render::testing::RecordingDevice;

namespace material_render_cache_tests_file {

// 에셋 id다(매니페스트는 AssetId 오름차순 — 더하는 순서도 이 순서다).
constexpr uint64 ProfileA = 0x51;
constexpr uint64 ProfileB = 0x52;
constexpr uint64 ToonA = 0x53;
constexpr uint64 ToonB = 0x54;
constexpr uint64 RootMaterial = 0x61;
constexpr uint64 BrokenMaterial = 0x62;
constexpr uint64 OverrideInstance = 0x63;
constexpr uint64 PostMaterial = 0x64;
constexpr uint64 PostInstance = 0x65;
// SVT 시험의 에셋이다(같은 순서 규칙).
constexpr uint64 VolumeA = 0x71;
constexpr uint64 VolumeB = 0x72;
constexpr uint64 VolumeMaterial = 0x81;
constexpr uint64 VolumeInstance = 0x82;
constexpr Guid VolumeParameterId{0x83, 1};
// profile마다 다른 평균 자유 경로 거리다(값 복사 확인).
constexpr float DistanceA = 0.25f;
constexpr float DistanceB = 0.75f;
// toon profile마다 다른 그림자 소멸 계수다.
constexpr float ExtinctionA = 3.0f;
constexpr float ExtinctionB = 7.0f;
// Update 돌기 상한이다(읽기·풀기가 몇 바퀴 안에 끝난다).
constexpr uint32 MaxRounds = 16;

// 만든 대표 객체다(머티리얼·인스턴스가 참조한다).
struct MadeHandle {
    uint64 id = 0;
    ObjectHandle handle{};
};

// 쿠킹 장면·로더·AssetManager·렌더 lane·텍스처·머티리얼 캐시다. 닫는 순서: 머티리얼 캐시 →
// 텍스처 캐시 → AssetManager → lane.
struct MaterialCacheRig {
    MaterialCacheRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), packages(allocator), handles(allocator),
          io(allocator), worker(allocator), device(allocator), lane(allocator, device) {
        ready = RegisterTextureTypes(modules).IsOk() && RegisterMaterialTypes(modules).IsOk() &&
                names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        constexpr uint64 SourceContextHigh = 0x4d52434143484553ull;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{SourceContextHigh, 1}, options);
        if (made) {
            source = Move(made.Value());
        }

        ready = ready && source.Get() != nullptr;
    }

    ~MaterialCacheRig() noexcept {
        Close();
        handles.Clear();
        packages.Clear();
        source.Reset();
        CHECK(modules.Unregister());
    }

    // 패키지를 쿠킹 byte로 쓰고 매니페스트·IO에 더한다(패키지는 장면이 끝날 때까지 쥔다).
    bool Publish(uint64 id, RootRef<Package>&& package, ObjectHandle asset) noexcept {
        Array<uint8> file = Write(allocator, *source, package.Handle(), CookedOptions());
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (!added || !FillLoaderEntry(allocator, *added.Value(), file, id)) {
            return false;
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        return LoaderPackagePath(path, root, id, added.Value()->packageHash) &&
               copy.TryAssign(path.View()) && paths.TryPushBack(Move(copy)) &&
               files.TryPushBack(Move(file)) && packages.TryPushBack(Move(package)) &&
               handles.TryPushBack({id, asset}).IsOk();
    }

    ObjectHandle HandleOf(uint64 id) const noexcept {
        for (const MadeHandle& made : handles) {
            if (made.id == id) {
                return made.handle;
            }
        }

        return ObjectHandle{};
    }

    bool AddProfile(uint64 id, float distance) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle profile = Make<SubsurfaceProfile>(
            registry, GeneratedType<SubsurfaceProfile>::Id(), package.Value().Handle(), "");
        const bool filled =
            WithBorrow<SubsurfaceProfile>(registry, profile, [&](SubsurfaceProfile& value) {
                value.settings.meanFreePathDistance = distance;
                return true;
            });
        return filled && Publish(id, Move(package.Value()), profile);
    }

    bool AddToonProfile(uint64 id, float extinction) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle profile = Make<ToonProfile>(registry, GeneratedType<ToonProfile>::Id(),
                                                       package.Value().Handle(), "");
        const bool filled = WithBorrow<ToonProfile>(registry, profile, [&](ToonProfile& value) {
            value.shadowExtinction = extinction;
            return value.TrySetDefaultRamps().IsOk();
        });
        return filled && Publish(id, Move(package.Value()), profile);
    }

    // toon profile 칸 slots(0이면 null 칸)를 가진 머티리얼 패키지다.
    bool AddToonMaterial(uint64 id, const uint64 (&slots)[2]) noexcept {
        return AddProfileMaterial(
            id, slots, [](Material& value) noexcept -> auto& { return value.toonProfiles; });
    }

    // profile 칸 slots(0이면 null 칸)를 가진 머티리얼 패키지다.
    bool AddMaterial(uint64 id, const uint64 (&slots)[2]) noexcept {
        return AddProfileMaterial(
            id, slots, [](Material& value) noexcept -> auto& { return value.subsurfaceProfiles; });
    }

    template <class Slots>
    bool AddProfileMaterial(uint64 id, const uint64 (&slots)[2], Slots&& slotsOf) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle material =
            Make<Material>(registry, GeneratedType<Material>::Id(), package.Value().Handle(), "");
        const bool linked = WithBorrow<Material>(registry, material, [&](Material& value) {
            for (const uint64 slot : slots) {
                const ObjectHandle target = slot == 0 ? ObjectHandle{} : HandleOf(slot);
                if (!registry.AddReference(access, material, slotsOf(value), target)) {
                    return false;
                }
            }

            return true;
        });
        return linked && Publish(id, Move(package.Value()), material);
    }

    // parent의 인스턴스 패키지다(profile override = profile).
    bool AddOverrideInstance(uint64 id, uint64 parent, uint64 profile) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle instance = Make<MaterialInstance>(
            registry, GeneratedType<MaterialInstance>::Id(), package.Value().Handle(), "");
        const bool linked =
            WithBorrow<MaterialInstance>(registry, instance, [&](MaterialInstance& value) {
                value.overrideSubsurfaceProfile = true;
                return registry.SetReference(access, instance, value.parent, HandleOf(parent))
                           .IsOk() &&
                       registry
                           .SetReference(access, instance, value.subsurfaceProfileOverride,
                                         HandleOf(profile))
                           .IsOk();
            });
        return linked && Publish(id, Move(package.Value()), instance);
    }

    // parent의 인스턴스 패키지다(toon profile override = profile).
    bool AddToonOverrideInstance(uint64 id, uint64 parent, uint64 profile) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle instance = Make<MaterialInstance>(
            registry, GeneratedType<MaterialInstance>::Id(), package.Value().Handle(), "");
        const bool linked =
            WithBorrow<MaterialInstance>(registry, instance, [&](MaterialInstance& value) {
                value.overrideToonProfile = true;
                return registry.SetReference(access, instance, value.parent, HandleOf(parent))
                           .IsOk() &&
                       registry
                           .SetReference(access, instance, value.toonProfileOverride,
                                         HandleOf(profile))
                           .IsOk();
            });
        return linked && Publish(id, Move(package.Value()), instance);
    }

    // PostProcess 영역 머티리얼(파라미터 하나 — 값 base)과, 값·자리·priority·사용자 텍스처 이름을
    // 바꾼 그 인스턴스 패키지다.
    bool AddPostMaterials(double base, float own) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto heat = names.TryIntern("Heat");
        auto cold = names.TryIntern("Cold");
        auto package = NewPackage(registry, access, FixedId(PostMaterial), PackageKind::Cooked);
        auto instancePackage =
            NewPackage(registry, access, FixedId(PostInstance), PackageKind::Cooked);
        if (!heat || !cold || !package || !instancePackage) {
            return false;
        }

        const Guid parameterId{0x4d5243504f5354ull, 1};
        const ObjectHandle material =
            Make<Material>(registry, GeneratedType<Material>::Id(), package.Value().Handle(), "");
        const ObjectHandle instance = Make<MaterialInstance>(
            registry, GeneratedType<MaterialInstance>::Id(), instancePackage.Value().Handle(), "");
        const bool filled =
            WithBorrow<Material>(registry, material,
                                 [&](Material& value) {
                                     value.traits.domain = MaterialDomain::PostProcess;
                                     value.traits.postProcess.location =
                                         material::BlendableLocation::SceneColorBeforeBloom;
                                     material::MaterialParameterInfo parameter(allocator);
                                     parameter.key.parameterId = parameterId;
                                     parameter.defaults[0] = base;
                                     return value.parameters.TryPushBack(Move(parameter)).IsOk();
                                 }) &&
            WithBorrow<MaterialInstance>(registry, instance, [&](MaterialInstance& value) {
                material::ScalarParameterOverride scalar(allocator);
                scalar.key.parameterId = parameterId;
                scalar.value = own;
                value.traitOverrides.blendableLocation =
                    material::BlendableLocation::SceneColorAfterDepthOfField;
                value.traitOverrides.blendablePriority = 7;
                return value.scalarOverrides.TryPushBack(Move(scalar)).IsOk() &&
                       value.userSceneTextureOverrides.TryPushBack({heat.Value(), cold.Value()})
                           .IsOk() &&
                       registry.SetReference(access, instance, value.parent, material).IsOk();
            });
        return filled && Publish(PostMaterial, Move(package.Value()), material) &&
               Publish(PostInstance, Move(instancePackage.Value()), instance);
    }

    // 프레임 없는 SVT 패키지다(머티리얼 캐시는 에셋 id만 본다).
    bool AddVolume(uint64 id) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle volume = Make<StaticSparseVolumeTexture>(
            registry, GeneratedType<StaticSparseVolumeTexture>::Id(), package.Value().Handle(), "");
        return !volume.IsNull() && Publish(id, Move(package.Value()), volume);
    }

    static void SetVolumeKey(material::ParameterKey& key, uint64 owner) noexcept {
        key.ownerAssetId = FixedId(owner);
        key.parameterId = VolumeParameterId;
    }

    // SVT 표 하나(volume)와 그것을 기본값으로 갖는 SVT 파라미터 하나인 머티리얼 패키지다.
    bool AddVolumeMaterial(uint64 id, uint64 volume) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle material =
            Make<Material>(registry, GeneratedType<Material>::Id(), package.Value().Handle(), "");
        const bool linked = WithBorrow<Material>(registry, material, [&](Material& value) {
            material::MaterialParameterInfo info(value.parameters.GetAllocator());
            SetVolumeKey(info.key, id);
            info.type = material::MaterialParameterType::SparseVolumeTexture;
            info.texture = 0;
            return registry
                       .AddReference(access, material, value.referencedSparseVolumeTextures,
                                     HandleOf(volume))
                       .IsOk() &&
                   value.parameters.TryPushBack(Move(info)).IsOk();
        });
        return linked && Publish(id, Move(package.Value()), material);
    }

    // parent의 SVT 파라미터를 volume으로 바꾼 인스턴스 패키지다.
    bool AddVolumeInstance(uint64 id, uint64 parent, uint64 volume) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle instance = Make<MaterialInstance>(
            registry, GeneratedType<MaterialInstance>::Id(), package.Value().Handle(), "");
        const bool linked =
            WithBorrow<MaterialInstance>(registry, instance, [&](MaterialInstance& value) {
                auto& overrides = value.sparseVolumeTextureOverrides;
                auto index = registry.AddElement(access, instance, overrides);
                if (!index) {
                    return false;
                }

                SetVolumeKey(overrides[index.Value()].key, parent);
                return registry.SetReference(access, instance, value.parent, HandleOf(parent))
                           .IsOk() &&
                       registry
                           .SetElementReference(access, instance, overrides, index.Value(),
                                                overrides[index.Value()].value, HandleOf(volume))
                           .IsOk();
            });
        return linked && Publish(id, Move(package.Value()), instance);
    }

    // 매니페스트를 검증하고 AssetManager·lane·캐시를 시작한다.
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

        constexpr uint64 ManagerContextHigh = 0x4d52434d4752ull;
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
        auto textureCache =
            UniquePtr<TextureRenderCache>::TryMake(allocator, allocator, *manager, lane, device);
        if (!textureCache) {
            return false;
        }

        textures = Move(textureCache.Value());
        auto materialCache =
            UniquePtr<MaterialRenderCache>::TryMake(allocator, allocator, *manager, *textures);
        if (!materialCache) {
            return false;
        }

        materials = Move(materialCache.Value());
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

    // material이 Loading을 벗어날 때까지 읽고 캐시를 돌린다(상한 MaxRounds).
    bool Run(AssetId material, MaterialRenderInfo& out) noexcept {
        for (uint32 round = 0; round < MaxRounds; ++round) {
            if (!Settle()) {
                return false;
            }

            (void)textures->Update();
            (void)materials->Update();
            if (materials->Find(material, out) && out.state != MaterialRenderState::Loading &&
                out.state != MaterialRenderState::WaitingTextures) {
                return true;
            }
        }

        return false;
    }

    // 닫는 순서(위 주석)다. 두 번째 호출은 무동작이다.
    void Close() noexcept {
        if (materials) {
            materials->Shutdown();
        }

        if (textures) {
            textures->Shutdown();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }

        materials.Reset();
        textures.Reset();
        manager.Reset();
        if (laneStarted) {
            laneStarted = false;
            CHECK(lane.Shutdown());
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
    Array<RootRef<Package>> packages;
    Array<MadeHandle> handles;
    StringView root = "cooked";
    TestPackageIo io;
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    RecordingDevice device;
    render::RenderLane lane;
    bool laneStarted = false;
    UniquePtr<TextureRenderCache> textures;
    UniquePtr<MaterialRenderCache> materials;
    bool ready = false;
};

// profile 머티리얼이 Ready가 되면 정보에 칸 에셋·값(같은 순서)이 실리고 desc는 칸 수만 갖는다
// (렌더러 id는 장면 연결이 채운다). override 인스턴스는 칸이 부모 그대로이고 override가 실린다.
// null 칸 머티리얼은 Failed이고 profile 정보가 비어 있다.
TEST(WorldIntegration_MaterialRenderCacheSubsurfaceProfiles) {
    MaterialCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddProfile(ProfileA, DistanceA));
    REQUIRE(rig.AddProfile(ProfileB, DistanceB));
    const uint64 rootSlots[2] = {ProfileA, ProfileB};
    const uint64 brokenSlots[2] = {ProfileA, 0};
    REQUIRE(rig.AddMaterial(RootMaterial, rootSlots));
    REQUIRE(rig.AddMaterial(BrokenMaterial, brokenSlots));
    REQUIRE(rig.AddOverrideInstance(OverrideInstance, RootMaterial, ProfileB));
    REQUIRE(rig.Start());

    REQUIRE(rig.materials->Acquire(FixedId(RootMaterial)));
    MaterialRenderInfo root;
    REQUIRE(rig.Run(FixedId(RootMaterial), root));
    REQUIRE(root.state == MaterialRenderState::Ready);
    REQUIRE(root.desc != nullptr);
    CHECK(root.desc->subsurfaceProfileCount == 2);
    CHECK(root.desc->subsurfaceProfiles.IsEmpty());
    REQUIRE(root.subsurfaceProfileAssets.Size() == 2 && root.subsurfaceProfileSettings.Size() == 2);
    CHECK(root.subsurfaceProfileAssets[0] == FixedId(ProfileA));
    CHECK(root.subsurfaceProfileAssets[1] == FixedId(ProfileB));
    CHECK(root.subsurfaceProfileSettings[0].meanFreePathDistance == DistanceA);
    CHECK(root.subsurfaceProfileSettings[1].meanFreePathDistance == DistanceB);
    CHECK(root.subsurfaceProfileOverride.IsNull());
    CHECK(root.subsurfaceProfileOverrideSettings == nullptr);

    REQUIRE(rig.materials->Acquire(FixedId(OverrideInstance)));
    MaterialRenderInfo instance;
    REQUIRE(rig.Run(FixedId(OverrideInstance), instance));
    REQUIRE(instance.state == MaterialRenderState::Ready);
    CHECK(instance.desc->subsurfaceProfileCount == 2);
    REQUIRE(instance.subsurfaceProfileAssets.Size() == 2);
    CHECK(instance.subsurfaceProfileAssets[0] == FixedId(ProfileA));
    CHECK(instance.subsurfaceProfileOverride == FixedId(ProfileB));
    REQUIRE(instance.subsurfaceProfileOverrideSettings != nullptr);
    CHECK(instance.subsurfaceProfileOverrideSettings->meanFreePathDistance == DistanceB);

    REQUIRE(rig.materials->Acquire(FixedId(BrokenMaterial)));
    MaterialRenderInfo broken;
    REQUIRE(rig.Run(FixedId(BrokenMaterial), broken));
    CHECK(broken.state == MaterialRenderState::Failed);
    CHECK(broken.error == ErrorCode::NotFound);
    CHECK(broken.desc == nullptr);
    CHECK(broken.subsurfaceProfileAssets.IsEmpty() && broken.subsurfaceProfileSettings.IsEmpty());
    CHECK(broken.subsurfaceProfileOverride.IsNull());

    CHECK(rig.materials->Release(FixedId(RootMaterial)));
    CHECK(rig.materials->Release(FixedId(OverrideInstance)));
    CHECK(rig.materials->Release(FixedId(BrokenMaterial)));
}

// toon profile 머티리얼도 같은 규칙이다(Docs/Design/ToonShading 5절): 정보에 칸 에셋과 값이 실리고
// desc는 칸 수만 갖는다. null 칸 머티리얼은 Failed다.
TEST(WorldIntegration_MaterialRenderCacheToonProfiles) {
    MaterialCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddToonProfile(ToonA, ExtinctionA));
    REQUIRE(rig.AddToonProfile(ToonB, ExtinctionB));
    const uint64 rootSlots[2] = {ToonA, ToonB};
    const uint64 brokenSlots[2] = {ToonA, 0};
    REQUIRE(rig.AddToonMaterial(RootMaterial, rootSlots));
    REQUIRE(rig.AddToonMaterial(BrokenMaterial, brokenSlots));
    REQUIRE(rig.AddToonOverrideInstance(OverrideInstance, RootMaterial, ToonB));
    REQUIRE(rig.Start());

    REQUIRE(rig.materials->Acquire(FixedId(RootMaterial)));
    MaterialRenderInfo root;
    REQUIRE(rig.Run(FixedId(RootMaterial), root));
    REQUIRE(root.state == MaterialRenderState::Ready);
    REQUIRE(root.desc != nullptr);
    CHECK(root.desc->toonProfileCount == 2);
    CHECK(root.desc->toonProfiles.IsEmpty());
    CHECK(root.desc->subsurfaceProfileCount == 0);
    REQUIRE(root.toonProfileAssets.Size() == 2 && root.toonProfiles.Size() == 2);
    CHECK(root.toonProfileAssets[0] == FixedId(ToonA));
    CHECK(root.toonProfileAssets[1] == FixedId(ToonB));
    REQUIRE(root.toonProfiles[0] && root.toonProfiles[1]);
    CHECK(root.toonProfiles[0]->settings.shadowExtinction == ExtinctionA);
    CHECK(root.toonProfiles[1]->settings.shadowExtinction == ExtinctionB);
    CHECK(root.toonProfiles[0]->Desc().ramp.Size() == render::RenderToonRampSamples);
    CHECK(root.toonProfileOverride.IsNull());
    CHECK(root.toonProfileOverrideData == nullptr);

    REQUIRE(rig.materials->Acquire(FixedId(OverrideInstance)));
    MaterialRenderInfo instance;
    REQUIRE(rig.Run(FixedId(OverrideInstance), instance));
    REQUIRE(instance.state == MaterialRenderState::Ready);
    CHECK(instance.desc->toonProfileCount == 2);
    CHECK(instance.toonProfileOverride == FixedId(ToonB));
    REQUIRE(instance.toonProfileOverrideData != nullptr && *instance.toonProfileOverrideData);
    CHECK((*instance.toonProfileOverrideData)->settings.shadowExtinction == ExtinctionB);

    REQUIRE(rig.materials->Acquire(FixedId(BrokenMaterial)));
    MaterialRenderInfo broken;
    REQUIRE(rig.Run(FixedId(BrokenMaterial), broken));
    CHECK(broken.state == MaterialRenderState::Failed);
    CHECK(broken.error == ErrorCode::NotFound);
    CHECK(broken.toonProfileAssets.IsEmpty() && broken.toonProfiles.IsEmpty());

    CHECK(rig.materials->Release(FixedId(RootMaterial)));
    CHECK(rig.materials->Release(FixedId(OverrideInstance)));
    CHECK(rig.materials->Release(FixedId(BrokenMaterial)));
}

// PostProcess 영역 머티리얼은 사슬로 푼 후처리 속성과 이름 바꾸기, 섞기에 쓸 기반 값을
// 준다(Renderer 51.9.7절 PP6d). 다른 영역은 비어 있다.
TEST(WorldIntegration_MaterialRenderCachePostProcess) {
    constexpr double Base = 0.25;
    constexpr float Own = 3.0f;
    MaterialCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddProfile(ProfileA, DistanceA));
    REQUIRE(rig.AddProfile(ProfileB, DistanceB));
    const uint64 slots[2] = {ProfileA, ProfileB};
    REQUIRE(rig.AddMaterial(RootMaterial, slots));
    REQUIRE(rig.AddPostMaterials(Base, Own));
    REQUIRE(rig.Start());

    const uint64 ids[] = {RootMaterial, PostMaterial, PostInstance};
    MaterialRenderInfo infos[3];
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(rig.materials->Acquire(FixedId(ids[index])));
        REQUIRE(rig.Run(FixedId(ids[index]), infos[index]));
        REQUIRE(infos[index].state == MaterialRenderState::Ready && infos[index].desc != nullptr);
    }

    CHECK(infos[0].desc->postProcess == nullptr && infos[0].baseValues.IsEmpty());
    const MaterialRenderInfo& post = infos[1];
    REQUIRE(post.desc->postProcess != nullptr);
    CHECK(post.desc->postProcess->location == material::BlendableLocation::SceneColorBeforeBloom);
    CHECK(post.desc->userSceneTextureOverrides.IsEmpty());
    CHECK(!post.desc->sceneColorTextureName.IsNone());
    CHECK(!post.isInstance && post.rootMaterial == FixedId(PostMaterial));
    REQUIRE(post.baseValues.Size() == 1 && post.baseValues[0].x == Base);

    const MaterialRenderInfo& instance = infos[2];
    REQUIRE(instance.desc->postProcess != nullptr);
    CHECK(instance.desc->postProcess->location ==
              material::BlendableLocation::SceneColorAfterDepthOfField &&
          instance.desc->postProcess->priority == 7);
    REQUIRE(instance.desc->userSceneTextureOverrides.Size() == 1);
    CHECK(!instance.desc->userSceneTextureOverrides[0].value.IsNone());
    CHECK(instance.isInstance && instance.rootMaterial == FixedId(PostMaterial));
    REQUIRE(instance.desc->parameters.Size() == 1 && instance.baseValues.Size() == 1);
    CHECK(instance.desc->parameters[0].defaults[0] == static_cast<double>(Own));
    CHECK(instance.baseValues[0].x == Base);
    for (const uint64 id : ids) {
        CHECK(rig.materials->Release(FixedId(id)));
    }
}

// SVT 머티리얼은 SVT를 기다리지 않고 Ready가 되며 정보에 SVT 표 칸마다 에셋 id가 실린다. desc는
// 수만 갖고 렌더러 id는 비어 있다(장면 연결이 채운다 — MaterialSystem 6.14절 8항). 인스턴스
// override는 표 뒤에 붙고 파라미터 번호가 그 칸이다. 텍스처 칸은 없다.
TEST(WorldIntegration_MaterialRenderCacheSparseVolumeTextures) {
    MaterialCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddVolume(VolumeA));
    REQUIRE(rig.AddVolume(VolumeB));
    REQUIRE(rig.AddVolumeMaterial(VolumeMaterial, VolumeA));
    REQUIRE(rig.AddVolumeInstance(VolumeInstance, VolumeMaterial, VolumeB));
    REQUIRE(rig.Start());

    REQUIRE(rig.materials->Acquire(FixedId(VolumeMaterial)));
    MaterialRenderInfo root;
    REQUIRE(rig.Run(FixedId(VolumeMaterial), root));
    REQUIRE(root.state == MaterialRenderState::Ready);
    REQUIRE(root.desc != nullptr);
    CHECK(root.desc->referencedSparseVolumeTextureCount == 1);
    CHECK(root.desc->sparseVolumeTextures.IsEmpty());
    CHECK(root.desc->referencedTextureCount == 0);
    REQUIRE(root.sparseVolumeTextureAssets.Size() == 1);
    CHECK(root.sparseVolumeTextureAssets[0] == FixedId(VolumeA));
    REQUIRE(root.desc->parameters.Size() == 1);
    CHECK(root.desc->parameters[0].texture == 0);

    REQUIRE(rig.materials->Acquire(FixedId(VolumeInstance)));
    MaterialRenderInfo instance;
    REQUIRE(rig.Run(FixedId(VolumeInstance), instance));
    REQUIRE(instance.state == MaterialRenderState::Ready);
    CHECK(instance.desc->referencedSparseVolumeTextureCount == 2);
    REQUIRE(instance.sparseVolumeTextureAssets.Size() == 2);
    CHECK(instance.sparseVolumeTextureAssets[0] == FixedId(VolumeA));
    CHECK(instance.sparseVolumeTextureAssets[1] == FixedId(VolumeB));
    REQUIRE(instance.desc->parameters.Size() == 1);
    CHECK(instance.desc->parameters[0].texture == 1);

    CHECK(rig.materials->Release(FixedId(VolumeInstance)));
    CHECK(rig.materials->Release(FixedId(VolumeMaterial)));
}

} // namespace material_render_cache_tests_file
