#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include "../InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Meta/TypeSchema.h>
#include <Object/ValueText.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SelectionCause.h>

// String·Name·Guid 후보 콤보다(Docs/Design/EditorMetadata 2.5절 Options — UE SPropertyEditorCombo의
// GetOptions 목록, Localization 8.4절 "LZ5e 구현 규칙" LZ5e3). 글자 붙은 후보 콤보는 LZ5e5b3, 빈 값
// 항목은 LZ5e5c다.
namespace rocks::editor {

namespace {

// 후보 콤보 행의 상태다(콜백이 함께 쥔다). shown은 행 값 글자(대상 값이 다르면 비고
// undetermined), listed는 마지막으로 읽은 후보, options는 보이는 항목이다(Offered면 빈 값 항목,
// 지금 값이 후보 밖이면 그 값, 그다음 후보 순). 후보 함수는 칸을 만들 때와 펼칠 때만 부른다
// (다시 보이기는 listed로 짓는다).
struct OptionsEdit {
    explicit OptionsEdit(Allocator& allocator) noexcept
        : shown(allocator), listed(allocator), options(allocator), labels(allocator),
          headers(allocator), views(allocator), headerViews(allocator) {
    }

    FieldHandle handle;
    ValueKind kind = ValueKind::Opaque;
    Allocator* allocator = nullptr;
    String shown;
    bool undetermined = false;
    // 행 값을 읽지 못했는지다(shown은 비고 고름 없음 — 빈 값으로 보이지 않는다).
    bool unread = false;
    Array<String> listed;
    Array<String> options;
    // 글자 붙은 칸(labeled)의 항목 글자다(options와 같은 순서 — 아니면 비어 있다).
    Array<String> labels;
    // 콤보 머리 글자다(머리 글자 labeler가 있는 칸만 — options와 같은 순서, 아니면 비어 있다).
    Array<String> headers;
    // 콤보에 주는 항목 글자다(labeled면 labels, 아니면 options).
    Array<StringView> views;
    Array<StringView> headerViews;
    bool labeled = false;
    InspectorOptionLabels labelers{};
    // 빈 값 항목을 맨 앞에 둘지다(글자 붙은 칸만 — 아니면 Hidden).
    InspectorEmptyOption empty = InspectorEmptyOption::Hidden;
    // 후보 함수 실패를 이 칸에서 이미 알렸는지다(펼칠 때마다 다시 부르므로 한 번만 남긴다).
    bool warned = false;
    // labeler 실패를 이 칸에서 이미 알렸는지다.
    bool labelWarned = false;
    // 빈 값 항목 글자를 풀지 못한 것을 이 칸에서 이미 알렸는지다.
    bool noneWarned = false;
    // 행 값 읽기 실패를 이 칸에서 이미 알렸는지다.
    bool readWarned = false;

    // 경고에 쓰는 필드 이름이다.
    StringView FieldName() const noexcept {
        const FieldSchema* field = handle.Field();
        const Span<const char> name =
            field != nullptr ? EffectiveToolName(*field) : Span<const char>();
        return StringView(name.Data(), name.Size());
    }

    // 행 값을 shown에 읽는다(다르거나 읽지 못하면 빈 글자 — 둘 다 고름 없음). 읽기 실패는 칸마다
    // Warning 한 번이다(Offered에서 빈 값 항목을 고른 것처럼 보이지 않게 unread로 둔다).
    Result<void> ReadShown(const InspectorValueArgs& args) noexcept {
        shown.Clear();
        unread = false;
        undetermined = args.item.undetermined;
        if (undetermined) {
            return Result<void>::Success();
        }

        FieldValue value(args.allocator);
        if (auto read = args.handle.Read(value); !read) {
            unread = true;
            if (!readWarned) {
                readWarned = true;
                Log::Warning(LogInspector,
                             "The Inspector could not read {Field} ({Error}); the options show "
                             "no choice",
                             FieldName(), ErrorCodeName(read.Error()));
            }

            return Result<void>::Success();
        }

        // 0 Guid는 빈 값이다.
        if (kind == ValueKind::Guid) {
            if (value.guid == Guid{}) {
                return Result<void>::Success();
            }

            char text[detail::GuidTextBytes];
            const Span<const char> written = detail::FormatGuidText(value.guid, text);
            return shown.TryAssign(StringView(written.Data(), written.Size()));
        }

        // None은 빈 값이다(Name 표시 글자 "None"을 후보 밖 값으로 더하지 않는다 — Hidden이면 고름
        // 없음, Offered면 빈 값 항목이다. UE SCulturePicker도 culture 없음은 None 항목이다).
        if (kind == ValueKind::Name) {
            return value.name.IsNone() ? Result<void>::Success()
                                       : args.handle.NameText(value.name, shown);
        }

        return shown.TryAssign(value.string.View());
    }

