#include "PostProcessMaterialTestSupport.h"
#include "RenderSceneTestSupport.h"
#include <AssetRuntime/Tests/LoaderTestSupport.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <CurveAssets/CurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <RenderData/PostCurve.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Camera/CameraComponent.h>
#include <World/PostProcess/PostProcessAssets.generated.h>
#include <World/PostProcess/PostProcessAssets.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/PostProcess/PostProcessSettings.generated.h>
#include <WorldIntegration/Rendering/PostProcessView.h>

// 후처리 에셋 시험이다(Docs/Design/Renderer 51.9.3절 PP6a2): 볼륨의 텍스처·커브를 잡고 놓기, 층
// 순서대로 view에 싣기, 읽는 중·쓸 수 없는 에셋 건너뛰기.
using namespace rocks;
using namespace rocks::test::render_scene_test_support;
namespace post_process_asset_cache_tests_file {

namespace {

constexpr AssetId LutA{Guid{0x5050415353455400ull, 1}};
constexpr AssetId LutB{Guid{0x5050415353455400ull, 2}};
constexpr AssetId Dirt{Guid{0x5050415353455400ull, 3}};
constexpr AssetId Cube{Guid{0x5050415353455400ull, 4}};
constexpr AssetId Rain{Guid{0x5050415353455400ull, 5}};
constexpr AssetId Storm{Guid{0x5050415353455400ull, 6}};
constexpr AssetId RainRoot{Guid{0x5050415353455400ull, 7}};
// 후처리가 쥔 머티리얼의 사용자 수다. 텍스처 크기를 재지 않는 쓰임이라 연결이
// MaterialUserKind::Unmeasured로 하나 더 잡는다.
constexpr int32 MaterialUsers = 2;

bool Same(float value, float expected) noexcept {
    const float difference = value - expected;
    return difference < 1.0e-5f && difference > -1.0e-5f;
}

// 렌더 장면 시험 장면에 후처리 볼륨을 더하는 도우미다.
struct PostRig {
    // 어디서나 걸리는 볼륨이다.
    ObjectHandle AddVolume(float priority, float weight = 1.0f) noexcept {
        auto actor = scene.world->SpawnActor<SceneActor>();
        if (!actor) {
            return {};
        }

        lastActor = actor.Value();
        auto added = scene.world->AddComponent<PostProcessComponent>(actor.Value());
        if (!added) {
            return {};
        }

        (void)scene.world->With<PostProcessComponent>(
            added.Value(), [&](PostProcessComponent& component) noexcept {
                CHECK(component.SetPriority(priority));
                CHECK(component.SetBlendWeight(weight));
            });
        return added.Value();
    }

