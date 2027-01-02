#include <SkeletonView/SkeletonBonePicker.h>

#include "SkeletonViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonBonePickerRow.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonModelSource.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_bone_picker_file {

namespace {

constexpr TextLiteral SearchHint = Loc("SkeletonTree.BonePicker.Search", "Search...");

// UE SBoneTreeMenu의 크기와 여백이다.
constexpr Vec2 PickerSize{300.0f, 512.0f};
constexpr float PickerPadding = 6.0f;
constexpr float PartGap = 4.0f;
constexpr float LineThickness = 1.0f;

void WarnPicker(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogSkeletonView, "The bone picker could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace skeleton_bone_picker_file

using namespace skeleton_bone_picker_file;

SkeletonBonePicker::SkeletonBonePicker(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), filter_(allocator), keys_(allocator),
      searchText_(allocator) {
}

SkeletonBonePicker::~SkeletonBonePicker() noexcept {
    if (args_.source) {
        (void)args_.source->OnModelChanged().RemoveAll(this);
    }

    if (tree_) {
        tree_->SetOnItemClicked({});
    }
}

Result<void> SkeletonBonePicker::Initialize(Args&& args) noexcept {
    if (column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.source || !args.shaper || args.title.IsEmpty() || !args.onPicked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    auto ready = BuildParts(*column.Value());
    if (ready) {
        ready = TryAddChild(column.Value());
    }

    if (!ready) {
        return ready;
    }

    if (auto heard = args_.source->OnModelChanged().TryAddRaw(this, &SkeletonBonePicker::Sync);
        !heard) {
        return Result<void>::Failure(heard.Error());
    }

    column_ = Move(column.Value());
    Sync();
    return Result<void>::Success();
}

Result<void> SkeletonBonePicker::BuildParts(ui::StackPanel& column) noexcept {
    auto title = ui::MakeStyledLabel(allocator_, args_.shaper, args_.title,
                                     {.typeface = ui::Typeface::Bold, .size = ui::NormalFontSize});
    auto line = SharedPtr<ui::Separator>::TryMake(allocator_, allocator_);
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, args_.shaper, args_.platform);
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!title || !line || !search || !tree) {
        return Result<void>::Failure(!title    ? title.Error()
                                     : !line   ? line.Error()
                                     : !search ? search.Error()
                                               : tree.Error());
    }

    search_ = Move(search.Value());
    tree_ = Move(tree.Value());
    tree_->SetSelectionMode(ui::ListSelectionMode::Single);
    tree_->SetOnItemClicked(Delegate<void(uint64)>::CreateRaw(this, &SkeletonBonePicker::Pick));
    auto ready = tree_->SetRowHeight(SkeletonBonePickerRowHeight);
    if (ready) {
        ready = line.Value()->SetThickness(LineThickness);
    }

    if (ready) {
        ready = search_->Initialize({.hint = Text(SearchHint),
                                     .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                         [this](StringView text) noexcept {
                                             WarnPicker(SetSearchText(text), "search the bones");
                                         })});
    }

    if (ready) {
        ready = column.TryAddSlot(title.Value(), {.after = PartGap});
    }

    if (ready) {
        ready = column.TryAddSlot(line.Value(), {.after = PartGap});
    }

    if (ready) {
        ready = column.TryAddSlot(search_, {.after = PartGap});
    }

    return ready ? column.TryAddSlot(tree_, {.rule = ui::StackSizeRule::Fill}) : Move(ready);
}

// ---- 거르기 ----

Result<void> SkeletonBonePicker::SetSearchText(StringView text) noexcept {
    String next(allocator_);
    if (auto copied = next.TryAssign(text); !copied) {
        return copied;
    }

    searchText_ = Move(next);
    Sync();
    return Result<void>::Success();
}

Result<void> SkeletonBonePicker::Collect() noexcept {
    const SkeletonModel& model = args_.source->Model();
    if (auto assigned = keys_.Assign(model); !assigned) {
        return assigned;
    }

    return filter_.Apply(model, {.text = searchText_.View(),
                                 .sockets = SkeletonSocketFilter::None,
                                 .flatten = true,
                                 .hideParents = true,
                                 .skeletonBonesOnly = !args_.showsMeshOnlyBones,
                                 .bonesOnly = true});
}

void SkeletonBonePicker::Sync() noexcept {
    auto collected = Collect();
    if (!collected) {
        // 옛 모델의 번호로 행을 찾지 않게 비운다.
        (void)filter_.Apply(SkeletonModel(allocator_), {});
    }

    WarnPicker(collected, "read the bones");
    WarnPicker(tree_->ExpandAll(), "expand the bones");
    tree_->Refresh();
}

