#include "NameFindList.h"

#include "../EditorMeshLog.h"
#include "NameFindRow.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace name_find_list_file {

namespace {

constexpr TextLiteral ResultsToolTip =
    Loc("NameFind.Column.ResultsToolTip", "The matching results that are in each asset");
constexpr TextLiteral CountText =
    Loc("NameFind.Count", "{Count, plural, one {# item} other {# items}}");
constexpr TextLiteral SelectedCountText =
    Loc("NameFind.SelectedCount",
        "{Count, plural, one {# item} other {# items}} ({Selected} selected)");

constexpr float FooterPadding = 4.0f;

struct ColumnText {
    StringView id;
    TextLiteral label;
    // null이면 도움말이 없다.
    const TextLiteral* toolTip = nullptr;
    float width = 1.0f;
};

// NameFind…Column의 차례다.
constexpr ColumnText Columns[] = {
    {"Name", Loc("NameFind.Column.Name", "Name"), nullptr, 0.25f},
    {"Results", Loc("NameFind.Column.Results", "Results"), &ResultsToolTip, 0.35f},
    {"Type", Loc("NameFind.Column.Type", "Type"), nullptr, 0.15f},
    {"Path", Loc("NameFind.Column.Path", "Path"), nullptr, 0.25f},
};

void WarnList(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The list of found names could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace name_find_list_file

using namespace name_find_list_file;

NameFindList::NameFindList(Allocator& allocator, Args&& args) noexcept
    : Element(allocator), allocator_(allocator), args_(Move(args)), serials_(allocator),
      shown_(allocator) {
}

NameFindList::~NameFindList() noexcept {
    if (list_) {
        list_->SetOnSelectionChanged({});
        list_->SetOnItemDoubleClicked({});
    }

    if (header_) {
        header_->SetOnSort({});
        header_->SetOnColumnsChanged({});
    }
}

Result<void> NameFindList::Initialize() noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args_.state || !args_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto ready = BuildHeader();
    if (ready) {
        ready = BuildList();
    }

    if (ready) {
        UpdateFooter();
    }

    return ready;
}

Result<void> NameFindList::BuildHeader() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, args_.shaper);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    auto ready = header.Value()->Initialize(ui::NormalFontSize);
    for (const ColumnText& column : Columns) {
        if (!ready) {
            return ready;
        }

        const auto added = header.Value()->AddColumn(
            {.id = column.id,
             .label = Text(column.label),
             .toolTip = column.toolTip != nullptr ? Text(*column.toolTip) : Text(),
             .sizing = ui::HeaderColumnSizing::Fill,
             .width = column.width,
             .sortable = true,
             .hideable = false});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        ready = header.Value()->SetSortMode(sortColumn_, sortMode_);
    }

    if (ready) {
        ready = TryAddChild(header.Value());
    }

    if (ready) {
        header_ = Move(header.Value());
        header_->SetOnSort(ui::HeaderRow::SortRequest::CreateRaw(this, &NameFindList::SetSort));
        header_->SetOnColumnsChanged(Delegate<void()>::CreateLambda([this]() noexcept {
            ForEachRow([](NameFindRow& row) noexcept { row.InvalidateArrangement(); });
        }));
    }

    return ready;
}

Result<void> NameFindList::BuildList() noexcept {
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    auto footer = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!list || !footer) {
        return Result<void>::Failure(!list ? list.Error() : footer.Error());
    }

    auto ready = list.Value()->SetRowHeight(NameFindRowHeight);
    if (ready) {
        ready = TryAddChild(list.Value());
    }

    if (ready) {
        ready = TryAddChild(footer.Value());
    }

    if (!ready) {
        return ready;
    }

    list_ = Move(list.Value());
    footer_ = Move(footer.Value());
    footer_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    // 스크롤 막대의 칸만큼 머리글 줄의 오른쪽을 비운다.
    list_->SetHeaderRow(header_);
    list_->SetSelectionMode(ui::ListSelectionMode::Multi);
    list_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [this](ui::SelectionCause) noexcept { UpdateFooter(); }));
    list_->SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateRaw(this, &NameFindList::Open));
    return Result<void>::Success();
}

