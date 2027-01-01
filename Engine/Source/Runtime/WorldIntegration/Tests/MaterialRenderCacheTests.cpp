#include "../../RenderBase/Tests/LogErrorCapture.h"
#include "TextureRenderCacheTestSupport.h"

#include <MaterialSchema/MaterialCollectionValues.h>
#include <AssetRuntime/Tests/CookedSidecarTestSupport.h>
#include <AssetRuntime/Tests/SavedEntriesPreparer.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// 렌더 머티리얼 캐시 시험이다(Docs/Design/Renderer 32.6.12절 RS9b1b4a — subsurface profile 표).
// 쿠킹 SubsurfaceProfile·Material·MaterialInstance 패키지를 손으로 돌리는 로더 위의 AssetManager로
// 읽고 캐시가 Ready로 만든 정보를 본다. 순서는 시험이 정한다(Settle — 시간에 기대지 않는다).
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::texture_cache_test;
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
constexpr uint64 MaskedMaterial = 0x66;
constexpr uint64 MaskedInstance = 0x67;
constexpr uint64 TranslucentMaterial = 0x68;
constexpr Guid PostParameter{0x4d5243504f5354ull, 1};
// SVT 시험의 에셋이다(같은 순서 규칙).
constexpr uint64 VolumeA = 0x71;
constexpr uint64 VolumeB = 0x72;
constexpr uint64 VolumeMaterial = 0x81;
constexpr uint64 VolumeInstance = 0x82;
constexpr uint64 GroundA = 0x73;
constexpr uint64 GroundB = 0x74;
constexpr uint64 GroundMaterial = 0x83;
constexpr uint64 GroundInstance = 0x84;
constexpr uint64 CollectionA = 0x75;
constexpr uint64 CollectionB = 0x76;
constexpr uint64 CollectionMaterial = 0x85;
constexpr uint64 CollectionInstance = 0x86;
constexpr Guid VolumeParameterId{0x83, 1};
// 물리 재질 출력 시험의 에셋이다(같은 순서 규칙).
constexpr uint64 PhysicalSoil = 0x75;
constexpr uint64 PhysicalRock = 0x76;
constexpr uint64 PhysicalOutputMaterial = 0x85;
constexpr uint64 PhysicalOutputInstance = 0x86;
constexpr uint64 BrokenPhysicalMaterial = 0x87;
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

// 시험 머티리얼의 셰이더가 읽는 텍스처 slot 하나다.
struct TestSlot {
    // 몇 번째 셰이더(artifact)인가다. 0부터 빈 번호 없이 준다.
    uint32 artifact = 0;
    // 머티리얼의 텍스처 표 번호다.
    uint32 texture = 0;
    bool wholeResident = false;
};

// AddTraitMaterial이 특성이 기본값인 셰이더 형식을 어디에 더하는가다.
enum class PlainArtifact : uint8 {
    None,
    Before,
    After
};