    // 카메라 컴포넌트를 새 Actor에 더한다.
    ObjectHandle AddCamera() noexcept {
        auto actor = scene.world->SpawnActor<SceneActor>();
        if (!actor) {
            return {};
        }

        lastActor = actor.Value();
        auto added = scene.world->AddComponent<CameraComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    // 볼륨의 에셋 값을 고친다.
    template <class Edit>
    bool EditAssets(ObjectHandle volume, Edit&& edit) noexcept {
        return scene.world
            ->With<PostProcessComponent>(
                volume,
                [&](PostProcessComponent& component) noexcept {
                    PostProcessAssets assets(scene.allocator);
                    if (auto copied = assets.TryCopyFrom(component.Assets()); !copied) {
                        return copied;
                    }

                    edit(assets);
                    return component.SetAssets(assets);
                })
            .IsOk();
    }

    void
    Texture(AssetId asset, TextureRenderState state,
            graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D) noexcept {
        FakeResources::Entry& entry = scene.resources.Ensure(asset);
        entry.textureState = state;
        entry.dimension = dimension;
    }

    int32 Users(AssetId asset) noexcept {
        const FakeResources::Entry* entry = scene.resources.Find(asset);
        return entry != nullptr ? entry->users : 0;
    }

    // 한 프레임을 돌려 packet을 받아들이고 렌더 lane이 끝나기를 기다린다.
    bool Frame() noexcept {
        RenderSceneFrame frame;
        if (!scene.Frame(frame)) {
            return false;
        }

        scene.connection->Commit(true);
        return scene.Settle();
    }

    // 지금 걸리는 후처리를 새 설정에 싣는다.
    render::PostSettings View(Span<const PostProcessLayer> cameraLayers = {}) noexcept {
        render::PostSettings post;
        WorldPostProcessRequest request;
        request.cameraLayers = cameraLayers;
        auto applied = ApplyWorldPostProcess(*scene.world, scene.allocator, request, post);
        CHECK(applied);
        return post;
    }

    // 지금 걸리는 후처리 머티리얼을 host 목록 뒤에 싣는다.
    Span<const render::ViewPostMaterial>
    Materials(Span<const render::ViewPostMaterial> host = {}) noexcept {
        Span<const render::ViewPostMaterial> materials = host;
        render::PostSettings post;
        WorldPostProcessRequest request;
        request.postMaterials = &materials;
        auto applied = ApplyWorldPostProcess(*scene.world, scene.allocator, request, post);
        CHECK(applied);
        return materials;
    }

    // 볼륨에 가중 머티리얼을 더한다.
    bool AddBlendable(ObjectHandle volume, AssetId asset, float weight) noexcept {
        return EditAssets(volume, [&](PostProcessAssets& assets) noexcept {
            WeightedBlendable blendable(scene.allocator);
            blendable.weight = weight;
            CHECK(blendable.material.TryAssign(asset, StringView()));
            CHECK(assets.weightedBlendables.TryPushBack(Move(blendable)));
        });
    }

    bool Is(render::RenderTextureRef texture, AssetId asset) noexcept {
        return !texture.IsNull() &&
               texture == render::RenderTextureRef{scene.resources.TextureSlot(asset)};
    }

    SceneRig scene;
    ObjectHandle lastActor;
};

} // namespace

// 카메라 컴포넌트의 텍스처도 미리 잡고, 카메라 층이 볼륨 위에 놓인다. 카메라 층이 없으면 볼륨만
// 걸린다 (51.9.4절).
TEST(PostProcessAssets_CameraLayerWinsOverVolumes) {
    PostRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle volume = rig.AddVolume(100.0f);
    const ObjectHandle camera = rig.AddCamera();
    REQUIRE(!volume.IsNull() && !camera.IsNull());
    rig.Texture(Dirt, TextureRenderState::Ready);
    rig.Texture(LutA, TextureRenderState::Ready);
    const auto dirt = [](AssetId asset) noexcept {
        return [asset](PostProcessAssets& assets) noexcept {
            assets.overrideBloomDirtMask = true;
            CHECK(assets.bloomDirtMask.TryAssign(asset, StringView()));
        };
    };
    REQUIRE(rig.EditAssets(volume, dirt(LutA)));
    REQUIRE(rig.scene.world->With<CameraComponent>(camera, [&](CameraComponent& value) noexcept {
        PostProcessAssets assets(rig.scene.allocator);
        dirt(Dirt)(assets);
        CHECK(value.SetPostProcessAssets(assets));
    }));
    REQUIRE(rig.Frame());
    CHECK(rig.Users(Dirt) == 1);
    CHECK(rig.Users(LutA) == 1);
    CHECK(rig.Is(rig.View().lens.bloomDirtMask, LutA));

    PostProcessSettings settings;
    settings.overrideVignetteIntensity = true;
    settings.vignetteIntensity = 0.75f;
    const PostProcessLayer layers[] = {{camera, 1.0f, &settings}};
    const render::PostSettings post = rig.View(Span<const PostProcessLayer>(layers, 1));
    CHECK(rig.Is(post.lens.bloomDirtMask, Dirt));
    CHECK(post.vignetteIntensity == 0.75f);

    // 카메라가 사라지면 놓는다. 렌더러가 다음 packet을 받은 뒤라 한 프레임이 더 걸린다.
    REQUIRE(rig.scene.world->DestroyActor(rig.lastActor));
    REQUIRE(rig.Frame());
    REQUIRE(rig.Frame());
    CHECK(rig.Users(Dirt) == 0);
}

// 표지가 켜진 텍스처만 잡고, 참조가 바뀌거나 볼륨이 사라지면 놓는다.
TEST(PostProcessAssets_TexturesAreHeldWhileWanted) {
    PostRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle volume = rig.AddVolume(0.0f);
    REQUIRE(!volume.IsNull());
    const ObjectHandle actor = rig.lastActor;
    REQUIRE(rig.EditAssets(volume, [](PostProcessAssets& assets) noexcept {
        CHECK(assets.bloomDirtMask.TryAssign(Dirt, StringView()));
    }));
    REQUIRE(rig.Frame());
    // 표지가 꺼진 참조는 잡지 않는다.
    CHECK(rig.Users(Dirt) == 0);

    REQUIRE(rig.EditAssets(volume, [](PostProcessAssets& assets) noexcept {
        assets.overrideBloomDirtMask = true;
        assets.overrideColorGradingLut = true;
        CHECK(assets.colorGradingLut.TryAssign(LutA, StringView()));
    }));
    REQUIRE(rig.Frame());
    REQUIRE(rig.Frame());
    CHECK(rig.Users(Dirt) == 1);
    CHECK(rig.Users(LutA) == 1);

    REQUIRE(rig.EditAssets(volume, [](PostProcessAssets& assets) noexcept {
        CHECK(assets.colorGradingLut.TryAssign(LutB, StringView()));
    }));
    REQUIRE(rig.Frame());
    REQUIRE(rig.Frame());
    CHECK(rig.Users(LutA) == 0);
    CHECK(rig.Users(LutB) == 1);

    REQUIRE(rig.scene.world->DestroyActor(actor));
    REQUIRE(rig.Frame());
    REQUIRE(rig.Frame());
    CHECK(rig.Users(Dirt) == 0);
    CHECK(rig.Users(LutB) == 0);
}

// 볼륨의 후처리 머티리얼(51.9.7절 PP6d): 가중치가 0이어도 잡고, 읽는 중인 것은 뺀다. 층 순서로
// 섞이고 호스트가 먼저 건 것은 앞에 남는다. 배열에서 빠지면 놓는다.
TEST(PostProcessAssets_MaterialsBlendInLayerOrder) {
    PostRig rig;
    test::post_process_material_support::PostMaterialFixture rain(rig.scene.allocator, RainRoot,
                                                                  true);
    rain.Add(1, material::MaterialParameterType::Scalar, 0.0, 8.0);
    test::post_process_material_support::PostMaterialFixture storm(rig.scene.allocator, RainRoot,
                                                                   true);
    storm.Add(1, material::MaterialParameterType::Scalar, 0.0, 16.0);
    REQUIRE(rain.ready && storm.ready);
    REQUIRE(rig.scene.Begin());
    const ObjectHandle low = rig.AddVolume(0.0f, 0.5f);
    const ObjectHandle high = rig.AddVolume(1.0f);
    REQUIRE(!low.IsNull() && !high.IsNull());
    REQUIRE(rig.AddBlendable(low, Rain, 0.5f));
    REQUIRE(rig.AddBlendable(high, Storm, 0.0f));
    FakeResources::Entry& rainEntry = rig.scene.resources.Ensure(Rain);
    FakeResources::Entry& stormEntry = rig.scene.resources.Ensure(Storm);
    rainEntry.materialInfo = &rain.Info();
    stormEntry.materialInfo = &storm.Info();
    REQUIRE(rig.Frame());
    CHECK(rig.Users(Rain) == MaterialUsers && rig.Users(Storm) == MaterialUsers);
    CHECK(rig.Materials().IsEmpty());

    rainEntry.state = MaterialRenderState::Ready;
    stormEntry.state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame());
    const render::ViewPostMaterial host[] = {{render::RenderMaterialId{SlotHandle{99, 1}}, {}}};
    Span<const render::ViewPostMaterial> list = rig.Materials(host);
    REQUIRE(list.Size() == 2);
    CHECK(list[0].material == host[0].material);
    // 0.5(항목) × 0.5(볼륨)만큼 0에서 8로 간다.
    REQUIRE(list[1].parameterValues.Size() == 1);
    CHECK(list[1].parameterValues[0].x == 2.0);
    const render::RenderMaterialId rainId = list[1].material;