void NameFindList::Disconnect() noexcept {
    args_.kinds = nullptr;
    shown_.Clear();
    if (list_) {
        list_->Refresh();
        UpdateFooter();
    }
}

// ---- 항목과 정렬 ----

int32 NameFindList::Compare(const NameFindResult& a, const NameFindResult& b,
                            usize column) const noexcept {
    int32 order = 0;
    if (column == NameFindNameColumn) {
        order = CompareIgnoringAsciiCase(a.Name(), b.Name());
    } else if (column == NameFindResultsColumn) {
        // 맞은 수다. 글로 견주면 앞 이름만 보는 셈이다.
        const usize left = a.names.Size() + a.morphs.Size() + a.parameters.Size();
        const usize right = b.names.Size() + b.morphs.Size() + b.parameters.Size();
        order = left == right ? 0 : (left < right ? -1 : 1);
    } else if (column == NameFindTypeColumn) {
        order = CompareIgnoringAsciiCase(TypePattern(a.type), TypePattern(b.type));
    }

    return order != 0 ? order : CompareIgnoringAsciiCase(a.path.View(), b.path.View());
}

Result<void> NameFindList::CollectShown(Array<Shown>& out) noexcept {
    const Span<const NameFindResult> results = State().Results();
    if (auto reserved = out.TryReserve(results.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < results.Size(); ++index) {
        const uint32 next = static_cast<uint32>(serials_.Count()) + 1;
        const auto serial = serials_.FindOrAdd(results[index].id, next);
        if (!serial) {
            return Result<void>::Failure(serial.Error());
        }

        (void)out.TryPushBack({.key = *serial.Value().value, .result = index});
    }

    const bool descending = sortMode_ == ui::ColumnSortMode::Descending;
    out.Sort([&](const Shown& a, const Shown& b) noexcept {
        const int32 order = Compare(results[a.result], results[b.result], sortColumn_);
        return descending ? order > 0 : order < 0;
    });
    return Result<void>::Success();
}

void NameFindList::Sync() noexcept {
    if (!list_) {
        return;
    }

    Array<Shown> next(allocator_);
    if (auto collected = CollectShown(next); !collected) {
        WarnList(collected, "read the results");
        next.Clear();
    }

    bool same = next.Size() == shown_.Size();
    for (usize index = 0; same && index < next.Size(); ++index) {
        same = next[index].key == shown_[index].key;
    }

    shown_ = Move(next);
    if (!same) {
        // 목록에서 빠진 키는 고른 것에서도 빠진다.
        list_->Refresh();
    } else if (!list_->IsRefreshPending()) {
        ForEachRow(
            [](NameFindRow& row) noexcept { WarnList(row.Bind(row.Item()), "show an asset"); });
    }

    UpdateFooter();
    InvalidateLayout();
}

void NameFindList::SetSort(usize column, ui::ColumnSortMode mode) noexcept {
    sortColumn_ = column;
    sortMode_ = mode;
    for (usize index = 0; index < header_->ColumnCount(); ++index) {
        WarnList(header_->SetSortMode(index, index == column ? mode : ui::ColumnSortMode::None),
                 "show its order");
    }

    Sync();
}

StringView NameFindList::TypePattern(TypeId type) const noexcept {
    const AssetKindDesc* const kind = args_.kinds != nullptr ? args_.kinds->Find(type) : nullptr;
    return kind != nullptr ? kind->displayName.SourcePattern() : StringView();
}

Text NameFindList::TypeText(TypeId type) const noexcept {
    const AssetKindDesc* const kind = args_.kinds != nullptr ? args_.kinds->Find(type) : nullptr;
    return kind != nullptr ? kind->displayName.Clone() : Text::FromValue(StringView());
}

const NameFindResult* NameFindList::ItemOf(uint64 key) const noexcept {
    const Span<const NameFindResult> results = State().Results();
    for (const Shown& shown : shown_) {
        if (shown.key == key) {
            return shown.result < results.Size() ? &results[shown.result] : nullptr;
        }
    }

    return nullptr;
}

bool NameFindList::HasSelection() const noexcept {
    return !list_->SelectedKeys().IsEmpty();
}

Result<void> NameFindList::CollectSelected(Array<AssetId>& out) const noexcept {
    HashSet<uint64> selected(allocator_);
    for (const uint64 key : list_->SelectedKeys()) {
        if (!selected.Add(key)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const Span<const NameFindResult> results = State().Results();
    for (const Shown& shown : shown_) {
        if (shown.result < results.Size() && selected.Contains(shown.key)) {
            if (auto added = out.TryPushBack(results[shown.result].id); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void NameFindList::UpdateFooter() noexcept {
    const usize selected = list_->SelectedKeys().Size();
    const Text text =
        selected == 0
            ? CountText.Format({{"Count", shown_.Size()}})
            : SelectedCountText.Format({{"Count", shown_.Size()}, {"Selected", selected}});
    WarnList(ui::BindPlainLabel(*footer_, args_.shaper, text, ui::NormalFontSize),
             "show the number of items");
}

void NameFindList::Open(uint64 key) noexcept {
    const NameFindResult* const result = ItemOf(key);
    if (result == nullptr || args_.kinds == nullptr) {
        return;
    }

    // 여는 동안 색인이 바뀌면 결과가 사라질 수 있다.
    const TypeId type = result->type;
    const AssetId id = result->id;
    WarnList(args_.kinds->Open(type, id), "open an asset");
}

// ---- 부품과 배치 ----

template <class Fn>
void NameFindList::ForEachRow(Fn&& fn) const noexcept {
    for (usize index = 0; list_ && index < list_->RowCount(); ++index) {
        if (auto* row = ui::ElementCast<NameFindRow>(list_->ChildAt(index)); row != nullptr) {
            fn(*row);
        }
    }
}

ui::HeaderRow* NameFindList::Header() const noexcept {
    return header_.Get();
}

ui::ListView* NameFindList::List() const noexcept {
    return list_.Get();
}

ui::TextLabel* NameFindList::Footer() const noexcept {
    return footer_.Get();
}

NameFindRow* NameFindList::FindRow(AssetId asset) const noexcept {
    NameFindRow* found = nullptr;
    ForEachRow([&](NameFindRow& row) noexcept {
        if (row.Asset() == asset) {
            found = &row;
        }
    });
    return found;
}

Vec2 NameFindList::ComputeDesiredSize(float) const noexcept {
    // 남는 자리를 채우고 안에서 스크롤한다.
    return {};
}

Result<void> NameFindList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    // 열의 자리는 머리글 줄을 놓은 뒤에 정해지므로 행보다 먼저 놓는다.
    const Vec2 size = geometry.size;
    const float top = math::Min(header_->GetDesiredSize().y, size.y);
    const Vec2 count = footer_->GetDesiredSize();
    const float bottom = math::Min(count.y + FooterPadding * 2.0f, size.y - top);
    auto placed =
        header_->ArrangeIfNeeded(geometry.MakeChild({size.x, top}, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (placed) {
        placed = list_->ArrangeIfNeeded(
            geometry.MakeChild({size.x, size.y - top - bottom}, {1, 0, 0, 1, 0, top}, {}, {}));
    }

    return placed
               ? footer_->ArrangeIfNeeded(geometry.MakeChild(
                     count, {1, 0, 0, 1, FooterPadding, size.y - bottom + FooterPadding}, {}, {}))
               : Move(placed);
}

// ---- 행 ----

uint32 NameFindList::RootCount() const noexcept {
    return static_cast<uint32>(shown_.Size());
}

uint64 NameFindList::RootKey(uint32 index) const noexcept {
    return shown_[index].key;
}

Result<SharedPtr<ui::Element>> NameFindList::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<NameFindRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    if (auto ready = row.Value()->Initialize(); !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(row.Value());
}

Result<void> NameFindList::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<NameFindRow&>(row).Bind(item);
}

} // namespace rocks::editor
