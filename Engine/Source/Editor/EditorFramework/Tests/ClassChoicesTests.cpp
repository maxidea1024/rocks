#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <EditorFramework/ClassPicker/ClassChoices.h>
#include <EditorFramework/Style/ClassIcons.h>
#include <Object/TypeLease.h>
#include <World/WorldSettings.generated.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>
#include <WorldTestFixtures/CommandShapeFixture.h>
#include <WorldTestFixtures/PlacementFixture.generated.h>
#include <WorldTestFixtures/PlacementFixture.h>
#include <WorldTestFixtures/WorldSettingsFixture.generated.h>
#include <WorldTestFixtures/WorldSettingsFixture.h>

#include "ClassPickerTypesFixture.h"

// 고를 수 있는 클래스 모으기의 시험이다(Docs/Design/RocksStrata 56.3절).
namespace rocks::editor {

namespace {

using class_picker_test::ClassPickerTypes;
using namespace world_fixture;

const ClassChoice* FindClassChoice(const Array<ClassChoice>& choices, TypeId type) noexcept {
    for (const ClassChoice& choice : choices) {
        if (choice.type == type) {
            return &choice;
        }
    }

    return nullptr;
}

} // namespace

// 추상 기반, 숨긴 것, Deprecated는 빠진다. 먼저 든 값은 비운다.
TEST(ClassChoices_SkipsUnpickable) {
    ClassPickerTypes scene;
    REQUIRE(scene.ready);
    Array<ClassChoice> choices(scene.allocator);
    REQUIRE(choices.TryPushBack(ClassChoice{}));
    REQUIRE(CollectClassChoices(scene.types, ObjectTypeIdOf<CommandShapeKind>(), {}, choices));
    REQUIRE(choices.Size() == 1);
    CHECK(choices[0].type == ObjectTypeIdOf<CommandShapeKindPlain>());
    CHECK(choices[0].name.SourcePattern() == StringView("Command Shape Kind Plain"));
    CHECK(choices[0].help.IsEmpty());
    CHECK(choices[0].icon == ClassIcons::Fallback());

    // 다른 갈래의 기반이면 자신만이다. 구체 클래스면 자신도 후보다.
    REQUIRE(CollectClassChoices(scene.types, ObjectTypeIdOf<CommandShapeKindPlain>(), {}, choices));
    CHECK(choices.Size() == 1);
}

TEST(ClassChoices_NamesAndHelp) {
    ClassPickerTypes scene;
    REQUIRE(scene.ready);
    Array<ClassChoice> choices(scene.allocator);
    REQUIRE(
        CollectClassChoices(scene.types, ObjectTypeIdOf<PlacementFixtureBaseActor>(), {}, choices));
    REQUIRE(choices.Size() == 1);
    CHECK(choices[0].name.SourcePattern() == StringView("Placement Plain"));
    CHECK(choices[0].help.SourcePattern() == StringView("A plain actor to place."));
}

// 표시 이름의 차례고, 구체 기반도 든다.
TEST(ClassChoices_SortsAndFilters) {
    ClassPickerTypes scene;
    REQUIRE(scene.ready);
    const TypeId base = ObjectTypeIdOf<WorldSettings>();
    Array<ClassChoice> choices(scene.allocator);
    REQUIRE(CollectClassChoices(scene.types, base, {}, choices));
    REQUIRE(choices.Size() >= 3);
    for (usize index = 1; index < choices.Size(); ++index) {
        CHECK(CompareIgnoringAsciiCase(choices[index - 1].name.SourcePattern(),
                                       choices[index].name.SourcePattern()) < 0);
    }

    CHECK(FindClassChoice(choices, base) != nullptr);
    CHECK(FindClassChoice(choices, ObjectTypeIdOf<ArenaWorldSettings>()) != nullptr);
    CHECK(FindClassChoice(choices, ObjectTypeIdOf<AbstractWorldSettings>()) == nullptr);
    CHECK(FindClassChoice(choices, ObjectTypeIdOf<SettingsProbeActor>()) == nullptr);

    const usize all = choices.Size();
    const auto filter = [base](const TypeLease& type) noexcept { return type.Id() != base; };
    REQUIRE(
        CollectClassChoices(scene.types, base, ClassChoiceFilter::CreateLambda(filter), choices));
    CHECK(choices.Size() == all - 1 && FindClassChoice(choices, base) == nullptr);
}

TEST(ClassChoices_UnknownBase) {
    ClassPickerTypes scene;
    REQUIRE(scene.ready);
    Array<ClassChoice> choices(scene.allocator);
    REQUIRE(choices.TryPushBack(ClassChoice{}));
    const auto collected = CollectClassChoices(scene.types, TypeId{1, 2}, {}, choices);
    CHECK(!collected && collected.Error() == ErrorCode::NotFound);
    CHECK(choices.IsEmpty());
}

} // namespace rocks::editor