    REQUIRE(rig.EditAssets(high, [](PostProcessAssets& assets) noexcept {
        assets.weightedBlendables[0].weight = 0.5f;
    }));
    // 값만 바꾼 것은 같은 프레임에 보인다.
    list = rig.Materials();
    REQUIRE(list.Size() == 1);
    CHECK(list[0].material == rainId && list[0].parameterValues[0].x == 9.0);

    REQUIRE(rig.EditAssets(
        low, [](PostProcessAssets& assets) noexcept { assets.weightedBlendables.Clear(); }));
    REQUIRE(rig.Frame());
    REQUIRE(rig.Frame());
    CHECK(rig.Users(Rain) == 0 && rig.Users(Storm) == MaterialUsers);
    list = rig.Materials();
    REQUIRE(list.Size() == 1);
    CHECK(!(list[0].material == rainId) && list[0].parameterValues[0].x == 8.0);
    REQUIRE(rig.scene.scene->AttachConnection(nullptr));
    REQUIRE(rig.Frame());
    REQUIRE(rig.Frame());
    CHECK(rig.Users(Storm) == 0);
}

// 실패한 머티리얼과 다른 영역의 머티리얼은 건너뛴다. 같은 머티리얼이 배열에 여럿이어도 한
// 번만 잡는다.
TEST(PostProcessAssets_MaterialsSkipUnusable) {
    PostRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle volume = rig.AddVolume(0.0f);
    REQUIRE(!volume.IsNull());
    REQUIRE(rig.AddBlendable(volume, Rain, 1.0f));
    REQUIRE(rig.AddBlendable(volume, Rain, 1.0f));
    REQUIRE(rig.AddBlendable(volume, Storm, 1.0f));
    REQUIRE(rig.AddBlendable(volume, AssetId{}, 1.0f));
    rig.scene.resources.Ensure(Rain).state = MaterialRenderState::Failed;
    // materialInfo가 없으면 postProcess 없는 표면 머티리얼이다.
    rig.scene.resources.Ensure(Storm).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame());
    CHECK(rig.Users(Rain) == MaterialUsers && rig.Users(Storm) == MaterialUsers);
    CHECK(rig.Materials().IsEmpty());
}

