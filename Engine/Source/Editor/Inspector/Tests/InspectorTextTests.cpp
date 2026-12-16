#include "InspectorTestFixture.h"

#include "../Private/Editors/InspectorTextMenu.h"
#include "../Private/Editors/InspectorTextOptions.h"

#include <Base/Compiler.h>
#include <Localization/CodeTextRegistry.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <WorldTestFixtures/CommandTextFixture.generated.h>

// Inspector Text 값 칸 시험이다(Docs/Design/Localization 6.4절 "LZ5c1 구현 규칙" — 창 없이): 칸
// 모양(원문 상자 + 메뉴 단추, Multiple Values, 코드 문구 읽기 전용), 형태 유지 확정(대상별 요청 —
// 기록 하나), 서식 오류 표시와 지우기, 메뉴 동작(Localize·Code Text·Unlink), 읽기 전용 줄.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_text_tests_file {

using editor::InspectorLocalizeState;
using editor::InspectorSource;
using editor::InspectorTextMenu;
using editor::InspectorTextOptions;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using inspector_test_fixture::ShownText;
using world_fixture::CommandTextProbeComponent;

namespace {

constexpr StringView LabelRow = "CommandTextProbeComponent/Texts/label";
constexpr StringView ShownOnlyRow = "CommandTextProbeComponent/Texts/shownOnly";
constexpr StringView CodeKey = "InspectorText.Ok";

// 시험이 채운 코드 문구 등록부를 끝에 비운다.
struct CodeRegistryScope {
    ~CodeRegistryScope() noexcept {
        ClearCodeTextRegistry();
    }
};

// 대상 하나의 label 형태와 원문이다.
struct LabelShape {
    explicit LabelShape(Allocator& allocator) noexcept : source(allocator) {
    }

    TextPersistentForm form = TextPersistentForm::Empty;
    TextId id{};
    String source;
};

LabelShape Label(Fixture& fixture, ObjectHandle probe) noexcept {
    LabelShape shape(fixture.allocator);
    (void)fixture.world->With<CommandTextProbeComponent>(
        probe, [&](CommandTextProbeComponent& value) noexcept {
            TextPersistentView view;
            if (value.label.TryGetPersistentForm(view)) {
                shape.form = view.form;
                shape.id = view.id;
                CHECK(shape.source.TryAssign(view.source).IsOk());
            }

            return Result<void>::Success();
        });
    return shape;
}

void SetLabel(Fixture& fixture, ObjectHandle probe, Text text) noexcept {
    (void)fixture.world->With<CommandTextProbeComponent>(
        probe, [&](CommandTextProbeComponent& value) noexcept {
            value.label = Move(text);
            return Result<void>::Success();
        });
}

// 값 칸 원본 준비다(기본 공장 등록부와 시험 셰이퍼).
struct TextSetup {
    explicit TextSetup(Fixture& fixture) noexcept
        : editors(fixture.allocator), source(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(editors).IsOk();
        if (made) {
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = made.Value()});
        }
    }

    InspectorValueEditors editors;
    InspectorSource source;
    bool ready = false;
};

} // namespace

