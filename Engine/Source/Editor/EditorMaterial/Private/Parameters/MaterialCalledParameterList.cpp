#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCalledParameterList.h"

#include "MaterialTableRow.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral CalledListTitleText =
    Loc("MaterialEditor.CalledParameters.Title", "Parameters in Functions");
constexpr TextLiteral CalledListToolTip =
    Loc("MaterialEditor.CalledParameters.ToolTip",
        "The parameters of the functions this graph calls. Double-click one to change it in its "
        "function.");
constexpr TextLiteral CalledListNameText = Loc("MaterialEditor.CalledParameters.Name", "Name");
constexpr TextLiteral CalledListDefaultText =
    Loc("MaterialEditor.CalledParameters.Default", "Default",
        {.note = "The value a parameter has in the function"});
constexpr TextLiteral CalledListFunctionText =
    Loc("MaterialEditor.CalledParameters.Function", "Function");
// 이름을 적지 않은 파라미터와 에셋이 없는 값이다.
constexpr TextLiteral CalledListNoneText = Loc("MaterialEditor.CalledParameters.None", "None");

constexpr usize CalledNameColumn = 0;
constexpr usize CalledDefaultColumn = 1;
constexpr usize CalledFunctionColumn = 2;

constexpr Vec2 CalledListTitlePadding{6.0f, 4.0f};
// 호스트가 자리를 정하지 않을 때의 크기다.
constexpr Vec2 CalledListDesiredSize{240.0f, 160.0f};

Text CalledCellText(StringView text) noexcept {
    return text.IsEmpty() ? Text(CalledListNoneText) : Text::FromValue(text);
}

} // namespace

// 목록 키는 줄의 번호 + 1이다. 줄이 바뀌면 목록을 새로 채운다.
class MaterialCalledParameterList::Rows final : public ui::TableRowSource {
public:
    Rows(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
         SharedPtr<ui::HeaderRow> header) noexcept
        : parameters(allocator), shaper_(Move(shaper)), header_(Move(header)) {
    }

    uint32 RootCount() const noexcept override {
        return static_cast<uint32>(parameters.Size());
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return static_cast<uint64>(index) + 1;
    }

    Optional<uint32> FindRootIndex(uint64 key) const noexcept override {
        return key != 0 && key <= parameters.Size() ? Optional<uint32>(static_cast<uint32>(key - 1))
                                                    : Optional<uint32>();
    }

    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<MaterialTableRow>::TryMake(allocator, allocator, header_);
        if (!row) {
            return Result<SharedPtr<ui::Element>>::Failure(row.Error());
        }

        for (usize column = 0; column < header_->ColumnCount(); ++column) {
            auto label = SharedPtr<ui::TextLabel>::TryMake(allocator, allocator);
            if (!label) {
                return Result<SharedPtr<ui::Element>>::Failure(label.Error());
            }

            Result<void> added =
                ui::EnableEllipsis(*label.Value(), allocator, shaper_, ui::NormalFontSize);
            if (added) {
                added = row.Value()->AddCell(label.Value());
            }

            if (!added) {
                return Result<SharedPtr<ui::Element>>::Failure(added.Error());
            }
        }

        return Result<SharedPtr<ui::Element>>::Success(row.Value());
    }

    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override {
        const Optional<uint32> index = FindRootIndex(item.key);
        if (!index) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const MaterialCalledParameter& parameter = parameters[*index];
        Result<void> bound = Bind(row, CalledNameColumn, CalledCellText(parameter.name.View()));
        if (bound) {
            bound = Bind(row, CalledDefaultColumn, CalledCellText(parameter.value.View()));
        }

        return bound
                   ? Bind(row, CalledFunctionColumn, Text::FromValue(parameter.functionName.View()))
                   : Move(bound);
    }

    Array<MaterialCalledParameter> parameters;

private:
    Result<void> Bind(ui::Element& row, usize column, const Text& text) noexcept {
        auto* label = ui::ElementCast<ui::TextLabel>(row.ChildAt(column));
        return label != nullptr ? ui::BindPlainLabel(*label, shaper_, text, ui::NormalFontSize)
                                : Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::HeaderRow> header_;
};

