#include "CurveViewTestBench.h"

#include <Base/InitializerList.h>
#include <ToolElements/Curves/CurveKeyFields.h>
#include <ToolElements/Curves/CurveViewCommands.h>
#include <UiCore/KeyChord.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

// 곡선 화면의 명령·메뉴·키 숫자 칸 시험이다(Docs/Design/UiToolkit 53.12.5절 규칙 3·5·6): 접선
// 방식과 가중치, 범위 밖 방식, 시간·값 넣기, 실패하면 모두 되돌리기, 앱이 준 단축키.

namespace rocks::ui {

namespace curve_command_tests_file {

using namespace curve_test_support;

// 켜면 쓰기를 거절한다. 다른 곡선까지 되돌리는지 본다.
class RefusingSource final : public TangentCurveSource {
public:
    RefusingSource(Allocator& allocator, TangentCurve& curve) noexcept
        : TangentCurveSource(allocator, curve, Text::FromValue("Refusing"), LinearColor::White()) {
    }

    Result<void> MoveKeys(Span<const CurveKeyMove> moves, EditChange change) noexcept override {
        return refuse ? Result<void>::Failure(ErrorCode::Unsupported)
                      : TangentCurveSource::MoveKeys(moves, change);
    }

    Result<void> EditKeys(Span<const CurveKeyEdit> edits, EditChange change) noexcept override {
        return refuse ? Result<void>::Failure(ErrorCode::Unsupported)
                      : TangentCurveSource::EditKeys(edits, change);
    }

    Result<void> SetExtrapolation(CurveExtrapolation before,
                                  CurveExtrapolation after) noexcept override {
        return refuse ? Result<void>::Failure(ErrorCode::Unsupported)
                      : TangentCurveSource::SetExtrapolation(before, after);
    }

