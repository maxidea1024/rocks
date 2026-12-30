#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <EditorFramework/ClassPicker/ClassPickerDialog.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/ListView.h>
#include <World/WorldSettings.generated.h>
#include <WorldTestFixtures/WorldSettingsFixture.generated.h>
#include <WorldTestFixtures/WorldSettingsFixture.h>

#include "../Private/ClassPicker/ClassPickerList.h"
#include "../Private/ClassPicker/ClassPickerRow.h"
#include "ClassPickerTypesFixture.h"

// 클래스 고르기 창의 시험이다(Docs/Design/RocksStrata 56.4절). 입력은 대화상자 창의 Application으로
// 보낸다.
namespace rocks::editor {

namespace {

using class_picker_test::ClassPickerTypes;
using namespace world_fixture;

constexpr usize ClassPickerSelect = 0;
constexpr usize ClassPickerCancel = 1;

struct ClassPickerBench {
    // 열린 창은 닫힐 때까지 자신을 잡으므로 닫고 끝낸다.
    ~ClassPickerBench() {
        if (dialog && dialog->Dialog() != nullptr && dialog->Dialog()->IsOpen()) {
            CHECK(dialog->Dialog()->Close());
        }
    }

    // WorldSettings의 하위 클래스를 고르는 창을 연다.
    bool Open() noexcept {
        if (!scene.ready || !bench.Make()) {
            return false;
        }

        Allocator& allocator = bench.owner.allocator;
        auto made = SharedPtr<ClassPickerDialog>::TryMake(allocator, allocator, bench.owner.shaper,
                                                          ui::Platform{});
        if (!made) {
            return false;
        }

        dialog = made.Value();
        return TryOpen().IsOk() && bench.DialogFrame();
    }

    Result<void> TryOpen() noexcept {
        return dialog->Open(
            *bench.opener, scene.types,
            {.title = Loc("Test.Pick", "Pick Class"), .base = ObjectTypeIdOf<WorldSettings>()},
            ClassPickerDialog::PickedCallback::CreateLambda([this](TypeId type) noexcept {
                picked = type;
                ++pickCount;
            }));
    }

    ClassPickerList& List() noexcept {
        return *dialog->List();
    }

    bool CanSelect() noexcept {
        return dialog->Dialog()->ButtonAt(ClassPickerSelect)->IsEnabled();
    }

    bool IsSelected(TypeId type) noexcept {
        const ClassChoice* selected = List().Selected();
        return selected != nullptr && selected->type == type;
    }

    // 초점에 글자를 친다.
    bool Type(StringView text) noexcept {
        for (usize index = 0; index < text.ByteCount(); ++index) {
            if (!bench.dialogApp.RouteKey(
                    0, input::InputEvent::Text(static_cast<uint32>(text.Data()[index])))) {
                return false;
            }
        }

        return bench.DialogFrame();
    }

    // 검색 글을 모두 지운다.
    bool ClearSearch() noexcept {
        List().Search()->Clear(0);
        return bench.DialogFrame();
    }

    // index 줄을 누른다. count가 2면 두 번째 누름이다.
    bool Press(usize index, uint8 count) noexcept {
        const ui::Geometry& geometry = List().List()->GetGeometry();
        const float y = (static_cast<float>(index) + 0.5f) * ClassPickerRowHeight;
        const Vec2 at = geometry.render.Apply({geometry.size.x * 0.25f, y});
        ui::PointerEvent down{.type = ui::PointerEventType::Down, .position = at};
        down.clickCount = count;
        const bool pressed = bench.dialogApp.RoutePointer(down).IsOk();
        return bench.dialogApp.RoutePointer({.type = ui::PointerEventType::Up, .position = at})
                   .IsOk() &&
               pressed && bench.DialogFrame();
    }