MaterialCalledParameterList::MaterialCalledParameterList(Allocator& allocator,
                                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

MaterialCalledParameterList::~MaterialCalledParameterList() noexcept = default;

Result<void> MaterialCalledParameterList::Initialize() noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto title =
        ui::MakePlainLabel(allocator_, shaper_, Text(CalledListTitleText), ui::NormalFontSize);
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    if (!title || !header) {
        return Result<void>::Failure(!title ? title.Error() : header.Error());
    }

    Result<void> ready = header.Value()->Initialize(ui::NormalFontSize);
    if (ready) {
        ready = ui::SetTextToolTip(*title.Value(), allocator_, shaper_, Text(CalledListToolTip));
    }

    struct Column {
        StringView id;
        TextLiteral label;
    };

    constexpr Column Columns[] = {{"Name", CalledListNameText},
                                  {"Default", CalledListDefaultText},
                                  {"Function", CalledListFunctionText}};
    for (const Column& column : Columns) {
        if (!ready) {
            break;
        }

        auto added = header.Value()->AddColumn(
            {.id = column.id, .label = Text(column.label), .sortable = false, .hideable = false});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (!ready) {
        return ready;
    }

    auto rows = SharedPtr<Rows>::TryMake(allocator_, allocator_, shaper_, header.Value());
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    // 목록이 행을 다 돌려줄 때까지 줄을 붙잡는다.
    auto list = SharedPtr<ui::ListView>::TryMake(
        allocator_, allocator_, SharedRef<ui::TableRowSource>(rows.Value().ToSharedRef()));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    list.Value()->SetHeaderRow(header.Value());
    list.Value()->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateLambda([this](uint64 key) noexcept {
            const Optional<uint32> index = rows_ ? rows_->FindRootIndex(key) : Optional<uint32>();
            if (index) {
                onOpened_.ExecuteIfBound(rows_->parameters[*index]);
            }
        }));
    LinkMaterialTableColumns(*header.Value(), *list.Value());
    ready = list.Value()->SetRowHeight(MaterialTableRowHeight);
    if (ready) {
        ready = TryAddChild(title.Value());
    }

    if (ready) {
        ready = TryAddChild(header.Value());
    }

    if (ready) {
        ready = TryAddChild(list.Value());
    }

    if (!ready) {
        return ready;
    }

    rows_ = Move(rows.Value());
    title_ = Move(title.Value());
    header_ = Move(header.Value());
    list_ = Move(list.Value());
    return Result<void>::Success();
}

void MaterialCalledParameterList::SetParameters(
    Array<MaterialCalledParameter>&& parameters) noexcept {
    if (!list_) {
        return;
    }

    rows_->parameters = Move(parameters);
    list_->ClearSelection();
    list_->Refresh();
}

Span<const MaterialCalledParameter> MaterialCalledParameterList::Parameters() const noexcept {
    return rows_ ? static_cast<const Rows&>(*rows_).parameters.View()
                 : Span<const MaterialCalledParameter>();
}

SharedPtr<ui::Element> MaterialCalledParameterList::FocusDelegate() const noexcept {
    return SharedPtr<ui::Element>(list_);
}

Vec2 MaterialCalledParameterList::ComputeDesiredSize(float) const noexcept {
    return CalledListDesiredSize;
}

Result<void> MaterialCalledParameterList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    const float width = geometry.size.x;
    const float titleHeight = title_->GetDesiredSize().y;
    const float headerHeight = header_->GetDesiredSize().y;
    const float headerTop = titleHeight + CalledListTitlePadding.y * 2.0f;
    const float listTop = headerTop + headerHeight;
    Result<void> placed = title_->ArrangeIfNeeded(geometry.MakeChild(
        {math::Max(width - CalledListTitlePadding.x * 2.0f, 0.0f), titleHeight},
        {1, 0, 0, 1, CalledListTitlePadding.x, CalledListTitlePadding.y}, {}, {}));
    if (placed) {
        placed = header_->ArrangeIfNeeded(
            geometry.MakeChild({width, headerHeight}, {1, 0, 0, 1, 0, headerTop}, {}, {}));
    }

    return placed ? list_->ArrangeIfNeeded(
                        geometry.MakeChild({width, math::Max(geometry.size.y - listTop, 0.0f)},
                                           {1, 0, 0, 1, 0, listTop}, {}, {}))
                  : Move(placed);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