    bool refuse = false;
};

const TangentCurveKey& KeyOf(const Bench& bench, usize curve, usize index) noexcept {
    return bench.curves[curve].Keys()[index];
}

bool SelectKey(Bench& bench, CurveSource& source, usize index,
               SelectMode mode = SelectMode::Replace) noexcept {
    return static_cast<bool>(bench.view->Select(bench.KeyAt(source, index), mode));
}

// 메뉴에서 위아래 순서로 만나는 항목이다.
void CollectRows(Element& element, Array<MenuRow*>& rows) noexcept {
    if (auto* row = ElementCast<MenuRow>(&element)) {
        CHECK(rows.TryPushBack(row));
        return;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        CollectRows(*element.ChildAt(i), rows);
    }
}

bool HasRow(const Array<MenuRow*>& rows, StringView label) noexcept {
    for (const MenuRow* row : rows) {
        if (row->LabelText() == label) {
            return true;
        }
    }

    return false;
}

TEST(ToolElements_CurveCommandsSetInterpolation) {
    Bench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    // 고른 키가 없으면 꺼져 있고 단축키도 밖으로 나간다.
    CHECK(!commands.IsEnabled(CurveInterpAutoCommand));
    CHECK(!commands.Process({.key = input::Key::Digit1}, false));
    CHECK(!commands.Process({.key = input::Key::Delete}, false));

    REQUIRE(SelectKey(bench, bench.first, 1));
    CHECK(commands.IsChecked(CurveInterpLinearCommand));
    CHECK(!commands.IsEnabled(CurveFlattenCommand));
    REQUIRE(commands.Process({.key = input::Key::Digit1}, false));
    CHECK(KeyOf(bench, 0, 1).interp == CurveInterp::Cubic);
    CHECK(KeyOf(bench, 0, 1).tangentMode == CurveTangentMode::Auto);
    CHECK(commands.IsChecked(CurveInterpAutoCommand));
    CHECK(!commands.IsChecked(CurveInterpLinearCommand));
    CHECK(commands.IsEnabled(CurveFlattenCommand));
    CHECK(bench.log.kept == 1);

    // 이미 그 방식이면 되돌리기 항목을 만들지 않는다.
    REQUIRE(commands.Process({.key = input::Key::Digit1}, false));
    CHECK(bench.log.begun == 1);
    REQUIRE(commands.Process({.key = input::Key::Digit3}, false));
    CHECK(KeyOf(bench, 0, 1).tangentMode == CurveTangentMode::Break);
    REQUIRE(commands.Process({.key = input::Key::Digit5}, false));
    CHECK(KeyOf(bench, 0, 1).interp == CurveInterp::Constant);
    CHECK(commands.IsChecked(CurveInterpConstantCommand));
    CHECK(bench.log.kept == 3 && bench.log.dropped == 0);
    // 고르지 않은 키는 그대로다.
    CHECK(KeyOf(bench, 0, 0).interp == CurveInterp::Linear);

    // 섞이면 아무것도 체크되지 않는다.
    REQUIRE(SelectKey(bench, bench.first, 0, SelectMode::Add));
    CHECK(!bench.view->SelectionInfo().interp);
    CHECK(!commands.IsChecked(CurveInterpConstantCommand));
    CHECK(!commands.IsChecked(CurveInterpLinearCommand));
}

TEST(ToolElements_CurveCommandsShapeTangents) {
    Bench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    REQUIRE(SelectKey(bench, bench.first, 1));
    REQUIRE(bench.view->SetSelectedInterp(CurveInterp::Cubic, CurveTangentMode::Break));
    bench.first.guarded = false;
    const CurveKeyEdit edit{
        .handle = bench.KeyAt(bench.first, 1).key, .arriveTangent = 0.25f, .leaveTangent = 0.75f};
    REQUIRE(bench.first.EditKeys({&edit, 1}, EditChange::Final));
    bench.first.guarded = true;

    REQUIRE(commands.Execute(CurveStraightenCommand));
    CHECK(KeyOf(bench, 0, 1).arriveTangent == 0.5f && KeyOf(bench, 0, 1).leaveTangent == 0.5f);

    CHECK(!commands.IsChecked(CurveWeightedCommand));
    REQUIRE(commands.Process({.key = input::Key::W, .control = true}, false));
    CHECK(KeyOf(bench, 0, 1).tangentWeight == CurveTangentWeight::Both);
    CHECK(commands.IsChecked(CurveWeightedCommand));

    // 평평하게 하면 가중치는 남고 길이는 처음 값(시간 간격 3의 1/3)이다.
    bench.first.guarded = false;
    const CurveKeyEdit longer{
        .handle = bench.KeyAt(bench.first, 1).key, .arriveWeight = 2.0f, .leaveWeight = 2.5f};
    REQUIRE(bench.first.EditKeys({&longer, 1}, EditChange::Final));
    bench.first.guarded = true;
    REQUIRE(commands.Process({.key = input::Key::Digit6}, false));
    const TangentCurveKey& flat = KeyOf(bench, 0, 1);
    CHECK(flat.arriveTangent == 0.0f && flat.leaveTangent == 0.0f);
    CHECK(flat.tangentWeight == CurveTangentWeight::Both);
    CHECK(Near(static_cast<double>(flat.arriveTangentWeight), 1));
    CHECK(Near(static_cast<double>(flat.leaveTangentWeight), 1));

    REQUIRE(commands.Execute(CurveWeightedCommand));
    CHECK(KeyOf(bench, 0, 1).tangentWeight == CurveTangentWeight::None);
    CHECK(bench.log.kept == 5 && bench.log.dropped == 0);
}

TEST(ToolElements_CurveCommandsSetExtrapolation) {
    Bench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    // 곡선이 둘이고 고른 키가 없으면 어느 곡선인지 알 수 없다.
    CHECK(!commands.IsEnabled(CurveExtrapolateAfterCycleCommand));
    REQUIRE(SelectKey(bench, bench.first, 0));
    REQUIRE(commands.Execute(CurveExtrapolateAfterCycleCommand));
    CHECK(bench.first.ExtrapolationAfter() == CurveExtrapolation::Cycle);
    CHECK(bench.first.ExtrapolationBefore() == CurveExtrapolation::Constant);
    CHECK(bench.second.ExtrapolationAfter() == CurveExtrapolation::Constant);
    CHECK(commands.IsChecked(CurveExtrapolateAfterCycleCommand));
    CHECK(!commands.IsChecked(CurveExtrapolateAfterConstantCommand));
    REQUIRE(commands.Execute(CurveExtrapolateBeforeLinearCommand));
    CHECK(bench.first.ExtrapolationBefore() == CurveExtrapolation::Linear);
    CHECK(bench.first.ExtrapolationAfter() == CurveExtrapolation::Cycle);
    CHECK(bench.log.kept == 2);

    // 번호를 주면 선택과 상관없다.
    REQUIRE(bench.view->SetExtrapolation(CurveSide::After, CurveExtrapolation::Oscillate, bench.b));
    CHECK(bench.second.ExtrapolationAfter() == CurveExtrapolation::Oscillate);
    CHECK(bench.first.ExtrapolationAfter() == CurveExtrapolation::Cycle);
    auto missing = bench.view->SetExtrapolation(CurveSide::After, CurveExtrapolation::Cycle,
                                                static_cast<CurveId>(99));
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);

