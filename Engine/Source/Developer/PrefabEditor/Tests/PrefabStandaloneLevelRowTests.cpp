#include "PrefabPlacementTestScene.h"

#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <math.h>

// 레벨 배치가 펼친 레벨 인스턴스의 행 시험이다(Docs/Design/WorldStreaming 3.10절): 펼친 인스턴스는
// runtimeBehavior와 무관하게 standaloneLevels에 배치의 인스턴스 Guid로 들고, 배치마다 여러 행일 수
// 있다. 레벨 복제는 행의 entity를 배치와 같은 변환으로 바꾼다.
namespace rocks::prefab_standalone_level_row_tests_file {

using namespace prefab_placement_test;

namespace {

constexpr uint64 InnerId = 5731;
constexpr uint64 CopyId = 5732;
// 원형 안 두 번째 인스턴스의 자리다(cm).
constexpr double SecondRootX = 40.0;
constexpr double PlaceTolerance = 1.0e-6;

// 저작 World에 InnerId를 가리키는 인스턴스 Actor를 둔다(실패하면 빈 handle).
ObjectHandle AuthorInstance(PlacementScene& scene, double x,
                            LevelInstanceRuntimeBehavior behavior) noexcept {
    auto level = scene.author->GetActorLevel(scene.authored);
    if (!level) {
        return {};
    }

    auto actor = scene.author->SpawnActor<LevelInstanceActor>(
        SpawnParams::At(At(x, 0.0, 0.0), level.Value()));
    if (!actor) {
        return {};
    }

    auto set = scene.author->With<LevelInstanceActor>(
        actor.Value(), [&](LevelInstanceActor& value) noexcept {
            value.runtimeBehavior = behavior;
            return value.level.TryAssign(FixedId(InnerId), "");
        });
    return set ? actor.Value() : ObjectHandle{};
}

const LevelAsset* SavedLevel(PlacementScene& scene, uint64 id) noexcept {
    auto package = scene.set->Open(FixedId(id));
    if (!package) {
        return nullptr;
    }

    auto asset =
        scene.set->Registry().FindChild(scene.set->Access(), package.Value(), StringView());
    return asset ? Pointer<LevelAsset>(scene.set->Registry(), asset.Value()) : nullptr;
}

usize CountTag(PlacementScene& scene, uint64 id, StringView key) noexcept {
    auto entry = scene.project.index.FindById(FixedId(id));
    usize count = 0;
    if (entry) {
        for (const PackageTag& tag : entry.Value()->tags) {
            count += tag.key.View() == key ? 1 : 0;
        }
    }

    return count;
}

// 행 둘이 모두 entity의 것이고 Inner를 가리키며 자리가 firstX·secondX인지다(순서는 자리 순).
bool HasRows(const LevelAsset* level, const Guid& entity, double firstX, double secondX) noexcept {
    if (level == nullptr || level->standaloneLevels.Size() != 2 ||
        !level->embeddedLevels.IsEmpty()) {
        return false;
    }

    const double expected[] = {firstX, secondX};
    for (usize index = 0; index < 2; ++index) {
        const LevelInstanceRow& row = level->standaloneLevels[index];
        if (!(row.entity == entity) || !(row.level == FixedId(InnerId)) ||
            fabs(row.transform.translation.x - expected[index]) > PlaceTolerance) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(LevelStandalone_PlacementRows) {
    PlacementScene scene("level-standalone-placement");
    REQUIRE(scene.ready);
    auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/PlacedInner");
    REQUIRE(path);
    REQUIRE(NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types, path.Value(),
                          FixedId(InnerId)));
    UniquePtr<World> innerWorld = scene.MakeWorld("PlacedInnerEditor", 21);
    REQUIRE(innerWorld.Get() != nullptr);
    auto inner = OpenLevel(scene.env.allocator, *scene.set, *innerWorld, FixedId(InnerId));
    REQUIRE(inner);
    REQUIRE(SaveLevel(scene.env.allocator, *scene.set, scene.lock, *innerWorld, inner.Value().level,
                      FixedId(InnerId)));
    CHECK(innerWorld->Shutdown());

    // 원형은 굽는 인스턴스와 따로 읽는 인스턴스다. 펼치면 둘 다 따로 읽는다.
    const ObjectHandle roots[] = {
        AuthorInstance(scene, 0.0, LevelInstanceRuntimeBehavior::Embedded),
        AuthorInstance(scene, SecondRootX, LevelInstanceRuntimeBehavior::Standalone)};
    REQUIRE(!roots[0].IsNull() && !roots[1].IsNull());
    REQUIRE(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                       MakePrefabBodySaveInput(roots), FixedId(PrefabId)));

    EditorSide side(scene);
    REQUIRE(side.Start(22));
    REQUIRE(side.Open());
    REQUIRE(side.Place(FirstInstance, At(FirstX, 0.0, 0.0)));
    REQUIRE(side.Save());
    CHECK(HasRows(SavedLevel(scene, LevelId), FirstInstance, FirstX, FirstX + SecondRootX));
    CHECK(CountTag(scene, LevelId, LevelStandaloneLevelTagKey) == 1);
    CHECK(CountTag(scene, LevelId, LevelEmbeddedLevelTagKey) == 0);

    auto copyPath = ParseLogicalPath(scene.env.allocator, "/Game/Maps/PlacedCopy");
    REQUIRE(copyPath);
    REQUIRE(scene.set->Duplicate(FixedId(LevelId), copyPath.Value(), FixedId(CopyId), scene.lock));
    const LevelAsset* copy = SavedLevel(scene, CopyId);
    REQUIRE(copy != nullptr && copy->standaloneLevels.Size() == 2);
    // 사본의 배치 행과 같은 값이라야 쿠킹이 짝을 찾는다.
    Guid placed;
    for (const StreamingActorDescriptor& row : copy->streamingDescriptors) {
        placed = row.kind == StreamingDescriptorKind::Placement ? row.entity : placed;
    }

    CHECK(!(placed == Guid{}) && !(placed == FirstInstance));
    CHECK(HasRows(copy, placed, FirstX, FirstX + SecondRootX));
}

} // namespace rocks::prefab_standalone_level_row_tests_file
