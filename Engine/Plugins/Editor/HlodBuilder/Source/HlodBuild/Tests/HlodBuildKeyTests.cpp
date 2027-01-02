#include <Core/Memory/SystemAllocator.h>
#include <Hlod/HlodInstancesSettings.generated.h>
#include <Hlod/HlodInstancesSettings.h>
#include <Hlod/HlodModule.h>
#include <HlodBuild/HlodBuildKey.h>
#include <HlodBuild/HlodInstancesBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TargetProfiles/TargetProfile.h>
#include <TargetProfiles/TargetProfiles.module.generated.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 다시 굽기를 정하는 key의 시험이다(Docs/Design/Hlod 3.5절).
using namespace rocks;
namespace hlod_build_key_tests_file {

namespace {

// 판만 다른 인스턴스 빌더다.
class OtherVersionBuilder final : public HlodBuilder {
public:
    StringView Name() const noexcept override {
        return HlodInstancesBuilderName;
    }

    uint32 Version() const noexcept override {
        return HlodInstancesBuilder().Version() + 1;
    }

    Result<void> ReadSettings(const HlodLayerAsset&, TypeRegistry&, Allocator&,
                              InstancedStruct<>&) const noexcept override {
        return Result<void>::Success();
    }

    Result<void> Build(Allocator&, const HlodBuildInput&,
                       HlodBuildOutput&) const noexcept override {
        return Result<void>::Success();
    }
};

struct KeyScene {
    KeyScene() noexcept
        : types(allocator), modules(types, allocator),
          registry(allocator, types, ContextId{0x484b4559ull, 1}), source(allocator),
          facts(allocator) {
        ready = RegisterWorldTypes(modules) && RegisterWorldIntegrationTypes(modules) &&
                RegisterHlodTypes(modules) &&
                generated::TargetProfiles::RegisterModuleTypes(modules) &&
                settings.Emplace<HlodInstancesSettings>(types, allocator) &&
                source.instances.TryPushBack(Mat4d()) && facts.lodScreenSizes.TryPushBack(1.0f);
        input.sources = Span<const HlodSource>(&source, 1);
        input.meshes = Span<const HlodMeshFacts>(&facts, 1);
        input.settings = &settings;
    }

    ~KeyScene() {
        settings.Reset();
        source.custom.Reset();
        CHECK(registry.Shutdown(registry.OwnerAccess()));
        CHECK(modules.Unregister());
    }

    ContentHash Key() noexcept {
        auto key = MakeHlodBuildKey(allocator, registry, builder, input, castShadow, profile);
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    }

    // change를 한 뒤 key가 앞의 모든 것과 다른지다. 되돌리지 않고 쌓는다.
    template <class Change>
    bool Differs(Change change) noexcept {
        const ContentHash before = Key();
        change();
        return !(Key() == before);
    }

    HlodInstancesSettings& Settings() noexcept {
        return *settings.Get<HlodInstancesSettings>();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    ObjectRegistry registry;
    HlodInstancesBuilder builder;
    HlodSource source;
    HlodMeshFacts facts;
    InstancedStruct<> settings;
    HlodBuildInput input;
    ContentHash profile;
    bool castShadow = true;
    bool ready = false;
};

} // namespace

TEST(HlodBuildKey_EveryInputChangesIt) {
    KeyScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Key() == scene.Key());
    HlodSource& source = scene.source;
    HlodMeshFacts& facts = scene.facts;
    CHECK(scene.Differs([&] { scene.castShadow = false; }));
    CHECK(scene.Differs([&] { scene.profile.bytes[0] = 1; }));
    CHECK(scene.Differs([&] { scene.input.visibleDistance = 1.0; }));
    CHECK(scene.Differs([&] { scene.input.bounds.max.z = 5.0; }));
    CHECK(scene.Differs([&] { scene.Settings().filterValue = 3.0f; }));
    CHECK(scene.Differs([&] { scene.Settings().lod = HlodInstanceLod::ByDistance; }));