    // 하나만 남으면 고르지 않아도 그 곡선이다.
    bench.view->RemoveCurve(bench.a);
    CHECK(commands.IsEnabled(CurveExtrapolateAfterCycleCommand));
}

TEST(ToolElements_CurveCommandsRestoreEveryCurveOnFailure) {
    Bench bench;
    TangentCurve curve(bench.allocator);
    RefusingSource refusing(bench.allocator, curve);
    REQUIRE(refusing.AddKey(3, 0.25, {.interp = CurveInterp::Linear}));
    REQUIRE(bench.Make());
    auto added = bench.view->AddCurve(refusing);
    REQUIRE(added);
    REQUIRE(SelectKey(bench, bench.first, 1));
    REQUIRE(bench.view->SetSelectedInterp(CurveInterp::Cubic, CurveTangentMode::User));
    const TangentCurveKey before = KeyOf(bench, 0, 1);
    Array<CurveKeyView> keys(bench.allocator);
    REQUIRE(refusing.ReadKeys(keys) && keys.Size() == 1);
    REQUIRE(bench.view->Select({added.Value(), keys[0].handle}, SelectMode::Add));

    refusing.refuse = true;
    CHECK(!bench.view->SetSelectedInterp(CurveInterp::Constant));
    CHECK(!bench.view->SetSelectedValue(0.75));
    CHECK(!bench.view->SetSelectedTime(6));
    CHECK(!bench.view->SetExtrapolation(CurveSide::Before, CurveExtrapolation::Cycle));
    const TangentCurveKey& after = KeyOf(bench, 0, 1);
    CHECK(after.interp == before.interp && after.tangentMode == before.tangentMode);
    CHECK(after.time == before.time && after.value == before.value);
    CHECK(after.leaveTangent == before.leaveTangent);
    CHECK(bench.first.ExtrapolationBefore() == CurveExtrapolation::Constant);
    CHECK(bench.log.kept == 1 && bench.log.dropped == 4);
    bench.view->RemoveCurve(added.Value());
}

TEST(ToolElements_CurveViewSetsSelectedTimeAndValue) {
    Bench bench;
    REQUIRE(bench.Make());
    // 고른 것이 없으면 아무 일도 없다.
    CHECK(bench.view->SetSelectedTime(1) && bench.view->SetSelectedValue(1));
    CHECK(bench.log.begun == 0);
    CHECK(bench.view->SelectionInfo().keyCount == 0 && !bench.view->SelectionInfo().editable);

    // 곡선마다 하나면 시간도 함께 정한다.
    REQUIRE(SelectKey(bench, bench.first, 0));
    REQUIRE(SelectKey(bench, bench.second, 0, SelectMode::Add));
    const CurveSelectionInfo& pair = bench.view->SelectionInfo();
    CHECK(pair.keyCount == 2 && pair.timeEditable && pair.editable && !pair.hasTangents);
    CHECK(pair.time && *pair.time == 2.0);
    CHECK(!pair.value);
    REQUIRE(bench.view->SetSelectedTime(3));
    CHECK(KeyOf(bench, 0, 0).time == 3.0f && KeyOf(bench, 1, 0).time == 3.0f);
    REQUIRE(bench.view->SetSelectedValue(0.25));
    CHECK(KeyOf(bench, 0, 0).value == 0.25f && KeyOf(bench, 1, 0).value == 0.25f);
    CHECK(bench.view->SelectionInfo().value && *bench.view->SelectionInfo().value == 0.25);
    CHECK(bench.log.kept == 2);
    // 같은 값을 다시 넣으면 묶음이 없다.
    CHECK(bench.view->SetSelectedValue(0.25) && bench.log.begun == 2);

    // 한 곡선에서 둘이면 시간을 정하지 못한다.
    REQUIRE(SelectKey(bench, bench.first, 1, SelectMode::Add));
    CHECK(!bench.view->SelectionInfo().timeEditable);
    auto stacked = bench.view->SetSelectedTime(4);
    CHECK(!stacked && stacked.Error() == ErrorCode::Unsupported);
    auto invalid = bench.view->SetSelectedValue(platform::PlatformMath::QuietNaN<double>());
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    CHECK(bench.log.begun == 2);

    // 다른 키 자리로 옮기면 그 키를 대신한다.
    REQUIRE(SelectKey(bench, bench.first, 1));
    REQUIRE(bench.view->SetSelectedTime(8));
    REQUIRE(bench.curves[0].Keys().Size() == 2);
    CHECK(KeyOf(bench, 0, 1).time == 8.0f && KeyOf(bench, 0, 1).value == 0.5f);

    // 읽기 전용 곡선의 키는 보이기만 한다.
    bench.first.SetReadOnly(true);
    bench.view->Refresh();
    REQUIRE(SelectKey(bench, bench.first, 0));
    CHECK(bench.view->SelectionInfo().time && !bench.view->SelectionInfo().editable);
    CHECK(!bench.view->Commands().IsEnabled(CurveDeleteKeysCommand));
    auto locked = bench.view->AddKey(bench.a, 5);
    CHECK(!locked && locked.Error() == ErrorCode::Unsupported);
}

TEST(ToolElements_CurveViewAddsKeyToOneCurve) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->AddKey(bench.a, 3.5));
    REQUIRE(bench.curves[0].Keys().Size() == 4);
    CHECK(KeyOf(bench, 0, 1).time == 3.5f && KeyOf(bench, 0, 1).value == 0.25f);
    CHECK(bench.curves[1].Keys().Size() == 2);
    CHECK(bench.view->SelectionInfo().keyCount == 1);
    CHECK(bench.view->SelectionInfo().time && *bench.view->SelectionInfo().time == 3.5);
    auto missing = bench.view->AddKey(static_cast<CurveId>(99), 1);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    auto invalid = bench.view->AddKey(bench.a, platform::PlatformMath::QuietNaN<double>());
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    CHECK(bench.log.kept == 1 && bench.log.begun == 1);
}