    // 후보를 다시 읽어 항목을 짓는다. 후보 함수 실패는 Warning 한 번 뒤 지금 값만이다. 오류: 할당
    // 실패(항목은 비어 있다).
    Result<void> Rebuild() noexcept {
        if (auto got = handle.ValueOptions(listed); !got) {
            if (got.Error() == ErrorCode::OutOfMemory) {
                ClearItems();
                return got;
            }

            if (!warned) {
                warned = true;
                Log::Warning(LogInspector,
                             "The Inspector could not list the options of {Field} ({Error}); only "
                             "the current value is offered",
                             FieldName(), ErrorCodeName(got.Error()));
            }
        }

        return Compose();
    }

    // 항목(값·글자·보이는 글자)을 모두 비운다(실패 경로 — 늘 함께 맞는다).
    void ClearItems() noexcept {
        options.Clear();
        labels.Clear();
        headers.Clear();
        views.Clear();
        headerViews.Clear();
    }

    // shown과 listed로 항목을 짓는다. 오류: 할당 실패(항목은 비어 있다).
    Result<void> Compose() noexcept {
        ClearItems();
        // Offered면 빈 값 항목이 늘 맨 앞이다(후보 속 빈 값은 아래에서 건너뛴다 — UE도 None은 늘
        // 맨 앞).
        const bool offered = empty == InspectorEmptyOption::Offered;
        if (offered) {
            if (auto pushed = options.TryPushBack(String(*allocator)); !pushed) {
                ClearItems();
                return pushed;
            }
        }

        // 지금 값이 후보에 없으면 그다음에 더한다(값을 조용히 바꾸지 않는다). 빈 값·다른 값은
        // 더하지 않는다(Hidden이면 고름 없음, Offered면 빈 값 항목).
        bool present = undetermined || unread || shown.IsEmpty();
        for (const String& option : listed) {
            present = present || option.View() == shown.View();
        }

        if (!present) {
            String current(*allocator);
            if (auto copied = current.TryAssign(shown.View()); !copied) {
                ClearItems();
                return copied;
            }

            if (auto pushed = options.TryPushBack(Move(current)); !pushed) {
                ClearItems();
                return pushed;
            }
        }

        for (const String& option : listed) {
            if (offered && option.IsEmpty()) {
                continue;
            }

            String copy(*allocator);
            auto pushed = copy.TryAssign(option.View());
            if (pushed) {
                pushed = options.TryPushBack(Move(copy));
            }

            if (!pushed) {
                ClearItems();
                return pushed;
            }
        }

        if (labeled) {
            if (auto named = Label(); !named) {
                ClearItems();
                return named;
            }
        }

        if (auto reserved = views.TryReserve(options.Size()); !reserved) {
            ClearItems();
            return reserved;
        }

        if (auto reserved = headerViews.TryReserve(headers.Size()); !reserved) {
            ClearItems();
            return reserved;
        }

        for (const String& header : headers) {
            (void)headerViews.TryPushBack(header.View());
        }

        for (const String& option : labeled ? labels : options) {
            (void)views.TryPushBack(option.View());
        }

        return Result<void>::Success();
    }

    // 빈 값 항목 글자("None"을 지금 UI 언어로 푼 것)를 out에 둔다. 풀지 못하면 칸마다 Warning 한
    // 번 뒤 원문이다. 오류: 할당 실패.
    Result<void> NoneLabel(String& out) noexcept {
        const Text text(InspectorComboNoneText);
        const TextContextSnapshot context = CurrentTextContext();
        auto resolved = ResolveText(text, context);
        if (!resolved && resolved.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(resolved.Error());
        }

        if (!resolved) {
            if (!noneWarned) {
                noneWarned = true;
                Log::Warning(LogInspector,
                             "The Inspector could not resolve the empty option of {Field} "
                             "({Error}); the option shows its source text",
                             FieldName(), ErrorCodeName(resolved.Error()));
            }

            return out.TryAssign(text.SourcePattern());
        }

        return out.TryAssign(resolved.Value().value.View());
    }

