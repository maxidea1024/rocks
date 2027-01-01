#include "PrefabPlacementTestScene.h"

#include <Base/Compiler.h>
#include <Object/ClassDefaults.h>
#include <Prefab/PrefabSubsystem.h>
#include <PrefabEditor/PrefabEditorSupply.h>
#include <TestSupport/Test.h>

// 배치 원형 공급의 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절):
// PrefabSubsystem::UseSupply의 첫 묶기·바꾸기·거부·되돌리기, 공급의 수명, 사본에만 하는 Adapt.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace prefab_placement_supply_tests_file {

using namespace prefab_placement_test;

namespace {

constexpr double AdaptShiftX = 10.0;

// 공급마다 시험이 보는 것이다.
struct SupplyProbe {
    uint32 destroyed = 0;
    uint32 resolved = 0;
    uint32 adapted = 0;
    ErrorCode bindError = ErrorCode::None;
    ErrorCode adaptError = ErrorCode::None;
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor;
};

// 편집기 공급을 감싸고 배치를 AdaptShiftX만큼 옮긴다.
class ProbedSupply final : public PrefabPlacementSupply {
public:
    ProbedSupply(Allocator& allocator, EditorPackageSet& packages, SupplyProbe& probe) noexcept
        : inner_(allocator, packages), probe_(probe) {
    }

    ~ProbedSupply() override {
        ++probe_.destroyed;
    }

    ClassDefaultsConfiguration Configuration() const noexcept override {
        return probe_.configuration;
    }

    Result<void> Bind(PrefabArchetypeCache& cache, TypeRegistry& types,
                      NamePool* names) noexcept override {
        return probe_.bindError == ErrorCode::None ? inner_.Bind(cache, types, names)
                                                   : Result<void>::Failure(probe_.bindError);
    }

    Result<PrefabPlacementSource> Resolve(AssetId asset,
                                          AssetDiagnostic* failure) noexcept override {
        ++probe_.resolved;
        return inner_.Resolve(asset, failure);
    }

    Result<void> Adapt(PrefabPlacement& placement, AssetDiagnostic*) noexcept override {
        ++probe_.adapted;
        placement.transform.translation.x += AdaptShiftX;
        return probe_.adaptError == ErrorCode::None ? Result<void>::Success()
                                                    : Result<void>::Failure(probe_.adaptError);
    }

private:
    PrefabEditorSupply inner_;
    SupplyProbe& probe_;
};

// PrefabSubsystem이 있는 편집 World와 레벨 하나다.
struct SupplyWorld {
    explicit SupplyWorld(PlacementScene& owner) noexcept
        : scene(owner), types{PrefabSubsystem::Type()} {
    }

    ~SupplyWorld() {
        Stop();
    }

    void Stop() noexcept {
        if (world != nullptr) {
            CHECK(world->Shutdown());
            world.Reset();
        }
    }

    bool Start(uint64 salt) noexcept {
        scene.worldSubsystems = types;
        world = scene.MakeWorld("SupplyWorld", salt);
        scene.worldSubsystems = {};
        if (world == nullptr) {
            return false;
        }

        prefabs = world->GetSubsystem<PrefabSubsystem>();
        auto made = world->CreateLevel("Supply");
        if (prefabs == nullptr || !made) {
            return false;
        }

        level = made.Value();
        return true;
    }

    ErrorCode Use(SupplyProbe& probe) noexcept {
        auto supply = UniquePtr<ProbedSupply>::TryMake(scene.env.allocator, scene.env.allocator,
                                                       *scene.set, probe);
        return supply ? ErrorOf(prefabs->UseSupply(Move(supply.Value()))) : supply.Error();
    }

    // 배치를 펼쳐 root의 x를 돌려준다(실패면 -1).
    double SpawnX(const PrefabPlacement& placement) noexcept {
        auto spawned = SpawnPrefabPlacement(*prefabs->Placements(), level, placement);
        const PrefabInstanceRecord* record =
            spawned ? prefabs->Prefabs()->FindInstance(spawned.Value()) : nullptr;
        if (record == nullptr || record->actors.IsEmpty()) {
            return -1.0;
        }

        world->FlushDeferredEditEffects();
        auto x = world->With<SceneComponent>(
            RootOf(*world, record->actors[0]),
            [](SceneComponent& root) noexcept { return root.WorldLocation().x; });
        return x ? x.Value() : -1.0;
    }

    PlacementScene& scene;
    WorldSubsystemType types[1];
    UniquePtr<World> world;
    PrefabSubsystem* prefabs = nullptr;
    ObjectHandle level{};
};

bool MakePlacement(PrefabPlacement& out, AssetId prefab = FixedId(PrefabId)) noexcept {
    out.instanceGuid = FirstInstance;
    out.transform = At(FirstX, 0.0, 0.0);
    return out.prefab.TryAssign(prefab, StringView()).IsOk();
}

} // namespace