TEST(ToolElements_CurveViewUsesAppShortcuts) {
    Bench bench;
    REQUIRE(bench.Make());
    CommandSet set(bench.allocator);
    BindingManager bindings(bench.allocator);
    REQUIRE(DefineCurveViewCommands(set) && bindings.Register(set));
    const CommandInfo* flatten = set.Find(CurveFlattenCommand);
    REQUIRE(flatten != nullptr);
    REQUIRE(bindings.SetChord(*flatten, 0, {.key = input::Key::T}));

    auto shaper = SharedPtr<RichTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    auto view = SharedPtr<CurveView>::TryMake(bench.allocator, bench.allocator, shaper.Value());
    REQUIRE(view);
    auto half = view.Value()->Initialize({.commandSet = &set});
    CHECK(!half && half.Error() == ErrorCode::InvalidArgument);
    REQUIRE(view.Value()->Initialize({.commandSet = &set, .bindings = &bindings}));
    bench.first.guarded = false;
    auto curve = view.Value()->AddCurve(bench.first);
    REQUIRE(curve);
    REQUIRE(view.Value()->Select({curve.Value(), bench.KeyAt(bench.first, 1).key},
                                 SelectMode::Replace));
    REQUIRE(view.Value()->SetSelectedInterp(CurveInterp::Cubic, CurveTangentMode::User));
    CHECK(!view.Value()->Commands().Process({.key = input::Key::Digit6}, false));
    CHECK(view.Value()->Commands().Process({.key = input::Key::T}, false));
    CHECK(KeyOf(bench, 0, 1).leaveTangent == 0.0f);
    view.Value()->RemoveCurve(curve.Value());
}

