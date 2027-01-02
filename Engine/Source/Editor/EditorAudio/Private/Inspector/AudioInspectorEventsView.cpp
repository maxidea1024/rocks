#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorEventsView.h"

#include "../EditorAudioLog.h"
#include "AudioInspectorModel.h"
#include "AudioInspectorSession.h"
#include "AudioInspectorTable.h"
#include "AudioInspectorText.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

namespace {

enum class EventColumn : uint8 {
    Time,
    PlayOrder,
    Event,
    Name,
    Category,
    Actor
};

struct EventColumnLook {
    StringView id;
    TextLiteral text;
    float weight = 1.0f;
};

constexpr EventColumnLook EventColumns[] = {
    {"Time", Loc("AudioInspector.EventColumn.Time", "Time"), 0.8f},
    {"PlayOrder", Loc("AudioInspector.EventColumn.PlayOrder", "Play Order"), 0.8f},
    {"Event", Loc("AudioInspector.EventColumn.Event", "Event"), 1.6f},
    {"Name", Loc("AudioInspector.EventColumn.Name", "Name"), 2.4f},
    {"Category", Loc("AudioInspector.EventColumn.Category", "Category"), 1.2f},
    {"Actor", Loc("AudioInspector.EventColumn.Actor", "Actor"), 1.2f}};

constexpr TextLiteral ClearEventsText = Loc("AudioInspector.ClearEvents", "Clear Events");

constexpr float MinEventColumnWidth = 40.0f;
constexpr usize EventColumnCount = sizeof(EventColumns) / sizeof(EventColumns[0]);
constexpr StringView EventsTableName = "Events";
// 이만큼 덜 내려와 있어도 끝을 보는 것이다(픽셀).
constexpr double EventEndTolerance = 1.0;

// 분:초.천분의 일초로 적는다.
Result<void> AppendEventTime(StringBuilderBase& out, double seconds) noexcept {
    const auto total = static_cast<uint64>(seconds > 0.0 ? seconds * 1000.0 + 0.5 : 0.0);
    const uint64 second = total / 1000 % 60;
    const uint64 thousandth = total % 1000;
    return out.TryAppendFormat("{}:{}{}.{}{}{}", total / 60000, second / 10, second % 10,
                               thousandth / 100, thousandth / 10 % 10, thousandth % 10);
}

const AudioInspectorEvent* FindEvent(Span<const AudioInspectorEvent> events,
                                     uint64 serial) noexcept {
    if (events.IsEmpty() || serial < events[0].serial ||
        serial - events[0].serial >= events.Size()) {
        return nullptr;
    }

    return &events[serial - events[0].serial];
}

} // namespace

// 테이블의 행 소스다. 키는 이벤트의 serial이고 1씩 커진다.
class AudioInspectorEventsView::RowSource final : public ui::TableRowSource {
public:
    explicit RowSource(AudioInspectorEventsView& view) noexcept : view_(view) {
    }

    uint32 RootCount() const noexcept override {
        return static_cast<uint32>(Events().Size());
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return Events()[index].serial;
    }

    Optional<uint32> FindRootIndex(uint64 key) const noexcept override {
        const AudioInspectorEvent* event = FindEvent(Events(), key);
        return event != nullptr ? Optional<uint32>(static_cast<uint32>(event - Events().Data()))
                                : Optional<uint32>();
    }

    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<AudioInspectorTableRow>::TryMake(allocator, allocator, view_.shaper_,
                                                              view_.header_);
        if (!row) {
            return Result<SharedPtr<ui::Element>>::Failure(row.Error());
        }

        auto ready = row.Value()->Initialize();
        return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                     : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override {
        auto& shown = ui::StaticElementCast<AudioInspectorTableRow>(row);
        shown.SetItem(item);
        return view_.BindRow(shown);
    }

    // 이벤트는 바뀌지 않는다. 줄의 번호만 옮긴다.
    Result<void> UpdateRow(ui::Element& row, ui::TableItem, ui::TableItem item) noexcept override {
        ui::StaticElementCast<AudioInspectorTableRow>(row).SetItem(item);
        return Result<void>::Success();
    }

    void SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept override {
        ui::StaticElementCast<AudioInspectorTableRow>(row).SetSelected(selected);
    }

private:
    Span<const AudioInspectorEvent> Events() const noexcept {
        return view_.session_.Model().Events();
    }

    AudioInspectorEventsView& view_;
};

AudioInspectorEventsView::AudioInspectorEventsView(Allocator& allocator,
                                                   const AudioInspectorViewArgs& args) noexcept
    : Element(allocator), allocator_(allocator), session_(args.session),
      preferences_(args.preferences), shaper_(args.shaper) {
}

AudioInspectorEventsView::~AudioInspectorEventsView() noexcept = default;

