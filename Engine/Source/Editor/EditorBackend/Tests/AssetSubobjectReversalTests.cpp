#include "AssetSubobjectTestSupport.h"

#include <AssetTestFixtures/TestAssets.generated.h>
#include <AssetTestFixtures/TestAssets.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/ReversalPlan.h>

// 에셋 안 객체의 만들기와 지우기를 골라 되돌리는 시험이다(Docs/Design/RocksStrata/
// 63-AssetSubobjects.ko.md 63.4절). 객체와 그것을 담는 목록은 늘 같이 되돌아가거나 같이 남는다.
// 하나만 되돌아가면 어느 목록에도 없는 객체가 파일에 저장된다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_subobject_reversal_tests_file {

using namespace rocks::asset_subobject_test;
using editor::DestroyAssetSubobjectsRecorded;
using editor::NewAssetSubobjectRecorded;
using editor::ReversalKeep;
using editor::ReversalOutcome;
using editor::ReversalPlan;

namespace {

constexpr int32 LaterLevel = 9;

// 만들어 목록에 넣는 거래다. 거래 번호를 준다(실패하면 0).
uint64 AddPart(SubobjectScene& scene, StringView name, ObjectHandle& made) noexcept {
    uint64 id = 0;
    const bool done = scene.Transact("Add Part", [&](uint64 transaction) noexcept {
        id = transaction;
        auto created = NewAssetSubobjectRecorded<EditableSubobject>(
            scene.History(), *scene.set, scene.Owner(), name, scene.Slot());
        made = created ? created.Value() : ObjectHandle{};
        return !made.IsNull() && scene.AddToList(made, transaction);
    });
    return done ? id : 0;
}

// 목록에서 빼고 지우는 거래다. 거래 번호를 준다(실패하면 0).
uint64 RemovePart(SubobjectScene& scene, ObjectHandle part) noexcept {
    uint64 id = 0;
    const bool done = scene.Transact("Remove Part", [&](uint64 transaction) noexcept {
        id = transaction;
        const AssetSubobjectRemoval removed[] = {{part, scene.Slot()}};
        return scene.RemoveFromList(part, transaction) &&
               DestroyAssetSubobjectsRecorded(scene.History(), *scene.set, removed).IsOk();
    });
    return done ? id : 0;
}

bool EditPart(SubobjectScene& scene, ObjectHandle part, int32 level) noexcept {
    return scene.Transact("Edit Part", [&](uint64 transaction) noexcept {
        return scene.EditLevel(part, level, transaction);
    });
}

Result<ReversalOutcome> Reverse(SubobjectScene& scene, uint64 id) noexcept {
    const uint64 ids[] = {id};
    return scene.History().Reverse(ids, {}, "Reverse");
}

// 있는 객체는 목록에 있고 없는 객체는 목록에 없는지다.
bool IsConsistent(SubobjectScene& scene, ObjectHandle part) noexcept {
    return scene.IsAlive(part) == scene.InList(part);
}

} // namespace

// 뒤에 고치지 않았으면 지운 객체와 목록이 함께 돌아온다. 다른 객체를 고친 것은 막지 않는다.
TEST(AssetSubobjectReversal_RestoresRemovedPartWithItsList) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    ObjectHandle part;
    ObjectHandle other;
    REQUIRE(AddPart(scene, "Part", part) != 0 && AddPart(scene, "Other", other) != 0);
    const uint64 removal = RemovePart(scene, part);
    REQUIRE(removal != 0);
    REQUIRE(EditPart(scene, other, LaterLevel));

    auto reversed = Reverse(scene, removal);
    REQUIRE(reversed);
    CHECK(reversed.Value().transaction != 0 && !reversed.Value().canceled &&
          reversed.Value().kept == 0);
    CHECK(scene.IsAlive(part) && scene.InList(part) && scene.Child("Part") == part);
    CHECK(scene.LevelOf(other) == LaterLevel);
    REQUIRE(scene.Save());
    CHECK(scene.InFile("Part"));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(scene.History().Undo());
        CHECK(!scene.IsAlive(part) && !scene.InList(part));
        REQUIRE(scene.History().Redo());
        CHECK(scene.IsAlive(part) && scene.InList(part));
    }
}