// 연결을 떼면 잡은 텍스처를 모두 놓는다.
TEST(PostProcessAssets_DetachReleasesTextures) {
    PostRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle volume = rig.AddVolume(0.0f);
    REQUIRE(rig.EditAssets(volume, [](PostProcessAssets& assets) noexcept {
        assets.overrideBloomDirtMask = true;
        CHECK(assets.bloomDirtMask.TryAssign(Dirt, StringView()));
    }));
    REQUIRE(rig.Frame());
    CHECK(rig.scene.connection->LiveTextures() == 1u);
    REQUIRE(rig.scene.scene->AttachConnection(nullptr));
    CHECK(rig.scene.connection->LiveTextures() == 0u);
}

// 텍스처는 Ready가 된 뒤에 실린다. 그 전에는 아래 층의 것이 남고, 빈 참조는 지운다.
TEST(PostProcessAssets_LayersReplaceTextures) {
    PostRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle low = rig.AddVolume(0.0f);
    const ObjectHandle high = rig.AddVolume(1.0f, 0.5f);
    REQUIRE(!low.IsNull() && !high.IsNull());
    rig.Texture(Dirt, TextureRenderState::Ready);
    rig.Texture(LutA, TextureRenderState::Uploading);
    REQUIRE(rig.EditAssets(low, [](PostProcessAssets& assets) noexcept {
        assets.overrideBloomDirtMask = true;
        CHECK(assets.bloomDirtMask.TryAssign(Dirt, StringView()));
    }));
    REQUIRE(rig.EditAssets(high, [](PostProcessAssets& assets) noexcept {
        assets.overrideBloomDirtMask = true;
        CHECK(assets.bloomDirtMask.TryAssign(LutA, StringView()));
    }));
    REQUIRE(rig.Frame());
    CHECK(rig.Is(rig.View().lens.bloomDirtMask, Dirt));

    rig.Texture(LutA, TextureRenderState::Ready);
    CHECK(rig.Is(rig.View().lens.bloomDirtMask, LutA));

    // 가중치가 1보다 작아도 텍스처는 통째로 바뀐다.
    REQUIRE(rig.EditAssets(high, [](PostProcessAssets& assets) noexcept {
        CHECK(assets.bloomDirtMask.TryAssign(AssetId{}, StringView()));
    }));
    CHECK(rig.View().lens.bloomDirtMask.IsNull());
}

