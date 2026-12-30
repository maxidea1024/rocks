#include "GraphActionTree.h"

#include "GraphActionTreeRow.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace {

// 분류 경로 조각 구분자다(UE FEdGraphSchemaAction 분류 "A|B").
constexpr StringView GraphActionTreeCategorySeparator = "|";

constexpr char GraphActionTreeLowerAscii(char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

bool IsGraphActionTreeSpace(char value) noexcept {
    return value == ' ' || value == '\t';
}

StringView TrimGraphActionTreePiece(StringView piece) noexcept {
    usize begin = 0;
    usize end = piece.ByteCount();
    while (begin < end && IsGraphActionTreeSpace(piece.Data()[begin])) {
        ++begin;
    }

    while (end > begin && IsGraphActionTreeSpace(piece.Data()[end - 1])) {
        --end;
    }

    return piece.SliceBytes(begin, end - begin);
}

// label 안 at 자리부터 term(소문자 접힘)이 ASCII 대소문자 무시로 맞는지다.
bool GraphActionTreeMatchesAt(StringView label, usize at, StringView term) noexcept {
    for (usize index = 0; index < term.ByteCount(); ++index) {
        if (GraphActionTreeLowerAscii(label.Data()[at + index]) != term.Data()[index]) {
            return false;
        }
    }

    return true;
}

const nodegraph::GraphActionEntry GraphActionTreeEmptyEntry{};

// rest에서 앞 분류 조각을 떼어 돌려준다(앞뒤 공백은 지운다 — 빈 조각이면 빈 글).
StringView TakeGraphActionTreePiece(StringView& rest) noexcept {
    const usize split =
        rest.Find(GraphActionTreeCategorySeparator, StringComparison::CaseSensitive);
    const bool last = split == StringView::NotFound;
    const StringView piece = TrimGraphActionTreePiece(last ? rest : rest.SliceBytes(0, split));
    rest = last ? StringView() : rest.SliceBytes(split + 1, rest.ByteCount() - split - 1);
    return piece;
}

} // namespace

GraphActionTree::GraphActionTree(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), entries_(allocator), texts_(allocator),
      terms_(allocator), nodes_(allocator), children_(allocator), entryNodes_(allocator) {
}

GraphActionTree::~GraphActionTree() noexcept = default;

Result<void> GraphActionTree::SetEntries(Span<const nodegraph::GraphActionEntry> entries) noexcept {
    ClearNodes();
    entries_.Clear();
    texts_.Clear();
    const auto fail = [this](ErrorCode error) noexcept {
        entries_.Clear();
        texts_.Clear();
        return Result<void>::Failure(error);
    };
    if (auto copied = entries_.TryAppend(entries); !copied) {
        return fail(copied.Error());
    }

    nodegraph::SortGraphActions(entries_.View());
    if (auto reserved = texts_.TryReserve(entries_.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const nodegraph::GraphActionEntry& entry : entries_) {
        nodegraph::GraphActionSearchText text(allocator_);
        if (auto built = text.Build(entry); !built) {
            return fail(built.Error());
        }

        if (auto pushed = texts_.TryPushBack(Move(text)); !pushed) {
            return fail(pushed.Error());
        }
    }

    return Result<void>::Success();
}

Result<uint64> GraphActionTree::Filter(StringView search) noexcept {
    ClearNodes();
    if (auto parsed = terms_.Parse(search); !parsed) {
        return Result<uint64>::Failure(parsed.Error());
    }

    Array<uint32> shown(allocator_);
    if (auto reserved = shown.TryReserve(entries_.Size()); !reserved) {
        return Result<uint64>::Failure(reserved.Error());
    }

    // 점수가 같으면 앞선 항목이다(UE ScoreAndAddActions).
    Optional<uint32> best;
    int64 bestScore = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Optional<int64> score = nodegraph::ScoreGraphAction(texts_[index], terms_);
        if (!score) {
            continue;
        }

        (void)shown.TryPushBack(static_cast<uint32>(index));
        if (!terms_.IsEmpty() && (!best || *score > bestScore)) {
            best = static_cast<uint32>(index);
            bestScore = *score;
        }
    }

    if (auto built = BuildNodes(shown.View()); !built) {
        ClearNodes();
        return Result<uint64>::Failure(built.Error());
    }

    shownCount_ = shown.Size();
    return Result<uint64>::Success(best ? KeyOfEntry(*best) : 0);
}

