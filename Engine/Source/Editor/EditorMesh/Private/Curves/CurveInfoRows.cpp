#include "CurveInfoRows.h"

#include "../EditorMeshLog.h"
#include "../Skeleton/SkeletonBonePicker.h"
#include "../Skeleton/SkeletonState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace curve_info_rows_file {

namespace {

constexpr TextLiteral MultipleValuesText =
    Loc("AnimCurves.Details.MultipleValues", "Multiple Values");
constexpr TextLiteral CategoryText = Loc("AnimCurves.Details.Category", "Curve");
constexpr TextLiteral NoneText = Invariant("None");
constexpr TextLiteral PickBoneText = Loc("AnimCurves.Details.PickBone", "Select...");
constexpr TextLiteral BoneToolTip =
    Loc("AnimCurves.Details.BoneToolTip", "Bone: {Bone}\n\nClick to choose a different bone");

struct FieldText {
    StringView name;
    StringView persistId;
    TextLiteral label;
    TextLiteral toolTip;
};

// CurveInfoField의 차례다.
constexpr FieldText Fields[CurveInfoFieldCount] = {
    {"name", "Curve/name", Loc("AnimCurves.Details.Name", "Curve Name"),
     Loc("AnimCurves.Details.NameToolTip", "The name of the curve.")},
    {"linkedBones", "Curve/linkedBones", Loc("AnimCurves.Details.Bones", "Connected Bones"),
     Loc("AnimCurves.Details.BonesToolTip", "The bones linked to this curve.")},
    {"maxLod", "Curve/maxLod", Loc("AnimCurves.Details.MaxLod", "Max LOD"),
     Loc("AnimCurves.Details.MaxLodToolTip",
         "Max (Lowest) LOD to evaluate the curve.\nSince LOD goes from 0 to a high number, we "
         "call it Max.\nFor example, if you have 3 LODs (0, 1, 2), and if you want this to work "
         "until LOD 1, type 1.\nThen the curve will be evaluated until LOD 1, but not for LOD "
         "2.\nThe default value is 255.")},
};

constexpr uint64 CategoryKey = 1;
constexpr uint64 FirstFieldKey = 2;
constexpr uint64 FirstBoneKey = 16;
constexpr StringView CategoryId = "Curve";
constexpr StringView BoneId = "Curve/linkedBones/bone";
constexpr uint8 DefaultMaxLod = 255;

Optional<CurveInfoField> FieldOf(uint64 key) noexcept {
    return key >= FirstFieldKey && key < FirstFieldKey + CurveInfoFieldCount
               ? Optional<CurveInfoField>(static_cast<CurveInfoField>(key - FirstFieldKey))
               : Optional<CurveInfoField>();
}

uint32 BoneIndexOf(uint64 key) noexcept {
    return static_cast<uint32>(key - FirstBoneKey);
}

// 대소문자만 다른 이름도 보이는 글이 다르다.
bool IsSameShown(Name left, Name right) noexcept {
    return left == right && left.displayId == right.displayId;
}

bool IsSameShown(const Optional<Name>& left, const Optional<Name>& right) noexcept {
    return left.HasValue() == right.HasValue() &&
           (!left.HasValue() || IsSameShown(left.Value(), right.Value()));
}

template <class Item>
bool IsSameList(Span<const Item> left, Span<const Item> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = IsSameShown(left[index], right[index]);
    }

    return same;
}

void WarnRows(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The curve details could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace curve_info_rows_file

using namespace curve_info_rows_file;

CurveInfoRows::CurveInfoRows(Allocator& allocator, Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)), bones_(allocator), boneButtons_(allocator) {
}

CurveInfoRows::~CurveInfoRows() noexcept = default;

void CurveInfoRows::Release() noexcept {
    args_ = {};
}

uint64 CurveInfoRows::KeyOf(CurveInfoField field) noexcept {
    return FirstFieldKey + static_cast<uint64>(field);
}

uint64 CurveInfoRows::BoneKey(uint32 index) noexcept {
    return FirstBoneKey + index;
}

Span<const Name> CurveInfoRows::Curves() const noexcept {
    if (!curves_) {
        return {};
    }

    const Array<Name>& curves = *curves_;
    return curves.View();
}

