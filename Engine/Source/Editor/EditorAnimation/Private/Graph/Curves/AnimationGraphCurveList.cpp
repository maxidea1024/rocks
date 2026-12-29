#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphCurveList.h"

#include "../../EditorAnimationLog.h"
#include "../Preview/AnimationGraphPreview.h"
#include "../Preview/AnimationGraphPreviewCurves.h"
#include "AnimationGraphCurve.h"
#include "AnimationGraphCurveRow.h"
#include "AnimationGraphCurveState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/HeaderColumnArgs.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_graph_curve_list {

constexpr TextLiteral NameColumnText = Loc("AnimationGraphEditor.Curves.Column.Name", "Curve Name");
constexpr TextLiteral TypeColumnText = Loc("AnimationGraphEditor.Curves.Column.Type", "Type");
constexpr TextLiteral TypeColumnToolTip =
    Loc("AnimationGraphEditor.Curves.Column.TypeToolTip",
        "What the curve drives: a morph target, a material, or both.");
constexpr TextLiteral WeightColumnText = Loc("AnimationGraphEditor.Curves.Column.Weight", "Weight");
constexpr TextLiteral WeightColumnToolTip =
    Loc("AnimationGraphEditor.Curves.Column.WeightToolTip", "The current weight of the curve.");
constexpr TextLiteral OverrideColumnToolTip =
    Loc("AnimationGraphEditor.Curves.Column.OverrideToolTip",
        "Whether this window sets the weight of the curve.");
constexpr TextLiteral EmptyText =
    Loc("AnimationGraphEditor.Curves.Empty", "No curves match the search and filters");

// 아이콘 둘이 들어가는 폭과 체크 상자의 폭이다(UE).
constexpr float TypeColumnWidth = 48.0f;
constexpr float OverrideColumnWidth = 24.0f;

void WarnList(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorAnimation, "The curve list could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace animation_graph_curve_list

AnimationGraphCurveList::AnimationGraphCurveList(Allocator& allocator,
                                                 AnimationGraphCurveState& state,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 const ui::Platform& platform) noexcept
    : ui::Element(allocator), allocator_(allocator), state_(state), shaper_(shaper),
      platform_(platform), searchText_(allocator), shown_(allocator), changed_(allocator) {
}

AnimationGraphCurveList::~AnimationGraphCurveList() noexcept {
    if (header_) {
        header_->SetOnColumnsChanged({});
    }
}

Result<void> AnimationGraphCurveList::Initialize() noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    Result<void> ready = BuildHeader();
    ready = ready ? list.Value()->SetRowHeight(AnimationGraphCurveRowHeight) : Move(ready);
    ready = ready ? TryAddChild(list.Value()) : Move(ready);
    ready = ready ? BuildEmptyLabel() : Move(ready);
    if (ready) {
        list_ = Move(list.Value());
        // 스크롤 막대의 칸만큼 머리글 줄의 오른쪽을 비운다.
        list_->SetHeaderRow(header_);
        list_->SetSelectionMode(ui::ListSelectionMode::Multi);
    }

    return ready;
}