// 쿠킹 장면·로더·AssetManager·렌더 lane·텍스처·머티리얼 캐시다. 닫는 순서: 머티리얼 캐시 →
// 텍스처 캐시 → AssetManager → lane.
struct MaterialCacheRig {
    MaterialCacheRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), packages(allocator), handles(allocator),
          payload(allocator), preparer(allocator), io(allocator), worker(allocator),
          device(allocator), lane(allocator, device) {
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

        EnableTextureUploads(device);
        ready = ready && source.Get() != nullptr && payload.Fill();
    }

    ~MaterialCacheRig() noexcept {
        Close();
        handles.Clear();
        packages.Clear();
        source.Reset();
        CHECK(modules.Unregister());
    }

    // 패키지를 쿠킹 byte로 쓰고 매니페스트·IO에 더한다(패키지는 장면이 끝날 때까지 쥔다).
    // bulk는 bulk ref가 있는 패키지의 원천이다.
    bool Publish(uint64 id, RootRef<Package>&& package, ObjectHandle asset,
                 TestBulkSource* bulk = nullptr) noexcept {
        PackageWriteOptions options = CookedOptions();
        options.bulkSource = bulk;
        auto sidecar = sidecars.TryEmplaceBack(allocator);
        if (!sidecar) {
            return false;
        }

        options.sidecar = &sidecar.Value()->sink;
        Array<uint8> file = Write(allocator, *source, package.Handle(), options);
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (!added || !FillLoaderEntry(allocator, *added.Value(), file, id) ||
            !sidecar.Value()->Fill(root, id, *added.Value())) {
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

    bool AddTexture(const TextureNode& node) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(node.id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle texture =
            Make<Texture2D>(registry, GeneratedType<Texture2D>::Id(), package.Value().Handle(), "");
        TestBulkSource bulk;
        const bool filled = WithBorrow<Texture2D>(registry, texture, [&](Texture2D& value) {
            return FillTexture(value, node, payload, bulk);
        });
        return filled && Publish(node.id, Move(package.Value()), texture, &bulk);
    }

    bool AddRenderTarget(const RenderTargetNode& node) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(node.id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle texture = Make<RenderTargetTexture2D>(
            registry, GeneratedType<RenderTargetTexture2D>::Id(), package.Value().Handle(), "");
        const bool filled =
            WithBorrow<RenderTargetTexture2D>(registry, texture, [&](RenderTargetTexture2D& value) {
                FillRenderTarget(value, node);
                return true;
            });
        return filled && Publish(node.id, Move(package.Value()), texture);
    }

    // 텍스처 표가 textures인 머티리얼 패키지다.
    bool AddTextureMaterial(uint64 id, std::initializer_list<uint64> slots) noexcept {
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
                if (!registry.AddReference(access, material, value.referencedTextures,
                                           HandleOf(slot))) {
                    return false;
                }
            }

            return true;
        });
        return linked && Publish(id, Move(package.Value()), material);
    }

    // 텍스처 표가 textures이고 셰이더가 slots를 읽는 머티리얼 패키지다. virtualTextureOutputs는
    // 런타임 가상 텍스처에 내는 출력의 bit다.
    bool AddSlotMaterial(uint64 id, Span<const uint64> textures, Span<const TestSlot> slots,
                         uint8 virtualTextureOutputs = 0) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle material =
            Make<Material>(registry, GeneratedType<Material>::Id(), package.Value().Handle(), "");
        const bool filled = WithBorrow<Material>(registry, material, [&](Material& value) {
            for (const uint64 texture : textures) {
                if (!registry.AddReference(access, material, value.referencedTextures,
                                           HandleOf(texture))) {
                    return false;
                }
            }

            for (const TestSlot& item : slots) {
                while (value.artifacts.Size() <= item.artifact) {
                    if (!value.artifacts.TryPushBack(
                            material::MaterialArtifact(value.artifacts.GetAllocator()))) {
                        return false;
                    }
                }

                material::MaterialArtifact& artifact = value.artifacts[item.artifact];
                material::MaterialTextureSample sample;
                sample.texture = static_cast<uint32>(artifact.textures.Size());
                sample.kind = material::MaterialTextureSampleKind::Unmeasured;
                material::MaterialTextureSlot slot;
                slot.texture = item.texture;
                slot.wholeResident = item.wholeResident;
                if (!artifact.textures.TryPushBack(slot) ||
                    !artifact.textureSamples.TryPushBack(sample)) {
                    return false;
                }
            }

            material::MaterialShaderTraits traits(allocator);
            traits.virtualTextureOutputs = virtualTextureOutputs;
            for (material::MaterialArtifact& artifact : value.artifacts) {
                if (!material::WriteMaterialShaderTraits(traits, artifact.traits)) {
                    return false;
                }
            }

            return true;
        });
        return filled && Publish(id, Move(package.Value()), material);
    }

    // 메시 UV에 스칼라 파라미터 하나(값 tiling)를 곱해 texture를 읽는 머티리얼 패키지다.
    bool AddTiledMaterial(uint64 id, uint64 texture, double tiling) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle material =
            Make<Material>(registry, GeneratedType<Material>::Id(), package.Value().Handle(), "");
        const bool filled = WithBorrow<Material>(registry, material, [&](Material& value) {
            material::MaterialParameterInfo parameter(value.parameters.GetAllocator());
            parameter.key.parameterId = PostParameter;
            parameter.defaultOwner = FixedId(id);
            parameter.defaults[0] = tiling;
            material::MaterialArtifact artifact(value.artifacts.GetAllocator());
            material::MaterialTextureSlot slot;
            slot.texture = 0;
            material::MaterialTextureSample sample;
            sample.kind = material::MaterialTextureSampleKind::Measured;
            sample.slopes[0] = 1.0f;
            sample.slopes[3] = 1.0f;
            sample.factorCount = 2;
            material::MaterialTextureSampleFactor factors[2];
            factors[1].row = 1;
            return registry
                       .AddReference(access, material, value.referencedTextures, HandleOf(texture))
                       .IsOk() &&
                   artifact.parameters.TryPushBack(0).IsOk() &&
                   artifact.textures.TryPushBack(slot).IsOk() &&
                   artifact.textureSamples.TryPushBack(sample).IsOk() &&
                   artifact.textureSampleFactors.TryAppend(factors).IsOk() &&
                   value.parameters.TryPushBack(Move(parameter)).IsOk() &&
                   value.artifacts.TryPushBack(Move(artifact)).IsOk();
        });
        return filled && Publish(id, Move(package.Value()), material);
    }

    // pattern이 0이 아니면 확산 offset 패턴 텍스처다(먼저 넣은 텍스처).
    bool AddToonProfile(uint64 id, float extinction, uint64 pattern = 0) noexcept {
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
            const bool linked =
                pattern == 0 || registry
                                    .SetReference(registry.OwnerAccess(), profile,
                                                  value.diffuseRampOffsetTexture, HandleOf(pattern))
                                    .IsOk();
            return linked && value.TrySetDefaultRamps().IsOk();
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

    // 쿠킹한 셰이더 특성의 섞기가 blend인 머티리얼 패키지다.
    bool AddBlendMaterial(uint64 id, BlendMode blend) noexcept {
        material::MaterialShaderTraits traits(allocator);
        traits.blendMode = blend;
        return AddTraitMaterial(id, traits);
    }

    // 셰이더 특성이 traits인 머티리얼 패키지다.
    bool AddTraitMaterial(uint64 id, const material::MaterialShaderTraits& traits) noexcept {
        return AddTraitMaterial(id, traits, [](Material&) noexcept {});
    }

    // edit는 머티리얼의 나머지 값을 정한다. 패키지를 쓴 뒤에 바꾼 값은 읽은 쪽에 가지 않는다.
    // plainArtifact가 None이 아니면 섞기(plainBlend) 말고는 특성이 기본값인 셰이더 형식 하나를
    // 앞이나 뒤에 더한다.
    template <typename Edit>
    bool AddTraitMaterial(uint64 id, const material::MaterialShaderTraits& traits,
                          const Edit& edit) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle material =
            Make<Material>(registry, GeneratedType<Material>::Id(), package.Value().Handle(), "");
        const bool filled = WithBorrow<Material>(registry, material, [&](Material& value) {
            edit(value);
            const auto add = [&](const material::MaterialShaderTraits& written) noexcept {
                material::MaterialArtifact artifact(value.artifacts.GetAllocator());
                return material::WriteMaterialShaderTraits(written, artifact.traits).IsOk() &&
                       value.artifacts.TryPushBack(Move(artifact)).IsOk();
            };
            material::MaterialShaderTraits plain(allocator);
            plain.blendMode = plainBlend;
            return (plainArtifact != PlainArtifact::Before || add(plain)) && add(traits) &&
                   (plainArtifact != PlainArtifact::After || add(plain));
        });
        return filled && Publish(id, Move(package.Value()), material);
    }

    // parent를 그대로 쓰는 인스턴스 패키지다.
    bool AddPlainInstance(uint64 id, uint64 parent) noexcept {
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
                return registry.SetReference(access, instance, value.parent, HandleOf(parent))
                    .IsOk();
            });
        return linked && Publish(id, Move(package.Value()), instance);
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
                                     parameter.key.parameterId = PostParameter;
                                     parameter.defaultOwner = FixedId(PostMaterial);
                                     parameter.defaults[0] = base;
                                     return value.parameters.TryPushBack(Move(parameter)).IsOk();
                                 }) &&
            WithBorrow<MaterialInstance>(registry, instance, [&](MaterialInstance& value) {
                material::ScalarParameterOverride scalar(allocator);
                scalar.key.parameterId = PostParameter;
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

    // scalar count개(기본값 value, value + 1, …)를 가진 컬렉션 패키지다.
    bool AddCollection(uint64 id, uint32 count, float value) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle collection = Make<ParameterCollection>(
            registry, GeneratedType<ParameterCollection>::Id(), package.Value().Handle(), "");
        const bool filled =
            WithBorrow<ParameterCollection>(registry, collection, [&](ParameterCollection& target) {
                for (uint32 index = 0; index < count; ++index) {
                    material::ScalarCollectionParameter parameter;
                    parameter.id = Guid{id, 1 + index};
                    parameter.defaultValue = value + static_cast<float>(index);
                    if (!target.scalars.TryPushBack(parameter)) {
                        return false;
                    }
                }

                return true;
            });
        return filled && Publish(id, Move(package.Value()), collection);
    }

    // collections를 번호 순으로 참조하는 머티리얼 패키지다. 0은 비운 자리다.
    bool AddCollectionMaterial(uint64 id, Span<const uint64> collections) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle material =
            Make<Material>(registry, GeneratedType<Material>::Id(), package.Value().Handle(), "");
        const bool linked = WithBorrow<Material>(registry, material, [&](Material& value) {
            for (const uint64 collection : collections) {
                if (!registry.AddReference(access, material, value.parameterCollections,
                                           HandleOf(collection))) {
                    return false;
                }
            }

            return true;
        });
        return linked && Publish(id, Move(package.Value()), material);
    }

    bool AddGround(uint64 id) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle ground = Make<RuntimeVirtualTexture>(
            registry, GeneratedType<RuntimeVirtualTexture>::Id(), package.Value().Handle(), "");
        return !ground.IsNull() && Publish(id, Move(package.Value()), ground);
    }

    // 가상 텍스처 표 하나(ground)와 그것을 기본값으로 갖는 파라미터 하나인 머티리얼 패키지다.
    bool AddGroundMaterial(uint64 id, uint64 ground) noexcept {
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
            info.type = material::MaterialParameterType::RuntimeVirtualTexture;
            info.texture = 0;
            return registry
                       .AddReference(access, material, value.referencedVirtualTextures,
                                     HandleOf(ground))
                       .IsOk() &&
                   value.parameters.TryPushBack(Move(info)).IsOk();
        });
        return linked && Publish(id, Move(package.Value()), material);
    }

    // parent의 가상 텍스처 파라미터를 ground로 바꾼 인스턴스 패키지다.
    bool AddGroundInstance(uint64 id, uint64 parent, uint64 ground) noexcept {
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
                auto& overrides = value.virtualTextureOverrides;
                auto index = registry.AddElement(access, instance, overrides);
                if (!index) {
                    return false;
                }

                SetVolumeKey(overrides[index.Value()].key, parent);
                return registry.SetReference(access, instance, value.parent, HandleOf(parent))
                           .IsOk() &&
                       registry
                           .SetElementReference(access, instance, overrides, index.Value(),
                                                overrides[index.Value()].value, HandleOf(ground))
                           .IsOk();
            });
        return linked && Publish(id, Move(package.Value()), instance);
    }

    bool AddPhysicalMaterial(uint64 id) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle physical = Make<PhysicalMaterial>(
            registry, GeneratedType<PhysicalMaterial>::Id(), package.Value().Handle(), "");
        return !physical.IsNull() && Publish(id, Move(package.Value()), physical);
    }

    // 물리 재질 표가 흙과 바위이고 셰이더의 출력 목록이 outputs(표 번호)인 머티리얼 패키지다.
    bool AddPhysicalOutputs(uint64 id, Span<const uint32> outputs) noexcept {
        ObjectRegistry& registry = *source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle material =
            Make<Material>(registry, GeneratedType<Material>::Id(), package.Value().Handle(), "");
        const bool filled = WithBorrow<Material>(registry, material, [&](Material& value) {
            for (const uint64 physical : {PhysicalSoil, PhysicalRock}) {
                if (!registry.AddReference(access, material, value.referencedPhysicalMaterials,
                                           HandleOf(physical))) {
                    return false;
                }
            }

            material::MaterialArtifact artifact(value.artifacts.GetAllocator());
            return material::WriteMaterialShaderTraits(material::MaterialShaderTraits(allocator),
                                                       artifact.traits)
                       .IsOk() &&
                   artifact.physicalMaterialOutputs.TryAppend(outputs).IsOk() &&
                   value.artifacts.TryPushBack(Move(artifact)).IsOk();
        });
        return filled && Publish(id, Move(package.Value()), material);
    }

    // from이 쿠킹한 파일을 IO에, 항목을 준비자에 더한다(from은 이 rig보다 오래 산다 — byte를
    // 빌린다).
    bool AddFiles(const MaterialCacheRig& from) noexcept {
        for (usize index = 0; index < from.files.Size(); ++index) {
            if (!io.Add(from.paths[index].View(), from.files[index].View()) ||
                !preparer.Save(from.manifest.entries[index]) ||
                !from.sidecars[index].AddTo(io, streamed)) {
                return false;
            }
        }

        return true;
    }

    // 디스크의 id들이 version의 내용이 되고(version은 시작하지 않은 rig다 — 같은 id의 패키지를 다시
    // 만들려면 Registry가 따로 있어야 한다) AssetManager가 새 판으로 바꾼다.
    bool Save(const MaterialCacheRig& version, std::initializer_list<uint64> ids) noexcept {
        if (!AddFiles(version)) {
            return false;
        }

        Array<AssetId> assets(allocator);
        for (const uint64 id : ids) {
            if (!assets.TryPushBack(FixedId(id))) {
                return false;
            }
        }

        return manager->RefreshAssets(assets.View()).IsOk() && manager->Pump().IsOk() &&
               manager->PendingRefreshes() == 0;
    }

    // 매니페스트를 검증하고 AssetManager·lane·캐시를 시작한다. refreshable이면 준비자가 있는 원천
    // 모드다(Save).
    bool Start(bool refreshable = false) noexcept {
        FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator)) {
            return false;
        }

        if (!AddFiles(*this)) {
            return false;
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
            if (!DeliverNotices()) {
                return false;
            }

            (void)materials->Update();
            if (materials->Find(material, out) && out.state != MaterialRenderState::Loading &&
                out.state != MaterialRenderState::WaitingTextures) {
                return true;
            }
        }

        return false;
    }

    // 읽기·올리기·통지·준비를 끝까지 한 번씩 돌린다.
    bool RunFrame() noexcept {
        if (!Settle()) {
            return false;
        }

        (void)textures->Update();
        if (!DeliverNotices()) {
            return false;
        }

        (void)materials->Update();
        return true;
    }

    // 게시한 lane 작업을 끝내고 통지를 텍스처 캐시에 넘긴다.
    bool DeliverNotices() noexcept {
        auto marker = lane.PostMarker();
        notices.Clear();
        if (!marker || !lane.WaitMarker(marker.Value()) || !lane.Notices().TakeAll(notices)) {
            return false;
        }

        (void)textures->HandleNotices(notices.View());
        return true;
    }

    // 텍스처를 쓰는 머티리얼이 처음 Ready가 되게 돌린다. 첫 프레임에 머티리얼이 텍스처를 얻고 다음
    // 프레임에 그 텍스처가 올라간다.
    bool RunTexturedStart() noexcept {
        return RunFrame() && RunFrame();
    }

    // 텍스처의 새 판을 옮긴 뒤 머티리얼의 새 판을 verdict로 판정해 옮긴다. 새 판이 된 머티리얼은
    // changed, 텍스처만 바뀐 머티리얼은 refilled에 남는다. 옮긴 머티리얼 수를 준다.
    uint32 PublishAll(MaterialNextVerdict verdict = MaterialNextVerdict::Publish) noexcept {
        changedTextures.Clear();
        changed.Clear();
        refilled.Clear();
        (void)textures->PublishNext(changedTextures, changedTargets);
        if (!changed.TryReserve(materials->Count()) || !refilled.TryReserve(materials->Count())) {
            return 0;
        }

        return materials->PublishNext(
            changedTextures.View(),
            [](void* context, AssetId, const MaterialRenderInfo&) noexcept {
                return *static_cast<MaterialNextVerdict*>(context);
            },
            &verdict, changed, refilled);
    }

    void ReleaseRetired() noexcept {
        materials->ReleaseRetired(materials->RetiredCount());
        textures->ReleaseRetired(textures->RetiredCount());
    }

    MaterialRenderInfo InfoOf(uint64 id) const noexcept {
        MaterialRenderInfo info;
        CHECK(materials->Find(FixedId(id), info));
        return info;
    }

    TextureRenderInfo TextureOf(uint64 id) const noexcept {
        TextureRenderInfo info;
        CHECK(textures->Find(FixedId(id), info));
        return info;
    }

    // 상주 단위 수다.
    usize ResidentUnits() noexcept {
        AssetManagerSnapshot snapshot(allocator);
        return manager->Describe(snapshot) ? snapshot.units.Size() : 0;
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
    // files와 같은 순서다. sidecar가 없으면 비어 있다.
    Array<CookedSidecar> sidecars{allocator};
    Array<RootRef<Package>> packages;
    Array<MadeHandle> handles;
    StringView root = "cooked";
    TexturePayload payload;
    SavedEntriesPreparer preparer;
    TestPackageIo io;
    GateStreamedIo streamed{allocator};
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    RecordingDevice device;
    render::RenderLane lane;
    bool laneStarted = false;
    UniquePtr<TextureRenderCache> textures;
    UniquePtr<MaterialRenderCache> materials;
    Array<render::RenderNotice> notices{allocator};
    Array<AssetId> changedTextures{allocator};
    Array<RuntimeRenderTargetId> changedTargets{allocator};
    Array<AssetId> changed{allocator};
    Array<AssetId> refilled{allocator};
    PlainArtifact plainArtifact = PlainArtifact::None;
    BlendMode plainBlend = BlendMode::Opaque;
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

// 그림자 캐시에 남는 모양이 텍스처에 달릴 수 있는지를 쿠킹한 셰이더 특성에서 읽는다(Docs/Design/
// TextureStreaming 5.7.7절).
TEST(WorldIntegration_MaterialRenderCacheTexturedShape) {
    using Traits = material::MaterialShaderTraits;
    struct Case {
        uint64 id;
        bool Traits::* trait;
    };
    const Case cases[] = {{MaskedMaterial, &Traits::usesOpacityMask},
                          {TranslucentMaterial, &Traits::usesWpo},
                          {MaskedInstance, &Traits::usesPdo},
                          {BrokenMaterial, &Traits::usesDisplacement},
                          {RootMaterial, nullptr}};
    for (const Case& entry : cases) {
        // 어느 셰이더 형식에만 있어도 같다.
        for (const PlainArtifact plain :
             {PlainArtifact::None, PlainArtifact::Before, PlainArtifact::After}) {
            MaterialCacheRig rig;
            REQUIRE(rig.ready);
            Traits traits(rig.allocator);
            if (entry.trait != nullptr) {
                traits.*entry.trait = true;
            }

            rig.plainArtifact = plain;
            REQUIRE(rig.AddTraitMaterial(entry.id, traits));
            REQUIRE(rig.Start());
            REQUIRE(rig.materials->Acquire(FixedId(entry.id)));
            MaterialRenderInfo info;
            REQUIRE(rig.Run(FixedId(entry.id), info));
            REQUIRE(info.state == MaterialRenderState::Ready);
            CHECK(info.hasTexturedShape == (entry.trait != nullptr));
            CHECK(rig.materials->Release(FixedId(entry.id)));
        }
    }
}

// 표면을 bounds 밖으로 밀 수 있는 길이다(Docs/Design/TextureStreaming 5.8.2절). 셰이더가 그 기능을
// 쓸 때만 있고, 인스턴스는 부모의 셰이더로 정한다.
TEST(WorldIntegration_MaterialRenderCacheSurfaceReach) {
    constexpr float Offset = 25.0f;
    constexpr float Magnitude = 8.0f;
    constexpr float Center = 0.25f;
    // 어느 셰이더 형식에만 있어도 같다.
    const struct {
        bool usesWpo;
        bool usesDisplacement;
        PlainArtifact plain;
    } cases[] = {{false, false, PlainArtifact::None},  {true, false, PlainArtifact::None},
                 {false, true, PlainArtifact::None},   {true, true, PlainArtifact::None},
                 {true, false, PlainArtifact::Before}, {false, true, PlainArtifact::Before},
                 {true, false, PlainArtifact::After},  {false, true, PlainArtifact::After}};
    for (const auto& [usesWpo, usesDisplacement, plain] : cases) {
        MaterialCacheRig rig;
        REQUIRE(rig.ready);
        rig.plainArtifact = plain;
        material::MaterialShaderTraits traits(rig.allocator);
        traits.usesWpo = usesWpo;
        traits.usesDisplacement = usesDisplacement;
        REQUIRE(rig.AddTraitMaterial(MaskedMaterial, traits, [](Material& value) noexcept {
            value.traits.maxWorldPositionOffset = Offset;
            value.traits.displacement.magnitude = Magnitude;
            value.traits.displacement.center = Center;
        }));
        REQUIRE(rig.AddPlainInstance(MaskedInstance, MaskedMaterial));
        REQUIRE(rig.Start());
        for (const uint64 id : {MaskedMaterial, MaskedInstance}) {
            REQUIRE(rig.materials->Acquire(FixedId(id)));
            MaterialRenderInfo info;
            REQUIRE(rig.Run(FixedId(id), info));
            REQUIRE(info.state == MaterialRenderState::Ready);
            CHECK(info.worldOffsetReach == (usesWpo ? Offset : 0.0f));
            CHECK(info.displacementReach ==
                  (usesDisplacement ? (1.0f - Center) * Magnitude : 0.0f));
            CHECK(rig.materials->Release(FixedId(id)));
        }
    }
}

// Polyte로 그릴 수 있는지를 쿠킹한 셰이더 특성에서 읽는다(Docs/Design/Polyte 8.1.1절). 인스턴스는
// 셰이더를 가진 부모의 것이고, 셰이더가 없으면 엔진 기본 머티리얼처럼 불투명이다.
void CheckPolyteSupport(PlainArtifact plain, BlendMode plainBlend) noexcept {
    MaterialCacheRig rig;
    REQUIRE(rig.ready);
    rig.plainArtifact = plain;
    rig.plainBlend = plainBlend;
    const uint64 noProfiles[2] = {ProfileA, ProfileA};
    REQUIRE(rig.AddProfile(ProfileA, DistanceA) && rig.AddMaterial(RootMaterial, noProfiles));
    REQUIRE(rig.AddBlendMaterial(MaskedMaterial, BlendMode::Masked));
    REQUIRE(rig.AddPlainInstance(MaskedInstance, MaskedMaterial));
    REQUIRE(rig.AddBlendMaterial(TranslucentMaterial, BlendMode::Translucent));
    REQUIRE(rig.Start());
    struct Case {
        uint64 id;
        material::PolyteMaterialSupport support;
    };
    const Case cases[] = {{RootMaterial, material::PolyteMaterialSupport::Opaque},
                          {MaskedMaterial, material::PolyteMaterialSupport::Masked},
                          {MaskedInstance, material::PolyteMaterialSupport::Masked},
                          {TranslucentMaterial, material::PolyteMaterialSupport::Unsupported}};
    for (const Case& entry : cases) {
        REQUIRE(rig.materials->Acquire(FixedId(entry.id)));
        MaterialRenderInfo info;
        REQUIRE(rig.Run(FixedId(entry.id), info));
        REQUIRE(info.state == MaterialRenderState::Ready);
        CHECK(info.polyte == entry.support);
        CHECK(rig.materials->Release(FixedId(entry.id)));
    }
}

TEST(WorldIntegration_MaterialRenderCachePolyteSupport) {
    // 셰이더 형식 하나라도 Polyte로 그리지 못하면 보통 메시로 그린다.
    for (const PlainArtifact plain :
         {PlainArtifact::None, PlainArtifact::Before, PlainArtifact::After}) {
        for (const BlendMode blend : {BlendMode::Opaque, BlendMode::Masked}) {
            CheckPolyteSupport(plain, blend);
        }
    }
}

// Polyte 대체 머티리얼은 인스턴스가 부모의 것을 물려받고, 자기 자신이면 없는 것이다(Docs/Design/
// Polyte 12.4절).
TEST(WorldIntegration_MaterialRenderCachePolyteOverride) {
    MaterialCacheRig rig;
    REQUIRE(rig.ready);
    const material::MaterialShaderTraits traits(rig.allocator);
    const auto add = [&](uint64 id, uint64 replacement) noexcept {
        bool assigned = false;
        const bool added = rig.AddTraitMaterial(id, traits, [&](Material& value) noexcept {
            assigned = value.virtualizedGeometryOverride.TryAssign(FixedId(replacement), {}).IsOk();
        });
        return added && assigned;
    };
    REQUIRE(add(RootMaterial, MaskedMaterial));
    REQUIRE(rig.AddPlainInstance(OverrideInstance, RootMaterial));
    REQUIRE(add(MaskedMaterial, MaskedInstance));
    REQUIRE(rig.AddPlainInstance(MaskedInstance, MaskedMaterial));
    REQUIRE(rig.AddBlendMaterial(TranslucentMaterial, BlendMode::Translucent));
    REQUIRE(rig.Start());
    struct Case {
        uint64 id;
        AssetId replacement;
    };

    const Case cases[] = {{RootMaterial, FixedId(MaskedMaterial)},
                          {OverrideInstance, FixedId(MaskedMaterial)},
                          {MaskedMaterial, FixedId(MaskedInstance)},
                          {MaskedInstance, AssetId{}},
                          {TranslucentMaterial, AssetId{}}};
    for (const Case& entry : cases) {
        REQUIRE(rig.materials->Acquire(FixedId(entry.id)));
        MaterialRenderInfo info;
        REQUIRE(rig.Run(FixedId(entry.id), info));
        REQUIRE(info.state == MaterialRenderState::Ready);
        CHECK(info.polyteOverride == entry.replacement);
        CHECK(rig.materials->Release(FixedId(entry.id)));
    }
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

// 저장하지 않은 기본값은 다시 읽지 않고 desc의 값만 바꾼다. 인스턴스의 override는 그대로이고 그
// 기반 값은 바뀐다. 다른 에셋이나 종류의 값, 같은 값은 아무것도 바꾸지 않는다.
TEST(WorldIntegration_MaterialRenderCacheDraftDefaults) {
    constexpr double Base = 0.25;
    constexpr double Edited = 0.75;
    constexpr float Own = 3.0f;
    constexpr double SavedBase = 0.5;
    MaterialCacheRig version;
    REQUIRE(version.ready && version.AddPostMaterials(SavedBase, Own));
    MaterialCacheRig rig;
    REQUIRE(rig.ready && rig.AddPostMaterials(Base, Own) && rig.Start(true));
    MaterialRenderCache& cache = *rig.materials;
    const AssetId owner = FixedId(PostMaterial);
    REQUIRE(cache.Acquire(owner) && cache.Acquire(FixedId(PostInstance)) && rig.RunFrame());
    REQUIRE(rig.InfoOf(PostMaterial).state == MaterialRenderState::Ready);
    REQUIRE(rig.InfoOf(PostInstance).state == MaterialRenderState::Ready);
    const auto shown = [&rig](uint64 id) noexcept {
        return rig.InfoOf(id).desc->parameters[0].defaults[0];
    };
    const auto base = [&rig](uint64 id) noexcept { return rig.InfoOf(id).baseValues[0].x; };
    const auto draft = [&](double value) noexcept {
        return MaterialDraftDefault{.owner = owner,
                                    .parameterId = PostParameter,
                                    .type = material::MaterialParameterType::Scalar,
                                    .values = {value}};
    };

    const uint64 before = rig.InfoOf(PostMaterial).version;
    const Span<const material::MaterialParameterInfo> sent =
        rig.InfoOf(PostMaterial).desc->parameters;
    MaterialDraftDefault edited = draft(Edited);
    REQUIRE(cache.SetDraftDefaults(owner, Span<const MaterialDraftDefault>(&edited, 1)));
    CHECK(cache.HasDraftChanges() && shown(PostMaterial) == Base);
    // 렌더 lane이 읽고 있을 수 있는 옛 배열은 놓을 때까지 옛 값이다. 인스턴스는 자기 값이라 배열이
    // 그대로다.
    CHECK(rig.PublishAll() == 1 && rig.changed.IsEmpty() && rig.refilled.Size() == 2);
    CHECK(!cache.HasDraftChanges() && cache.RetiredCount() == 1);
    CHECK(sent[0].defaults[0] == Base);
    rig.ReleaseRetired();
    CHECK(shown(PostMaterial) == Edited && base(PostMaterial) == Edited);
    CHECK(shown(PostInstance) == static_cast<double>(Own) && base(PostInstance) == Edited);
    CHECK(rig.InfoOf(PostMaterial).version != before);

    REQUIRE(cache.SetDraftDefaults(owner, Span<const MaterialDraftDefault>(&edited, 1)));
    CHECK(!cache.HasDraftChanges());
    // 다른 에셋의 값이다.
    REQUIRE(cache.SetDraftDefaults(FixedId(RootMaterial),
                                   Span<const MaterialDraftDefault>(&edited, 1)));
    CHECK(cache.HasDraftChanges() && rig.PublishAll() == 0 && rig.refilled.IsEmpty());
    // 종류가 다르면 저장된 값이다.
    MaterialDraftDefault wrong = draft(Edited);
    wrong.type = material::MaterialParameterType::Vector;
    REQUIRE(cache.SetDraftDefaults(owner, Span<const MaterialDraftDefault>(&wrong, 1)));
    CHECK(rig.PublishAll() == 1 && rig.refilled.Size() == 2 && shown(PostMaterial) == Base);

    // 새로 준비하는 판도 값을 쓴다. 놓은 뒤에 준비하는 판은 저장된 값을 쓴다.
    REQUIRE(cache.SetDraftDefaults(owner, Span<const MaterialDraftDefault>(&edited, 1)));
    REQUIRE(cache.Release(owner) && cache.Acquire(owner) && rig.RunFrame());
    CHECK(shown(PostMaterial) == Edited);
    // 아직 보내지 않은 값은 놓아도 한 번은 보인다.
    cache.ReleaseDraftDefaults(owner);
    CHECK(rig.PublishAll() == 0 && base(PostInstance) == Edited);
    REQUIRE(rig.Save(version, {PostMaterial, PostInstance}) && rig.RunFrame());
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    CHECK(shown(PostMaterial) == Edited);
    CHECK(rig.PublishAll() == 2 && shown(PostMaterial) == SavedBase &&
          base(PostInstance) == SavedBase);
    rig.ReleaseRetired();

    // 비운 값은 저장된 기본값이다.
    REQUIRE(cache.SetDraftDefaults(owner, Span<const MaterialDraftDefault>(&edited, 1)));
    CHECK(rig.PublishAll() == 1 && shown(PostMaterial) == Edited);
    REQUIRE(cache.SetDraftDefaults(owner, {}));
    cache.ReleaseDraftDefaults(owner);
    CHECK(rig.PublishAll() == 1 && shown(PostMaterial) == SavedBase);
    REQUIRE(cache.Release(owner) && cache.Release(FixedId(PostInstance)));
    cache.Shutdown();
    CHECK(cache.SetDraftDefaults(owner, {}).Error() == ErrorCode::ShuttingDown);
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

// 가상 텍스처를 읽는 머티리얼의 desc는 표 칸마다 에셋의 id를 바로 갖는다. 장면 연결이 채울 것이
// 없다 (VirtualTexture 7.7절). 인스턴스 override는 표 뒤에 붙는다.
// 컬렉션마다 배치의 서명과 기본값이 번호 순으로 나온다. 지운 컬렉션의 자리는 비고, 인스턴스는
// 부모의 것을 쓴다.
TEST(WorldIntegration_MaterialRenderCacheParameterCollections) {
    constexpr uint32 FirstScalars = 5;
    constexpr uint64 Collections[] = {CollectionB, 0, CollectionA};
    MaterialCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddCollection(CollectionA, FirstScalars, 1.0f));
    REQUIRE(rig.AddCollection(CollectionB, 1, 9.0f));
    REQUIRE(rig.AddCollectionMaterial(CollectionMaterial, Collections));
    REQUIRE(rig.AddPlainInstance(CollectionInstance, CollectionMaterial));
    REQUIRE(rig.Start());
    for (const uint64 asset : {CollectionMaterial, CollectionInstance}) {
        REQUIRE(rig.materials->Acquire(FixedId(asset)));
        MaterialRenderInfo info;
        REQUIRE(rig.Run(FixedId(asset), info));
        REQUIRE(info.state == MaterialRenderState::Ready);
        CHECK(info.desc->parameterCollectionCount == 3);
        const Span<const material::MaterialCollectionValues> found =
            info.desc->parameterCollections;
        REQUIRE(found.Size() == 3);
        CHECK(found[0].collection == FixedId(CollectionB) && found[0].values.Size() == 1);
        CHECK(found[0].values[0].x == 9.0f);
        CHECK(found[1].collection.IsNull() && found[1].values.IsEmpty());
        REQUIRE(found[2].collection == FixedId(CollectionA) && found[2].values.Size() == 2);
        CHECK(found[2].values[0].w == 4.0f && found[2].values[1].x == 5.0f);
        CHECK(!(found[0].layout == found[2].layout) && !(found[2].layout == ContentHash{}));

        material::MaterialCollectionEntry entries[FirstScalars];
        for (uint32 index = 0; index < FirstScalars; ++index) {
            entries[index] = {Guid{CollectionA, 1 + index}, index / 4,
                              static_cast<uint8>(index % 4)};
        }

        CHECK(found[2].layout == material::MaterialCollectionSignature(entries, 2));
    }

    CHECK(rig.materials->Release(FixedId(CollectionInstance)));
    CHECK(rig.materials->Release(FixedId(CollectionMaterial)));
}

TEST(WorldIntegration_MaterialRenderCacheVirtualTextures) {
    MaterialCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddGround(GroundA));
    REQUIRE(rig.AddGround(GroundB));
    REQUIRE(rig.AddGroundMaterial(GroundMaterial, GroundA));
    REQUIRE(rig.AddGroundInstance(GroundInstance, GroundMaterial, GroundB));
    REQUIRE(rig.Start());

    REQUIRE(rig.materials->Acquire(FixedId(GroundMaterial)));
    MaterialRenderInfo root;
    REQUIRE(rig.Run(FixedId(GroundMaterial), root));
    REQUIRE(root.state == MaterialRenderState::Ready);
    REQUIRE(root.desc->virtualTextures.Size() == 1);
    CHECK(root.desc->virtualTextures[0].asset == FixedId(GroundA));
    CHECK(root.desc->referencedTextureCount == 0);
    CHECK(root.physicalMaterialOutputs.IsEmpty());
    REQUIRE(root.desc->parameters.Size() == 1);
    CHECK(root.desc->parameters[0].texture == 0);

    REQUIRE(rig.materials->Acquire(FixedId(GroundInstance)));
    MaterialRenderInfo instance;
    REQUIRE(rig.Run(FixedId(GroundInstance), instance));
    REQUIRE(instance.state == MaterialRenderState::Ready);
    REQUIRE(instance.desc->virtualTextures.Size() == 2);
    CHECK(instance.desc->virtualTextures[0].asset == FixedId(GroundA));
    CHECK(instance.desc->virtualTextures[1].asset == FixedId(GroundB));
    REQUIRE(instance.desc->parameters.Size() == 1);
    CHECK(instance.desc->parameters[0].texture == 1);

    CHECK(rig.materials->Release(FixedId(GroundInstance)));
    CHECK(rig.materials->Release(FixedId(GroundMaterial)));
}

// 물리 재질 출력은 출력 번호 순서의 에셋으로 나온다(Docs/Design/MaterialSystem 21.5절). 인스턴스는
// 부모의 목록을 물려받고, 그런 출력이 없으면 빈다. 표 밖의 번호는 손상이다.
TEST(WorldIntegration_MaterialRenderCachePhysicalMaterialOutputs) {
    MaterialCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddPhysicalMaterial(PhysicalSoil));
    REQUIRE(rig.AddPhysicalMaterial(PhysicalRock));
    const uint32 outputs[] = {1, 0, 1};
    const uint32 broken[] = {0, 2};
    REQUIRE(rig.AddPhysicalOutputs(PhysicalOutputMaterial, outputs));
    REQUIRE(rig.AddPlainInstance(PhysicalOutputInstance, PhysicalOutputMaterial));
    REQUIRE(rig.AddPhysicalOutputs(BrokenPhysicalMaterial, broken));
    REQUIRE(rig.Start());

    for (const uint64 id : {PhysicalOutputMaterial, PhysicalOutputInstance}) {
        REQUIRE(rig.materials->Acquire(FixedId(id)));
        MaterialRenderInfo info;
        REQUIRE(rig.Run(FixedId(id), info));
        REQUIRE(info.state == MaterialRenderState::Ready);
        REQUIRE(info.physicalMaterialOutputs.Size() == 3);
        CHECK(info.physicalMaterialOutputs[0] == FixedId(PhysicalRock));
        CHECK(info.physicalMaterialOutputs[1] == FixedId(PhysicalSoil));
        CHECK(info.physicalMaterialOutputs[2] == FixedId(PhysicalRock));
    }

    REQUIRE(rig.materials->Acquire(FixedId(BrokenPhysicalMaterial)));
    MaterialRenderInfo failed;
    REQUIRE(rig.Run(FixedId(BrokenPhysicalMaterial), failed));
    CHECK(failed.state == MaterialRenderState::Failed);
    CHECK(failed.error == ErrorCode::CorruptData);
    CHECK(failed.physicalMaterialOutputs.IsEmpty());

    for (const uint64 id :
         {PhysicalOutputMaterial, PhysicalOutputInstance, BrokenPhysicalMaterial}) {
        CHECK(rig.materials->Release(FixedId(id)));
    }
}

