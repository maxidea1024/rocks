#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreviewRows.h"

#include "../../AssetName.h"
#include "../../EditorAnimationLog.h"
#include "AnimationGraphPreview.h"

#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Localization/Loc.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>
#include <UiFramework/Controls/SuggestionTextBox.h>

#include <Base/InitializerList.h>

// 줄의 구조와 값이다. 칸은 AnimationGraphPreviewRowCells.cpp에 있다.
namespace rocks::editor {

namespace animation_graph_preview_rows {

constexpr TextLiteral ParametersText =
    Loc("AnimationGraphEditor.PreviewParameters.Parameters", "Parameters");
constexpr TextLiteral OuterGraphText =
    Loc("AnimationGraphEditor.PreviewParameters.OuterGraph", "Outer Graph: {Graph}",
        {.note = "The animation graph chosen under Preview In. The edited graph plays in one of "
                 "its layers."});
constexpr TextLiteral UnreadableText = Loc("AnimationGraphEditor.PreviewParameters.Unreadable",
                                           "This graph could not be read; see Messages");
// 고른 그래프는 이 그래프의 컴파일에 들지 않아 Messages에 나오지 않는다.
constexpr TextLiteral UnreadableChoiceText =
    Loc("AnimationGraphEditor.PreviewParameters.UnreadableChoice", "This graph could not be read");
constexpr TextLiteral LayerText = Loc("AnimationGraphEditor.PreviewParameters.Layer", "Graph");
constexpr TextLiteral LayerToolTip =
    Loc("AnimationGraphEditor.PreviewParameters.LayerToolTip",
        "The graph that the preview plays in this Layer node. Clear it to play the default graph "
        "of the node. This does not change the asset.");
constexpr TextLiteral PinNoteText =
    Loc("AnimationGraphEditor.PreviewParameters.PinNote",
        "A pin of the calling node sets this value. This is the value the graph last received.");
constexpr TextLiteral FollowNoteText =
    Loc("AnimationGraphEditor.PreviewParameters.FollowNote",
        "This is the current value of the debug target. Choose Preview as the debug target to "
        "change the preview values.");
constexpr TextLiteral AroundNoteText =
    Loc("AnimationGraphEditor.PreviewParameters.AroundNote",
        "The edited graph plays inside this layer. Choose another layer under Preview In to change "
        "this one.");
constexpr TextLiteral RequestGroupText =
    Loc("AnimationGraphEditor.PreviewParameters.RequestTransition", "Request Transition");
constexpr TextLiteral RequestNameText =
    Loc("AnimationGraphEditor.PreviewParameters.RequestName", "Name");
constexpr TextLiteral RequestNameToolTip =
    Loc("AnimationGraphEditor.PreviewParameters.RequestNameToolTip",
        "The name that a Transition Requested node waits for.");
constexpr TextLiteral RequestLifetimeText =
    Loc("AnimationGraphEditor.PreviewParameters.RequestLifetime", "Lifetime (ms)");
constexpr TextLiteral RequestLifetimeToolTip =
    Loc("AnimationGraphEditor.PreviewParameters.RequestLifetimeToolTip",
        "How long the request waits for a transition that uses it.");

// 펼침을 저장하지 않지만 격자는 줄마다 이름을 받는다.
constexpr StringView GroupId = "Parameters";
constexpr StringView ParameterId = "Parameters/Value";
constexpr StringView UnreadableId = "Parameters/Unreadable";
constexpr StringView LayerId = "Parameters/Graph";
constexpr StringView RequestGroupId = "RequestTransition";
constexpr StringView RequestNameId = "RequestTransition/Name";
constexpr StringView RequestLifetimeId = "RequestTransition/Lifetime";

// 키는 그래프, 종류, 묶음, 묶음 안의 번호를 잇는다. 묶음의 번호는 다시 읽어도 같아 펼침이 남는다.
constexpr uint32 PartShift = 62;
constexpr uint32 KindShift = 56;
constexpr uint32 ScopeShift = 24;

constexpr uint64 MakeKey(uint32 kind, uint32 scope, uint32 index,
                         AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) noexcept {
    return static_cast<uint64>(part) << PartShift | (static_cast<uint64>(kind) + 1) << KindShift |
           static_cast<uint64>(scope) << ScopeShift | index;
}

// 줄이 없는 묶음의 번호다.
constexpr uint32 NoRow = NumericLimits<uint32>::Max();

constexpr double MillisecondsPerSecond = 1000.0;

double DefaultLifetime() noexcept {
    // 초로 적힌 0.2f를 곱하면 200보다 조금 크다. 정수 ms로 맞춘다.
    const double lifetime = AnimationTransitionRequestOptions{}.lifetime * MillisecondsPerSecond;
    return static_cast<double>(static_cast<int64>(lifetime + 0.5));
}

ui::PropertyGridValueWidth WidthOf(AnimationValueType type) noexcept {
    switch (type) {
    case AnimationValueType::Bool:
        return ui::PropertyGridBoolValueWidth;
    case AnimationValueType::Vec2:
        return ui::PropertyGridVectorValueWidth(2);
    case AnimationValueType::Vec3:
        return ui::PropertyGridVectorValueWidth(3);
    case AnimationValueType::Name:
        return ui::PropertyGridTextValueWidth;
    case AnimationValueType::Int:
    case AnimationValueType::Float:
        break;
    }

    return ui::PropertyGridNumericValueWidth;
}

} // namespace animation_graph_preview_rows

AnimationGraphPreviewRows::AnimationGraphPreviewRows(Allocator& allocator, Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)), cells_(allocator), table_(allocator),
      pinNote_(animation_graph_preview_rows::PinNoteText),
      followNote_(animation_graph_preview_rows::FollowNoteText),
      aroundNote_(animation_graph_preview_rows::AroundNoteText), requestName_(allocator),
      requestLifetime_(animation_graph_preview_rows::DefaultLifetime()) {
}