// 편집 World는 공급을 받을 때까지 아무것도 묶지 않는다. 받으면 편집 중인 prefab을 펼치고, 펼친
// 것이 있으면 공급을 바꾸지 않는다. 공급은 World와 함께 사라진다.
TEST(PrefabPlacementSupply_EditorWorld) {
    PlacementScene scene("prefab-supply-editor");
    REQUIRE(scene.ready);
    SupplyProbe first;
    SupplyProbe second;
    SupplyWorld side(scene);
    REQUIRE(side.Start(41));
    CHECK(side.prefabs->Prefabs() == nullptr && side.prefabs->Supply() == nullptr);
    CHECK(ErrorOf(side.prefabs->UseSupply({})) == ErrorCode::InvalidArgument);

    REQUIRE(side.Use(first) == ErrorCode::None);
    REQUIRE(side.prefabs->Prefabs() != nullptr && side.prefabs->Placements() != nullptr);
    CHECK(side.prefabs->Supply() != nullptr && side.prefabs->Manager() == nullptr);
    CHECK(side.prefabs->Prefabs()->Configuration() == ClassDefaultsConfiguration::Editor);
    CHECK(side.prefabs->Prefabs()->Assets() == nullptr);

    // 펼치기 전에는 바꿀 수 있다. 앞 공급은 바로 사라지고 PrefabWorld는 그대로다.
    const PrefabWorld* prefabs = side.prefabs->Prefabs();
    REQUIRE(side.Use(second) == ErrorCode::None);
    CHECK(first.destroyed == 1 && second.destroyed == 0);
    CHECK(side.prefabs->Prefabs() == prefabs);

    PrefabPlacement placement(scene.env.allocator);
    REQUIRE(MakePlacement(placement));
    CHECK(side.SpawnX(placement) == FirstX + AdaptShiftX);
    CHECK(first.resolved == 0 && second.resolved == 1 && second.adapted == 1);
    // 사본만 바꿨다.
    CHECK(placement.transform.translation.x == FirstX);

    CHECK(side.Use(first) == ErrorCode::Busy);
    CHECK(first.destroyed == 2 && second.destroyed == 0);
    side.Stop();
    CHECK(second.destroyed == 1);
}

// 거부한 공급은 사라지고 앞 공급이 그대로 일한다.
TEST(PrefabPlacementSupply_FailureKeepsThePrevious) {
    PlacementScene scene("prefab-supply-failure");
    REQUIRE(scene.ready);
    SupplyProbe good;
    SupplyProbe broken;
    SupplyWorld side(scene);
    REQUIRE(side.Start(42));
    broken.bindError = ErrorCode::IoError;
    CHECK(side.Use(broken) == ErrorCode::IoError);
    CHECK(side.prefabs->Prefabs() == nullptr && broken.destroyed == 1);

    REQUIRE(side.Use(good) == ErrorCode::None);
    CHECK(side.Use(broken) == ErrorCode::IoError);
    broken.bindError = ErrorCode::None;
    broken.configuration = ClassDefaultsConfiguration::Cooked;
    CHECK(side.Use(broken) == ErrorCode::InvalidArgument);
    CHECK(good.destroyed == 0 && broken.destroyed == 3);
    PrefabPlacement placement(scene.env.allocator);
    REQUIRE(MakePlacement(placement));
    CHECK(side.SpawnX(placement) == FirstX + AdaptShiftX);
    CHECK(good.resolved == 1);
}

// 맞추지 못한 배치는 실패이고, 보관해 다시 펼칠 때도 맞춘다. 보관한 것이 있으면 공급을 바꾸지
// 않는다.
TEST(PrefabPlacementSupply_AdaptFailureAndRetry) {
    PlacementScene scene("prefab-supply-adapt");
    REQUIRE(scene.ready);
    SupplyProbe probe;
    SupplyProbe other;
    SupplyWorld side(scene);
    REQUIRE(side.Start(43));
    REQUIRE(side.Use(probe) == ErrorCode::None);
    PrefabLevelPlacements& placements = *side.prefabs->Placements();
    PrefabPlacement placement(scene.env.allocator);
    REQUIRE(MakePlacement(placement));

    probe.adaptError = ErrorCode::Unsupported;
    AssetDiagnostic failure;
    auto spawned = SpawnPrefabPlacement(placements, side.level, placement, nullptr, &failure);
    CHECK(!spawned && spawned.Error() == ErrorCode::Unsupported);
    CHECK(failure.error == ErrorCode::Unsupported && failure.asset == FixedId(PrefabId));
    CHECK(probe.resolved == 0);

    REQUIRE(placements.KeepPlacement(side.level, placement));
    CHECK(side.Use(other) == ErrorCode::Busy);
    probe.adaptError = ErrorCode::None;
    auto remaining = RetryFailedPrefabPlacements(placements, side.level);
    REQUIRE(remaining);
    CHECK(remaining.Value() == 0 && probe.adapted == 2);
    CHECK(side.prefabs->Prefabs()->InstanceCount() == 1);
}

} // namespace prefab_placement_supply_tests_file

#endif
