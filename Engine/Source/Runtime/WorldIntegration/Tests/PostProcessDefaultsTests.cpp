#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/PostProcess/PostProcessSettings.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/PostProcessDefaults.h>
#include <WorldIntegration/Rendering/PostProcessView.h>

// 후처리 프로젝트 기본값과 층 순서 시험이다(Docs/Design/Renderer 51.9.4절 PP6a3).
using namespace rocks;
namespace post_process_defaults_tests_file {

namespace {

// 켜진 override 표지로 view에 옮겨진 필드 수다.
uint32 AppliedFields(const PostProcessSettings& settings) noexcept {
    render::PostSettings post;
    return ApplyPostProcessToView(settings, post).applied;
}

// 후처리 볼륨 하나를 둘 수 있는 World다.
struct DefaultsRig {
    DefaultsRig() noexcept : types(allocator), modules(types, allocator) {
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        WorldDesc desc;
        desc.name = "PostDefaults";
        desc.context = {0x5050444546ull, 1};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            world = Move(made.Value());
        }
    }

    ~DefaultsRig() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // 어디서나 걸리는 볼륨을 더한다.
    bool AddVolume(const PostProcessSettings& settings, float weight) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return false;
        }

        auto added = world->AddComponent<PostProcessComponent>(actor.Value());
        return added &&
               world
                   ->With<PostProcessComponent>(added.Value(),
                                                [&](PostProcessComponent& volume) noexcept {
                                                    CHECK(volume.SetSettings(settings));
                                                    CHECK(volume.SetBlendWeight(weight));
                                                })
                   .IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
};

} // namespace

// 엔진 기본값은 표지를 하나도 켜지 않는다(호스트 값을 덮지 않는다). lens flare만 World 기본값 1
// 대신 0에서 시작한다.
TEST(PostProcessDefaults_EngineDefaultsKeepHostValues) {
    const PostProcessSettings defaults = MakePostProcessDefaults({}, true);
    CHECK(AppliedFields(defaults) == 0);
    CHECK(defaults.lensFlareIntensity == 0.0f);
    PostProcessSettings expected;
    expected.lensFlareIntensity = 0.0f;
    CHECK(defaults == expected);
    // 설정 문맥이 없는 스레드는 엔진 기본값을 읽는다.
    const PostProcessDefaultFeatures read = ReadPostProcessDefaultFeatures();
    CHECK(MakePostProcessDefaults(read, true) == defaults);
}

// 바꾼 기능만 표지가 켜지고 UE StartFinalPostprocessSettings와 같은 값이 된다.
TEST(PostProcessDefaults_ChangedFeaturesBecomeOverrides) {
    PostProcessDefaultFeatures features;
    features.bloom = false;
    features.ambientOcclusion = false;
    features.motionBlur = false;
    features.lensFlare = true;
    features.autoExposureMethod = AutoExposureMethod::Manual;
    features.autoExposureBias = 2.5f;
    features.localExposureHighlightContrast = -3.0f;
    features.localExposureShadowContrast = 0.5f;
    const PostProcessSettings settings = MakePostProcessDefaults(features, true);
    CHECK(settings.overrideBloomIntensity && settings.bloomIntensity == 0.0f);
    CHECK(settings.overrideAmbientOcclusionIntensity && settings.ambientOcclusionIntensity == 0.0f);
    CHECK(settings.overrideMotionBlurAmount && settings.motionBlurAmount == 0.0f);
    CHECK(settings.overrideLensFlareIntensity && settings.lensFlareIntensity == 1.0f);
    CHECK(settings.overrideAutoExposureMethod &&
          settings.autoExposureMethod == AutoExposureMethod::Manual);
    CHECK(settings.overrideAutoExposureBias && settings.autoExposureBias == 2.5f);
    CHECK(settings.overrideLocalExposureHighlightContrastScale &&
          settings.localExposureHighlightContrastScale == 0.0f);
    CHECK(settings.overrideLocalExposureShadowContrastScale &&
          settings.localExposureShadowContrastScale == 0.5f);
    CHECK(AppliedFields(settings) == 8);

    // 자동 노출을 끄면 방식은 그대로 두고 밝기 범위를 한 점으로 만든다(EV100 log2(1 / 1.2), 휘도
    // 1).
    features = PostProcessDefaultFeatures{};
    features.autoExposure = false;
    features.autoExposureMethod = AutoExposureMethod::Basic;
    const PostProcessSettings extended = MakePostProcessDefaults(features, true);
    CHECK(!extended.overrideAutoExposureMethod);
    CHECK(extended.overrideAutoExposureMinBrightness && extended.overrideAutoExposureMaxBrightness);
    CHECK(extended.autoExposureMinBrightness > -0.2631f &&
          extended.autoExposureMinBrightness < -0.2630f);
    CHECK(extended.autoExposureMaxBrightness == extended.autoExposureMinBrightness);
    const PostProcessSettings luminance = MakePostProcessDefaults(features, false);
    CHECK(luminance.autoExposureMinBrightness == 1.0f &&
          luminance.autoExposureMaxBrightness == 1.0f);
}

// 순서: 기본값 → 볼륨 → 카메라 층. 가중치가 1보다 작은 층은 앞 결과에서 출발한다.
TEST(PostProcessDefaults_LayersBlendInOrder) {
    DefaultsRig rig;
    REQUIRE(rig.world.Get() != nullptr);
    PostProcessSettings volume;
    volume.overrideLensFlareIntensity = true;
    volume.lensFlareIntensity = 4.0f;
    volume.overrideBloomIntensity = true;
    volume.bloomIntensity = 2.0f;
    REQUIRE(rig.AddVolume(volume, 0.5f));

    PostProcessDefaultFeatures features;
    features.bloom = false;
    const PostProcessSettings defaults = MakePostProcessDefaults(features, true);
    WorldPostProcessRequest request;
    request.defaults = &defaults;
    render::PostSettings post;
    auto applied = ApplyWorldPostProcess(*rig.world, rig.allocator, request, post);
    REQUIRE(applied);
    CHECK(applied.Value() == 1);
    // lens flare는 0(기본값)에서, bloom도 0(끈 기본값)에서 반만 간다.
    CHECK(post.lens.lensFlareIntensity == 2.0f);
    CHECK(post.bloomIntensity == 1.0f);

    // 카메라 층은 볼륨 결과 위에 놓이고, 볼륨 수에는 들어가지 않는다.
    PostProcessSettings under;
    under.overrideBloomIntensity = true;
    under.bloomIntensity = 5.0f;
    PostProcessSettings over;
    over.overrideBloomIntensity = true;
    over.bloomIntensity = 3.0f;
    const PostProcessLayer layers[] = {{{}, 1.0f, &under}, {{}, 0.25f, &over}};
    request.cameraLayers = Span<const PostProcessLayer>(layers, 2);
    applied = ApplyWorldPostProcess(*rig.world, rig.allocator, request, post);
    REQUIRE(applied);
    CHECK(applied.Value() == 1);
    CHECK(post.bloomIntensity == 4.5f);

    // view 함수는 카메라 위치와 엔진 기본값을 쓴다.
    render::ViewDesc view;
    auto viewed =
        ApplyWorldPostProcessToView(*rig.world, rig.allocator, request.cameraLayers, view);
    REQUIRE(viewed);
    CHECK(viewed.Value() == 1);
    CHECK(view.post.bloomIntensity == 4.5f);
    CHECK(view.post.lens.lensFlareIntensity == 2.0f);
}

} // namespace post_process_defaults_tests_file