// 텍스처를 쓰는 머티리얼 시험의 에셋이다(AssetId 오름차순).
constexpr uint64 TextureA = 0x31;
constexpr uint64 TextureB = 0x32;
constexpr uint64 TexturedMaterial = 0x41;
constexpr uint64 OtherMaterial = 0x42;

TextureNode ChangedTexture(uint64 id) noexcept {
    TextureNode node{id};
    node.alpha = TextureSwizzle::Zero;
    return node;
}

// profile 둘을 쓰는 RootMaterial을 Ready로 만든다.
bool StartProfiles(MaterialCacheRig& rig) noexcept {
    const uint64 slots[2] = {ProfileA, ProfileB};
    return rig.ready && rig.AddProfile(ProfileA, DistanceA) &&
           rig.AddProfile(ProfileB, DistanceB) && rig.AddMaterial(RootMaterial, slots) &&
           rig.Start(true) && rig.materials->Acquire(FixedId(RootMaterial)).IsOk() &&
           rig.RunFrame() && rig.InfoOf(RootMaterial).state == MaterialRenderState::Ready;
}

// RootMaterial의 profile 칸을 slots로 저장한 판이다.
bool CookProfiles(MaterialCacheRig& version, const uint64 (&slots)[2]) noexcept {
    return version.ready && version.AddProfile(ProfileA, DistanceA) &&
           version.AddProfile(ProfileB, DistanceB) && version.AddMaterial(RootMaterial, slots);
}