// LUT는 세기 × 가중치로 섞인다.
TEST(PostProcessAssets_LutsBlendByIntensityAndWeight) {
    PostRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle low = rig.AddVolume(0.0f);
    const ObjectHandle high = rig.AddVolume(1.0f, 0.5f);
    REQUIRE(!low.IsNull() && !high.IsNull());
    rig.Texture(LutA, TextureRenderState::Ready);
    rig.Texture(LutB, TextureRenderState::Ready);
    REQUIRE(rig.EditAssets(low, [](PostProcessAssets& assets) noexcept {
        assets.overrideColorGradingLut = true;
        CHECK(assets.colorGradingLut.TryAssign(LutA, StringView()));
        // 표지가 꺼진 세기는 1로 본다.
        assets.colorGradingIntensity = 0.25f;
    }));
    REQUIRE(rig.EditAssets(high, [](PostProcessAssets& assets) noexcept {
        assets.overrideColorGradingLut = true;
        CHECK(assets.colorGradingLut.TryAssign(LutB, StringView()));
        assets.overrideColorGradingIntensity = true;
        assets.colorGradingIntensity = 0.5f;
    }));
    REQUIRE(rig.Frame());
    const render::PostSettings post = rig.View();
    REQUIRE(post.color.gradingLutCount == 2u);
    CHECK(rig.Is(post.color.gradingLuts[0].texture, LutA));
    CHECK(Same(post.color.gradingLuts[0].weight, 0.75f));
    CHECK(rig.Is(post.color.gradingLuts[1].texture, LutB));
    CHECK(Same(post.color.gradingLuts[1].weight, 0.25f));
    CHECK(Same(post.color.neutralLutWeight, 0.0f));
}

// cubemap은 세기 표지가 켜졌을 때 더해지고, tint 표지가 꺼졌으면 흰색이다.
TEST(PostProcessAssets_AmbientCubemapsAccumulate) {
    PostRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle volume = rig.AddVolume(0.0f, 0.5f);
    REQUIRE(!volume.IsNull());
    rig.Texture(Cube, TextureRenderState::Ready, graphics::TextureDimension::TextureCube);
    REQUIRE(rig.EditAssets(volume, [](PostProcessAssets& assets) noexcept {
        CHECK(assets.ambientCubemap.TryAssign(Cube, StringView()));
        assets.ambientCubemapTint = LinearColor(0.5f, 1.0f, 1.0f, 1.0f);
        assets.ambientCubemapIntensity = 4.0f;
    }));
    REQUIRE(rig.Frame());
    CHECK(rig.View().ambientCubemapCount == 0u);
    CHECK(rig.Users(Cube) == 0);

    REQUIRE(rig.EditAssets(volume, [](PostProcessAssets& assets) noexcept {
        assets.overrideAmbientCubemapIntensity = true;
    }));
    REQUIRE(rig.Frame());
    render::PostSettings post = rig.View();
    REQUIRE(post.ambientCubemapCount == 1u);
    CHECK(rig.Is(post.ambientCubemaps[0].cubemap, Cube));
    CHECK(Same(post.ambientCubemaps[0].tintMulScale[0], 2.0f));

    REQUIRE(rig.EditAssets(volume, [](PostProcessAssets& assets) noexcept {
        assets.overrideAmbientCubemapTint = true;
    }));
    post = rig.View();
    REQUIRE(post.ambientCubemapCount == 1u);
    CHECK(Same(post.ambientCubemaps[0].tintMulScale[0], 1.0f));
    CHECK(Same(post.ambientCubemaps[0].tintMulScale[1], 2.0f));
}