TEST(ToolElements_CurveViewMenuFollowsWhatWasClicked) {
    Bench bench;
    REQUIRE(bench.Make());
    CHECK(bench.view->ContextMenuContent() == nullptr);

    // 키 위: 그 키를 고르고 키 명령을 보인다.
    REQUIRE(bench.Click(bench.At(5, 0.5), input::MouseButton::Right));
    REQUIRE(bench.view->ContextMenuContent() != nullptr);
    CHECK(bench.view->Selection().ContainsKey(bench.a, bench.KeyAt(bench.first, 1).key));
    Array<MenuRow*> rows(bench.allocator);
    CollectRows(*bench.view->ContextMenuContent(), rows);
    CHECK(HasRow(rows, "Delete") && HasRow(rows, "Weighted Tangents") && HasRow(rows, "Auto"));
    CHECK(!HasRow(rows, "Add Key") && !HasRow(rows, "Pre-Infinity"));
    CHECK(HasRow(rows, "Fit") && HasRow(rows, "Tangents") && HasRow(rows, "View Mode"));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(bench.view->ContextMenuContent() == nullptr);

    // 곡선 위: 그 곡선에 누른 시간의 키를 넣는다.
    REQUIRE(bench.Click(bench.At(3.5, 0.25), input::MouseButton::Right));
    REQUIRE(bench.view->ContextMenuContent() != nullptr);
    rows.Clear();
    CollectRows(*bench.view->ContextMenuContent(), rows);
    REQUIRE(!rows.IsEmpty());
    CHECK(rows[0]->LabelText() == "Add Key");
    CHECK(HasRow(rows, "Pre-Infinity") && HasRow(rows, "Post-Infinity"));
    CHECK(!HasRow(rows, "Delete"));
    const Geometry& row = rows[0]->GetGeometry();
    REQUIRE(bench.Click(row.render.Apply(row.size * 0.5f)));
    CHECK(bench.view->ContextMenuContent() == nullptr);
    REQUIRE(bench.curves[0].Keys().Size() == 4);
    CHECK(Near(static_cast<double>(KeyOf(bench, 0, 1).time), 3.5));
    CHECK(bench.curves[1].Keys().Size() == 2);

    // 빈 곳: 고른 키가 있으면 그 키의 명령이다(UE).
    REQUIRE(bench.Click(bench.At(1, 0.8), input::MouseButton::Right));
    REQUIRE(bench.view->ContextMenuContent() != nullptr);
    rows.Clear();
    CollectRows(*bench.view->ContextMenuContent(), rows);
    CHECK(HasRow(rows, "Delete") && !HasRow(rows, "Add Key"));
    REQUIRE(bench.Tap(input::Key::Escape));
    bench.view->ClearSelection();

    // 고른 키가 없으면 모든 곡선의 명령이다.
    REQUIRE(bench.Click(bench.At(1, 0.8), input::MouseButton::Right));
    REQUIRE(bench.view->ContextMenuContent() != nullptr);
    rows.Clear();
    CollectRows(*bench.view->ContextMenuContent(), rows);
    CHECK(HasRow(rows, "Add Key") && HasRow(rows, "Select All Keys"));
    CHECK(!HasRow(rows, "Pre-Infinity") && !HasRow(rows, "Delete"));
    REQUIRE(bench.Tap(input::Key::Escape));

    // 끌면 옮기기이고 메뉴는 열리지 않는다.
    REQUIRE(bench.Drag({200, 100}, {240, 100}, input::MouseButton::Right));
    CHECK(bench.view->ContextMenuContent() == nullptr);
    bench.app.Shutdown();
}

// 밖에서 더한 항목은 화면의 명령 뒤에 온다.
TEST(ToolElements_CurveViewMenuExtension) {
    Bench bench;
    REQUIRE(bench.Make());
    bench.view->SetMenuExtension(MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
        menu.AddEntry(Invariant("Extra"), {});
        return Result<void>::Success();
    }));
    Array<MenuRow*> rows(bench.allocator);
    for (const Vec2 at : {bench.At(5, 0.5), bench.At(1, 0.8)}) {
        REQUIRE(bench.Click(at, input::MouseButton::Right));
        REQUIRE(bench.view->ContextMenuContent() != nullptr);
        rows.Clear();
        CollectRows(*bench.view->ContextMenuContent(), rows);
        REQUIRE(rows.Size() > 1);
        CHECK(rows[rows.Size() - 1]->LabelText() == "Extra");
        REQUIRE(bench.Tap(input::Key::Escape));
    }

    bench.app.Shutdown();
}