bool CurveInfoRows::CanEdit() const noexcept {
    return args_.edits && args_.edits->CanEdit();
}

// ---- 커브와 값 ----

Result<void> CurveInfoRows::Collect(Array<Name>& curves, Array<SharedBone>& bones,
                                    bool& countsDiffer) const noexcept {
    for (const Name name : args_.state->Selected()) {
        const CurveInfoItem* const curve = args_.state->Find(name);
        if (curve == nullptr) {
            continue;
        }

        const Array<Name>& linked = curve->info.linkedBones;
        const bool first = curves.IsEmpty();
        if (auto added = curves.TryPushBack(curve->info.name); !added) {
            return added;
        }

        countsDiffer = countsDiffer || (!first && linked.Size() != bones.Size());
        for (usize index = 0; index < linked.Size() && !countsDiffer; ++index) {
            if (first) {
                if (auto added = bones.TryPushBack(linked[index]); !added) {
                    return added;
                }
            } else if (bones[index].HasValue() &&
                       !IsSameShown(bones[index].Value(), linked[index])) {
                bones[index] = SharedBone();
            }
        }
    }

    if (countsDiffer) {
        bones.Clear();
    }

    return Result<void>::Success();
}

bool CurveInfoRows::Sync() noexcept {
    if (!args_.state) {
        return false;
    }

    auto next = CurveList::TryMake(allocator_, allocator_);
    Array<SharedBone> bones(allocator_);
    bool countsDiffer = false;
    auto collected =
        next ? Collect(*next.Value(), bones, countsDiffer) : Result<void>::Failure(next.Error());
    if (!collected) {
        WarnRows(collected, "read the selected curves");
        const bool shown = !Curves().IsEmpty();
        curves_ = {};
        bones_.Clear();
        countsDiffer_ = false;
        return shown;
    }

    const Array<Name>& nextCurves = *next.Value();
    const Array<SharedBone>& nextBones = bones;
    const Array<SharedBone>& shownBones = bones_;
    if (countsDiffer == countsDiffer_ && IsSameList(Curves(), nextCurves.View()) &&
        IsSameList(shownBones.View(), nextBones.View())) {
        return false;
    }

    curves_ = Move(next.Value());
    bones_ = Move(bones);
    countsDiffer_ = countsDiffer;
    return true;
}

Optional<uint8> CurveInfoRows::SharedMaxLod() const noexcept {
    Optional<uint8> shared;
    for (const Name name : Curves()) {
        const CurveInfoItem* const curve = args_.state ? args_.state->Find(name) : nullptr;
        if (curve == nullptr) {
            continue;
        }

        if (shared.HasValue() && shared.Value() != curve->info.maxLod) {
            return {};
        }

        shared = curve->info.maxLod;
    }

    return shared;
}

void CurveInfoRows::ShowValues() noexcept {
    if (!args_.state) {
        return;
    }

    auto shown = ShowName();
    if (shown) {
        shown = ShowMaxLod();
    }

    WarnRows(shown, "show the values of the curves");
    args_.onValuesShown.ExecuteIfBound();
}

// ---- 격자의 원본 ----

uint32 CurveInfoRows::RootCount() const noexcept {
    return Curves().IsEmpty() ? 0 : 1;
}

uint64 CurveInfoRows::RootKey(uint32 index) const noexcept {
    (void)index;
    return CategoryKey;
}

uint32 CurveInfoRows::ChildCount(uint64 parent) const noexcept {
    if (parent == CategoryKey) {
        return CurveInfoFieldCount;
    }

    return parent == KeyOf(CurveInfoField::Bones) ? static_cast<uint32>(bones_.Size()) : 0;
}

uint64 CurveInfoRows::ChildKey(uint64 parent, uint32 index) const noexcept {
    return parent == CategoryKey ? FirstFieldKey + index : BoneKey(index);
}