    // value의 글자를 labeler로 out에 짓는다. 실패(대상이 사라짐 포함)는 칸마다 Warning 한 번 뒤
    // fallback이다. 오류: 할당 실패.
    Result<void> LabelOne(const InspectorOptionLabeler& labeler, StringView value,
                          StringView fallback, String& out) noexcept {
        // 약한 대상(CreateWeak)이 사라졌으면 IsBound가 거짓이다 — 실패와 같다.
        Result<void> made = labeler.IsBound() ? labeler.Execute(value, out)
                                              : Result<void>::Failure(ErrorCode::NotReady);
        if (made || made.Error() == ErrorCode::OutOfMemory) {
            return made;
        }

        if (!labelWarned) {
            labelWarned = true;
            Log::Warning(LogInspector,
                         "The Inspector could not name the option \"{Text}\" of {Field} "
                         "({Error}); it shows \"{Shown}\"",
                         value, FieldName(), ErrorCodeName(made.Error()), fallback);
        }

        out.Clear();
        return out.TryAssign(fallback);
    }

    // options마다 글자를 labels에, 머리 글자 labeler가 있으면 headers에도 짓는다(Offered의 빈 값
    // 항목은 둘 다 NoneLabel). 오류: 할당 실패(부르는 쪽이 항목을 비운다).
    Result<void> Label() noexcept {
        labels.Clear();
        headers.Clear();
        const bool separateHeaders = labelers.header.IsBound();
        if (auto reserved = labels.TryReserve(options.Size()); !reserved) {
            return reserved;
        }

        if (separateHeaders) {
            if (auto reserved = headers.TryReserve(options.Size()); !reserved) {
                return reserved;
            }
        }

        for (const String& option : options) {
            const bool none = empty == InspectorEmptyOption::Offered && option.IsEmpty();
            String label(*allocator);
            if (auto named = none ? NoneLabel(label)
                                  : LabelOne(labelers.item, option.View(), option.View(), label);
                !named) {
                return named;
            }

            if (separateHeaders) {
                String header(*allocator);
                if (auto named =
                        none ? header.TryAssign(label.View())
                             : LabelOne(labelers.header, option.View(), label.View(), header);
                    !named) {
                    return named;
                }

                (void)headers.TryPushBack(Move(header));
            }

            (void)labels.TryPushBack(Move(label));
        }

        return Result<void>::Success();
    }

    // 콤보에 주는 항목이다(뷰는 다음 Compose까지 산다).
    ui::SearchableComboItems Items() const noexcept {
        return {.names = views.View(),
                .headers = headerViews.View(),
                .pinned = empty == InspectorEmptyOption::Offered && !views.IsEmpty() ? 1u : 0u,
                .selected = SelectedIndex()};
    }

    // combo가 이미 지금 항목을 보이는가다.
    bool IsShownBy(const ui::SearchableComboBox& combo) const noexcept {
        const ui::SearchableComboItems items = Items();
        if (combo.OptionCount() != items.names.Size() || combo.PinnedCount() != items.pinned ||
            combo.Combo() == nullptr || combo.Combo()->SelectedIndex() != items.selected) {
            return false;
        }

        for (usize index = 0; index < items.names.Size(); ++index) {
            const StringView header =
                index < items.headers.Size() && !items.headers[index].IsEmpty()
                    ? items.headers[index]
                    : items.names[index];
            if (combo.OptionAt(index) != items.names[index] || combo.HeaderAt(index) != header) {
                return false;
            }
        }

        return true;
    }