    CHECK(scene.Differs([&] { source.actor.low = 1; }));
    CHECK(scene.Differs([&] { CHECK(source.component.TryAssign("Mesh")); }));
    CHECK(scene.Differs([&] { source.type.low = 1; }));
    CHECK(scene.Differs([&] { source.batching = HlodBatching::Instances; }));
    CHECK(scene.Differs([&] { CHECK(source.builder.TryAssign("Terrain")); }));
    CHECK(scene.Differs([&] { source.mesh.value.low = 1; }));
    CHECK(scene.Differs([&] { CHECK(source.materials.TryPushBack(AssetId{})); }));
    CHECK(scene.Differs([&] { source.materials[0].value.low = 1; }));
    CHECK(scene.Differs([&] { CHECK(source.settings.TryPushBack(uint8{1})); }));
    CHECK(scene.Differs([&] { source.instances[0].m[13] = 0.5; }));
    CHECK(scene.Differs([&] { CHECK(source.customData.TryPushBack(1.0f)); }));
    CHECK(scene.Differs([&] { source.customFloats = 1; }));
    CHECK(scene.Differs([&] { source.randomSeed = 1; }));
    CHECK(scene.Differs([&] { source.bounds.min.x = -1.0; }));
    CHECK(scene.Differs([&] { source.instanced = true; }));
    CHECK(scene.Differs([&] { source.canInstance = true; }));
    CHECK(scene.Differs([&] { source.standsAlone = true; }));
    CHECK(scene.Differs([&] { source.drawnInMainPass = false; }));
    CHECK(scene.Differs([&] { source.layerOverride.value.low = 1; }));
    CHECK(scene.Differs([&] {
        CHECK(source.custom.Emplace<HlodInstancesSettings>(scene.types, scene.allocator));
    }));
    CHECK(scene.Differs([&] { source.custom.Get<HlodInstancesSettings>()->allowPolyte = false; }));

    CHECK(scene.Differs([&] { facts.mesh.value.low = 1; }));
    CHECK(scene.Differs([&] { facts.content.bytes[31] = 1; }));
    CHECK(scene.Differs([&] { facts.bounds.origin.x = 1.0; }));
    CHECK(scene.Differs([&] { facts.bounds.boxExtent.y = 1.0; }));
    CHECK(scene.Differs([&] { facts.bounds.sphereRadius = 1.0; }));
    // 화면 크기는 구울 때만 구하므로 key가 그대로다.
    CHECK(!scene.Differs([&] { facts.lodScreenSizes[0] = 0.5f; }));
    CHECK(scene.Differs([&] { facts.hasPolyte = true; }));
    CHECK(scene.Differs([&] { scene.input.meshes = {}; }));
    CHECK(scene.Differs([&] { scene.input.sources = {}; }));
    CHECK(scene.Differs([&] { scene.input.settings = nullptr; }));

    auto other = MakeHlodBuildKey(scene.allocator, scene.registry, OtherVersionBuilder(),
                                  scene.input, scene.castShadow, scene.profile);
    REQUIRE(other);
    CHECK(!(other.Value() == scene.Key()));
}

TEST(HlodBuildKey_ProfileHoldsWhatDiffers) {
    KeyScene scene;
    REQUIRE(scene.ready);
    const auto hash = [&](const TargetProfile& profile) noexcept {
        auto hashed = HashHlodProfile(scene.allocator, scene.registry, profile);
        CHECK(hashed);
        return hashed ? hashed.Value() : ContentHash{};
    };

    TargetProfile profile(scene.allocator);
    const ContentHash standard = hash(profile);
    profile.polyte = true;
    const ContentHash polyte = hash(profile);
    CHECK(!(polyte == standard));
    // struct인 칸은 안의 다른 칸까지 본다.
    profile.meshDistanceFields.generate = true;
    const ContentHash nested = hash(profile);
    CHECK(!(nested == polyte));
    profile.meshDistanceFields.maxMeshResolution /= 2;
    CHECK(!(hash(profile) == nested));

    profile.meshDistanceFields = MeshDistanceFieldSettings{};
    profile.polyte = false;
    CHECK(hash(profile) == standard);
    REQUIRE(profile.id.TryAssign("Windows"));
    CHECK(!(hash(profile) == standard));
}

} // namespace hlod_build_key_tests_file