bool CurveInfoRows::Describe(uint64 key, ui::PropertyGridItem& out) const noexcept {
    out.key = key;
    out.enabled = CanEdit();
    if (key == CategoryKey) {
        out.kind = ui::PropertyGridItemKind::Category;
        out.persistId = CategoryId;
        out.displayName = CategoryText;
        out.enabled = true;
        return true;
    }

    if (key >= FirstBoneKey) {
        const uint32 index = BoneIndexOf(key);
        if (index >= bones_.Size()) {
            return false;
        }

        out.kind = ui::PropertyGridItemKind::ArrayElement;
        out.persistId = BoneId;
        out.arrayIndex = index;
        out.undetermined = !bones_[index].HasValue();
        out.valueWidth = ui::PropertyGridComboValueWidth;
        return true;
    }

    const Optional<CurveInfoField> field = FieldOf(key);
    if (!field.HasValue()) {
        return false;
    }

    const FieldText& text = Fields[static_cast<usize>(field.Value())];
    out.persistId = text.persistId;
    out.internalName = text.name;
    out.displayName = text.label;
    out.toolTip = text.toolTip;
    switch (field.Value()) {
    case CurveInfoField::Name:
        out.kind = ui::PropertyGridItemKind::Property;
        out.valueWidth = ui::PropertyGridTextValueWidth;
        out.readOnly = true;
        out.undetermined = Curves().Size() > 1;
        break;
    case CurveInfoField::Bones:
        out.kind = ui::PropertyGridItemKind::ArrayHeader;
        out.arrayCount = static_cast<uint32>(bones_.Size());
        out.undetermined = countsDiffer_;
        out.readOnly = countsDiffer_;
        break;
    case CurveInfoField::MaxLod: {
        const Optional<uint8> lod = SharedMaxLod();
        out.kind = ui::PropertyGridItemKind::Property;
        out.valueWidth = ui::PropertyGridByteValueWidth;
        out.undetermined = !lod.HasValue();
        out.differsFromDefault = !lod.HasValue() || lod.Value() != DefaultMaxLod;
        break;
    }
    }

    return true;
}

CurveInfoRows::ElementResult CurveInfoRows::MakeValueElement(const ui::PropertyGridItem& item,
                                                             Allocator& allocator) noexcept {
    // 놓은 뒤에 격자가 미룬 다시 짓기를 할 수 있다.
    if (!args_.shaper) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (item.key == KeyOf(CurveInfoField::Name)) {
        return MakeName(allocator);
    }

    if (item.key == KeyOf(CurveInfoField::MaxLod)) {
        return MakeMaxLod(allocator);
    }

    return item.key >= FirstBoneKey ? MakeBone(allocator, BoneIndexOf(item.key))
                                    : ElementResult::Failure(ErrorCode::InvalidArgument);
}

void CurveInfoRows::OnResetToDefault(uint64 key) noexcept {
    if (args_.edits && key == KeyOf(CurveInfoField::MaxLod)) {
        // 고치는 동안의 알림이 목록을 바꿀 수 있어 쥔다. 실패는 편집이 알린다(아래도 같다).
        const CurveList held = curves_;
        (void)args_.edits->SetMaxLod(Curves(), DefaultMaxLod);
    }
}

// ---- 이름 ----

CurveInfoRows::ElementResult CurveInfoRows::MakeName(Allocator& allocator) noexcept {
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, args_.shaper,
                                                       args_.platform, false);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    if (auto ready = box.Value()->Initialize({}, InspectorValueFontSize); !ready) {
        return ElementResult::Failure(ready.Error());
    }

    box.Value()->Editor().SetReadOnly(true);
    name_ = WeakPtr<ui::EditableTextBox>(box.Value());
    if (auto shown = ShowName(); !shown) {
        return ElementResult::Failure(shown.Error());
    }

    return ElementResult::Success(Move(box.Value()));
}

Result<void> CurveInfoRows::ShowName() noexcept {
    const SharedPtr<ui::EditableTextBox> box = name_.Lock();
    const Span<const Name> curves = Curves();
    if (!box || !args_.edits || curves.IsEmpty()) {
        return Result<void>::Success();
    }

    if (curves.Size() > 1) {
        // 글을 비우고 뜻을 흐린 글로 보인다(Inspector의 여럿 값과 같다).
        auto cleared = box->Editor().SetText({});
        return cleared ? box->Editor().SetHintText(Text(MultipleValuesText)) : Move(cleared);
    }

    String text(allocator_);
    auto copied = args_.edits->CopyNameText(curves[0], text);
    return copied ? box->Editor().SetText(text.View()) : Move(copied);
}