    ClassPickerTypes scene;
    ui::DialogBench bench;
    SharedPtr<ClassPickerDialog> dialog;
    TypeId picked{};
    int32 pickCount = 0;
};

} // namespace

TEST(ClassPickerDialog_StartsWithoutSelection) {
    ClassPickerBench bench;
    REQUIRE(bench.Open());
    CHECK(bench.bench.service->title.View() == StringView("Pick Class"));
    CHECK(bench.List().ShownCount() >= 3 && bench.List().Selected() == nullptr);
    CHECK(!bench.CanSelect());
    const SharedPtr<ui::Element> focus = bench.bench.dialogApp.GetFocus(0);
    CHECK(focus && focus->IsWithin(*bench.List().Search()));

    // 고른 것이 없으면 Enter는 아무 일도 아니다.
    CHECK(bench.bench.Key(input::Key::Enter));
    CHECK(bench.dialog->Dialog()->IsOpen() && bench.pickCount == 0);
    CHECK(bench.TryOpen().Error() == ErrorCode::AlreadyExists);
}

TEST(ClassPickerDialog_ClickThenSelect) {
    ClassPickerBench bench;
    REQUIRE(bench.Open());
    const TypeId second = bench.List().ShownAt(1).type;
    REQUIRE(bench.Press(1, 1));
    CHECK(bench.IsSelected(second) && bench.CanSelect() && bench.pickCount == 0);
    REQUIRE(bench.dialog->Dialog()->PressButton(ClassPickerSelect));
    CHECK(!bench.dialog->Dialog()->IsOpen());
    CHECK(bench.pickCount == 1 && bench.picked == second);
}

TEST(ClassPickerDialog_DoubleClickPicks) {
    ClassPickerBench bench;
    REQUIRE(bench.Open());
    const TypeId first = bench.List().ShownAt(0).type;
    REQUIRE(bench.Press(0, 1) && bench.dialog->Dialog()->IsOpen());
    REQUIRE(bench.Press(0, 2));
    CHECK(!bench.dialog->Dialog()->IsOpen());
    CHECK(bench.pickCount == 1 && bench.picked == first);
}

// 치는 대로 거르고, 고른 줄은 보이는 동안 그대로다.
TEST(ClassPickerDialog_Search) {
    ClassPickerBench bench;
    REQUIRE(bench.Open());
    const usize all = bench.List().ShownCount();
    REQUIRE(bench.Type("arena"));
    CHECK(bench.List().ShownCount() == 2);
    // 이름의 차례로 "Arena Night…"이 앞이다.
    CHECK(bench.IsSelected(ObjectTypeIdOf<ArenaNightWorldSettings>()) && bench.CanSelect());
    CHECK(bench.bench.Key(input::Key::Down));
    CHECK(bench.IsSelected(ObjectTypeIdOf<ArenaWorldSettings>()));

    REQUIRE(bench.Type(" world"));
    CHECK(bench.List().ShownCount() == 2);
    CHECK(bench.IsSelected(ObjectTypeIdOf<ArenaWorldSettings>()));
    REQUIRE(bench.Type(" night"));
    CHECK(bench.List().ShownCount() == 1);
    CHECK(bench.IsSelected(ObjectTypeIdOf<ArenaNightWorldSettings>()));
    REQUIRE(bench.Type(" zzz"));
    CHECK(bench.List().ShownCount() == 0 && bench.List().Selected() == nullptr);
    CHECK(!bench.CanSelect() && !bench.List().Search()->Box()->HasError());

    REQUIRE(bench.ClearSearch());
    CHECK(bench.List().ShownCount() == all && bench.List().Selected() == nullptr);
    // 읽을 수 없는 식은 맞는 것이 없고 까닭을 보인다.
    REQUIRE(bench.Type("(arena"));
    CHECK(bench.List().ShownCount() == 0 && bench.List().Search()->Box()->HasError());
    REQUIRE(bench.Type(")"));
    CHECK(bench.List().ShownCount() == 2 && !bench.List().Search()->Box()->HasError());
    CHECK(bench.pickCount == 0);
}

TEST(ClassPickerDialog_Keys) {
    ClassPickerBench bench;
    REQUIRE(bench.Open());
    const usize count = bench.List().ShownCount();
    // 고른 것이 없으면 위는 끝 줄이고, 끝에서 멈춘다.
    CHECK(bench.bench.Key(input::Key::Up));
    CHECK(bench.IsSelected(bench.List().ShownAt(count - 1).type));
    CHECK(bench.bench.Key(input::Key::Down));
    CHECK(bench.IsSelected(bench.List().ShownAt(count - 1).type));
    CHECK(bench.bench.Key(input::Key::Up));
    const TypeId wanted = bench.List().ShownAt(count - 2).type;
    CHECK(bench.IsSelected(wanted));
    const SharedPtr<ui::Element> focus = bench.bench.dialogApp.GetFocus(0);
    CHECK(focus && focus->IsWithin(*bench.List().Search()));
    CHECK(bench.bench.Key(input::Key::Enter));
    CHECK(!bench.dialog->Dialog()->IsOpen());
    CHECK(bench.pickCount == 1 && bench.picked == wanted);
}

// 취소하는 길은 셋이고, 고른 것이 있어도 알리지 않는다.
TEST(ClassPickerDialog_CancelPicksNothing) {
    enum class Way : uint8 {
        Escape,
        Button,
        Window
    };
    for (const Way way : {Way::Escape, Way::Button, Way::Window}) {
        ClassPickerBench bench;
        REQUIRE(bench.Open() && bench.List().MoveSelection(1) && bench.CanSelect());
        if (way == Way::Escape) {
            // 목록에 초점이 있어도 창이 받는다.
            REQUIRE(bench.Press(1, 1));
            CHECK(bench.bench.Key(input::Key::Escape));
        } else if (way == Way::Button) {
            CHECK(bench.dialog->Dialog()->PressButton(ClassPickerCancel));
        } else {
            bench.bench.service->RequestClose();
        }

        CHECK(!bench.dialog->Dialog()->IsOpen() && bench.pickCount == 0);
    }
}

// 창이 닫힌 뒤 객체를 먼저 놓아도 늦은 입력이 해롭지 않다.
TEST(ClassPickerDialog_ReleasedAfterClose) {
    ClassPickerBench bench;
    REQUIRE(bench.Open());
    const SharedPtr<ui::CustomDialog> window = bench.dialog->Dialog()->SharedFromThis();
    const SharedPtr<ui::Element> list = bench.List().Parent()->FindChild(&bench.List());
    REQUIRE(window && list && window->Close());
    bench.dialog = nullptr;
    CHECK(ui::StaticElementCast<ClassPickerList>(*list).MoveSelection(1));
    CHECK(bench.pickCount == 0);
}

} // namespace rocks::editor