// 곡선 화면 위에 숫자 칸을 겹친 화면이다. 고르기는 함수로 한다.
struct FieldBench : Bench {
    bool MakeFields() noexcept {
        if (!Make()) {
            return false;
        }

        auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return false;
        }

        auto made =
            SharedPtr<CurveKeyFields>::TryMake(allocator, allocator, shaper.Value(), Platform{});
        if (!made || !made.Value()->Initialize(view, 8) ||
            !view->Parent()->TryAddChild(made.Value())) {
            return false;
        }

        fields = made.Value();
        return Paint();
    }

    static StringView TextOf(const NumericEntryBox* box) noexcept {
        return box->TextBox()->Editor().GetText();
    }

    bool Focus(Element& element) noexcept {
        return static_cast<bool>(app.SetFocus(0, element, FocusCause::Pointer));
    }

    bool Type(NumericEntryBox* box, StringView text) noexcept {
        if (!Focus(box->TextBox()->Editor())) {
            return false;
        }

        for (usize i = 0; i < text.ByteCount(); ++i) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])))) {
                return false;
            }
        }

        return Key(input::Key::Enter) && Key(input::Key::Enter, false) && Paint();
    }

    SharedPtr<CurveKeyFields> fields;
};

TEST(ToolElements_CurveKeyFieldsShowAndSetKeys) {
    FieldBench bench;
    REQUIRE(bench.MakeFields());
    NumericEntryBox* time = bench.fields->TimeBox();
    NumericEntryBox* value = bench.fields->ValueBox();
    REQUIRE(time != nullptr && value != nullptr);
    CHECK(!time->IsEnabled() && !value->IsEnabled());
    CHECK(!time->Value() && bench.TextOf(time).IsEmpty());

    REQUIRE(SelectKey(bench, bench.first, 1));
    CHECK(time->IsEnabled() && value->IsEnabled());
    CHECK(time->Value() && *time->Value() == 5.0);
    CHECK(value->Value() && *value->Value() == 0.5);
    REQUIRE(bench.Type(value, "0.75"));
    CHECK(KeyOf(bench, 0, 1).value == 0.75f);
    REQUIRE(bench.Type(time, "6"));
    CHECK(KeyOf(bench, 0, 1).time == 6.0f);
    CHECK(bench.log.kept == 2);

    // 화면에서 옮긴 것도 따라온다.
    REQUIRE(bench.Focus(*bench.view));
    REQUIRE(bench.view->SetSelectedTime(4));
    CHECK(time->Value() && *time->Value() == 4.0);

    // 값이 다르면 글자로 알리고, 넣으면 모두 그 값이다.
    REQUIRE(SelectKey(bench, bench.first, 0, SelectMode::Add));
    CHECK(!time->IsEnabled() && value->IsEnabled());
    CHECK(!value->Value() && bench.TextOf(value) == "Multiple Values");
    REQUIRE(bench.Type(value, "0.25"));
    CHECK(KeyOf(bench, 0, 0).value == 0.25f && KeyOf(bench, 0, 1).value == 0.25f);
    CHECK(bench.log.kept == 4);

    REQUIRE(bench.Focus(*bench.view));
    bench.view->ClearSelection();
    CHECK(!value->IsEnabled() && bench.TextOf(value).IsEmpty());
}

// 이름의 길이가 달라도 두 칸 모두 글자가 잘리지 않는다.
TEST(ToolElements_CurveKeyFieldsFitTheWiderField) {
    Bench bench;
    REQUIRE(bench.Make());
    auto shaper = SharedPtr<RichTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    auto fields = SharedPtr<CurveKeyFields>::TryMake(bench.allocator, bench.allocator,
                                                     shaper.Value(), Platform{});
    REQUIRE(fields);
    REQUIRE(fields.Value()->Initialize(
        bench.view, 8,
        {.time = Text::FromValue("In"),
         .value = Text::FromValue("A label that is far longer than the other one")}));
    auto row = SharedPtr<StackPanel>::TryMake(bench.allocator, bench.allocator,
                                              StackDirection::Horizontal);
    REQUIRE(row && row.Value()->TryAddSlot(fields.Value(), {}));
    REQUIRE(bench.view->Parent()->TryAddChild(row.Value()));
    REQUIRE(SelectKey(bench, bench.first, 1));
    REQUIRE(bench.Paint());
    const NumericEntryBox* time = fields.Value()->TimeBox();
    const NumericEntryBox* value = fields.Value()->ValueBox();
    CHECK(value->GetDesiredSize().x > time->GetDesiredSize().x);
    CHECK(value->GetGeometry().size.x >= value->GetDesiredSize().x);
    CHECK(time->GetGeometry().size.x == value->GetGeometry().size.x);
}