// 형태 유지 확정: Invariant 대상은 Invariant, 나머지는 에셋 문구(id 유지)로 한 기록이다(제목은 행
// 이름). 서식 오류는 명령 없이 오류 문구를 두고, 다음 성공이 지운다. 같은 값은 기록이 없다.
TEST(InspectorText_CommitKeepsForms) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<CommandTextProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<CommandTextProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    SetLabel(fixture, first, Text::FromValue("Plain"));

    InspectorSource source(fixture.allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const uint64 label = source.FindKey(LabelRow);
    REQUIRE(label != 0);
    InspectorTextMenu menu(fixture.allocator, source.Handle(label), false);
    REQUIRE(menu.Refresh().IsOk());
    CHECK(menu.IsUndetermined());
    CHECK(menu.Source().IsEmpty());
    CHECK(menu.CanEditSource());
    CHECK(menu.LocalizeState() == InspectorLocalizeState::Mixed);
    CHECK(!menu.IsLocalizable());

    auto set = menu.Commit("Hello {Name}");
    REQUIRE(set.IsOk());
    CHECK(set.Value().IsSuccess());
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Label"));
    const LabelShape plain = Label(fixture, first);
    const LabelShape asset = Label(fixture, second);
    CHECK(plain.form == TextPersistentForm::Invariant && plain.source.View() == "Hello {Name}");
    CHECK(asset.form == TextPersistentForm::Localized && asset.source.View() == "Hello {Name}");
    CHECK(menu.Error().IsEmpty());

    // 에셋 문구가 될 대상이 있으면 서식을 먼저 본다(쓰지 않음 — 오류 문구).
    REQUIRE(menu.Refresh().IsOk());
    CHECK(menu.Commit("Broken {").Error() == ErrorCode::InvalidArgument);
    CHECK(!menu.Error().IsEmpty());
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(Label(fixture, second).source.View() == "Hello {Name}");

    // 원문 편집은 에셋 문구 id를 둔다. 성공은 오류를 지운다.
    auto edited = menu.Commit("Hi {Name}");
    REQUIRE(edited.IsOk());
    CHECK(edited.Value().IsSuccess());
    CHECK(menu.Error().IsEmpty());
    CHECK(Label(fixture, second).id == asset.id);
    CHECK(fixture.History().UndoCount() == 2);

    // Invariant만이면 서식을 보지 않는다.
    InspectorSource single(fixture.allocator);
    const ObjectHandle only[] = {first};
    REQUIRE(single.SetTargets(fixture.Targets(only)).IsOk());
    InspectorTextMenu plainMenu(fixture.allocator, single.Handle(single.FindKey(LabelRow)), false);
    REQUIRE(plainMenu.Refresh().IsOk());
    CHECK(plainMenu.Source() == StringView("Hi {Name}"));
    auto raw = plainMenu.Commit("{raw");
    REQUIRE(raw.IsOk());
    CHECK(raw.Value().IsSuccess());
    CHECK(Label(fixture, first).source.View() == "{raw");
    CHECK(Label(fixture, first).form == TextPersistentForm::Invariant);

    // 같은 값은 기록이 없다.
    const usize records = fixture.History().UndoCount();
    REQUIRE(plainMenu.Refresh().IsOk());
    REQUIRE(plainMenu.Commit("{raw").IsOk());
    CHECK(fixture.History().UndoCount() == records);

    // 원문이 이미 text인 대상은 그대로다(UE 1175–1179행): 같은 id를 함께 쥔 복사본도 새 id를
    // 받지 않는다(기록 없음).
    Text copy;
    (void)fixture.world->With<CommandTextProbeComponent>(
        second, [&](CommandTextProbeComponent& value) noexcept {
            copy = value.label.Clone();
            return Result<void>::Success();
        });
    SetLabel(fixture, first, Move(copy));
    REQUIRE(menu.Refresh().IsOk());
    REQUIRE(menu.Commit("Hi {Name}").IsOk());
    CHECK(fixture.History().UndoCount() == records);
    CHECK(Label(fixture, first).id == Label(fixture, second).id);

    // 다른 쪽이 값을 바꾼 뒤 Refresh 없이 동작해도 지금 값으로 정한다(확정 뒤 초점이 남아 다시
    // 보이기를 받지 못한 칸).
    SetLabel(fixture, second, Text::FromValue("Typed"));
    REQUIRE(menu.SetLocalizable(true).IsOk());
    const LabelShape typed = Label(fixture, second);
    CHECK(typed.form == TextPersistentForm::Localized && typed.source.View() == "Typed");
    CHECK(Label(fixture, first).id == asset.id);
}