// cube가 아닌 cubemap과 읽지 못한 텍스처는 쓰지 않는다.
TEST(PostProcessAssets_UnusableTexturesAreSkipped) {
    PostRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle volume = rig.AddVolume(0.0f);
    REQUIRE(!volume.IsNull());
    rig.Texture(Cube, TextureRenderState::Ready, graphics::TextureDimension::Texture2D);
    rig.Texture(LutA, TextureRenderState::Failed);
    REQUIRE(rig.EditAssets(volume, [](PostProcessAssets& assets) noexcept {
        assets.overrideAmbientCubemapIntensity = true;
        CHECK(assets.ambientCubemap.TryAssign(Cube, StringView()));
        assets.overrideColorGradingLut = true;
        CHECK(assets.colorGradingLut.TryAssign(LutA, StringView()));
        // 패키지 안의 하위 객체는 쓰지 않는다.
        assets.overrideBloomDirtMask = true;
        CHECK(assets.bloomDirtMask.TryAssign(Dirt, StringView("Inner")));
    }));
    REQUIRE(rig.Frame());
    const render::PostSettings post = rig.View();
    CHECK(post.ambientCubemapCount == 0u);
    CHECK(post.color.gradingLutCount == 0u);
    CHECK(Same(post.color.neutralLutWeight, 1.0f));
    CHECK(post.lens.bloomDirtMask.IsNull());
    CHECK(rig.Users(Dirt) == 0);
}

namespace {

// 시험 커브 패키지 id다(FixedId 하위 값 — 매니페스트는 id 오름차순).
constexpr uint64 ShortCurve = 21;
constexpr uint64 LongCurve = 22;
constexpr usize ShortCurveKeys = 2;
constexpr usize LongCurveKeys = render::PostCurveMaxKeys + 1;

// 쿠킹 커브 패키지를 읽는 AssetManager와 그것을 쓰는 렌더 장면이다. 읽기 순서는 시험이 정한다
// (Settle — 시간에 기대지 않는다). 파괴 순서: World → AssetManager → source Registry → 장면.
struct CurveRig : PostRig {
    CurveRig() noexcept
        : names(scene.allocator), manifest(scene.allocator), files(scene.allocator),
          paths(scene.allocator), io(scene.allocator), worker(scene.allocator) {
    }

    ~CurveRig() {
        if (scene.world) {
            CHECK(scene.world->Shutdown());
            scene.world.Reset();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }

        manager.Reset();
        source.Reset();
    }

    bool Start() noexcept {
        if (!scene.registered || !names.Initialize()) {
            return false;
        }

        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(
            scene.allocator, scene.allocator, scene.types, ContextId{0x505043ull, 1}, options);
        if (!made) {
            return false;
        }

        source = Move(made.Value());
        return AddCurve(ShortCurve, ShortCurveKeys) && AddCurve(LongCurve, LongCurveKeys) &&
               StartManager() && StartWorld();
    }

    // 키 keys개(시간 i, 값 10 + i)의 커브 패키지를 더한다.
    bool AddCurve(uint64 id, usize keys) noexcept {
        ObjectRegistry& registry = *source;
        auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                                  PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle asset = asset_test::Make<FloatCurveAsset>(
            registry, GeneratedType<FloatCurveAsset>::Id(), package.Value().Handle(), "");
        const bool filled =
            !asset.IsNull() &&
            asset_test::WithBorrow<FloatCurveAsset>(registry, asset, [&](FloatCurveAsset& value) {
                for (usize index = 0; index < keys; ++index) {
                    const auto time = static_cast<float>(index);
                    if (!value.curve.TryAddKey(time, 10.0f + time)) {
                        return false;
                    }
                }

                return true;
            });
        if (!filled) {
            return false;
        }

        Array<uint8> file = asset_test::Write(scene.allocator, registry, package.Value().Handle(),
                                              asset_test::CookedOptions());
        auto added = manifest.entries.TryEmplaceBack(scene.allocator);
        if (file.IsEmpty() || !added ||
            !asset_test::FillLoaderEntry(scene.allocator, *added.Value(), file, id)) {
            return false;
        }

        StringBuilder<128> path(scene.allocator);
        String copy(scene.allocator);
        return asset_test::LoaderPackagePath(path, root, id, added.Value()->packageHash) &&
               copy.TryAssign(path.View()).IsOk() && paths.TryPushBack(Move(copy)).IsOk() &&
               files.TryPushBack(Move(file)).IsOk();
    }