void GraphActionTree::ClearNodes() noexcept {
    nodes_.Clear();
    children_.Clear();
    entryNodes_.Clear();
    shownCount_ = 0;
}

const nodegraph::GraphActionEntry& GraphActionTree::EntryAt(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index] : GraphActionTreeEmptyEntry;
}

bool GraphActionTree::IsCategoryKey(uint64 key) const noexcept {
    return key != 0 && key < nodes_.Size() && nodes_[key].entry == NoEntry;
}

Optional<usize> GraphActionTree::EntryOfKey(uint64 key) const noexcept {
    if (key == 0 || key >= nodes_.Size() || nodes_[key].entry == NoEntry) {
        return {};
    }

    return static_cast<usize>(nodes_[key].entry);
}

uint64 GraphActionTree::KeyOfEntry(usize entry) const noexcept {
    return entry < entryNodes_.Size() ? entryNodes_[entry] : 0;
}

uint64 GraphActionTree::FindEntryKey(const nodegraph::GraphActionEntry& entry) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        const nodegraph::GraphActionEntry& candidate = entries_[index];
        if (candidate.kind == entry.kind && candidate.nodeType == entry.nodeType &&
            candidate.domainAction == entry.domainAction && candidate.hostItem == entry.hostItem &&
            candidate.category == entry.category) {
            return KeyOfEntry(index);
        }
    }

    return 0;
}