// 뒤에 같은 목록을 고쳤으면 지운 객체도 되살아나지 않는다.
TEST(AssetSubobjectReversal_KeepsRemovalWhenTheListChangedLater) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    ObjectHandle part;
    ObjectHandle later;
    REQUIRE(AddPart(scene, "Part", part) != 0);
    const uint64 removal = RemovePart(scene, part);
    REQUIRE(removal != 0 && AddPart(scene, "Later", later) != 0);

    const uint64 ids[] = {removal};
    ReversalPlan plan(env.allocator);
    REQUIRE(scene.History().PlanReversal(ids, {}, plan));
    const auto* list = plan.Find(scene.Owner(), scene.Slot().field);
    const auto* removed = plan.Find(part, {});
    REQUIRE((list != nullptr && removed != nullptr));
    CHECK(list->keep == ReversalKeep::EditedLater && removed->keep == ReversalKeep::EditedLater);
    CHECK(plan.reversible == 0);

    auto reversed = Reverse(scene, removal);
    REQUIRE(reversed);
    CHECK(reversed.Value().transaction == 0);
    CHECK(!scene.IsAlive(part) && IsConsistent(scene, part));
    CHECK(scene.InList(later) && scene.ListSize() == 1);
}

// 만든 객체를 되돌리면 목록에서도 빠진다. 뒤에 그 객체를 고쳤으면 객체와 목록이 모두 남는다.
TEST(AssetSubobjectReversal_KeepsCreatedPartInItsList) {
    for (const bool editedLater : {false, true}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        SubobjectScene scene(env);
        REQUIRE(scene.Start());
        ObjectHandle part;
        const uint64 added = AddPart(scene, "Part", part);
        REQUIRE(added != 0);
        REQUIRE(!editedLater || EditPart(scene, part, LaterLevel));

        auto reversed = Reverse(scene, added);
        REQUIRE(reversed);
        CHECK((reversed.Value().transaction != 0) == !editedLater && !reversed.Value().canceled);
        CHECK(scene.IsAlive(part) == editedLater && IsConsistent(scene, part));
        if (editedLater) {
            const uint64 ids[] = {added};
            ReversalPlan plan(env.allocator);
            REQUIRE(scene.History().PlanReversal(ids, {}, plan));
            const auto* list = plan.Find(scene.Owner(), scene.Slot().field);
            REQUIRE(list != nullptr);
            CHECK(list->keep == ReversalKeep::CreatedObjectKept);
            CHECK(scene.LevelOf(part) == LaterLevel);
        }
    }
}

// 거래 둘이 같은 목록에 하나씩 만들었고 뒤에 앞의 것만 고쳤다. 목록을 일부만 되돌릴 수 없으므로 둘
// 다 남는다.
TEST(AssetSubobjectReversal_KeepsEveryPartOfAHeldList) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SubobjectScene scene(env);
    REQUIRE(scene.Start());
    ObjectHandle first;
    ObjectHandle second;
    const uint64 ids[] = {AddPart(scene, "First", first), AddPart(scene, "Second", second)};
    REQUIRE((ids[0] != 0 && ids[1] != 0 && EditPart(scene, first, LaterLevel)));
    auto reversed = scene.History().Reverse(ids, {}, "Reverse");
    REQUIRE(reversed);
    CHECK(reversed.Value().transaction == 0);
    CHECK(scene.IsAlive(first) && scene.InList(first));
    CHECK(scene.IsAlive(second) && scene.InList(second));
}

} // namespace asset_subobject_reversal_tests_file

#endif