// 메뉴 동작: Localize 끄기·켜기(바꿀 것이 없는 대상은 그대로), Code Text 고르기(원문 읽기 전용),
// Unlink(같은 원문의 새 id), 읽기 전용 줄, 읽기 전용 행·저장할 수 없는 값의 거부.
TEST(InspectorText_MenuActions) {
    CodeRegistryScope registryScope;
    Fixture fixture;
    REQUIRE(fixture.Start());
    const CodeTextSource entries[] = {{CodeKey, "OK"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    const ObjectHandle probe = fixture.MakeProbe<CommandTextProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    InspectorTextMenu menu(fixture.allocator, source.Handle(source.FindKey(LabelRow)), false);
    const TextContextSnapshot context = TextContextSnapshot::Source();

    // 빈 값은 번역 대상으로 본다(UE) — 끄기는 바꿀 것이 없다.
    REQUIRE(menu.Refresh().IsOk());
    CHECK(menu.LocalizeState() == InspectorLocalizeState::On);
    CHECK(!menu.CanUnlink());
    REQUIRE(menu.SetLocalizable(false).IsOk());
    CHECK(fixture.History().UndoCount() == 0);
    auto emptyIdentity = menu.IdentityText();
    REQUIRE(emptyIdentity.IsOk());
    CHECK(!emptyIdentity.Value().IsValid());

    REQUIRE(menu.Commit("Hi").IsOk());
    const LabelShape hi = Label(fixture, probe);
    REQUIRE(hi.form == TextPersistentForm::Localized);
    REQUIRE(menu.Refresh().IsOk());
    auto idLine = menu.IdentityText();
    REQUIRE(idLine.IsOk());
    CHECK(ShownText(idLine.Value(), context, fixture.allocator).View().StartsWith("Id "));
    CHECK(ShownText(menu.SourceText(), context, fixture.allocator).View() == "Hi");
    CHECK(ShownText(menu.ShownText(), context, fixture.allocator).View() == "Hi");

    // Localize 끄기 → Invariant(같은 원문), 켜기 → 새 id의 에셋 문구.
    REQUIRE(menu.SetLocalizable(false).IsOk());
    CHECK(Label(fixture, probe).form == TextPersistentForm::Invariant);
    REQUIRE(menu.Refresh().IsOk());
    CHECK(!menu.IsLocalizable());
    auto notLocalized = menu.IdentityText();
    REQUIRE(notLocalized.IsOk());
    CHECK(ShownText(notLocalized.Value(), context, fixture.allocator).View() == "Not localized");
    REQUIRE(menu.SetLocalizable(true).IsOk());
    const LabelShape again = Label(fixture, probe);
    CHECK(again.form == TextPersistentForm::Localized && again.source.View() == "Hi");
    CHECK(again.id != hi.id);

    // Code Text 고르기 → 원문 읽기 전용, 키 줄, Unlink 켜짐.
    REQUIRE(menu.Refresh().IsOk());
    auto picked = menu.PickCode(CodeKey);
    REQUIRE(picked.IsOk());
    CHECK(picked.Value().IsSuccess());
    REQUIRE(menu.Refresh().IsOk());
    CHECK(Label(fixture, probe).form == TextPersistentForm::CodeLiteral);
    CHECK(menu.CodeKey() == CodeKey);
    CHECK(!menu.CanEditSource());
    CHECK(menu.CanUnlink());
    CHECK(menu.Commit("Typed").Error() == ErrorCode::PermissionDenied);
    auto keyLine = menu.IdentityText();
    REQUIRE(keyLine.IsOk());
    CHECK(ShownText(keyLine.Value(), context, fixture.allocator).View() == "Key InspectorText.Ok");
    auto tip = menu.ToolTip();
    REQUIRE(tip.IsOk());
    CHECK(ShownText(tip.Value(), context, fixture.allocator).View() ==
          "Key InspectorText.Ok\nSource: OK\nShown: OK");

    // 없는 키는 명령 거부(오류 문구), 쓰지 않는다.
    const usize records = fixture.History().UndoCount();
    auto missing = menu.PickCode("InspectorText.Gone");
    REQUIRE(missing.IsOk());
    CHECK(missing.Value().status == editor::CommandStatus::Rejected);
    CHECK(!menu.Error().IsEmpty());
    CHECK(fixture.History().UndoCount() == records);

    // Unlink → 같은 원문의 에셋 문구.
    REQUIRE(menu.Refresh().IsOk());
    REQUIRE(menu.Unlink().IsOk());
    const LabelShape unlinked = Label(fixture, probe);
    CHECK(unlinked.form == TextPersistentForm::Localized && unlinked.source.View() == "OK");
    REQUIRE(menu.Refresh().IsOk());
    CHECK(!menu.CanUnlink());
    CHECK(menu.Unlink().Error() == ErrorCode::PermissionDenied);

    // 저장할 수 없는 값(숫자 이력)은 모든 동작이 꺼진다.
    SetLabel(fixture, probe, Text::Integer(3));
    source.ReadValues();
    REQUIRE(menu.Refresh().IsOk());
    CHECK(!menu.CanEditSource() && !menu.CanChangeForm());
    CHECK(menu.SetLocalizable(false).Error() == ErrorCode::PermissionDenied);
    CHECK(menu.PickCode(CodeKey).Error() == ErrorCode::PermissionDenied);

    // 읽기 전용 행은 쓰지 않는다.
    InspectorTextMenu shownOnly(fixture.allocator, source.Handle(source.FindKey(ShownOnlyRow)),
                                true);
    REQUIRE(shownOnly.Refresh().IsOk());
    CHECK(!shownOnly.CanEditSource() && !shownOnly.CanChangeForm());
    CHECK(shownOnly.Commit("x").Error() == ErrorCode::PermissionDenied);
}

// 값 칸: 원문 상자 + 메뉴 단추, Multiple Values 힌트, 코드 문구는 읽기 전용 상자, 다시 보이기가
// 값과 오류 표시를 맞춘다. 메뉴는 만들 수 있다(코드 문구 목록 포함).
TEST(InspectorText_ValueCell) {
    CodeRegistryScope registryScope;
    Fixture fixture;
    REQUIRE(fixture.Start());
    const CodeTextSource entries[] = {{CodeKey, "OK"}};
    REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(entries)));
    const ObjectHandle first = fixture.MakeProbe<CommandTextProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<CommandTextProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    SetLabel(fixture, first, Text::FromValue("One"));
    SetLabel(fixture, second, Text::FromValue("Two"));

    TextSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle both[] = {first, second};
    REQUIRE(setup.source.SetTargets(fixture.Targets(both)).IsOk());
    const uint64 label = setup.source.FindKey(LabelRow);
    REQUIRE(label != 0);
    auto cell = setup.source.MakeValueElement(Describe(setup.source, label), fixture.allocator);
    REQUIRE(cell.IsOk() && cell.Value());
    auto* row = ui::ElementCast<ui::HorizontalStack>(cell.Value().Get());
    REQUIRE(row != nullptr);
    REQUIRE(row->ChildCount() == 2u);
    auto* box = ui::ElementCast<ui::EditableTextBox>(row->ChildAt(0));
    auto* options = ui::ElementCast<InspectorTextOptions>(row->ChildAt(1));
    REQUIRE(box != nullptr && options != nullptr);
    CHECK(box->Editor().GetText().IsEmpty());
    CHECK(box->Editor().HintText().IsValid());
    CHECK(!box->Editor().IsReadOnly());
    CHECK(options->HasToolTip());
    // 화면 트리에 붙지 않은 단추는 메뉴를 만들지 않는다(MenuContext::ForElement — 메뉴 모양은
    // 스냅샷으로 확인한다).
    CHECK(options->MakeMenu().Error() == ErrorCode::NotReady);

    // 동작 뒤 칸이 다시 보이기 없이 맞춰진다(확정 뒤 초점이 남은 상자는 다시 보이기를 받지
    // 못한다): 성공은 새 원문, 서식 오류는 상자 오류(입력한 글자는 그대로).
    REQUIRE(options->Menu()->Commit("Same").IsOk());
    CHECK(box->Editor().GetText() == StringView("Same"));
    CHECK(!box->HasError());
    REQUIRE(options->Menu()->SetLocalizable(true).IsOk());
    CHECK(options->Menu()->Commit("Broken {").Error() == ErrorCode::InvalidArgument);
    CHECK(box->HasError());
    CHECK(box->Editor().GetText() == StringView("Same"));

    // 같은 값이면 원문을 보인다. 코드 문구면 상자가 읽기 전용이다.
    REQUIRE(options->Menu()->PickCode(CodeKey).IsOk());
    setup.source.SyncCells(nullptr);
    CHECK(box->Editor().GetText() == StringView("OK"));
    CHECK(box->Editor().IsReadOnly());
    CHECK(!box->HasError());
    CHECK(options->Menu()->CodeKey() == CodeKey);

    // 읽기 전용 행의 칸도 읽기 전용 상자다.
    const uint64 shownOnly = setup.source.FindKey(ShownOnlyRow);
    REQUIRE(shownOnly != 0);
    auto shownCell =
        setup.source.MakeValueElement(Describe(setup.source, shownOnly), fixture.allocator);
    REQUIRE(shownCell.IsOk() && shownCell.Value());
    auto* shownRow = ui::ElementCast<ui::HorizontalStack>(shownCell.Value().Get());
    REQUIRE(shownRow != nullptr);
    auto* shownBox = ui::ElementCast<ui::EditableTextBox>(shownRow->ChildAt(0));
    REQUIRE(shownBox != nullptr);
    CHECK(shownBox->Editor().IsReadOnly());
}

} // namespace inspector_text_tests_file

#endif