    // 고름이 없을 때 머리 글이다: 다르면 "Multiple Values", 빈 값 항목이 없는 글자 붙은 칸의 빈
    // 값이면 머리 글자 labeler("")(없으면 item)의 글자다(빈 값이 뜻하는 것 — 예: 지금 쓰는 언어).
    // labeler 실패는 칸마다 Warning 한 번 뒤 빈칸이다.
    Text EmptyText(const InspectorValueArgs& args) noexcept {
        if (undetermined || unread || !labeled || empty != InspectorEmptyOption::Hidden ||
            !shown.IsEmpty()) {
            return InspectorEmptyComboText(args);
        }

        const InspectorOptionLabeler& labeler =
            labelers.header.IsBound() ? labelers.header : labelers.item;
        String text(*allocator);
        auto made = labeler.IsBound() ? labeler.Execute(StringView{}, text)
                                      : Result<void>::Failure(ErrorCode::NotFound);
        if (made) {
            return text.IsEmpty() ? Text{} : Text::FromValue(text.View());
        }

        if (!labelWarned) {
            labelWarned = true;
            Log::Warning(LogInspector,
                         "The Inspector could not name the empty value of {Field} ({Error}); the "
                         "option shows no text",
                         FieldName(), ErrorCodeName(made.Error()));
        }

        return Text{};
    }

    // 지금 값의 항목 번호다(다르거나 빈 값이 후보에 없으면 −1 — 고름 없음).
    int32 SelectedIndex() const noexcept {
        if (undetermined || unread) {
            return -1;
        }

        for (usize index = 0; index < options.Size(); ++index) {
            if (options[index].View() == shown.View()) {
                return static_cast<int32>(index);
            }
        }

        return -1;
    }

    // 사용자가 고른 콤보 항목(index, 보이는 글자 chosen)을 쓴다. 글자 없는 칸은 보이는 글자가
    // 값이다(항목 바꾸기가 할당 실패로 남은 이전 항목이어도 보이는 글자를 쓴다). 글자 붙은 칸은
    // 번호로 값을 찾고, 지금 항목 글자가 보이는 글자와 다르면(이전 항목) 쓰지 않고 알린다.
    void Selected(int32 index, StringView chosen) noexcept {
        if (!labeled) {
            Write(chosen);
            return;
        }

        const auto at = static_cast<usize>(index);
        if (index < 0 || at >= views.Size() || views[at] != chosen) {
            Log::Warning(LogInspector,
                         "The options of {Field} changed before the choice \"{Text}\" was "
                         "written; the value is unchanged",
                         FieldName(), chosen);
            return;
        }

        Write(options[at].View());
    }