Result<void> GraphActionTree::CategoryPath(uint64 key, String& out) const noexcept {
    out.Clear();
    if (!IsCategoryKey(key)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 뿌리에서 가까운 것부터 잇는다.
    const Node& node = nodes_[key];
    if (node.parent != 0) {
        if (auto above = CategoryPath(node.parent, out); !above) {
            return above;
        }

        if (auto separated = out.TryAppend(GraphActionTreeCategorySeparator); !separated) {
            return separated;
        }
    }

    return out.TryAppend(node.label);
}

uint64 GraphActionTree::FindCategoryKey(StringView path) const noexcept {
    uint32 at = 0;
    while (!path.IsEmpty()) {
        const StringView piece = TakeGraphActionTreePiece(path);
        if (piece.IsEmpty()) {
            continue;
        }

        at = FindCategory(at, piece);
        if (at == 0) {
            return 0;
        }
    }

    return at;
}

StringView GraphActionTree::KeyLabel(uint64 key) const noexcept {
    return key != 0 && key < nodes_.Size() ? nodes_[key].label : StringView();
}

StringView GraphActionTree::KeyToolTip(uint64 key) const noexcept {
    const Optional<usize> entry = EntryOfKey(key);
    return entry ? entries_[*entry].tooltip : StringView();
}

Text GraphActionTree::KeyShortcut(uint64 key) const noexcept {
    const Optional<usize> entry = EntryOfKey(key);
    return entry && keyText_.IsBound() ? keyText_.Execute(entries_[*entry]) : Text();
}

Optional<LinearColor> GraphActionTree::KeySwatch(uint64 key) const noexcept {
    const Optional<usize> entry = EntryOfKey(key);
    return entry && swatch_.IsBound() ? swatch_.Execute(entries_[*entry]) : Optional<LinearColor>();
}

Result<void> GraphActionTree::KeyHighlights(uint64 key,
                                            Array<ui::TextByteRange>& out) const noexcept {
    out.Clear();
    const StringView label = KeyLabel(key);
    for (usize term = 0; term < terms_.Count(); ++term) {
        const StringView folded = terms_.Term(term);
        if (folded.IsEmpty() || folded.ByteCount() > label.ByteCount()) {
            continue;
        }

        for (usize at = 0; at + folded.ByteCount() <= label.ByteCount(); ++at) {
            if (!GraphActionTreeMatchesAt(label, at, folded)) {
                continue;
            }

            if (auto pushed = out.TryPushBack(ui::TextByteRange{at, at + folded.ByteCount()});
                !pushed) {
                out.Clear();
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

uint32 GraphActionTree::RootCount() const noexcept {
    return ChildCount(0);
}

uint64 GraphActionTree::RootKey(uint32 index) const noexcept {
    return ChildKey(0, index);
}

uint32 GraphActionTree::ChildCount(uint64 parent) const noexcept {
    return parent < nodes_.Size() ? nodes_[parent].childCount : 0;
}

uint64 GraphActionTree::ChildKey(uint64 parent, uint32 index) const noexcept {
    return index < ChildCount(parent) ? children_[nodes_[parent].firstChild + index] : 0;
}

Result<SharedPtr<ui::Element>> GraphActionTree::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<GraphActionTreeRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> GraphActionTree::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<GraphActionTreeRow>(row).Bind(item);
}

Result<void> GraphActionTree::BuildNodes(Span<const uint32> shown) noexcept {
    nodes_.Clear();
    children_.Clear();
    entryNodes_.Clear();
    if (auto sized = entryNodes_.TryResize(entries_.Size()); !sized) {
        return sized;
    }

    for (uint32& node : entryNodes_) {
        node = 0;
    }

    Node root;
    root.entry = NoEntry;
    if (auto pushed = nodes_.TryPushBack(root); !pushed) {
        return pushed;
    }

    for (const uint32 index : shown) {
        const nodegraph::GraphActionEntry& entry = entries_[index];
        uint32 parent = 0;
        StringView rest = entry.category;
        while (!rest.IsEmpty()) {
            const StringView piece = TakeGraphActionTreePiece(rest);
            if (piece.IsEmpty()) {
                continue;
            }

            auto category = FindOrAddCategory(parent, piece, entry.grouping);
            if (!category) {
                return Result<void>::Failure(category.Error());
            }

            parent = category.Value();
        }

        Node leaf;
        leaf.label = entry.displayName;
        leaf.parent = parent;
        leaf.entry = index;
        leaf.grouping = entry.grouping;
        entryNodes_[index] = static_cast<uint32>(nodes_.Size());
        if (auto pushed = nodes_.TryPushBack(leaf); !pushed) {
            return pushed;
        }
    }

    // 자식 목록: 부모별로 모으고, 같은 부모 안은 분류 먼저 → grouping 큰 것 → 이름(대소문자 무시,
    // 그다음 byte) → 만든 순서다(UE GraphActionNode AlphabeticalNodeCompare).
    if (auto reserved = children_.TryReserve(nodes_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 node = 1; node < nodes_.Size(); ++node) {
        (void)children_.TryPushBack(node);
    }

    const Array<Node>& nodes = nodes_;
    algo::Sort(children_.View(), [&nodes](uint32 left, uint32 right) noexcept {
        const Node& a = nodes[left];
        const Node& b = nodes[right];
        if (a.parent != b.parent) {
            return a.parent < b.parent;
        }

        // UE AlphabeticalNodeCompare: grouping 큰 것 → 분류가 항목보다 먼저 → 이름.
        if (a.grouping != b.grouping) {
            return a.grouping > b.grouping;
        }

        const bool aCategory = a.entry == NoEntry;
        const bool bCategory = b.entry == NoEntry;
        if (aCategory != bCategory) {
            return aCategory;
        }

        if (const int folded = CompareIgnoringAsciiCase(a.label, b.label); folded != 0) {
            return folded < 0;
        }

        if (const int exact = StringView::CompareBytes(a.label, b.label); exact != 0) {
            return exact < 0;
        }

        return left < right;
    });

    for (usize at = 0; at < children_.Size();) {
        const uint32 parent = nodes_[children_[at]].parent;
        usize end = at;
        while (end < children_.Size() && nodes_[children_[end]].parent == parent) {
            ++end;
        }

        nodes_[parent].firstChild = static_cast<uint32>(at);
        nodes_[parent].childCount = static_cast<uint32>(end - at);
        at = end;
    }

    return Result<void>::Success();
}

uint32 GraphActionTree::FindCategory(uint32 parent, StringView label) const noexcept {
    for (uint32 node = 1; node < nodes_.Size(); ++node) {
        const Node& candidate = nodes_[node];
        if (candidate.parent == parent && candidate.entry == NoEntry && candidate.label == label) {
            return node;
        }
    }

    return 0;
}

Result<uint32> GraphActionTree::FindOrAddCategory(uint32 parent, StringView label,
                                                  int32 grouping) noexcept {
    if (const uint32 found = FindCategory(parent, label); found != 0) {
        nodes_[found].grouping = math::Max(nodes_[found].grouping, grouping);
        return Result<uint32>::Success(found);
    }

    Node category;
    category.label = label;
    category.parent = parent;
    category.entry = NoEntry;
    category.grouping = grouping;
    const auto index = static_cast<uint32>(nodes_.Size());
    if (auto pushed = nodes_.TryPushBack(category); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(index);
}

} // namespace rocks::editor