AnimationGraphPreviewRows::~AnimationGraphPreviewRows() noexcept = default;

void AnimationGraphPreviewRows::Release() noexcept {
    cells_.Clear();
    args_ = {};
    // 격자가 미룬 다시 짓기가 남아 있어도 지을 줄이 없다.
    table_ = Table(allocator_);
    dragged_ = {};
}

// --- 구조 ---

bool AnimationGraphPreviewRows::IsDragging() const noexcept {
    const SharedPtr<Cell> cell = dragged_.Lock();
    // 끌던 칸이 화면에서 사라지면 끝도 오지 않는다.
    return cell && !cell->element.IsExpired();
}

bool AnimationGraphPreviewRows::NeedsSync() const noexcept {
    return args_.preview && !IsDragging() &&
           (!shape_ || *shape_ != args_.preview->Tree().ShapeRevision() ||
            issues_ != args_.preview->LayerIssueRevision() || !(outer_ == LookOuter()) ||
            !IsSameHidden());
}

Optional<AnimationGraphPreviewRows::OuterShape>
AnimationGraphPreviewRows::LookOuter() const noexcept {
    const AnimationGraphPreviewOuter::Content* const shown = args_.preview->ShownOuter();
    if (shown == nullptr) {
        return {};
    }

    return OuterShape{.revision = args_.preview->Outer().Revision(),
                      .shape = shown->tree.ShapeRevision(),
                      .issues = shown->layers.IssueRevision()};
}

bool AnimationGraphPreviewRows::PlaysAnother(
    const AnimationGraphPreviewGroup& group) const noexcept {
    if (!group.isLayer || !args_.preview->IsFollowing()) {
        return false;
    }

    const AssetId played = args_.preview->PlayedLayer(group.path);
    return !played.IsNull() && !(played == group.graph);
}

bool AnimationGraphPreviewRows::IsSameHidden() const noexcept {
    const Span<const AnimationGraphPreviewGroup> groups = args_.preview->Tree().Groups();
    usize seen = 0;
    for (uint32 index = 0; index < groups.Size(); ++index) {
        if (!PlaysAnother(groups[index])) {
            continue;
        }

        if (seen == table_.hidden.Size() || table_.hidden[seen] != index) {
            return false;
        }

        ++seen;
    }

    return seen == table_.hidden.Size();
}