    bool StartManager() noexcept {
        asset_test::FillManifestHeader(manifest);
        for (usize index = 0; index < files.Size(); ++index) {
            if (!io.Add(paths[index].View(), files[index].View())) {
                return false;
            }
        }

        AssetManagerConfig config;
        config.loader.allocator = &scene.allocator;
        config.loader.types = &scene.types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = root;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{0x50504dull, 1};
        config.registryOptions.names = &names;
        auto made = UniquePtr<AssetManager>::TryMake(scene.allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    // 렌더 장면과 ComponentAssetLoader가 있는 World로 바꿔 시작한다.
    bool StartWorld() noexcept {
        subsystems[0] = RenderSceneSubsystem::Type();
        subsystems[1] = ComponentAssetLoader::Type();
        WorldDesc desc;
        desc.name = "PostProcessCurves";
        desc.context = {0x505057ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 2);
        auto created =
            UniquePtr<World>::TryMake(scene.allocator, scene.allocator, scene.types, desc);
        if (!created) {
            return false;
        }

        scene.world = Move(created.Value());
        if (!scene.Begin()) {
            return false;
        }

        auto* loader = scene.world->GetSubsystem<ComponentAssetLoader>();
        return loader != nullptr && loader->BindManager(*manager).IsOk();
    }

    // 로더 IO·worker를 내보내며 읽기가 끝날 때까지 Pump를 되풀이한다(횟수 상한).
    bool SettleLoads() noexcept {
        constexpr uint32 MaxRounds = 1000;
        for (uint32 round = 0; round < MaxRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(scene.allocator);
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

    static constexpr StringView root = "cooked";
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    asset_test::TestPackageIo io;
    asset_test::TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    WorldSubsystemType subsystems[2];
};

} // namespace

// 커브는 읽기가 끝난 뒤 실리고, 빈 참조는 아래 층의 커브를 지운다.
TEST(PostProcessAssets_CurvesLoadAndClear) {
    CurveRig rig;
    REQUIRE(rig.Start());
    const ObjectHandle low = rig.AddVolume(0.0f);
    const ObjectHandle high = rig.AddVolume(1.0f);
    REQUIRE(!low.IsNull() && !high.IsNull());
    REQUIRE(rig.EditAssets(low, [](PostProcessAssets& assets) noexcept {
        assets.overrideAutoExposureBiasCurve = true;
        CHECK(
            assets.autoExposureBiasCurve.TryAssign(asset_test::FixedId(ShortCurve), StringView()));
    }));
    REQUIRE(rig.Frame());
    CHECK(!rig.View().autoExposureBiasCurve.present);
    REQUIRE(rig.SettleLoads());
    const render::PostSettings loaded = rig.View();
    REQUIRE(loaded.autoExposureBiasCurve.present);
    REQUIRE(loaded.autoExposureBiasCurve.keyCount == ShortCurveKeys);
    CHECK(loaded.autoExposureBiasCurve.keys[1].value == 11.0f);
    CHECK(!loaded.localExposureHighlightContrastCurve.present);

    REQUIRE(rig.EditAssets(high, [](PostProcessAssets& assets) noexcept {
        assets.overrideAutoExposureBiasCurve = true;
    }));
    REQUIRE(rig.Frame());
    CHECK(!rig.View().autoExposureBiasCurve.present);

    // 참조를 거두면 읽은 커브도 놓는다.
    REQUIRE(rig.EditAssets(low, [](PostProcessAssets& assets) noexcept {
        assets.overrideAutoExposureBiasCurve = false;
    }));
    REQUIRE(rig.Frame());
    CHECK(rig.scene.world->GetSubsystem<ComponentAssetLoader>()->Stats().held == 0u);
}

// 키가 너무 많은 커브는 쓰지 않는다(몰래 자르지 않는다).
TEST(PostProcessAssets_LongCurveIsSkipped) {
    CurveRig rig;
    REQUIRE(rig.Start());
    const ObjectHandle volume = rig.AddVolume(0.0f);
    REQUIRE(!volume.IsNull());
    REQUIRE(rig.EditAssets(volume, [](PostProcessAssets& assets) noexcept {
        assets.overrideLocalExposureShadowContrastCurve = true;
        CHECK(assets.localExposureShadowContrastCurve.TryAssign(asset_test::FixedId(LongCurve),
                                                                StringView()));
    }));
    REQUIRE(rig.Frame());
    REQUIRE(rig.SettleLoads());
    CHECK(!rig.View().localExposureShadowContrastCurve.present);
}

} // namespace post_process_asset_cache_tests_file