// TextureA를 쓰는 TexturedMaterial을 Ready로 만든다.
bool StartTextured(MaterialCacheRig& rig) noexcept {
    return rig.ready && rig.AddTexture({TextureA}) && rig.AddTexture({TextureB}) &&
           rig.AddTextureMaterial(TexturedMaterial, {TextureA}) && rig.Start(true) &&
           rig.materials->Acquire(FixedId(TexturedMaterial)).IsOk() && rig.RunTexturedStart() &&
           rig.InfoOf(TexturedMaterial).state == MaterialRenderState::Ready;
}

// 새 판: 준비하는 동안 Find는 옛 desc다. 판정이 Wait면 다음에 다시 묻고, Publish면 바뀐 id를
// 알린다. 옛 desc와 값은 ReleaseRetired까지 읽을 수 있다.
TEST(WorldIntegration_MaterialRenderCacheRefresh) {
    MaterialCacheRig version;
    REQUIRE(CookProfiles(version, {ProfileB, ProfileA}));
    MaterialCacheRig rig;
    REQUIRE(StartProfiles(rig));
    MaterialRenderCache& cache = *rig.materials;
    const MaterialRenderInfo old = rig.InfoOf(RootMaterial);
    REQUIRE(rig.Save(version, {RootMaterial}));
    CHECK(cache.Update() == 0 && cache.NextCount() == 1 && !cache.HasReadyNext());
    CHECK(rig.PublishAll() == 0 && rig.changed.IsEmpty());
    REQUIRE(rig.RunFrame());
    CHECK(cache.HasReadyNext() && rig.InfoOf(RootMaterial).desc == old.desc);
    CHECK(rig.PublishAll(MaterialNextVerdict::Wait) == 0 && rig.changed.IsEmpty());
    CHECK(cache.HasReadyNext() && rig.InfoOf(RootMaterial).desc == old.desc);
    CHECK(old.version != 0 && rig.InfoOf(RootMaterial).version == old.version);

    CHECK(rig.PublishAll() == 1);
    REQUIRE(rig.changed.Size() == 1);
    CHECK(rig.changed[0] == FixedId(RootMaterial));
    const MaterialRenderInfo fresh = rig.InfoOf(RootMaterial);
    REQUIRE(fresh.state == MaterialRenderState::Ready && fresh.desc != nullptr);
    REQUIRE(fresh.subsurfaceProfileAssets.Size() == 2 && old.subsurfaceProfileAssets.Size() == 2);
    CHECK(fresh.desc != old.desc && fresh.subsurfaceProfileAssets[0] == FixedId(ProfileB));
    CHECK(fresh.version != 0 && fresh.version != old.version);
    CHECK(fresh.subsurfaceProfileSettings[0].meanFreePathDistance == DistanceB);
    CHECK(!old.refreshFailed && !fresh.refreshFailed);
    CHECK(old.revision != 0 && fresh.revision > old.revision);
    CHECK(old.subsurfaceProfileAssets[0] == FixedId(ProfileA) &&
          old.desc->subsurfaceProfileCount == 2);
    CHECK(cache.NextCount() == 0 && cache.RetiredCount() == 1);
    rig.ReleaseRetired();
    CHECK(cache.RetiredCount() == 0);
    REQUIRE(rig.RunFrame());
    CHECK(cache.NextCount() == 0 && rig.PublishAll() == 0);
    REQUIRE(cache.Release(FixedId(RootMaterial)));
}