// ---- Max LOD ----

CurveInfoRows::ElementResult CurveInfoRows::MakeMaxLod(Allocator& allocator) noexcept {
    auto box =
        SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, args_.shaper, args_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(InspectorValueFontSize, true);
    if (made) {
        made = entry.SetNumericKind(ui::NumericKind::UInt8);
    }

    if (made) {
        made = entry.SetUndeterminedText(Text(MultipleValuesText));
    }

    if (made) {
        maxLod_ = WeakPtr<ui::NumericEntryBox>(box.Value());
        made = ShowMaxLod();
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    // 끄는 동안에는 칸의 값만 바뀌고 놓을 때 한 번 쓴다.
    entry.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [weak = WeakFromThis(), curves = curves_](double value, ui::SpinCommitReason) noexcept {
            if (const SharedPtr<CurveInfoRows> live = weak.Lock()) {
                live->CommitMaxLod(curves, value);
            }
        }));
    return ElementResult::Success(Move(box.Value()));
}

Result<void> CurveInfoRows::ShowMaxLod() noexcept {
    const SharedPtr<ui::NumericEntryBox> box = maxLod_.Lock();
    if (!box) {
        return Result<void>::Success();
    }

    const Optional<uint8> lod = SharedMaxLod();
    return box->SetValue(lod.HasValue() ? Optional<double>(lod.Value()) : Optional<double>());
}

void CurveInfoRows::CommitMaxLod(const CurveList& curves, double value) noexcept {
    if (!args_.edits || !curves) {
        return;
    }

    const Array<Name>& written = *curves;
    (void)args_.edits->SetMaxLod(written.View(), static_cast<uint8>(value));
    // 쓰지 못했으면 앞의 값으로 되돌린다.
    ShowValues();
}

// ---- 연결 본 ----

Result<Text> CurveInfoRows::BoneText(const SharedBone& bone) const noexcept {
    if (!bone.HasValue()) {
        return Result<Text>::Success(Text(MultipleValuesText));
    }

    if (bone.Value().IsNone()) {
        return Result<Text>::Success(Text(NoneText));
    }

    String text(allocator_);
    if (auto copied = args_.edits->CopyNameText(bone.Value(), text); !copied) {
        return Result<Text>::Failure(copied.Error());
    }

    return Result<Text>::Success(Text::FromValue(text.View()));
}

CurveInfoRows::ElementResult CurveInfoRows::MakeBone(Allocator& allocator, uint32 index) noexcept {
    if (index >= bones_.Size() || !args_.edits) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto name = BoneText(bones_[index]);
    if (!name) {
        return ElementResult::Failure(name.Error());
    }

    auto label = ui::MakePlainLabel(allocator, args_.shaper, name.Value(), InspectorValueFontSize);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator, allocator);
    auto cell = SharedPtr<BoneCell>::TryMake(allocator);
    if (!label || !combo || !cell) {
        return ElementResult::Failure(ErrorCode::OutOfMemory);
    }

    cell.Value()->curves = curves_;
    cell.Value()->index = index;
    cell.Value()->button = WeakPtr<ui::ComboButton>(combo.Value());
    // 좁은 열에서 긴 이름이 화살표 위로 나가지 않는다.
    label.Value()->SetClipping(ui::ElementClipping::OnDemand);
    auto made =
        combo.Value()->Construct({.content = label.Value(),
                                  .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                                      [weak = WeakFromThis(), cell = cell.Value()]() noexcept {
                                          const SharedPtr<CurveInfoRows> live = weak.Lock();
                                          return live ? live->MakeBoneMenu(cell)
                                                      : ElementResult::Failure(ErrorCode::NotReady);
                                      })});
    if (made) {
        made = ui::SetTextToolTip(*combo.Value(), allocator, args_.shaper,
                                  BoneToolTip.Format({{"Bone", name.Value()}}));
    }

    while (made && boneButtons_.Size() <= index) {
        made = boneButtons_.TryPushBack(WeakPtr<ui::ComboButton>());
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    boneButtons_[index] = WeakPtr<ui::ComboButton>(combo.Value());
    return ElementResult::Success(Move(combo.Value()));
}