Result<void> AnimationGraphCurveList::BuildHeader() noexcept {
    using namespace animation_graph_curve_list;
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    // AnimationGraphCurve…Column의 차례다.
    const ui::HeaderColumnArgs columns[] = {
        {.id = "Name", .label = Text(NameColumnText), .sortable = false, .hideable = false},
        {.id = "Type",
         .label = Text(TypeColumnText),
         .toolTip = Text(TypeColumnToolTip),
         .sizing = ui::HeaderColumnSizing::Fixed,
         .width = TypeColumnWidth,
         .sortable = false,
         .hideable = false},
        {.id = "Weight",
         .label = Text(WeightColumnText),
         .toolTip = Text(WeightColumnToolTip),
         .sortable = false,
         .hideable = false},
        {.id = "Override",
         .toolTip = Text(OverrideColumnToolTip),
         .sizing = ui::HeaderColumnSizing::Fixed,
         .width = OverrideColumnWidth,
         .sortable = false,
         .hideable = false},
    };
    Result<void> ready = header.Value()->Initialize(ui::NormalFontSize);
    for (const ui::HeaderColumnArgs& column : columns) {
        if (ready) {
            const auto added = header.Value()->AddColumn(column);
            ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    ready = ready ? TryAddChild(header.Value()) : Move(ready);
    if (ready) {
        header_ = Move(header.Value());
        header_->SetOnColumnsChanged(Delegate<void()>::CreateLambda([this]() noexcept {
            ForEachRow([](AnimationGraphCurveRow& row) noexcept { row.InvalidateArrangement(); });
        }));
    }

    return ready;
}

Result<void> AnimationGraphCurveList::BuildEmptyLabel() noexcept {
    auto label = ui::MakePlainLabel(
        allocator_, shaper_, Text(animation_graph_curve_list::EmptyText), ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    Result<void> ready =
        ui::EnableEllipsis(*label.Value(), allocator_, shaper_, ui::NormalFontSize);
    ready = ready ? TryAddChild(label.Value()) : Move(ready);
    if (ready) {
        empty_ = Move(label.Value());
        empty_->SetVisibility(ui::Visibility::HitTestInvisible);
    }

    return ready;
}

// --- 보일 커브 ---

bool AnimationGraphCurveList::Shows(const AnimationGraphCurve& curve) const noexcept {
    // 노드의 커브를 보일 때는 덮은 것도 노드가 내야 Active다(28.7절).
    const bool isActive = curve.isActive || (curve.isOverridden && !state_.IsShowingPose());
    return (!HasFilter(AnimationGraphCurveFilter::Active) || isActive) &&
           (!HasFilter(AnimationGraphCurveFilter::MorphTarget) || curve.isMorphTarget) &&
           (!HasFilter(AnimationGraphCurveFilter::Material) || curve.isMaterial) &&
           (searchText_.IsEmpty() || curve.text.View().Contains(searchText_.View()));
}

Result<void> AnimationGraphCurveList::CollectShown(Array<Shown>& out) const noexcept {
    if (auto reserved = out.TryReserve(state_.Curves().Size()); !reserved) {
        return reserved;
    }

    for (const AnimationGraphCurve& curve : state_.Curves()) {
        if (Shows(curve)) {
            (void)out.TryPushBack({.key = curve.key, .curve = curve.name});
        }
    }

    return Result<void>::Success();
}

void AnimationGraphCurveList::Sync() noexcept {
    using namespace animation_graph_curve_list;
    if (!list_) {
        return;
    }

    Array<Shown> next(allocator_);
    if (auto collected = CollectShown(next); !collected) {
        WarnList(collected, "read the curves");
        return;
    }

    bool isSame = next.Size() == shown_.Size();
    for (usize index = 0; isSame && index < next.Size(); ++index) {
        isSame = next[index].key == shown_[index].key;
    }

    shown_ = Move(next);
    if (!isSame) {
        // 같은 커브의 행은 남는다. 끌거나 치는 중인 칸이 이어진다.
        list_->RefreshItems();
        empty_->SetVisibility(shown_.IsEmpty() ? ui::Visibility::HitTestInvisible
                                               : ui::Visibility::Collapsed);
        InvalidateLayout();
    }

    const bool isRebuilt = listed_ != state_.ListRevision();
    listed_ = state_.ListRevision();
    ForEachRow([this, isRebuilt](AnimationGraphCurveRow& row) noexcept {
        // 사라진 커브의 행은 목록이 다음 배치에 거둔다.
        if (CurveOf(row.Item().key) != nullptr) {
            WarnList(isRebuilt ? row.Bind(row.Item()) : row.SyncValue(), "show a curve");
        }
    });
}

Result<void> AnimationGraphCurveList::SetSearchText(StringView text) noexcept {
    String next(allocator_);
    if (auto copied = next.TryAssign(text.TrimAscii()); !copied) {
        return copied;
    }

    searchText_ = Move(next);
    Sync();
    return Result<void>::Success();
}

void AnimationGraphCurveList::SetFilter(AnimationGraphCurveFilter filter, bool isOn) noexcept {
    bool& current = filters_[static_cast<usize>(filter)];
    if (current != isOn) {
        current = isOn;
        Sync();
    }
}

template <class Fn>
void AnimationGraphCurveList::ForEachRow(Fn&& fn) const noexcept {
    for (usize index = 0; list_ && index < list_->RowCount(); ++index) {
        if (auto* const row = ui::ElementCast<AnimationGraphCurveRow>(list_->ChildAt(index))) {
            fn(*row);
        }
    }
}

const AnimationGraphCurve* AnimationGraphCurveList::CurveOf(uint64 key) const noexcept {
    const Optional<uint32> index = FindRootIndex(key);
    return index ? state_.Find(shown_[*index].curve) : nullptr;
}

AnimationGraphCurveRow* AnimationGraphCurveList::FindRow(Name curve) const noexcept {
    AnimationGraphCurveRow* found = nullptr;
    ForEachRow([&](AnimationGraphCurveRow& row) noexcept {
        if (row.Curve() == curve) {
            found = &row;
        }
    });
    return found;
}

// --- 값 덮기 ---

bool AnimationGraphCurveList::CanOverride() const noexcept {
    return state_.CanOverride();
}

Result<void> AnimationGraphCurveList::CollectChanged(Name curve, Array<Changed>& out) noexcept {
    const AnimationGraphPreview* const preview = state_.Preview();
    const AnimationGraphCurve* const target = state_.Find(curve);
    if (preview == nullptr || target == nullptr) {
        return Result<void>::Success();
    }

    // 고르지 않은 줄의 칸을 만지면 그 줄이 고른 줄이 된다(UE).
    if (!list_->IsSelected(target->key) && FindRootIndex(target->key)) {
        list_->ClearSelection();
        if (auto picked = list_->SetItemSelection(target->key, true); !picked) {
            return picked;
        }
    }

    for (const Shown& shown : shown_) {
        if (!list_->IsSelected(shown.key)) {
            continue;
        }

        if (auto added = out.TryPushBack(
                {.curve = shown.curve, .before = preview->Curves().Find(shown.curve)});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void AnimationGraphCurveList::BeginWeight(Name curve) noexcept {
    changed_.Clear();
    if (auto collected = CollectChanged(curve, changed_); !collected) {
        changed_.Clear();
        animation_graph_curve_list::WarnList(collected, "change the weights");
    }
}

void AnimationGraphCurveList::ChangeWeight(float value) noexcept {
    AnimationGraphPreview* const preview = state_.Preview();
    for (const Changed& item : changed_) {
        if (preview != nullptr) {
            preview->OverrideCurve(item.curve, value);
        }
    }
}

void AnimationGraphCurveList::RevertWeight() noexcept {
    AnimationGraphPreview* const preview = state_.Preview();
    if (preview == nullptr) {
        return;
    }

    for (const Changed& item : changed_) {
        if (item.before) {
            preview->OverrideCurve(item.curve, *item.before);
        } else {
            preview->ReleaseCurve(item.curve);
        }
    }
}

void AnimationGraphCurveList::EndWeight() noexcept {
    changed_.Clear();
}

void AnimationGraphCurveList::SetOverridden(Name curve, bool isOverridden) noexcept {
    AnimationGraphPreview* const preview = state_.Preview();
    const AnimationGraphCurve* const shown = state_.Find(curve);
    if (preview == nullptr || shown == nullptr) {
        return;
    }

    if (!isOverridden) {
        preview->ReleaseCurve(curve);
    } else if (!shown->isOverridden) {
        preview->OverrideCurve(curve, shown->value);
    }
}

// --- 배치 ---

Vec2 AnimationGraphCurveList::ComputeDesiredSize(float) const noexcept {
    // 남는 자리를 채우고 안에서 스크롤한다.
    return {};
}

Result<void> AnimationGraphCurveList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    // 열의 자리는 머리글 줄을 놓은 뒤에 정해지므로 행보다 먼저 놓는다.
    const float top = math::Min(header_->GetDesiredSize().y, geometry.size.y);
    const Vec2 rest{geometry.size.x, geometry.size.y - top};
    Result<void> placed = header_->ArrangeIfNeeded(
        geometry.MakeChild({geometry.size.x, top}, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (placed) {
        placed = list_->ArrangeIfNeeded(geometry.MakeChild(rest, {1, 0, 0, 1, 0, top}, {}, {}));
    }

    if (!placed || empty_->GetVisibility() == ui::Visibility::Collapsed) {
        return placed;
    }

    const Vec2 wanted = empty_->GetDesiredSize();
    const Vec2 size{math::Min(wanted.x, rest.x), math::Min(wanted.y, rest.y)};
    return empty_->ArrangeIfNeeded(geometry.MakeChild(
        size, {1, 0, 0, 1, (rest.x - size.x) * 0.5f, top + (rest.y - size.y) * 0.5f}, {}, {}));
}

// --- 행 소스 ---

uint32 AnimationGraphCurveList::RootCount() const noexcept {
    return static_cast<uint32>(shown_.Size());
}

uint64 AnimationGraphCurveList::RootKey(uint32 index) const noexcept {
    return shown_[index].key;
}

Optional<uint32> AnimationGraphCurveList::FindRootIndex(uint64 key) const noexcept {
    for (uint32 index = 0; index < shown_.Size(); ++index) {
        if (shown_[index].key == key) {
            return index;
        }
    }

    return {};
}

Result<SharedPtr<ui::Element>> AnimationGraphCurveList::CreateRow(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<AnimationGraphCurveRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Made::Failure(row.Error());
    }

    const Result<void> ready = row.Value()->Initialize();
    return ready ? Made::Success(Move(row.Value())) : Made::Failure(ready.Error());
}

Result<void> AnimationGraphCurveList::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<AnimationGraphCurveRow&>(row).Bind(item);
}

ui::HeaderRow* AnimationGraphCurveList::Header() const noexcept {
    return header_.Get();
}

ui::ListView* AnimationGraphCurveList::List() const noexcept {
    return list_.Get();
}

ui::TextLabel* AnimationGraphCurveList::EmptyLabel() const noexcept {
    return empty_.Get();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