// 새 판의 실패(해석·로드·셰이더 판정)마다 옛 판이 남고 고쳐 저장하면 바뀐다. 의존 에셋을 고쳐
// 저장해도(머티리얼은 상주하지 않아 판 번호가 그대로다) 다시 시도한다.
TEST(WorldIntegration_MaterialRenderCacheRefreshFailure) {
    enum class Failure : uint8 {
        Resolve,
        Load,
        Shader
    };
    for (const Failure failure : {Failure::Resolve, Failure::Load, Failure::Shader}) {
        MaterialCacheRig broken;
        if (failure == Failure::Resolve) {
            REQUIRE(CookProfiles(broken, {ProfileB, 0}));
        } else {
            REQUIRE(CookProfiles(broken, {ProfileB, ProfileB}));
        }

        MaterialCacheRig repaired;
        REQUIRE(CookProfiles(repaired, {ProfileB, ProfileA}));
        MaterialCacheRig rig;
        REQUIRE(StartProfiles(rig));
        MaterialRenderCache& cache = *rig.materials;
        const MaterialRenderInfo old = rig.InfoOf(RootMaterial);
        REQUIRE(rig.Save(broken, {RootMaterial}));
        TestPackageIo::File* file = rig.io.FindFile(broken.paths[2].View());
        REQUIRE(file != nullptr);
        file->completeError = failure == Failure::Load ? ErrorCode::IoError : ErrorCode::None;
        CHECK(cache.Update() == 0 && cache.NextCount() == 1);
        REQUIRE(rig.RunFrame());
        if (failure == Failure::Shader) {
            CHECK(cache.HasReadyNext());
            CHECK(rig.PublishAll(MaterialNextVerdict::Drop) == 0 && rig.changed.IsEmpty());
        }

        CHECK(cache.NextCount() == 0 && cache.RetiredCount() == 0);
        CHECK(rig.InfoOf(RootMaterial).desc == old.desc);
        CHECK(rig.InfoOf(RootMaterial).refreshFailed && !rig.InfoOf(RootMaterial).isRefreshing);
        REQUIRE(rig.RunFrame());
        CHECK(cache.NextCount() == 0);

        // 실패했다는 표시는 다음 판이 보일 때까지 남는다(준비하는 동안에도).
        REQUIRE(rig.Save(repaired, {RootMaterial}));
        REQUIRE(rig.RunFrame());
        REQUIRE(rig.RunFrame());
        CHECK(cache.HasReadyNext() && rig.InfoOf(RootMaterial).refreshFailed);
        CHECK(rig.InfoOf(RootMaterial).isRefreshing);
        CHECK(rig.PublishAll() == 1);
        CHECK(!rig.InfoOf(RootMaterial).refreshFailed && !rig.InfoOf(RootMaterial).isRefreshing);
        CHECK(rig.InfoOf(RootMaterial).subsurfaceProfileAssets[1] == FixedId(ProfileA));
        rig.ReleaseRetired();
    }

    // 텍스처를 잘못 저장하면 그것을 가리키는 머티리얼의 새 판도 로드하지 못한다. 텍스처만 고쳐
    // 저장해도 둘 다 새 판이 된다.
    MaterialCacheRig broken;
    REQUIRE(broken.ready && broken.AddTexture(ChangedTexture(TextureA)));
    MaterialCacheRig repaired;
    TextureNode good{TextureA};
    good.alpha = TextureSwizzle::R;
    REQUIRE(repaired.ready && repaired.AddTexture(good));
    MaterialCacheRig rig;
    REQUIRE(StartTextured(rig));
    const MaterialRenderInfo old = rig.InfoOf(TexturedMaterial);
    REQUIRE(rig.Save(broken, {TextureA}));
    TestPackageIo::File* file = rig.io.FindFile(broken.paths[0].View());
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::IoError;
    REQUIRE(rig.RunFrame());
    REQUIRE(rig.RunFrame());
    CHECK(rig.materials->NextCount() == 0 && rig.textures->NextCount() == 0);
    CHECK(rig.InfoOf(TexturedMaterial).desc == old.desc);
    REQUIRE(rig.Save(repaired, {TextureA}));
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(rig.RunFrame());
        (void)rig.PublishAll();
    }

    CHECK(rig.materials->NextCount() == 0 && rig.textures->NextCount() == 0);
    CHECK(rig.TextureOf(TextureA).swizzle.alpha == graphics::SwizzleSource::Red);
    CHECK(rig.InfoOf(TexturedMaterial).desc != old.desc);
    CHECK(rig.InfoOf(TexturedMaterial).desc->textures[0].slot ==
          rig.TextureOf(TextureA).handle.slot);
    rig.ReleaseRetired();
}

// 준비가 실패하면(번역되지 않는 머티리얼) 원인은 이미 남아 있으므로 캐시는 Error도 Warning도 남기지
// 않는다. 지금 판은 남고 실패 표시도 같다. 읽기가 실패하면 캐시가 새 판의 Error를 남긴다
// (AssetSystem 22.11절).
TEST(WorldIntegration_MaterialRenderCacheDoesNotRepeatReportedFailures) {
    for (const bool isPrepareFailure : {false, true}) {
        texture_cache_test::LogErrorCapture logs("WorldIntegration.Materials");
        REQUIRE(logs.started);
        MaterialCacheRig version;
        REQUIRE(CookProfiles(version, {ProfileB, ProfileB}));
        MaterialCacheRig rig;
        REQUIRE(StartProfiles(rig));
        const MaterialRenderInfo old = rig.InfoOf(RootMaterial);
        REQUIRE(rig.Save(version, {RootMaterial}));
        if (isPrepareFailure) {
            rig.preparer.broken = FixedId(RootMaterial);
        } else {
            TestPackageIo::File* file = rig.io.FindFile(version.paths[2].View());
            REQUIRE(file != nullptr);
            file->completeError = ErrorCode::IoError;
        }

        CHECK(rig.materials->Update() == 0 && rig.materials->NextCount() == 1);
        REQUIRE(rig.RunFrame());
        CHECK(rig.materials->NextCount() == 0);
        CHECK(rig.InfoOf(RootMaterial).desc == old.desc && rig.InfoOf(RootMaterial).refreshFailed);
        CHECK(logs.Errors() == (isPrepareFailure ? 0u : 1u) && logs.Warnings() == 0);
        rig.ReleaseRetired();
    }
}

// 첫 로드가 Failed인 머티리얼은 고쳐 저장하면 살아난다. 준비하는 동안 또 저장하면 마지막 판만
// 보인다.
TEST(WorldIntegration_MaterialRenderCacheRefreshRecovers) {
    MaterialCacheRig repaired;
    REQUIRE(CookProfiles(repaired, {ProfileA, ProfileB}));
    MaterialCacheRig last;
    REQUIRE(CookProfiles(last, {ProfileB, ProfileA}));
    MaterialCacheRig rig;
    REQUIRE(CookProfiles(rig, {ProfileA, 0}));
    REQUIRE(rig.Start(true));
    REQUIRE(rig.materials->Acquire(FixedId(RootMaterial)));
    REQUIRE(rig.RunFrame());
    CHECK(rig.InfoOf(RootMaterial).state == MaterialRenderState::Failed);
    CHECK(rig.materials->Update() == 0 && rig.materials->NextCount() == 0);
    REQUIRE(rig.Save(repaired, {RootMaterial}));
    REQUIRE(rig.RunFrame());
    REQUIRE(rig.RunFrame());
    CHECK(rig.materials->HasReadyNext());
    REQUIRE(rig.Save(last, {RootMaterial}));
    CHECK(rig.materials->Update() == 0 && !rig.materials->HasReadyNext());
    REQUIRE(rig.RunFrame());
    CHECK(rig.PublishAll() == 1);
    const MaterialRenderInfo info = rig.InfoOf(RootMaterial);
    REQUIRE(info.state == MaterialRenderState::Ready && info.error == ErrorCode::None);
    CHECK(info.subsurfaceProfileAssets[0] == FixedId(ProfileB));
    rig.ReleaseRetired();
}

// 텍스처를 저장하면 그 텍스처를 가리키는 머티리얼도 새 판을 준비한다. 텍스처가 준비되지 않았으면
// 머티리얼의 새 판은 기다리고, 텍스처가 바뀌는 자리에서 옛 판의 handle을 새로 채워 다시 보낸다.
// 다른 텍스처를 쓰는 머티리얼은 그대로다.
TEST(WorldIntegration_MaterialRenderCacheRefreshTexture) {
    MaterialCacheRig version;
    REQUIRE(version.ready && version.AddTexture(ChangedTexture(TextureA)));
    MaterialCacheRig rig;
    REQUIRE(rig.ready && rig.AddTexture({TextureA}) && rig.AddTexture({TextureB}) &&
            rig.AddTextureMaterial(TexturedMaterial, {TextureA, TextureB}) &&
            rig.AddTextureMaterial(OtherMaterial, {TextureB}) && rig.Start(true));
    MaterialRenderCache& cache = *rig.materials;
    REQUIRE(cache.Acquire(FixedId(TexturedMaterial)));
    REQUIRE(cache.Acquire(FixedId(OtherMaterial)));
    REQUIRE(rig.RunTexturedStart());
    const MaterialRenderInfo old = rig.InfoOf(TexturedMaterial);
    const MaterialRenderInfo other = rig.InfoOf(OtherMaterial);
    REQUIRE(old.state == MaterialRenderState::Ready && other.state == MaterialRenderState::Ready);
    const render::RenderHandle oldTexture = rig.TextureOf(TextureA).handle;
    CHECK(old.desc->textures[0].slot == oldTexture.slot);
    CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 1);

    REQUIRE(rig.Save(version, {TextureA}));
    (void)rig.textures->Update();
    (void)cache.Update();
    CHECK(rig.textures->NextCount() == 1 && cache.NextCount() == 1);
    // 머티리얼을 먼저 읽어도 텍스처의 새 판이 옮겨지기 전에는 Ready가 아니다.
    REQUIRE(rig.RunFrame());
    CHECK(rig.textures->HasReadyNext() && !cache.HasReadyNext());
    CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 2);

    CHECK(rig.PublishAll() == 0);
    REQUIRE(rig.changedTextures.Size() == 1 && rig.refilled.Size() == 1);
    CHECK(rig.changed.IsEmpty() && rig.refilled[0] == FixedId(TexturedMaterial));
    const render::RenderHandle newTexture = rig.TextureOf(TextureA).handle;
    CHECK(!(newTexture == oldTexture));
    // 같은 기술의 칸만 바뀌어도 번호가 오른다. 다른 머티리얼은 그대로다.
    CHECK(rig.InfoOf(TexturedMaterial).desc == old.desc);
    CHECK(rig.InfoOf(TexturedMaterial).revision > old.revision);
    CHECK(rig.InfoOf(OtherMaterial).revision == other.revision);
    CHECK(old.desc->textures[0].slot == newTexture.slot);
    CHECK(old.desc->textures[1].slot == rig.TextureOf(TextureB).handle.slot);

    CHECK(cache.Update() == 1 && cache.HasReadyNext());
    CHECK(rig.PublishAll() == 1 && rig.changed.Size() == 1 && rig.refilled.IsEmpty());
    const MaterialRenderInfo fresh = rig.InfoOf(TexturedMaterial);
    CHECK(fresh.desc != old.desc && fresh.desc->textures[0].slot == newTexture.slot);
    CHECK(rig.InfoOf(OtherMaterial).desc == other.desc);
    // 옛 판이 텍스처 사용자를 쥐고 있다가 놓는다.
    CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 2);
    rig.ReleaseRetired();
    CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 1);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 2);
    REQUIRE(cache.Release(FixedId(TexturedMaterial)));
    REQUIRE(cache.Release(FixedId(OtherMaterial)));
    CHECK(rig.textures->Count() == 0);
}