CurveInfoRows::ElementResult CurveInfoRows::MakeBoneMenu(const SharedPtr<BoneCell>& cell) noexcept {
    const SharedPtr<ui::ComboButton> combo = cell->button.Lock();
    if (!combo || !args_.edits) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *combo, args_.shaper, *combo);
    auto picker = SharedPtr<SkeletonBonePicker>::TryMake(allocator_, allocator_);
    if (!context || !picker) {
        return ElementResult::Failure(!context ? context.Error() : picker.Error());
    }

    auto ready =
        picker.Value()->Initialize({.state = args_.skeleton,
                                    .shaper = args_.shaper,
                                    .platform = args_.platform,
                                    .title = Text(PickBoneText),
                                    .onPicked = Delegate<void(Name)>::CreateLambda(
                                        [weak = WeakFromThis(), cell](Name bone) noexcept {
                                            if (const SharedPtr<CurveInfoRows> live = weak.Lock()) {
                                                live->PickBone(*cell, bone);
                                            }
                                        })});
    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    ui::MenuBuilder menu(context.Value(), combo.Get());
    menu.AddWidget(Text(), picker.Value());
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

void CurveInfoRows::PickBone(const BoneCell& cell, Name bone) noexcept {
    // 메뉴를 닫으면 칸의 메뉴가 쥔 cell이 없어질 수 있고, 편집의 알림은 격자를 다시 짓는다.
    const SharedPtr<CurveInfoEdits> edits = args_.edits;
    const CurveList held = cell.curves;
    const uint32 index = cell.index;
    if (const SharedPtr<ui::ComboButton> open = cell.button.Lock()) {
        open->Close();
    }

    if (edits && held) {
        const Array<Name>& curves = *held;
        (void)edits->SetBone(curves.View(), index, bone);
    }
}

void CurveInfoRows::OnArrayAdd(uint64 key) noexcept {
    (void)key;
    if (args_.edits) {
        const CurveList held = curves_;
        (void)args_.edits->AddBone(Curves());
    }
}

void CurveInfoRows::OnArrayClear(uint64 key) noexcept {
    (void)key;
    if (args_.edits) {
        const CurveList held = curves_;
        (void)args_.edits->ClearBones(Curves());
    }
}

void CurveInfoRows::OnArrayInsert(uint64 key) noexcept {
    if (args_.edits && key >= FirstBoneKey) {
        const CurveList held = curves_;
        (void)args_.edits->InsertBone(Curves(), BoneIndexOf(key));
    }
}

void CurveInfoRows::OnArrayDelete(uint64 key) noexcept {
    if (args_.edits && key >= FirstBoneKey) {
        const CurveList held = curves_;
        (void)args_.edits->RemoveBone(Curves(), BoneIndexOf(key));
    }
}

void CurveInfoRows::OnArrayDuplicate(uint64 key) noexcept {
    if (args_.edits && key >= FirstBoneKey) {
        const CurveList held = curves_;
        (void)args_.edits->DuplicateBone(Curves(), BoneIndexOf(key));
    }
}

bool CurveInfoRows::CanArrayInsert(uint64 key) const noexcept {
    return key >= FirstBoneKey && CanEdit();
}

bool CurveInfoRows::CanArrayDuplicate(uint64 key) const noexcept {
    return key >= FirstBoneKey && CanEdit();
}

// ---- 시험이 보는 칸 ----

SharedPtr<ui::EditableTextBox> CurveInfoRows::NameBox() const noexcept {
    return name_.Lock();
}

SharedPtr<ui::NumericEntryBox> CurveInfoRows::MaxLodBox() const noexcept {
    return maxLod_.Lock();
}

SharedPtr<ui::ComboButton> CurveInfoRows::BoneButton(uint32 index) const noexcept {
    return index < boneButtons_.Size() ? boneButtons_[index].Lock() : SharedPtr<ui::ComboButton>();
}

} // namespace rocks::editor