    // 값 글자 chosen을 행에 쓴다. Name 행의 빈 값은 None, Guid 행의 빈 값은 0 Guid다(ReadShown의
    // 반대).
    void Write(StringView chosen) noexcept {
        FieldValue value(*allocator);
        value.kind = kind;
        if (kind == ValueKind::Guid) {
            if (!chosen.IsEmpty()) {
                auto guid = TryParseGuid(chosen);
                if (!guid) {
                    Log::Warning(LogInspector,
                                 "The option \"{Text}\" of {Field} is not an identifier; the "
                                 "value is unchanged",
                                 chosen, FieldName());
                    return;
                }

                value.guid = guid.Value();
            }
        } else if (kind == ValueKind::Name && chosen.IsEmpty()) {
            value.name = Name{};
        } else if (kind == ValueKind::Name) {
            auto name = handle.MakeName(chosen);
            if (!name) {
                Log::Warning(LogInspector,
                             "The Inspector could not make the name \"{Text}\" ({Error})", chosen,
                             ErrorCodeName(name.Error()));
                return;
            }

            value.name = name.Value();
        } else if (auto assigned = value.string.TryAssign(chosen); !assigned) {
            Log::Warning(LogInspector, "The Inspector could not keep the text ({Error})",
                         ErrorCodeName(assigned.Error()));
            return;
        }

        SubmitValue(handle, value);
    }
};

// 후보 콤보 칸이다(labeled면 글자는 labelers, empty는 빈 값 항목).
Result<InspectorValueCell> MakeOptionsCell(const InspectorValueArgs& args, bool labeled,
                                           InspectorOptionLabels labelers,
                                           InspectorEmptyOption empty) noexcept {
    const ValueKind kind = args.handle.Type().kind;
    if (kind != ValueKind::Utf8String && kind != ValueKind::Name && kind != ValueKind::Guid) {
        return Result<InspectorValueCell>::Failure(ErrorCode::TypeMismatch);
    }

    auto edit = SharedPtr<OptionsEdit>::TryMake(args.allocator, args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    OptionsEdit& state = *edit.Value();
    state.handle = args.handle;
    state.kind = kind;
    state.allocator = &args.allocator;
    state.labeled = labeled;
    state.labelers = Move(labelers);
    state.empty = empty;
    if (auto read = state.ReadShown(args); !read) {
        return Result<InspectorValueCell>::Failure(read.Error());
    }

    if (auto built = state.Rebuild(); !built) {
        return Result<InspectorValueCell>::Failure(built.Error());
    }

    auto combo = SharedPtr<ui::SearchableComboBox>::TryMake(args.allocator, args.allocator,
                                                            args.ui.shaper, args.ui.platform);
    if (!combo) {
        return Result<InspectorValueCell>::Failure(combo.Error());
    }

    const SharedPtr<OptionsEdit> shared = edit.Value();
    const WeakPtr<ui::SearchableComboBox> weakCombo(combo.Value());
    const ui::SearchableComboItems items = state.Items();
    auto made = combo.Value()->Construct(
        {.options = items.names,
         .selected = items.selected,
         .headers = items.headers,
         .pinned = items.pinned,
         .fontSize = args.ui.fontSize,
         .onSelectionChanged = Delegate<void(int32, ui::SelectionCause)>::CreateLambda(
             [shared, weakCombo](int32 index, ui::SelectionCause cause) noexcept {
                 // 코드가 고른 것(Direct — 다시 보이기·항목 바꾸기)은 사용자 편집이 아니다.
                 const SharedPtr<ui::SearchableComboBox> shown = weakCombo.Lock();
                 if (cause == ui::SelectionCause::Direct || !shown || index < 0 ||
                     static_cast<usize>(index) >= shown->OptionCount()) {
                     return;
                 }

                 shared->Selected(index, shown->OptionAt(static_cast<usize>(index)));
             }),
         // 펼칠 때마다 후보를 다시 읽는다(UE SPropertyComboBox 열기 → OnGetComboBoxStrings).
         .onOpening = Delegate<void()>::CreateLambda([shared, weakCombo]() noexcept {
             const SharedPtr<ui::SearchableComboBox> shown = weakCombo.Lock();
             if (!shown) {
                 return;
             }

             auto rebuilt = shared->Rebuild();
             if (rebuilt) {
                 rebuilt = shown->SetOptions(shared->Items());
             }

             if (!rebuilt) {
                 Log::Warning(LogInspector,
                              "The Inspector could not refresh the options ({Error}); the list "
                              "keeps its previous options",
                              ErrorCodeName(rebuilt.Error()));
             }
         }),
         .emptyText = state.EmptyText(args)});
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    combo.Value()->SetEnabled(!args.item.readOnly);

    // 다시 보이기: 값을 다시 읽고 마지막 후보로 항목을 지어, 항목이나 고름이 바뀐 때만 콤보에
    // 둔다(코드 고름 — 쓰지 않는다. 그대로면 열린 목록을 닫지 않는다).
    const auto sync = [shared](ui::Element& element, const InspectorValueArgs& next) noexcept {
        auto* shown = ui::ElementCast<ui::SearchableComboBox>(&element);
        if (shown == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        shown->SetEnabled(!next.item.readOnly);
        if (auto read = shared->ReadShown(next); !read) {
            return read;
        }

        if (auto composed = shared->Compose(); !composed) {
            return composed;
        }

        if (auto emptied = shown->SetEmptyText(shared->EmptyText(next)); !emptied) {
            return emptied;
        }

        return shared->IsShownBy(*shown) ? Result<void>::Success()
                                         : shown->SetOptions(shared->Items());
    };
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = combo.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

} // namespace

Result<InspectorValueCell> MakeOptionsValue(const InspectorValueArgs& args) noexcept {
    return MakeOptionsCell(args, false, InspectorOptionLabels{}, InspectorEmptyOption::Hidden);
}

Result<InspectorValueCell> MakeLabeledOptionsCell(const InspectorValueArgs& args,
                                                  InspectorOptionLabels labels,
                                                  InspectorEmptyOption empty) noexcept {
    if (!labels.item.IsBound()) {
        return Result<InspectorValueCell>::Failure(ErrorCode::InvalidArgument);
    }

    return MakeOptionsCell(args, true, Move(labels), empty);
}

} // namespace rocks::editor