Result<void> AudioInspectorEventsView::Initialize() noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    auto source = SharedPtr<RowSource>::TryMake(allocator_, *this);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!stack || !header || !source || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto list =
        SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, source.Value().ToSharedRef());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    stack_ = stack.Value();
    header_ = header.Value();
    source_ = source.Value();
    menu_ = menu.Value();
    list_ = list.Value();
    list_->SetRowStyle(ui::DefaultAlternatingTableRowStyle());
    menu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &AudioInspectorEventsView::MakeMenu));
    const AudioInspectorColumnStore store{.preferences = preferences_, .table = EventsTableName};
    Result<void> built = header_->Initialize(ui::NormalFontSize);
    for (usize column = 0; column < EventColumnCount; ++column) {
        if (!built) {
            return built;
        }

        const EventColumnLook& look = EventColumns[column];
        auto added = header_->AddColumn({.id = look.id,
                                         .label = look.text,
                                         .width = look.weight,
                                         .minWidth = MinEventColumnWidth,
                                         .sortable = false,
                                         .visible = store.Shows(column, look.id)});
        built = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (!built) {
        return built;
    }

    header_->SetCanSelectColumns(true);
    list_->SetHeaderRow(header_);
    built = LinkAudioInspectorColumns(allocator_, *header_, *list_, store);
    if (built) {
        built = list_->SetRowHeight(AudioInspectorRowHeight);
    }

    if (built) {
        built = stack_->TryAddSlot(header_, {});
    }

    if (built) {
        built = stack_->TryAddSlot(list_, ui::Fill(1));
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (built) {
        built = TryAddChild(menu_);
    }

    if (built) {
        Refresh();
    }

    return built;
}

Result<void> AudioInspectorEventsView::BindRow(AudioInspectorTableRow& row) noexcept {
    const AudioInspectorModel& model = session_.Model();
    const AudioInspectorEvent* event = FindEvent(model.Events(), row.Key());
    if (event == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<32> time(allocator_);
    Result<void> bound = AppendEventTime(time, event->time - model.StartSeconds());
    if (bound) {
        bound = row.SetText(static_cast<usize>(EventColumn::Time), time.View());
    }

    if (bound) {
        const auto order = static_cast<int64>(event->order);
        bound =
            row.SetValue(static_cast<usize>(EventColumn::PlayOrder), order, Text::Integer(order));
    }

    if (bound) {
        // 끝은 까닭까지 적는다.
        const Text text =
            event->kind == AudioInspectorEventKind::Ended
                ? Text::Format(Loc("AudioInspector.Event.EndedWithReason", "Ended ({Reason})"),
                               {{"Reason", Text(PlaybackEndReasonText(event->reason))}})
                : Text(AudioInspectorEventText(event->kind));
        bound = row.SetValue(static_cast<usize>(EventColumn::Event),
                             static_cast<int64>(event->serial), text);
    }

    if (bound) {
        bound = row.SetText(static_cast<usize>(EventColumn::Name), event->name.View());
    }

    if (bound) {
        bound = row.SetText(static_cast<usize>(EventColumn::Category), event->category.View());
    }

    if (bound) {
        bound = row.SetText(static_cast<usize>(EventColumn::Actor), event->actor.View());
    }

    return bound;
}

void AudioInspectorEventsView::Refresh() noexcept {
    if (!list_) {
        return;
    }

    const Span<const AudioInspectorEvent> events = session_.Model().Events();
    const uint64 last = events.IsEmpty() ? 0 : events[events.Size() - 1].serial;
    if (last == shownLast_ && events.Size() == shownCount_) {
        return;
    }

    shownLast_ = last;
    shownCount_ = events.Size();
    const bool atEnd = list_->ScrollOffset() + EventEndTolerance >= list_->MaxScrollOffset();
    list_->RefreshItems();
    if (atEnd) {
        (void)list_->ScrollToEnd();
    }
}

void AudioInspectorEventsView::Clear() noexcept {
    session_.Model().ClearEvents();
    Refresh();
}

Result<SharedPtr<ui::Element>> AudioInspectorEventsView::MakeMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *menu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    AudioInspectorEventsView* self = this;
    ui::MenuBuilder menu(context.Value(), menu_.Get());
    menu.AddEntry(Text(ClearEventsText),
                  {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Clear(); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return !self->session_.Model().Events().IsEmpty(); })});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

Vec2 AudioInspectorEventsView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> AudioInspectorEventsView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    auto arranged = stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    return arranged ? menu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {})) : Move(arranged);
}

ui::PointerReply AudioInspectorEventsView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!list_ || event.button != input::MouseButton::Right ||
        event.type != ui::PointerEventType::Up || !list_->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    ui::AffineTransform2D inverse;
    if (GetGeometry().render.TryInverse(inverse)) {
        auto opened =
            menu_->OpenAt(inverse.Apply(event.position), event.userId, ui::FocusCause::Pointer);
        if (!opened) {
            Log::Warning(LogEditorAudio, "The Audio Inspector menu could not open ({Error})",
                         ErrorCodeName(opened.Error()));
        }
    }

    return {.handled = true};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