// 텍스처를 읽는 배율은 지금 보이는 파라미터 값으로 계산한다: 저장하지 않은 기본값과 새 판을
// 따라가고, 옛 배열은 놓을 때까지 읽을 수 있다.
TEST(WorldIntegration_MaterialRenderCacheTextureScales) {
    constexpr double Saved = 2.0;
    constexpr double Edited = 5.0;
    constexpr double Next = 0.5;
    MaterialCacheRig version;
    REQUIRE(version.ready && version.AddTexture({TextureA}) &&
            version.AddTiledMaterial(TexturedMaterial, TextureA, Next));
    MaterialCacheRig rig;
    REQUIRE(rig.ready && rig.AddTexture({TextureA}) &&
            rig.AddTiledMaterial(TexturedMaterial, TextureA, Saved) && rig.Start(true));
    MaterialRenderCache& cache = *rig.materials;
    const AssetId owner = FixedId(TexturedMaterial);
    REQUIRE(cache.Acquire(owner) && rig.RunTexturedStart());
    REQUIRE(rig.InfoOf(TexturedMaterial).state == MaterialRenderState::Ready);
    const auto shows = [&rig](double scale) noexcept {
        const Span<const MaterialTextureScale> scales = rig.InfoOf(TexturedMaterial).textureScales;
        return scales.Size() == 1 && scales[0] == MaterialTextureScale{0, 0, scale};
    };
    CHECK(shows(Saved));

    const MaterialDraftDefault edited{.owner = owner,
                                      .parameterId = PostParameter,
                                      .type = material::MaterialParameterType::Scalar,
                                      .values = {Edited}};
    const Span<const MaterialTextureScale> old = rig.InfoOf(TexturedMaterial).textureScales;
    REQUIRE(cache.SetDraftDefaults(owner, Span<const MaterialDraftDefault>(&edited, 1)));
    CHECK(shows(Saved));
    CHECK(rig.PublishAll() == 1 && rig.refilled.Size() == 1 && shows(Edited));
    CHECK(old.Size() == 1 && old[0].scale == Saved);
    rig.ReleaseRetired();
    REQUIRE(cache.SetDraftDefaults(owner, {}));
    cache.ReleaseDraftDefaults(owner);
    CHECK(rig.PublishAll() == 1 && shows(Saved));
    rig.ReleaseRetired();

    REQUIRE(rig.Save(version, {TexturedMaterial}) && rig.RunFrame());
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    CHECK(shows(Saved));
    CHECK(rig.PublishAll() == 1 && shows(Next));
    REQUIRE(cache.Release(owner));
}

// toon 패턴 텍스처의 새 판은 그 텍스처를 쓰는 머티리얼의 패턴 handle을 제자리에서 바꾸고, 텍스처
// 사용자는 옛 판을 놓을 때 준다.
TEST(WorldIntegration_MaterialRenderCacheRefreshToonPattern) {
    const uint64 slots[2] = {ToonA, ToonB};
    const auto cook = [&slots](MaterialCacheRig& rig) noexcept {
        return rig.ready && rig.AddTexture({TextureA}) &&
               rig.AddToonProfile(ToonA, ExtinctionA, TextureA) &&
               rig.AddToonProfile(ToonB, ExtinctionB) && rig.AddToonMaterial(RootMaterial, slots);
    };
    MaterialCacheRig version;
    REQUIRE(cook(version));
    MaterialCacheRig rig;
    REQUIRE(cook(rig) && rig.Start(true));
    MaterialRenderCache& cache = *rig.materials;
    REQUIRE(cache.Acquire(FixedId(RootMaterial)));
    REQUIRE(rig.RunTexturedStart());
    const MaterialRenderInfo old = rig.InfoOf(RootMaterial);
    REQUIRE(old.state == MaterialRenderState::Ready && old.toonProfiles.Size() == 2);
    const render::RenderHandle oldTexture = rig.TextureOf(TextureA).handle;
    CHECK(old.toonProfiles[0]->patterns[0].texture.slot == oldTexture.slot);
    CHECK(old.toonProfiles[0]->patterns[0].width != 0);
    CHECK(old.toonProfiles[1]->patterns[0].texture == render::RenderTextureRef{});
    CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 1);

    REQUIRE(rig.Save(version, {TextureA}));
    (void)rig.textures->Update();
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    REQUIRE(rig.textures->HasReadyNext());
    (void)rig.PublishAll();
    const render::RenderHandle newTexture = rig.TextureOf(TextureA).handle;
    CHECK(!(newTexture == oldTexture));
    const MaterialRenderInfo fresh = rig.InfoOf(RootMaterial);
    REQUIRE(fresh.toonProfiles.Size() == 2);
    CHECK(fresh.toonProfiles[0]->patterns[0].texture.slot == newTexture.slot);
    CHECK(rig.refilled.Size() + rig.changed.Size() == 1);
    // 남은 새 판도 옮긴다.
    (void)cache.Update();
    (void)rig.PublishAll();
    rig.ReleaseRetired();
    CHECK(cache.NextCount() == 0 && rig.textures->UsersOf(FixedId(TextureA)) == 1);
    REQUIRE(cache.Release(FixedId(RootMaterial)));
    CHECK(rig.textures->Count() == 0);
}

// 꺼져 있으면 표의 텍스처가 모두 올라올 때까지 WaitingTextures다. 켜져 있으면 꼬리만으로
// Ready다. 나머지가 올라와도 기술과 handle은 그대로다.
TEST(WorldIntegration_MaterialRenderCacheWaitsForStreamedTextures) {
    for (const bool enabled : {false, true}) {
        TextureNode node{TextureA};
        node.side = 16;
        node.sidecar = true;
        MaterialCacheRig rig;
        REQUIRE(rig.ready && rig.AddTexture(node) &&
                rig.AddTextureMaterial(TexturedMaterial, {TextureA}) && rig.Start());
        rig.textures->Streamer().SetEnabled(enabled);
        rig.streamed.hold = true;
        REQUIRE(rig.materials->Acquire(FixedId(TexturedMaterial)));
        for (uint32 frame = 0; frame < 6; ++frame) {
            REQUIRE(rig.RunFrame());
        }

        CHECK(rig.InfoOf(TexturedMaterial).state ==
              (enabled ? MaterialRenderState::Ready : MaterialRenderState::WaitingTextures));
        const render::RenderHandle handle = rig.TextureOf(TextureA).handle;
        CHECK(!handle.IsNull());
        rig.streamed.hold = false;
        rig.streamed.Complete();
        for (uint32 frame = 0; frame < 12; ++frame) {
            REQUIRE(rig.RunFrame());
        }

        const MaterialRenderInfo info = rig.InfoOf(TexturedMaterial);
        REQUIRE(info.state == MaterialRenderState::Ready && info.desc != nullptr);
        CHECK(info.desc->textures[0].slot == handle.slot);
        CHECK(rig.TextureOf(TextureA).handle == handle);
        REQUIRE(rig.materials->Release(FixedId(TexturedMaterial)));
        CHECK(rig.textures->Count() == 0);
    }
}

// 셰이더 하나라도 모든 mip이 필요한 텍스처는 스트리밍이 켜져 있어도 모든 mip을 기다린다. 같은
// 머티리얼의 다른 텍스처는 꼬리로 그린다. 놓을 때 잡은 종류로 놓는다(다르면 항목이 남는다).
TEST(WorldIntegration_MaterialRenderCacheWholeResidentTextures) {
    struct Case {
        TestSlot slots[3];
        usize count;
        // 꼬리만 있을 때 그릴 수 있는가다. B는 꼬리뿐인 작은 텍스처다.
        bool tailIsEnough;
        uint8 virtualTextureOutputs = 0;
    };

    const Case cases[] = {// 표시가 없다.
                          {{{0, 0, false}, {0, 1, false}}, 2, true},
                          {{{0, 0, true}, {0, 1, false}}, 2, false},
                          // 다른 텍스처의 표시다.
                          {{{0, 0, false}, {0, 1, true}}, 2, true},
                          // 두 slot이 같은 텍스처를 읽고 둘째만 표시가 있다.
                          {{{0, 0, false}, {0, 0, true}, {0, 1, false}}, 3, false},
                          // 둘째 셰이더에만 표시가 있다.
                          {{{0, 0, false}, {1, 1, false}, {1, 0, true}}, 3, false},
                          // 표시가 있는 셰이더 뒤에 없는 셰이더가 온다.
                          {{{0, 0, true}, {1, 0, false}, {1, 1, false}}, 3, false},
                          // 가상 텍스처에 그려도 기다리지 않는다.
                          {{{0, 0, false}, {0, 1, false}}, 2, true, 1}};
    for (const Case& item : cases) {
        TextureNode node{TextureA};
        node.side = 16;
        node.sidecar = true;
        const uint64 table[] = {TextureA, TextureB};
        MaterialCacheRig rig;
        REQUIRE((rig.ready && rig.AddTexture(node) && rig.AddTexture({TextureB}) &&
                 rig.AddSlotMaterial(TexturedMaterial, table,
                                     Span<const TestSlot>(item.slots, item.count),
                                     item.virtualTextureOutputs) &&
                 rig.Start()));
        rig.textures->Streamer().SetEnabled(true);
        rig.streamed.hold = true;
        REQUIRE(rig.materials->Acquire(FixedId(TexturedMaterial)));
        for (uint32 frame = 0; frame < 6; ++frame) {
            REQUIRE(rig.RunFrame());
        }

        CHECK(rig.InfoOf(TexturedMaterial).state == (item.tailIsEnough
                                                         ? MaterialRenderState::Ready
                                                         : MaterialRenderState::WaitingTextures));
        rig.streamed.hold = false;
        rig.streamed.Complete();
        for (uint32 frame = 0; frame < 12; ++frame) {
            REQUIRE(rig.RunFrame());
        }

        const MaterialRenderInfo info = rig.InfoOf(TexturedMaterial);
        REQUIRE((info.state == MaterialRenderState::Ready && info.desc != nullptr));
        CHECK(info.desc->textures[0].slot == rig.TextureOf(TextureA).handle.slot);
        CHECK(info.desc->textures[1].slot == rig.TextureOf(TextureB).handle.slot);
        CHECK(info.drawsVirtualTextures == (item.virtualTextureOutputs != 0));
        REQUIRE(rig.materials->Release(FixedId(TexturedMaterial)));
        CHECK(rig.textures->Count() == 0);
    }
}

// 큰 mip을 읽지 못하면 있는 mip으로 그린다. 텍스처를 아예 만들지 못하면 다른 실패처럼 그 칸이 비고
// 머티리얼은 그려진다.
TEST(WorldIntegration_MaterialRenderCacheWholeResidentFailure) {
    for (const bool texture : {false, true}) {
        TextureNode node{TextureA};
        node.side = 16;
        // 큰 mip을 따로 두지 않으면 한 번에 만들고, 바이트 수가 틀리면 아무것도 남지 않는다.
        node.sidecar = !texture;
        node.wrongByteSize = texture;
        const uint64 table[] = {TextureA};
        const TestSlot slot{0, 0, true};
        MaterialCacheRig rig;
        REQUIRE((rig.ready && rig.AddTexture(node) &&
                 rig.AddSlotMaterial(TexturedMaterial, table, Span<const TestSlot>(&slot, 1)) &&
                 rig.Start()));
        rig.textures->Streamer().SetEnabled(true);
        rig.streamed.hold = true;
        REQUIRE(rig.materials->Acquire(FixedId(TexturedMaterial)));
        for (uint32 frame = 0; frame < 12; ++frame) {
            REQUIRE(rig.RunFrame());
            rig.streamed.FailFirst(ErrorCode::IoError);
        }

        const MaterialRenderInfo info = rig.InfoOf(TexturedMaterial);
        REQUIRE((info.state == MaterialRenderState::Ready && info.desc != nullptr));
        // 모든 mip을 바라는 쪽에는 둘 다 실패다. 꼬리로 그릴 수 있으면 handle이 있다.
        const TextureRenderInfo shown = rig.TextureOf(TextureA);
        CHECK(shown.state == TextureRenderState::Failed);
        CHECK(shown.handle.IsNull() == texture);
        CHECK(info.desc->textures[0].slot == shown.handle.slot);
        REQUIRE(rig.materials->Release(FixedId(TexturedMaterial)));
        CHECK(rig.textures->Count() == 0);
    }
}

