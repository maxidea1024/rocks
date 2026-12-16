#include "PrefabLayeredTestScene.h"

#include <AssetRuntime/DuplicatedTextId.h>
#include <ContentHashing/DeriveGuid.h>
#include <Localization/Text.h>
#include <Platform/Fatal.h>
#include <WorldTestFixtures/DuplicateTextFixture.generated.h>

// 레벨 복제의 프리팹 배치 override payload 에셋 문구 재발급 시험이다(Docs/Design/LevelPackage/
// 04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2 — 배치 hook이 EntityRemapAssets::textCopy로
// RewritePrefabOverrideTextIds를 부른다): 원형 DuplicateTextActor의 title을 배치에서 바꿔 저장한
// 레벨을 복제하면 사본 배치의 펼친 Actor title이 DeriveDuplicatedTextId(사본 id, 옛 id)이고 원본
// 배치는 옛 id 그대로다.

namespace rocks::prefab_placement_duplicate_text_tests_file {

using namespace prefab_placement_test;
using world_fixture::DuplicateTextActor;

namespace {

constexpr uint64 TextLevelCopyId = 5723;
constexpr const char* TextLevelCopyPath = "/Game/Maps/PlacedTextCopy";
constexpr TextId PlacedTextId{0x7e5a, 1};
constexpr uint64 PlacedTextRevision = 2;
// 배치·열기 World의 salt다.
constexpr uint64 PlaceSalt = 31;
constexpr uint64 ReopenSalt = 32;

// actor title의 Localized id다(Localized가 아니면 빈 Guid).
TextId TitleIdOf(World& world, ObjectHandle actor) noexcept {
    auto id = world.With<DuplicateTextActor>(actor, [](DuplicateTextActor& value) noexcept {
        TextPersistentView view;
        return value.title.TryGetPersistentForm(view) && view.form == TextPersistentForm::Localized
                   ? view.id
                   : TextId{};
    });
    return id ? id.Value() : TextId{};
}

} // namespace

TEST(PrefabPlacement_DuplicateReissuesOverrideTextIds) {
    PlacementScene scene("prefab-placement-duplicate-text");
    REQUIRE(scene.ready);
    // 원형을 SubobjectActor·DuplicateTextActor 두 root로 다시 저장한다.
    Guid node;
    {
        auto level = scene.author->GetActorLevel(scene.authored);
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        auto actor = scene.author->SpawnActor<DuplicateTextActor>(params);
        REQUIRE(actor);
        node = scene.author->GetEntityId(actor.Value());
        const ObjectHandle roots[] = {scene.authored, actor.Value()};
        REQUIRE(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                           MakePrefabBodySaveInput(roots), FixedId(PrefabId)));
    }

    {
        EditorSide side(scene);
        REQUIRE(side.Start(PlaceSalt));
        REQUIRE(side.Open());
        auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        auto actor = FindPrefabNode(*side.prefabs, placed.Value(), node);
        REQUIRE(actor);
        REQUIRE(side.world->With<DuplicateTextActor>(
            actor.Value(), [&](DuplicateTextActor& value) noexcept {
                auto made = Text::Localized(PlacedTextId, PlacedTextRevision, "Placed");
                if (!made) {
                    return false;
                }

                value.title = Move(made.Value());
                return true;
            }));
        REQUIRE(side.Save());
    }

    auto copyPath = ParseLogicalPath(scene.env.allocator, TextLevelCopyPath);
    REQUIRE(copyPath);
    REQUIRE(scene.set->Duplicate(FixedId(LevelId), copyPath.Value(), FixedId(TextLevelCopyId),
                                 scene.lock));

    EditorSide side(scene);
    REQUIRE(side.Start(ReopenSalt));
    auto original = side.Open();
    auto copy = OpenLevel(scene.env.allocator, *scene.set, *side.world, FixedId(TextLevelCopyId),
                          nullptr, false);
    REQUIRE(original && copy);
    CHECK(copy.Value().failedPlacements == 0);
    const Guid copyInstance =
        DeriveGuid(World::DuplicatedPlacementDomain, FixedId(TextLevelCopyId).value, FirstInstance);
    auto copied =
        FindPrefabNode(*side.prefabs, side.prefabs->FindInstanceByGuid(copyInstance), node);
    auto kept =
        FindPrefabNode(*side.prefabs, side.prefabs->FindInstanceByGuid(FirstInstance), node);
    REQUIRE(copied && kept);
    CHECK(TitleIdOf(*side.world, copied.Value()) ==
          DeriveDuplicatedTextId(FixedId(TextLevelCopyId), PlacedTextId));
    CHECK(TitleIdOf(*side.world, kept.Value()) == PlacedTextId);
}

} // namespace rocks::prefab_placement_duplicate_text_tests_file