void SkeletonBonePicker::Pick(uint64 key) noexcept {
    const uint32 item = keys_.ItemOf(key);
    if (item == NoSkeletonItem) {
        return;
    }

    // 받는 쪽이 메뉴를 닫으면 이 판이 없어진다. 부른 뒤에는 아무것도 만지지 않는다.
    const Name bone = args_.source->Model().Items()[item].ref.name;
    const Delegate<void(Name)> picked = Move(args_.onPicked);
    picked.ExecuteIfBound(bone);
}

ui::KeyReply SkeletonBonePicker::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 목록이 초점을 가진 채 위로 넘긴 키다.
    const bool enter =
        key.input.key == input::Key::Enter || key.input.key == input::Key::NumpadEnter;
    if (tree_ && key.input.type == input::InputEventType::KeyDown && !key.input.repeat && enter) {
        if (const Optional<uint64> selected = tree_->SelectedKey(); selected.HasValue()) {
            Pick(selected.Value());
            return ui::KeyReply::Handled();
        }
    }

    return Element::OnKeyEvent(key);
}

// ---- 행 ----

uint32 SkeletonBonePicker::RootCount() const noexcept {
    return static_cast<uint32>(filter_.Roots().Size());
}

uint64 SkeletonBonePicker::RootKey(uint32 index) const noexcept {
    return keys_.KeyOf(filter_.Roots()[index]);
}

uint32 SkeletonBonePicker::ChildCount(uint64 parent) const noexcept {
    const uint32 item = keys_.ItemOf(parent);
    return item != NoSkeletonItem ? static_cast<uint32>(filter_.ChildrenOf(item).Size()) : 0;
}

uint64 SkeletonBonePicker::ChildKey(uint64 parent, uint32 index) const noexcept {
    return keys_.KeyOf(filter_.ChildrenOf(keys_.ItemOf(parent))[index]);
}

Result<SharedPtr<ui::Element>> SkeletonBonePicker::CreateRow(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<SkeletonBonePickerRow>::TryMake(allocator, allocator);
    if (!row) {
        return ElementResult::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? ElementResult::Success(Move(row.Value()))
                 : ElementResult::Failure(ready.Error());
}

Result<void> SkeletonBonePicker::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const uint32 bone = keys_.ItemOf(item.key);
    if (bone == NoSkeletonItem) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return static_cast<SkeletonBonePickerRow&>(row).Bind(item, args_.source->Model().TextOf(bone),
                                                         searchText_.View(), args_.shaper);
}

SkeletonBonePickerRow* SkeletonBonePicker::FindRow(StringView name) const noexcept {
    for (usize index = 0; tree_ && index < tree_->RowCount(); ++index) {
        auto* const row = ui::ElementCast<SkeletonBonePickerRow>(tree_->ChildAt(index));
        const uint32 item = row != nullptr ? keys_.ItemOf(row->Item().key) : NoSkeletonItem;
        if (item != NoSkeletonItem && args_.source->Model().TextOf(item) == name) {
            return row;
        }
    }

    return nullptr;
}

ui::SearchBox* SkeletonBonePicker::Search() const noexcept {
    return search_.Get();
}

ui::TreeView* SkeletonBonePicker::List() const noexcept {
    return tree_.Get();
}

// ---- 배치와 초점 ----

void SkeletonBonePicker::RequestFocus() noexcept {
    ui::Application* const app = ui::Application::Find(*this);
    if (focusRequested_ || app == nullptr) {
        return;
    }

    // 배치하는 동안에는 초점을 옮길 수 없으므로 다음 프레임에 옮긴다.
    focusRequested_ = true;
    auto timer = app->StartFrameTimer(
        search_, Delegate<void(double)>::CreateLambda([this](double) noexcept { FocusSearch(); }));
    if (!timer) {
        WarnPicker(Result<void>::Failure(timer.Error()), "move the focus to its search box");
        return;
    }

    focusTimer_ = Move(timer.Value());
}

void SkeletonBonePicker::FocusSearch() noexcept {
    // 한 번만 돈다(Application이 실행 중인 타이머를 쥔다).
    focusTimer_.Reset();
    if (ui::Application* const app = ui::Application::Find(*this); app != nullptr) {
        WarnPicker(app->SetFocus(app->LastInputUser(), *search_),
                   "move the focus to its search box");
    }
}

Vec2 SkeletonBonePicker::ComputeDesiredSize(float) const noexcept {
    return PickerSize + Vec2{PickerPadding, PickerPadding} * 2.0f;
}

Result<void> SkeletonBonePicker::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!column_) {
        return Result<void>::Success();
    }

    RequestFocus();
    // 창이 좁으면 메뉴 자리가 여백보다 작을 수 있다. 음수 크기는 창 전체의 배치를 실패시킨다.
    const Vec2 inner{math::Max(0.0f, geometry.size.x - PickerPadding * 2.0f),
                     math::Max(0.0f, geometry.size.y - PickerPadding * 2.0f)};
    return column_->ArrangeIfNeeded(
        geometry.MakeChild(inner, {1, 0, 0, 1, PickerPadding, PickerPadding}, {}, {}));
}

} // namespace rocks::editor