// 읽지 못했던 큰 mip을 뒤에 읽으면, 모든 mip을 바라던 머티리얼을 다시 채운 것으로 알린다. handle이
// 그대로라 렌더러는 이 알림으로만 가상 텍스처의 페이지를 다시 그린다. 페이지에 그리는 출력이 있든
// 없든 같다.
TEST(WorldIntegration_MaterialRenderCacheWholeResidentRecovers) {
    for (const uint8 outputs : {uint8{0}, uint8{1}}) {
        TextureNode node{TextureA};
        node.side = 16;
        node.sidecar = true;
        const uint64 table[] = {TextureA};
        const TestSlot slot{0, 0, true};
        MaterialCacheRig rig;
        REQUIRE((
            rig.ready && rig.AddTexture(node) &&
            rig.AddSlotMaterial(TexturedMaterial, table, Span<const TestSlot>(&slot, 1), outputs) &&
            rig.Start()));
        rig.textures->Streamer().SetEnabled(true);
        rig.streamed.hold = true;
        REQUIRE(rig.materials->Acquire(FixedId(TexturedMaterial)));
        for (uint32 frame = 0; frame < 12; ++frame) {
            REQUIRE(rig.RunFrame());
            rig.streamed.FailFirst(ErrorCode::IoError);
        }

        REQUIRE(rig.InfoOf(TexturedMaterial).state == MaterialRenderState::Ready);
        const TextureRenderInfo failed = rig.TextureOf(TextureA);
        REQUIRE((failed.state == TextureRenderState::Failed && !failed.handle.IsNull()));
        (void)rig.PublishAll();
        CHECK(rig.refilled.IsEmpty() && rig.changed.IsEmpty());

        // 켜고 끄면 멈춘 것을 한 번 더 해 본다.
        rig.streamed.hold = false;
        rig.streamed.Complete();
        rig.textures->Streamer().SetEnabled(false);
        for (uint32 frame = 0; frame < 12; ++frame) {
            REQUIRE(rig.RunFrame());
        }

        REQUIRE(rig.TextureOf(TextureA).state == TextureRenderState::Ready);
        CHECK(rig.TextureOf(TextureA).handle == failed.handle);
        (void)rig.PublishAll();
        REQUIRE(rig.refilled.Size() == 1);
        CHECK(rig.refilled[0] == FixedId(TexturedMaterial) && rig.changed.IsEmpty());
        REQUIRE(rig.materials->Release(FixedId(TexturedMaterial)));
        CHECK(rig.textures->Count() == 0);
    }
}

// 텍스처는 그대로이고 표시만 바뀐 새 판이다. 두 판이 저마다의 종류로 잡고 놓는다.
TEST(WorldIntegration_MaterialRenderCacheWholeResidentChanges) {
    for (const bool whole : {false, true}) {
        TextureNode node{TextureA};
        node.side = 16;
        node.sidecar = true;
        const uint64 table[] = {TextureA};
        const TestSlot oldSlot{0, 0, !whole};
        const TestSlot newSlot{0, 0, whole};
        MaterialCacheRig version;
        REQUIRE(
            (version.ready && version.AddTexture(node) &&
             version.AddSlotMaterial(TexturedMaterial, table, Span<const TestSlot>(&newSlot, 1))));
        MaterialCacheRig rig;
        REQUIRE((rig.ready && rig.AddTexture(node) &&
                 rig.AddSlotMaterial(TexturedMaterial, table, Span<const TestSlot>(&oldSlot, 1)) &&
                 rig.Start(true)));
        rig.textures->Streamer().SetEnabled(true);
        MaterialRenderCache& cache = *rig.materials;
        REQUIRE(cache.Acquire(FixedId(TexturedMaterial)));
        for (uint32 frame = 0; frame < 12; ++frame) {
            REQUIRE(rig.RunFrame());
        }

        const MaterialRenderInfo old = rig.InfoOf(TexturedMaterial);
        REQUIRE(old.state == MaterialRenderState::Ready);
        REQUIRE(rig.Save(version, {TexturedMaterial}));
        for (uint32 frame = 0; frame < 6; ++frame) {
            REQUIRE(rig.RunFrame());
        }

        CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 2);
        CHECK(rig.PublishAll() == 1);
        CHECK(rig.InfoOf(TexturedMaterial).desc != old.desc);
        rig.ReleaseRetired();
        CHECK(rig.textures->UsersOf(FixedId(TextureA)) == 1);
        REQUIRE(cache.Release(FixedId(TexturedMaterial)));
        CHECK(rig.textures->Count() == 0);
    }
}