TEST(ToolElements_CurveKeyFieldsKeepUntouchedValues) {
    FieldBench bench;
    REQUIRE(bench.MakeFields());
    // 0.1f는 0.100000001…이고 칸에는 0.1로 보인다.
    REQUIRE(SelectKey(bench, bench.first, 1));
    REQUIRE(bench.view->SetSelectedValue(static_cast<double>(0.1f)));
    CHECK(bench.TextOf(bench.fields->ValueBox()) == "0.1");
    const int32 begun = bench.log.begun;
    REQUIRE(bench.Type(bench.fields->ValueBox(), ""));
    REQUIRE(bench.Focus(*bench.view));
    CHECK(bench.log.begun == begun);
    CHECK(KeyOf(bench, 0, 1).value == 0.1f);

    // 숫자가 아니면 그대로다.
    REQUIRE(bench.Type(bench.fields->ValueBox(), "abc"));
    CHECK(bench.log.begun == begun);
    CHECK(bench.TextOf(bench.fields->ValueBox()) == "0.1");
}

TEST(ToolElements_CurveKeyFieldsCommitToTheKeyTheyShow) {
    FieldBench bench;
    REQUIRE(bench.MakeFields());
    const auto put = [&bench](StringView text) noexcept {
        bool sent = bench.Focus(bench.fields->ValueBox()->TextBox()->Editor());
        for (usize i = 0; sent && i < text.ByteCount(); ++i) {
            sent = static_cast<bool>(
                bench.app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i]))));
        }

        return sent;
    };
    // Enter 없이 화면의 다른 키를 누르면 앞 키에 확정한 뒤 고른다. 숫자 칸이 화면을 덮으므로
    // 누름은 화면에 바로 준다.
    REQUIRE(SelectKey(bench, bench.first, 1));
    REQUIRE(put("0.75"));
    PointerEvent press{PointerEventType::Down, bench.At(8, 0)};
    press.button = input::MouseButton::Left;
    CHECK(bench.view->OnPointerEvent(press).handled);
    press.type = PointerEventType::Up;
    CHECK(bench.view->OnPointerEvent(press).handled);
    CHECK(KeyOf(bench, 0, 1).value == 0.75f && KeyOf(bench, 0, 2).value == 0.0f);
    CHECK(bench.log.kept == 1);
    CHECK(bench.fields->TimeBox()->Value() && *bench.fields->TimeBox()->Value() == 8.0);

    // 함수로 선택을 바꾸면 치던 글자를 버리고 새 키의 값을 보인다.
    REQUIRE(put("9"));
    REQUIRE(SelectKey(bench, bench.first, 1));
    CHECK(bench.TextOf(bench.fields->ValueBox()) == "0.75");
    REQUIRE(bench.Focus(*bench.view));
    CHECK(KeyOf(bench, 0, 1).value == 0.75f && KeyOf(bench, 0, 2).value == 0.0f);
    CHECK(bench.log.begun == 1);
}

TEST(ToolElements_CurveKeyFieldsStopListeningWhenDestroyed) {
    Bench bench;
    REQUIRE(bench.Make());
    auto shaper = SharedPtr<RichTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    {
        CurveKeyFields fields(bench.allocator, shaper.Value(), Platform{});
        auto missing = fields.Initialize({}, 8);
        CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);
        REQUIRE(fields.Initialize(bench.view, 8));
        auto again = fields.Initialize(bench.view, 8);
        CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
        CHECK(fields.GetSpacing() == DefaultMetricValue(CurveKeyFieldsSpacingMetric));
    }

    REQUIRE(SelectKey(bench, bench.first, 0));
    CHECK(bench.view->SelectionInfo().keyCount == 1);
}

} // namespace curve_command_tests_file

} // namespace rocks::ui