bool AnimationGraphPreviewRows::Sync() noexcept {
    if (!NeedsSync()) {
        return false;
    }

    // 실패해도 다음 변경까지 되풀이하지 않는다.
    shape_ = args_.preview->Tree().ShapeRevision();
    issues_ = args_.preview->LayerIssueRevision();
    outer_ = LookOuter();
    Table next(allocator_);
    if (auto collected = Collect(next); !collected) {
        Log::Error(LogEditorAnimation, "The preview parameters could not be shown ({Error})",
                   ErrorCodeName(collected.Error()));
        return false;
    }

    table_ = Move(next);
    return true;
}

void AnimationGraphPreviewRows::ShowValues() noexcept {
    cells_.Refresh();
}

Result<uint32> AnimationGraphPreviewRows::AddRow(Table& table, Row&& row) noexcept {
    const uint32 index = static_cast<uint32>(table.rows.Size());
    if (auto added = table.indexOf.Insert(row.key, index); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    auto pushed = table.rows.TryPushBack(Move(row));
    return pushed ? Result<uint32>::Success(index) : Result<uint32>::Failure(pushed.Error());
}

Result<void> AnimationGraphPreviewRows::AddChild(Table& table, Row&& row) noexcept {
    auto added = AddRow(table, Move(row));
    return added ? table.children.TryPushBack(added.Value()) : Result<void>::Failure(added.Error());
}

Result<void> AnimationGraphPreviewRows::Collect(Table& out) const noexcept {
    const AnimationGraphPreview& preview = *args_.preview;
    const Span<const AnimationGraphPreviewGroup> groups = preview.Tree().Groups();
    for (uint32 index = 0; index < groups.Size(); ++index) {
        if (PlaysAnother(groups[index])) {
            if (auto added = out.hidden.TryPushBack(index); !added) {
                return added;
            }
        }
    }

    auto collected = AddGroups(
        {.groups = groups, .values = *preview.FindValues(AnimationGraphPreviewPart::Own)}, out);
    collected = collected ? AddRequest(out) : Move(collected);
    const AnimationGraphPreviewOuter::Content* const outer = preview.ShownOuter();
    if (!collected || outer == nullptr) {
        return collected;
    }

    return AddGroups({.part = AnimationGraphPreviewPart::Outer,
                      .groups = outer->tree.Groups(),
                      .values = outer->values,
                      .replaced = preview.Outer().LayerGroup()},
                     out);
}

bool AnimationGraphPreviewRows::HasLines(const Source& source, uint32 group) noexcept {
    const AnimationGraphPreviewGroup& own = source.groups[group];
    if (source.replaced == 0 || !own.isShown) {
        return own.isShown;
    }

    if (group == source.replaced) {
        return false;
    }

    if (own.isLayer || !own.isReadable || !own.parameters.IsEmpty()) {
        return true;
    }

    // 안쪽 묶음은 늘 뒤에 있다.
    for (uint32 index = group + 1; index < source.groups.Size(); ++index) {
        if (source.groups[index].parent == group && HasLines(source, index)) {
            return true;
        }
    }

    return false;
}

Result<void> AnimationGraphPreviewRows::NameGroup(const Source& source, uint32 group,
                                                  String& out) const noexcept {
    const AnimationGraphPreviewGroup& own = source.groups[group];
    if (group != 0 || source.part == AnimationGraphPreviewPart::Own) {
        return out.TryAssign(own.label.View());
    }

    // 이름을 바꾸는 동안에는 잠시 없다. 이름 없이 보인다.
    const Result<void> read = args_.preview->ReadName(own.graph, out);
    return read || read.Error() != ErrorCode::OutOfMemory ? Result<void>::Success()
                                                          : Result<void>::Failure(read.Error());
}

Result<void> AnimationGraphPreviewRows::AddGroups(const Source& source, Table& out) const noexcept {
    using namespace animation_graph_preview_rows;
    const Span<const AnimationGraphPreviewGroup> groups = source.groups;
    const bool isOwn = source.part == AnimationGraphPreviewPart::Own;
    Array<uint32> groupRows(allocator_);
    for (uint32 index = 0; index < groups.Size(); ++index) {
        const AnimationGraphPreviewGroup& group = groups[index];
        // 이 그래프의 범주에는 부르는 노드의 것이 들지 않는다. 자기 줄이 없으면 두지 않는다. 바깥
        // 그래프는 모두 한 범주에 든다.
        const bool isInside = index != 0 && (!isOwn || group.parent != 0);
        const bool isOuterGone = isInside && ((isOwn && out.hidden.Contains(group.parent)) ||
                                              groupRows[group.parent] == NoRow);
        const bool isKept = index == 0 && isOwn ? !group.isReadable || !group.parameters.IsEmpty()
                                                : HasLines(source, index) && !isOuterGone;
        uint32 row = NoRow;
        if (isKept) {
            Row made(allocator_);
            made.key = GroupKey(source.values.FirstScope(group.scope), source.part);
            made.kind = RowKind::Group;
            made.isRoot = !isInside;
            made.target.part = source.part;
            made.target.scope = group.scope;
            if (auto named = NameGroup(source, index, made.label); !named) {
                return named;
            }

            const bool isRoot = made.isRoot;
            auto added = AddRow(out, Move(made));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            row = added.Value();
            if (isRoot) {
                if (auto rooted = out.roots.TryPushBack(row); !rooted) {
                    return rooted;
                }
            }
        }

        if (auto kept = groupRows.TryPushBack(row); !kept) {
            return kept;
        }
    }

    const Array<uint32>& kept = groupRows;
    for (uint32 index = 0; index < groups.Size(); ++index) {
        if (groupRows[index] == NoRow) {
            continue;
        }

        if (auto filled = FillGroup(source, index, kept.View(), out); !filled) {
            return filled;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphPreviewRows::FillGroup(const Source& source, uint32 group,
                                                  Span<const uint32> groupRows,
                                                  Table& out) const noexcept {
    using namespace animation_graph_preview_rows;
    const AnimationGraphPreviewGroup& shown = source.groups[group];
    const bool isOwn = source.part == AnimationGraphPreviewPart::Own;
    const uint32 first = static_cast<uint32>(out.children.Size());
    if (shown.isLayer) {
        if (auto added = AddLayer(source, group, out); !added) {
            return added;
        }
    }

    const bool isHidden = isOwn && out.hidden.Contains(group);
    if (!shown.isReadable && !isHidden) {
        Row unread(allocator_);
        unread.key = MakeKey(static_cast<uint32>(RowKind::Unreadable), shown.scope, 0, source.part);
        unread.kind = RowKind::Unreadable;
        unread.target.part = source.part;
        unread.layer.isChosen = !(shown.graph == shown.defaultGraph);
        if (auto added = AddChild(out, Move(unread)); !added) {
            return added;
        }
    }

    for (uint32 index = 0; !isHidden && index < shown.parameters.Size(); ++index) {
        const AnimationGraphPreviewParameter& parameter = shown.parameters[index];
        auto name = args_.names->Acquire(parameter.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        // 이 그래프를 끼운 Layer 노드의 핀도 값을 정한다.
        const bool isPin = parameter.isPin || (isOwn && group == 0 && outer_ &&
                                               args_.preview->Outer().HasPin(parameter.name));
        Row made(allocator_);
        made.key =
            MakeKey(static_cast<uint32>(RowKind::Parameter), shown.scope, index, source.part);
        made.kind = RowKind::Parameter;
        made.target = {.part = source.part,
                       .scope = shown.scope,
                       .name = parameter.name,
                       .type = parameter.type,
                       .path = shown.path,
                       .isPin = isPin};
        made.toolTip = parameter.toolTip.Clone();
        auto added = made.label.TryAssign(name.Value().View());
        if (added) {
            added = AddChild(out, Move(made));
        }

        if (!added) {
            return added;
        }

        out.hasPins = out.hasPins || isPin;
    }

    // 이 그래프의 부르는 노드는 저마다 범주다. 그 안의 것만 묶음으로 든다.
    const bool holdsGroups = group != 0 || !isOwn;
    for (uint32 index = group + 1; holdsGroups && index < source.groups.Size(); ++index) {
        if (source.groups[index].parent == group && groupRows[index] != NoRow) {
            if (auto added = out.children.TryPushBack(groupRows[index]); !added) {
                return added;
            }
        }
    }

    Row& row = out.rows[groupRows[group]];
    row.firstChild = first;
    row.childCount = static_cast<uint32>(out.children.Size()) - first;
    return Result<void>::Success();
}

Result<void> AnimationGraphPreviewRows::AddLayer(const Source& source, uint32 group,
                                                 Table& out) const noexcept {
    const AnimationGraphPreviewGroup& shown = source.groups[group];
    Row made(allocator_);
    made.key = LayerKey(source.values.FirstScope(shown.scope), source.part);
    made.kind = RowKind::Layer;
    made.layer = {.part = source.part,
                  .place = shown.place,
                  .path = shown.path,
                  .defaultGraph = shown.defaultGraph,
                  .graph = shown.graph,
                  .isChosen = !args_.preview->ChosenLayer(shown.place, source.part).IsNull(),
                  .isAroundOwn = source.part == AnimationGraphPreviewPart::Outer &&
                                 args_.preview->Outer().IsAroundLayer(group)};
    return AddChild(out, Move(made));
}

Result<void> AnimationGraphPreviewRows::AddRequest(Table& out) const noexcept {
    Row group(allocator_);
    group.key = RequestKey();
    group.kind = RowKind::RequestGroup;
    group.isRoot = true;
    group.firstChild = static_cast<uint32>(out.children.Size());
    group.childCount = 2;
    auto added = AddRow(out, Move(group));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    auto done = out.roots.TryPushBack(added.Value());
    if (done) {
        Row name(allocator_);
        name.key = RequestNameKey();
        name.kind = RowKind::RequestName;
        done = AddChild(out, Move(name));
    }

    if (done) {
        Row lifetime(allocator_);
        lifetime.key = RequestLifetimeKey();
        lifetime.kind = RowKind::RequestLifetime;
        done = AddChild(out, Move(lifetime));
    }

    return done;
}

// --- 키 ---

uint64 AnimationGraphPreviewRows::GroupKey(uint32 scope, AnimationGraphPreviewPart part) noexcept {
    return animation_graph_preview_rows::MakeKey(static_cast<uint32>(RowKind::Group), scope, 0,
                                                 part);
}

uint64 AnimationGraphPreviewRows::LayerKey(uint32 firstScope,
                                           AnimationGraphPreviewPart part) noexcept {
    return animation_graph_preview_rows::MakeKey(static_cast<uint32>(RowKind::Layer), firstScope, 0,
                                                 part);
}

uint64 AnimationGraphPreviewRows::RequestKey() noexcept {
    return animation_graph_preview_rows::MakeKey(static_cast<uint32>(RowKind::RequestGroup), 0, 0);
}

uint64 AnimationGraphPreviewRows::RequestNameKey() noexcept {
    return animation_graph_preview_rows::MakeKey(static_cast<uint32>(RowKind::RequestName), 0, 0);
}

uint64 AnimationGraphPreviewRows::RequestLifetimeKey() noexcept {
    return animation_graph_preview_rows::MakeKey(static_cast<uint32>(RowKind::RequestLifetime), 0,
                                                 0);
}

uint64 AnimationGraphPreviewRows::ParameterKey(uint32 scope, Name name, AnimationValueType type,
                                               AnimationGraphPreviewPart part) const noexcept {
    for (const Row& row : table_.rows) {
        if (row.kind == RowKind::Parameter && row.target.part == part &&
            row.target.scope == scope && row.target.name == name && row.target.type == type) {
            return row.key;
        }
    }

    return 0;
}

const AnimationGraphPreviewRows::Row*
AnimationGraphPreviewRows::FindRow(uint64 key) const noexcept {
    const uint32* const index = table_.indexOf.Find(key);
    return index != nullptr ? &table_.rows[*index] : nullptr;
}

// --- 격자의 원본 ---

uint32 AnimationGraphPreviewRows::RootCount() const noexcept {
    return static_cast<uint32>(table_.roots.Size());
}

uint64 AnimationGraphPreviewRows::RootKey(uint32 index) const noexcept {
    return table_.rows[table_.roots[index]].key;
}

uint32 AnimationGraphPreviewRows::ChildCount(uint64 parent) const noexcept {
    const Row* const row = FindRow(parent);
    return row != nullptr ? row->childCount : 0;
}

uint64 AnimationGraphPreviewRows::ChildKey(uint64 parent, uint32 index) const noexcept {
    const Row* const row = FindRow(parent);
    return row != nullptr ? table_.rows[table_.children[row->firstChild + index]].key : 0;
}

bool AnimationGraphPreviewRows::Describe(uint64 key, ui::PropertyGridItem& out) const noexcept {
    using namespace animation_graph_preview_rows;
    const Row* const row = FindRow(key);
    if (row == nullptr) {
        return false;
    }

    out.key = key;
    out.kind = ui::PropertyGridItemKind::Property;
    switch (row->kind) {
    case RowKind::Group:
        out.kind =
            row->isRoot ? ui::PropertyGridItemKind::Category : ui::PropertyGridItemKind::Group;
        out.persistId = GroupId;
        out.internalName = row->label.View();
        out.displayName =
            row->label.IsEmpty() ? Text(ParametersText) : Text::FromValue(row->label.View());
        if (row->isRoot && row->target.part == AnimationGraphPreviewPart::Outer) {
            const Text graph = out.displayName.text.Clone();
            out.displayName = OuterGraphText.Format({{"Graph", graph}});
        }

        break;
    case RowKind::Parameter:
        out.persistId = ParameterId;
        out.internalName = row->label.View();
        out.displayName = Text::FromValue(row->label.View());
        out.toolTip = row->toolTip.Clone();
        if (row->target.isPin) {
            out.toolTipNote = &pinNote_;
        } else if (args_.preview && args_.preview->IsFollowing()) {
            out.toolTipNote = &followNote_;
        }

        out.valueWidth = WidthOf(row->target.type);
        out.readOnly = !CanWrite(row->target);
        out.differsFromDefault = CanWrite(row->target) && IsGiven(row->target);
        break;
    case RowKind::Unreadable:
        out.persistId = UnreadableId;
        // Messages에는 이 그래프를 컴파일한 것만 있다.
        out.displayName =
            row->layer.isChosen || row->target.part == AnimationGraphPreviewPart::Outer
                ? UnreadableChoiceText
                : UnreadableText;
        out.readOnly = true;
        break;
    case RowKind::Layer: {
        const bool isFollowing = args_.preview && args_.preview->IsFollowing();
        out.persistId = LayerId;
        out.displayName = LayerText;
        out.toolTip = LayerToolTip;
        if (isFollowing) {
            out.toolTipNote = &followNote_;
        } else if (row->layer.isAroundOwn) {
            out.toolTipNote = &aroundNote_;
        }

        out.valueWidth = ui::PropertyGridAssetValueWidth;
        out.readOnly = !args_.preview || isFollowing || row->layer.isAroundOwn;
        out.differsFromDefault = !out.readOnly && row->layer.isChosen;
        if (args_.preview && !isFollowing) {
            out.nameWarning = args_.preview->LayerIssue(row->layer.place, row->layer.part);
        }

        break;
    }
    case RowKind::RequestGroup:
        out.kind = ui::PropertyGridItemKind::Category;
        out.persistId = RequestGroupId;
        out.displayName = RequestGroupText;
        break;
    case RowKind::RequestName:
        out.persistId = RequestNameId;
        out.displayName = RequestNameText;
        out.toolTip = RequestNameToolTip;
        out.valueWidth = ui::PropertyGridTextValueWidth;
        break;
    case RowKind::RequestLifetime:
        out.persistId = RequestLifetimeId;
        out.displayName = RequestLifetimeText;
        out.toolTip = RequestLifetimeToolTip;
        out.valueWidth = ui::PropertyGridNumericValueWidth;
        out.differsFromDefault = requestLifetime_ != DefaultLifetime();
        break;
    }

    return true;
}

void AnimationGraphPreviewRows::OnResetToDefault(uint64 key) noexcept {
    const Row* const row = FindRow(key);
    if (row == nullptr || !args_.preview) {
        return;
    }

    if (row->kind == RowKind::Parameter && CanWrite(row->target)) {
        args_.preview->ResetValue(row->target.scope, row->target.name, row->target.type,
                                  row->target.part);
    } else if (row->kind == RowKind::Layer && !args_.preview->IsFollowing()) {
        args_.preview->ChooseLayer(row->layer.place, {}, row->layer.part);
    } else if (row->kind == RowKind::RequestLifetime) {
        requestLifetime_ = animation_graph_preview_rows::DefaultLifetime();
        ++requestRevision_;
    }
}

bool AnimationGraphPreviewRows::InitialExpansion(const ui::PropertyGridItem& item, bool advanced,
                                                 bool defaultExpanded) const noexcept {
    (void)advanced;
    // 부르는 노드의 것은 접어 둔다.
    const Row* const row = FindRow(item.key);
    const bool isCall = row != nullptr && row->kind == RowKind::Group &&
                        row->target.scope != AnimationGraphPreviewValues::MainScope;
    return !isCall && defaultExpanded;
}

// --- 값 ---

bool AnimationGraphPreviewRows::CanWrite(const Target& target) const noexcept {
    return !target.isPin && args_.preview && !args_.preview->IsFollowing();
}

Delegate<bool()> AnimationGraphPreviewRows::AskCanWrite(const SharedPtr<Cell>& cell) noexcept {
    return Delegate<bool()>::CreateLambda([weak = WeakFromThis(), cell]() noexcept {
        const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock();
        return self && self->CanWrite(cell->target);
    });
}

bool AnimationGraphPreviewRows::IsGiven(const Target& target) const noexcept {
    const AnimationGraphPreviewValues* const values =
        args_.preview ? args_.preview->FindValues(target.part) : nullptr;
    return values != nullptr && values->Find(target.name, target.type, target.scope) != nullptr;
}

Optional<AnimationGraphValue> AnimationGraphPreviewRows::Read(const Target& target) const noexcept {
    if (!args_.preview) {
        return {};
    }

    if (target.isPin || args_.preview->IsFollowing()) {
        return args_.preview->PlayedValue(target.path, target.name, target.type, target.part);
    }

    const AnimationGraphPreviewValues* const values = args_.preview->FindValues(target.part);
    const AnimationGraphPreviewTree* const tree = args_.preview->FindTree(target.part);
    if (values == nullptr || tree == nullptr) {
        return {};
    }

    if (const AnimationGraphValue* const given =
            values->Find(target.name, target.type, target.scope)) {
        return *given;
    }

    const AnimationGraphPreviewParameter* const declared =
        tree->Find(target.scope, target.name, target.type);
    return declared != nullptr ? Optional<AnimationGraphValue>(declared->defaultValue)
                               : Optional<AnimationGraphValue>();
}

bool AnimationGraphPreviewRows::IsDeclared(const Target& target) const noexcept {
    const AnimationGraphPreviewTree* const tree =
        args_.preview ? args_.preview->FindTree(target.part) : nullptr;
    return tree != nullptr && tree->Find(target.scope, target.name, target.type) != nullptr;
}

void AnimationGraphPreviewRows::WriteAxis(const Target& target, uint32 axis,
                                          double value) noexcept {
    const Optional<AnimationGraphValue> now = Read(target);
    if (!now || !IsDeclared(target) || !CanWrite(target)) {
        return;
    }

    AnimationGraphValue next = *now;
    if (target.type == AnimationValueType::Int) {
        next.intValue = static_cast<int32>(value);
    } else {
        float* const axes[] = {&next.x, &next.y, &next.z};
        *axes[axis] = static_cast<float>(value);
    }

    args_.preview->GiveValue(target.scope, target.name, target.type, next, target.part);
}

void AnimationGraphPreviewRows::WriteBool(const Target& target, bool value) noexcept {
    if (IsDeclared(target) && CanWrite(target)) {
        AnimationGraphValue next;
        next.boolValue = value;
        args_.preview->GiveValue(target.scope, target.name, target.type, next, target.part);
    }
}

void AnimationGraphPreviewRows::WriteName(const Target& target, StringView text) noexcept {
    if (IsDeclared(target) && CanWrite(target)) {
        args_.preview->GiveNameValue(target.scope, target.name, text.TrimAscii(), target.part);
    }
}

Result<void> AnimationGraphPreviewRows::ReadNameText(const Target& target,
                                                     String& out) const noexcept {
    if (args_.preview->IsFollowing()) {
        return args_.preview->PlayedNameText(target.path, target.name, out, target.part);
    }

    const Optional<AnimationGraphValue> value = Read(target);
    if (!value) {
        return Result<void>::Success();
    }

    auto name = args_.names->Acquire(value->name);
    return name ? out.TryAssign(name.Value().View()) : Result<void>::Failure(name.Error());
}

void AnimationGraphPreviewRows::Drag(const SharedPtr<Cell>& cell, AnimationCellDrag step) noexcept {
    if (step == AnimationCellDrag::Began) {
        cell->wasGiven = IsGiven(cell->target);
        dragged_ = WeakPtr<Cell>(cell);
        return;
    }

    dragged_ = {};
    // 준 적이 없던 값이면 취소한 뒤에도 기본값을 따라간다. 끄는 동안 다른 캐릭터를 따라 하기
    // 시작했어도 이 창의 값은 되돌린다.
    if (step == AnimationCellDrag::Canceled && !cell->wasGiven && !cell->target.isPin &&
        args_.preview) {
        args_.preview->ResetValue(cell->target.scope, cell->target.name, cell->target.type,
                                  cell->target.part);
    }
}

// --- 전이 요청 ---

bool AnimationGraphPreviewRows::CanRequest() const noexcept {
    return args_.preview && args_.preview->CanRequestTransition() &&
           !RequestName().TrimAscii().IsEmpty();
}

StringView AnimationGraphPreviewRows::RequestName() const noexcept {
    const SharedPtr<ui::SuggestionTextBox> box = requestBox_.Lock();
    return box ? box->GetText() : requestName_.View();
}

void AnimationGraphPreviewRows::SetRequestName(StringView text) noexcept {
    if (text == requestName_.View()) {
        return;
    }

    if (auto kept = requestName_.TryAssign(text); !kept) {
        Log::Warning(LogEditorAnimation,
                     "The name of the transition request could not be kept ({Error})",
                     ErrorCodeName(kept.Error()));
    }

    ++requestRevision_;
}

void AnimationGraphPreviewRows::SuggestNames(StringView typed, Array<String>& out) const noexcept {
    if (!args_.preview) {
        return;
    }

    for (const String& name : args_.preview->Tree().TransitionNames()) {
        if (!name.View().Contains(typed)) {
            continue;
        }

        String copy(allocator_);
        auto added = copy.TryAssign(name.View());
        if (added) {
            added = out.TryPushBack(Move(copy));
        }

        if (!added) {
            Log::Warning(LogEditorAnimation,
                         "The names of the transition requests could not be listed ({Error})",
                         ErrorCodeName(added.Error()));
            return;
        }
    }
}

void AnimationGraphPreviewRows::Request() noexcept {
    if (CanRequest()) {
        args_.preview->RequestTransition(RequestName().TrimAscii(), requestLifetime_);
    }
}

SharedPtr<ui::SuggestionTextBox> AnimationGraphPreviewRows::RequestNameBox() const noexcept {
    return requestBox_.Lock();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