// 크기를 재지 않는 사용자가 있는 동안에만 텍스처마다 하나씩 센다. 새 판은 풀리면 세고, 놓기를
// 기다리는 옛 판은 놓을 때까지 센다. 잡은 적 없는 종류로는 놓을 수 없다.
TEST(WorldIntegration_MaterialRenderCacheUserKinds) {
    MaterialCacheRig version;
    REQUIRE(version.ready && version.AddTexture({TextureA}) && version.AddTexture({TextureB}) &&
            version.AddTextureMaterial(TexturedMaterial, {TextureB}));
    MaterialCacheRig rig;
    REQUIRE(StartTextured(rig));
    MaterialRenderCache& cache = *rig.materials;
    const AssetId material = FixedId(TexturedMaterial);
    const auto countOf = [&rig](uint64 texture) noexcept {
        return rig.textures->Streamer().UnmeasuredUsersOf(FixedId(texture));
    };
    // StartTextured가 기본값(재지 않는다)으로 하나 잡았다.
    CHECK(cache.UnmeasuredUsersOf(material) == 1 && countOf(TextureA) == 1);
    REQUIRE(cache.Acquire(material) && cache.Acquire(material, MaterialUserKind::Measured));
    CHECK(cache.UsersOf(material) == 3 && countOf(TextureA) == 1);

    REQUIRE(rig.Save(version, {TexturedMaterial}));
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    REQUIRE(rig.RunFrame());
    REQUIRE(cache.HasReadyNext());
    CHECK(countOf(TextureA) == 1 && countOf(TextureB) == 1);
    CHECK(rig.PublishAll() == 1);
    CHECK(countOf(TextureA) == 1 && countOf(TextureB) == 1);
    rig.ReleaseRetired();
    CHECK(countOf(TextureA) == 0 && countOf(TextureB) == 1);

    REQUIRE(cache.Release(material));
    CHECK(countOf(TextureB) == 1);
    REQUIRE(cache.Release(material));
    CHECK(cache.UsersOf(material) == 1 && countOf(TextureB) == 0);
    CHECK(cache.Release(material).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.UsersOf(material) == 1);
    // 이미 그리는 머티리얼에 재지 않는 사용자가 다시 생기면 바로 센다.
    REQUIRE(cache.Acquire(material));
    CHECK(countOf(TextureB) == 1);
    REQUIRE(cache.Release(material, MaterialUserKind::Measured));
    CHECK(cache.Release(material, MaterialUserKind::Measured).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(cache.Release(material));
    CHECK(cache.Release(material).Error() == ErrorCode::NotFound);
    CHECK(countOf(TextureB) == 0 && rig.textures->Count() == 0);
}

// profile 텍스처는 켜져 있어도 모든 mip을 기다린다. 셰이더가 받는 크기와 mip 수가 원래 값이다.
// 읽지 못한 텍스처가 뒤에 올라오면 그 값으로 다시 채운다.
TEST(WorldIntegration_MaterialRenderCacheProfileTexturesLoadWhole) {
    const uint64 slots[2] = {ToonA, ToonB};
    for (const bool enabled : {false, true}) {
        for (const bool fails : {false, true}) {
            TextureNode node{TextureA};
            node.side = 16;
            node.sidecar = true;
            MaterialCacheRig rig;
            REQUIRE(rig.ready && rig.AddTexture(node) &&
                    rig.AddToonProfile(ToonA, ExtinctionA, TextureA) &&
                    rig.AddToonProfile(ToonB, ExtinctionB) &&
                    rig.AddToonMaterial(RootMaterial, slots) && rig.Start(true));
            rig.textures->Streamer().SetEnabled(enabled);
            rig.streamed.hold = true;
            REQUIRE(rig.materials->Acquire(FixedId(RootMaterial)));
            for (uint32 frame = 0; frame < 8; ++frame) {
                REQUIRE(rig.RunFrame());
                if (fails) {
                    rig.streamed.FailFirst(ErrorCode::IoError);
                } else {
                    CHECK(rig.InfoOf(RootMaterial).state != MaterialRenderState::Ready);
                }
            }

            rig.streamed.hold = false;
            rig.streamed.Complete();
            for (uint32 frame = 0; frame < 12; ++frame) {
                REQUIRE(rig.RunFrame());
            }

            MaterialRenderInfo info = rig.InfoOf(RootMaterial);
            REQUIRE(info.state == MaterialRenderState::Ready && info.toonProfiles.Size() == 2);
            if (fails) {
                CHECK(info.toonProfiles[0]->patterns[0].width != 16);
                rig.textures->Streamer().SetEnabled(!enabled);
                for (uint32 frame = 0; frame < 12; ++frame) {
                    REQUIRE(rig.RunFrame());
                }

                (void)rig.PublishAll();
                CHECK(rig.changedTextures.Size() == 1 && rig.refilled.Size() == 1);
                info = rig.InfoOf(RootMaterial);
                REQUIRE(info.toonProfiles.Size() == 2);
            }

            const render::RenderProfileTexture& pattern = info.toonProfiles[0]->patterns[0];
            CHECK(pattern.texture.slot == rig.TextureOf(TextureA).handle.slot);
            CHECK(pattern.width == 16 && pattern.height == 16 && pattern.mips == 5);
            REQUIRE(rig.materials->Release(FixedId(RootMaterial)));
        }
    }
}

// 텍스처의 차원이 바뀌면 옛 판의 칸은 비운다(옛 셰이더는 옛 차원으로 읽는다). 새 판은 새 handle을
// 받는다.
TEST(WorldIntegration_MaterialRenderCacheRefreshTextureDimension) {
    MaterialCacheRig version;
    TextureNode array{TextureA};
    array.dimension = TextureDimension::Texture2DArray;
    REQUIRE(version.ready && version.AddTexture(array));
    MaterialCacheRig rig;
    REQUIRE(StartTextured(rig));
    const MaterialRenderInfo old = rig.InfoOf(TexturedMaterial);
    REQUIRE(rig.Save(version, {TextureA}));
    REQUIRE(rig.RunFrame());
    REQUIRE(rig.RunFrame());
    REQUIRE(rig.textures->HasReadyNext());
    CHECK(rig.PublishAll() == 0 && rig.refilled.Size() == 1);
    CHECK(rig.TextureOf(TextureA).dimension == graphics::TextureDimension::Texture2DArray);
    CHECK(old.desc->textures[0].slot == render::RenderTextureRef{}.slot);
    CHECK(rig.materials->Update() == 1);
    CHECK(rig.PublishAll() == 1);
    CHECK(rig.InfoOf(TexturedMaterial).desc->textures[0].slot ==
          rig.TextureOf(TextureA).handle.slot);
    rig.ReleaseRetired();
}

// 실행 중에 render target의 크기를 바꾸는 동안에도 머티리얼은 지금 텍스처로 준비되고, 바뀌면 그
// 칸만 새 handle이 된다. 다시 저장해서 크기가 바뀔 때는 텍스처의 새 판을 기다린다.
TEST(WorldIntegration_MaterialRenderCacheRenderTargetReshape) {
    MaterialCacheRig rig;
    REQUIRE(rig.ready && rig.AddRenderTarget({TextureA}) &&
            rig.AddTextureMaterial(TexturedMaterial, {TextureA}) &&
            rig.AddTextureMaterial(OtherMaterial, {TextureA}) && rig.Start(true));
    MaterialRenderCache& cache = *rig.materials;
    REQUIRE(cache.Acquire(FixedId(TexturedMaterial)));
    REQUIRE(rig.RunTexturedStart());
    const MaterialRenderInfo old = rig.InfoOf(TexturedMaterial);
    REQUIRE(old.state == MaterialRenderState::Ready);
    const render::RenderHandle oldTexture = rig.TextureOf(TextureA).handle;
    CHECK(old.desc->textures[0].slot == oldTexture.slot);

    RenderTargetShape shape;
    shape.sizeX = 32;
    shape.sizeY = 16;
    REQUIRE(rig.textures->ReshapeRenderTarget(FixedId(TextureA), shape));
    CHECK(rig.textures->NextCount() == 1 && !rig.TextureOf(TextureA).refreshing);
    // 바꾸는 동안 처음 준비된 머티리얼은 칸을 비우지 않는다.
    REQUIRE(cache.Acquire(FixedId(OtherMaterial)));
    REQUIRE(rig.RunTexturedStart());
    REQUIRE(rig.InfoOf(OtherMaterial).state == MaterialRenderState::Ready);
    CHECK(rig.InfoOf(OtherMaterial).desc->textures[0].slot == oldTexture.slot);

    CHECK(rig.PublishAll() == 0);
    CHECK(rig.changedTextures.Size() == 1 && rig.refilled.Size() == 2);
    const render::RenderHandle newTexture = rig.TextureOf(TextureA).handle;
    CHECK(!(newTexture == oldTexture));
    CHECK(rig.InfoOf(TexturedMaterial).desc->textures[0].slot == newTexture.slot);
    CHECK(rig.InfoOf(OtherMaterial).desc->textures[0].slot == newTexture.slot);
    CHECK(rig.InfoOf(TexturedMaterial).desc->textureExtents[0].x == 32);
    rig.ReleaseRetired();
    REQUIRE(cache.Release(FixedId(TexturedMaterial)));
    REQUIRE(cache.Release(FixedId(OtherMaterial)));
    CHECK(rig.textures->Count() == 0);
}

// 정수 형식의 render target은 머티리얼의 칸에 묶지 않는다. 처음부터 정수여도, 실행 중에 정수로
// 바뀌어도 그 칸은 비고, float 형식이 되면 다시 채운다. Error는 정수 형식이 될 때마다 하나다.
TEST(WorldIntegration_MaterialRenderCacheIntegerRenderTarget) {
    LogErrorCapture logs("WorldIntegration.Materials");
    REQUIRE(logs.started);
    MaterialCacheRig rig;
    RenderTargetNode integer{TextureA};
    integer.format = RenderTargetTextureFormat::R32Uint;
    REQUIRE(rig.ready && rig.AddRenderTarget(integer) &&
            rig.AddTextureMaterial(TexturedMaterial, {TextureA}) && rig.Start(true));
    MaterialRenderCache& cache = *rig.materials;
    REQUIRE(cache.Acquire(FixedId(TexturedMaterial)));
    REQUIRE(rig.RunTexturedStart());
    REQUIRE(rig.InfoOf(TexturedMaterial).state == MaterialRenderState::Ready);
    CHECK(!ReadsAsFloat(rig.TextureOf(TextureA)));
    const SlotHandle none = render::RenderTextureRef{}.slot;
    CHECK(rig.InfoOf(TexturedMaterial).desc->textures[0].slot == none);
    CHECK(logs.Errors() == 1);

    const auto reshape = [&rig](RenderTargetTextureFormat format) noexcept {
        RenderTargetShape shape;
        shape.sizeX = 8;
        shape.sizeY = 4;
        shape.format = format;
        return rig.textures->ReshapeRenderTarget(FixedId(TextureA), shape).IsOk() &&
               rig.RunFrame() && rig.PublishAll() == 0 && rig.refilled.Size() == 1;
    };
    REQUIRE(reshape(RenderTargetTextureFormat::R32Float));
    const render::RenderHandle readable = rig.TextureOf(TextureA).handle;
    CHECK(ReadsAsFloat(rig.TextureOf(TextureA)));
    CHECK(rig.InfoOf(TexturedMaterial).desc->textures[0].slot == readable.slot);
    CHECK(rig.InfoOf(TexturedMaterial).desc->textureExtents[0].x == 8);

    CHECK(logs.Errors() == 1);

    REQUIRE(reshape(RenderTargetTextureFormat::R32Sint));
    CHECK(rig.InfoOf(TexturedMaterial).desc->textures[0].slot == none);
    CHECK(rig.InfoOf(TexturedMaterial).desc->textureExtents[0].x ==
          render::RenderTextureExtent{}.x);
    CHECK(logs.Errors() == 2);
    // 정수 형식에서 정수 형식으로 바뀌면 다시 알리지 않는다.
    REQUIRE(reshape(RenderTargetTextureFormat::R32Uint));
    CHECK(rig.InfoOf(TexturedMaterial).desc->textures[0].slot == none);
    CHECK(logs.Errors() == 2);
    REQUIRE(reshape(RenderTargetTextureFormat::RGBA8));
    CHECK(!(rig.InfoOf(TexturedMaterial).desc->textures[0].slot == none));
    CHECK(logs.Errors() == 2);
    rig.ReleaseRetired();
    REQUIRE(cache.Release(FixedId(TexturedMaterial)));
    CHECK(rig.textures->Count() == 0);
}

// 정수 형식으로 다시 저장한 render target을 기다리는 칸은 새 판이 온 뒤에 한 번만 알린다.
TEST(WorldIntegration_MaterialRenderCacheWaitingIntegerRenderTarget) {
    LogErrorCapture logs("WorldIntegration.Materials");
    REQUIRE(logs.started);
    RenderTargetNode saved{TextureA};
    saved.format = RenderTargetTextureFormat::R32Uint;
    MaterialCacheRig version;
    REQUIRE(version.ready && version.AddRenderTarget(saved));
    MaterialCacheRig rig;
    REQUIRE(rig.ready && rig.AddRenderTarget({TextureA}) &&
            rig.AddTextureMaterial(TexturedMaterial, {TextureA}) &&
            rig.AddTextureMaterial(OtherMaterial, {TextureA}) && rig.Start(true));
    MaterialRenderCache& cache = *rig.materials;
    REQUIRE(cache.Acquire(FixedId(TexturedMaterial)));
    REQUIRE(rig.RunTexturedStart());
    const SlotHandle none = render::RenderTextureRef{}.slot;
    CHECK(!(rig.InfoOf(TexturedMaterial).desc->textures[0].slot == none));
    REQUIRE(cache.Acquire(FixedId(OtherMaterial)));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Save(version, {TextureA}));
    (void)rig.textures->Update();
    (void)cache.Update();
    REQUIRE(rig.InfoOf(OtherMaterial).state == MaterialRenderState::Ready);
    CHECK(rig.InfoOf(OtherMaterial).desc->textures[0].slot == none);
    CHECK(cache.HasBlankTextures() && logs.Errors() == 0);

    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(rig.RunFrame());
        (void)rig.PublishAll();
    }

    CHECK(!ReadsAsFloat(rig.TextureOf(TextureA)) && !cache.HasBlankTextures());
    CHECK(rig.InfoOf(TexturedMaterial).desc->textures[0].slot == none);
    CHECK(rig.InfoOf(OtherMaterial).desc->textures[0].slot == none);
    // 머티리얼마다 하나다.
    CHECK(logs.Errors() == 2);
}

// 텍스처의 새 판을 준비하는 동안 처음 준비된 머티리얼은 그 칸을 비우고 Ready가 된다. 텍스처의 새
// 판이 실패하면 바뀐 텍스처가 없어도 옛 handle로 칸을 채워 다시 보낸다.
TEST(WorldIntegration_MaterialRenderCacheRefreshTextureFailureFillsBlank) {
    MaterialCacheRig version;
    REQUIRE(version.ready && version.AddTexture(ChangedTexture(TextureA)));
    MaterialCacheRig rig;
    REQUIRE(rig.ready && rig.AddTexture({TextureA}) && rig.AddTexture({TextureB}) &&
            rig.AddTextureMaterial(TexturedMaterial, {TextureA}) &&
            rig.AddTextureMaterial(OtherMaterial, {TextureA}) && rig.Start(true));
    MaterialRenderCache& cache = *rig.materials;
    REQUIRE(cache.Acquire(FixedId(TexturedMaterial)));
    REQUIRE(rig.RunTexturedStart());
    const render::RenderHandle texture = rig.TextureOf(TextureA).handle;
    REQUIRE(!texture.IsNull());
    // 두 번째 머티리얼은 읽었지만 아직 풀지 않았다.
    REQUIRE(cache.Acquire(FixedId(OtherMaterial)));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Save(version, {TextureA}));
    TestPackageIo::File* file = rig.io.FindFile(version.paths[0].View());
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::IoError;
    (void)rig.textures->Update();
    (void)cache.Update();
    const MaterialRenderInfo other = rig.InfoOf(OtherMaterial);
    REQUIRE(other.state == MaterialRenderState::Ready);
    CHECK(other.desc->textures[0].slot == render::RenderTextureRef{}.slot);
    CHECK(cache.HasBlankTextures());
    CHECK(rig.PublishAll() == 0 && rig.refilled.IsEmpty() && cache.HasBlankTextures());

    REQUIRE(rig.RunFrame());
    CHECK(rig.textures->NextCount() == 0 && cache.NextCount() == 0);
    CHECK(rig.PublishAll() == 0 && rig.changedTextures.IsEmpty());
    REQUIRE(rig.refilled.Size() == 1);
    CHECK(rig.refilled[0] == FixedId(OtherMaterial) && !cache.HasBlankTextures());
    CHECK(rig.InfoOf(OtherMaterial).desc->textures[0].slot == texture.slot);
    CHECK(rig.PublishAll() == 0 && rig.refilled.IsEmpty());
}

// 새 판을 준비하는 동안의 Release·Shutdown은 두 판의 텍스처 사용자와 lease를 모두 놓는다.
TEST(WorldIntegration_MaterialRenderCacheRefreshRelease) {
    MaterialCacheRig version;
    REQUIRE(version.ready && version.AddTexture({TextureA}) && version.AddTexture({TextureB}) &&
            version.AddTextureMaterial(TexturedMaterial, {TextureB}));
    for (const bool shutdown : {false, true}) {
        for (const bool prepared : {false, true}) {
            MaterialCacheRig rig;
            REQUIRE(StartTextured(rig));
            REQUIRE(rig.Save(version, {TexturedMaterial}));
            CHECK(rig.materials->Update() == 0 && rig.materials->NextCount() == 1);
            if (prepared) {
                REQUIRE(rig.RunFrame());
                REQUIRE(rig.RunFrame());
                CHECK(rig.materials->HasReadyNext() && rig.textures->Count() == 2);
            }

            if (shutdown) {
                rig.materials->Shutdown();
            } else {
                REQUIRE(rig.materials->Release(FixedId(TexturedMaterial)));
            }

            CHECK(rig.materials->Count() == 0 && rig.textures->Count() == 0);
            for (uint32 round = 0; round < 4; ++round) {
                REQUIRE(rig.Settle());
            }

            CHECK(rig.ResidentUnits() == 0);
        }
    }
}

} // namespace material_render_cache_tests_file
