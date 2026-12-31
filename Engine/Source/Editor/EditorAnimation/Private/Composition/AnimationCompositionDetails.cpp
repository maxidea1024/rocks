#include "AnimationCompositionDetails.h"

#include "../Details/AnimationCells.h"
#include "../Details/NameChoice.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"

#include <Animation/BoneBlendProfile.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace animation_composition_details {

using ElementResult = Result<SharedPtr<ui::Element>>;

constexpr StringView BlendCategory = "Blend Option";
constexpr StringView AnimationCategory = "Animation";
constexpr StringView StretchCategory = "Time Stretch";
constexpr StringView SyncCategory = "Sync";

constexpr StringView BlendInProfilePath = "blendIn.boneProfile";
constexpr StringView BlendOutProfilePath = "blendOut.boneProfile";
constexpr StringView StretchCurvePath = "timeStretchCurve";
constexpr StringView SyncSlotPath = "syncSlot";

constexpr TextLiteral StretchCategoryText =
    Loc("AnimationCompositionEditor.Details.TimeStretchCategory", "Time Stretch");
constexpr TextLiteral BlendInProfileText =
    Loc("AnimationCompositionEditor.Details.BlendInProfile", "Blend In Profile");
constexpr TextLiteral BlendOutProfileText =
    Loc("AnimationCompositionEditor.Details.BlendOutProfile", "Blend Out Profile");
constexpr TextLiteral NoneText =
    Loc("AnimationCompositionEditor.Details.NoName", "None",
        {.note = "Choice that clears a blend profile or a curve of a composition."});
constexpr TextLiteral FirstSlotText =
    Loc("AnimationCompositionEditor.Details.FirstSlot", "First Slot");

// 이름을 고르는 행이다. AnimationCompositionDetails::NameField의 순서다.
struct NameLook {
    StringView path;
    StringView category;
    // 실행 취소 목록에 보이는 이름이다.
    StringView title;
};

constexpr NameLook NameLooks[] = {{BlendInProfilePath, BlendCategory, "Set Blend In Profile"},
                                  {BlendOutProfilePath, BlendCategory, "Set Blend Out Profile"},
                                  {StretchCurvePath, StretchCategory, "Set Time Stretch Curve"},
                                  {SyncSlotPath, SyncCategory, "Set Sync Slot"}};

// 문제가 가리키는 행이다.
struct IssueRow {
    AnimationCompositionIssue issue;
    // 진단의 번호다. blendIn이 0이고 blendOut이 1이다. AnimationCompositionNoIndex면 보지 않는다.
    uint32 index;
    StringView path;
};

constexpr IssueRow IssueRows[] = {
    {AnimationCompositionIssue::MissingSkeleton, AnimationCompositionNoIndex, "skeleton"},
    {AnimationCompositionIssue::BlendTime, 0, "blendIn.time"},
    {AnimationCompositionIssue::BlendTime, 1, "blendOut.time"},
    {AnimationCompositionIssue::BlendEasingRange, 0, "blendIn.easing"},
    {AnimationCompositionIssue::BlendEasingRange, 1, "blendOut.easing"},
    {AnimationCompositionIssue::BlendModeRange, 0, "blendIn.mode"},
    {AnimationCompositionIssue::BlendModeRange, 1, "blendOut.mode"},
    {AnimationCompositionIssue::BlendCurve, 0, "blendIn.customCurve"},
    {AnimationCompositionIssue::BlendCurve, 1, "blendOut.customCurve"},
    {AnimationCompositionIssue::BlendProfile, 0, BlendInProfilePath},
    {AnimationCompositionIssue::BlendProfile, 1, BlendOutProfilePath},
    {AnimationCompositionIssue::BlendOutTriggerTime, AnimationCompositionNoIndex,
     "blendOutTriggerTime"},
    {AnimationCompositionIssue::RateScale, AnimationCompositionNoIndex, "rateScale"},
    {AnimationCompositionIssue::TimeStretchCurve, AnimationCompositionNoIndex, StretchCurvePath},
    {AnimationCompositionIssue::SyncSlot, AnimationCompositionNoIndex, SyncSlotPath}};

constexpr usize IssueRowCount = sizeof(IssueRows) / sizeof(IssueRows[0]);
// Shape::issues의 비트 하나씩이다.
static_assert(IssueRowCount <= 32);

bool IsIssueOf(const IssueRow& row, const AnimationCompositionDiagnostic& diagnostic) noexcept {
    return diagnostic.issue == row.issue &&
           (row.index == AnimationCompositionNoIndex || row.index == diagnostic.index);
}

const NameLook* FindNameLook(StringView path) noexcept {
    for (const NameLook& look : NameLooks) {
        if (look.path == path) {
            return &look;
        }
    }

    return nullptr;
}

ElementResult NotReady() noexcept {
    return ElementResult::Failure(ErrorCode::NotReady);
}

bool IsSame(Span<const Name> left, Span<const Name> right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

} // namespace animation_composition_details

bool AnimationCompositionDetails::Shape::operator==(const Shape& other) const noexcept {
    using namespace animation_composition_details;
    return IsSame(profiles.View(), other.profiles.View()) &&
           IsSame(curves.View(), other.curves.View()) && IsSame(slots.View(), other.slots.View()) &&
           IsSame(values, other.values) && issues == other.issues &&
           hasSyncGroup == other.hasSyncGroup;
}

AnimationCompositionDetails::AnimationCompositionDetails(Allocator& allocator) noexcept
    : allocator_(allocator), shape_(allocator) {
}

AnimationCompositionDetails::~AnimationCompositionDetails() noexcept = default;

void AnimationCompositionDetails::Start(StartArgs&& args) noexcept {
    args_ = Move(args);
    layouts_[0] = {.type = ObjectTypeIdOf<AnimationComposition>(),
                   .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                       this, &AnimationCompositionDetails::Customize)};
}

void AnimationCompositionDetails::Release() noexcept {
    args_ = {};
    refresh_ = {};
}

bool AnimationCompositionDetails::CanEdit() const noexcept {
    return args_.edits != nullptr && args_.edits->CanEdit();
}

// ---- 구성 ----

Result<void> AnimationCompositionDetails::ReadShape(Shape& out) const noexcept {
    using namespace animation_composition_details;
    if (args_.edits == nullptr || args_.packages == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const AnimationCompositionEdits& edits = *args_.edits;
    auto done = Result<void>::Success();
    const AnimationCompositionDraft& draft = edits.Draft();
    for (uint32 track = 0; done && track < draft.TrackCount(); ++track) {
        done = out.slots.TryPushBack(draft.TrackSlot(track));
    }

    const bool isRead =
        edits.ReadComposition(Delegate<void(const AnimationComposition&)>::CreateLambda(
            [&](const AnimationComposition& composition) noexcept {
                out.values[static_cast<usize>(NameField::BlendInProfile)] =
                    composition.blendIn.boneProfile;
                out.values[static_cast<usize>(NameField::BlendOutProfile)] =
                    composition.blendOut.boneProfile;
                out.values[static_cast<usize>(NameField::TimeStretchCurve)] =
                    composition.timeStretchCurve;
                out.values[static_cast<usize>(NameField::SyncSlot)] = composition.syncSlot;
                out.hasSyncGroup = !composition.syncGroup.IsNone();
                for (const ClipCurve& curve : composition.curves) {
                    done = done ? out.curves.TryPushBack(curve.name) : Move(done);
                }
            }));
    if (done && !isRead) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (done && !edits.Skeleton().IsNull()) {
        done = ReadObject<rocks::Skeleton>(
            args_.packages->Registry(), args_.packages->Access(), edits.Skeleton(),
            [&](const rocks::Skeleton& skeleton) noexcept {
                for (const BoneBlendProfile& profile : skeleton.blendProfiles) {
                    // 컴포지션은 본마다의 세기를 쓰지 못한다.
                    if (profile.mode == BoneBlendProfileMode::BlendMask) {
                        continue;
                    }

                    if (auto added = out.profiles.TryPushBack(profile.name); !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            });
    }

    for (const AnimationCompositionProblem& problem : edits.Problems()) {
        uint32 bit = 1;
        for (const IssueRow& row : IssueRows) {
            out.issues |= IsIssueOf(row, problem.diagnostic) ? bit : 0;
            bit <<= 1;
        }
    }

    return done;
}

void AnimationCompositionDetails::Refresh() noexcept {
    // 끄는 동안에는 짓지 않는다. 놓은 뒤에 맞춘다.
    if (args_.edits == nullptr || args_.edits->IsEditing()) {
        return;
    }

    Shape shape(allocator_);
    // 읽지 못하면 다음에 다시 본다.
    if (ReadShape(shape) && !(shape == shape_)) {
        refresh_.Request();
    }
}

Text AnimationCompositionDetails::FindIssueText(usize row) const noexcept {
    using namespace animation_composition_details;
    for (const AnimationCompositionProblem& problem : args_.edits->Problems()) {
        if (IsIssueOf(IssueRows[row], problem.diagnostic)) {
            return AnimationCompositionIssueText(problem.diagnostic);
        }
    }

    return Text();
}

Result<void> AnimationCompositionDetails::Customize(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_composition_details;
    if (args_.edits == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 문서 알림이 창의 프레임보다 먼저 온다. 옛 값으로 짓지 않게 다시 읽는다.
    (void)args_.edits->Revision();
    Shape shape(allocator_);
    if (auto read = ReadShape(shape); !read) {
        return read;
    }

    shape_ = Move(shape);
    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();
    const StringView order[] = {BlendCategory, AnimationCategory, StretchCategory, SyncCategory};
    auto done = layout.SortCategories(order);
    // 이벤트는 타임라인에서 고르고 Details 탭에서 고친다.
    done = done ? layout.HideField("events") : Move(done);
    // 이 범주에는 다시 놓은 행만 남아 이름을 따로 줘야 한다.
    done = done ? layout.EditCategory(StretchCategory, InspectorCategoryPriority::Default,
                                      Text(StretchCategoryText))
                : Move(done);
    for (usize row = 0; done && row < IssueRowCount; ++row) {
        // 이름을 고르는 행은 아래에서 까닭까지 놓는다.
        if ((shape_.issues & (uint32{1} << row)) == 0 ||
            FindNameLook(IssueRows[row].path) != nullptr) {
            continue;
        }

        InspectorFieldEdit edit;
        edit.nameWarning = FindIssueText(row);
        edit.nameWarningIsError = true;
        done = layout.EditField(IssueRows[row].path, Move(edit));
    }

    for (const NameField field : {NameField::BlendInProfile, NameField::BlendOutProfile,
                                  NameField::TimeStretchCurve, NameField::SyncSlot}) {
        done = done ? AddNameRow(layout, field) : Move(done);
    }

    return done;
}

Result<void> AnimationCompositionDetails::AddNameRow(InspectorLayoutBuilder& layout,
                                                     NameField field) noexcept {
    using namespace animation_composition_details;
    const NameLook& look = NameLooks[static_cast<usize>(field)];
    const bool isProfile =
        field == NameField::BlendInProfile || field == NameField::BlendOutProfile;
    // 글자를 치는 원래 행을 숨기고 같은 필드의 행을 다시 놓는다. 되돌리기와 복사는 필드의 것이다.
    InspectorFieldEdit hide;
    hide.hidden = true;
    if (auto hidden = layout.EditField(look.path, Move(hide)); !hidden) {
        return hidden;
    }

    InspectorCustomRow row;
    row.tag = look.path;
    row.field = look.path;
    row.afterFields = true;
    if (isProfile) {
        const TextLiteral& name =
            field == NameField::BlendInProfile ? BlendInProfileText : BlendOutProfileText;
        row.name = Text(name);
        row.filterText = Text(name);
    }

    for (usize index = 0; index < IssueRowCount; ++index) {
        if (IssueRows[index].path == look.path && (shape_.issues & (uint32{1} << index)) != 0) {
            row.nameWarning = FindIssueText(index);
            row.nameWarningIsError = true;
        }
    }

    const WeakPtr<AnimationCompositionDetails> weak = WeakFromThis();
    row.makeValue = InspectorRowFactory::CreateLambda([weak, field](Allocator& allocator) noexcept {
        const SharedPtr<AnimationCompositionDetails> self = weak.Lock();
        return self ? self->MakeNameCell(field, allocator) : NotReady();
    });
    if (field == NameField::SyncSlot) {
        row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
            const SharedPtr<AnimationCompositionDetails> self = weak.Lock();
            return self && self->shape_.hasSyncGroup;
        });
    }

    return layout.AddCustomRow(look.category, Move(row));
}

// ---- 이름 칸 ----

Span<const Name> AnimationCompositionDetails::NamesOf(NameField field) const noexcept {
    switch (field) {
    case NameField::BlendInProfile:
    case NameField::BlendOutProfile:
        break;
    case NameField::TimeStretchCurve:
        return shape_.curves.View();
    case NameField::SyncSlot:
        return shape_.slots.View();
    }

    return shape_.profiles.View();
}

Optional<uint32> AnimationCompositionDetails::ReadName(NameField field) const noexcept {
    // 값이 바뀌면 다시 짓는다. 목록에 없는 이름은 끝에 있다.
    const Span<const Name> names = NamesOf(field);
    const auto place = PlaceOfName(shape_.values[static_cast<usize>(field)], names);
    return place ? place : Optional<uint32>(static_cast<uint32>(names.Size()) + 1);
}

void AnimationCompositionDetails::WriteName(NameField field, uint32 choice) noexcept {
    const Span<const Name> names = NamesOf(field);
    // 끝의 없는 이름은 이미 고른 것이다.
    if (args_.edits == nullptr || choice > names.Size()) {
        return;
    }

    const Name name = choice == 0 ? Name() : names[choice - 1];
    (void)args_.edits->EditAsset(
        animation_composition_details::NameLooks[static_cast<usize>(field)].title,
        AnimationCompositionAssetEdit::CreateLambda(
            [field, &name](AnimationComposition& composition) noexcept {
                Name& target = field == NameField::BlendInProfile ? composition.blendIn.boneProfile
                               : field == NameField::BlendOutProfile
                                   ? composition.blendOut.boneProfile
                               : field == NameField::TimeStretchCurve ? composition.timeStretchCurve
                                                                      : composition.syncSlot;
                target = name;
                return Result<void>::Success();
            }));
    Refresh();
}

Result<SharedPtr<ui::Element>>
AnimationCompositionDetails::MakeNameCell(NameField field, Allocator& allocator) noexcept {
    using namespace animation_composition_details;
    if (args_.cells == nullptr || args_.edits == nullptr) {
        return NotReady();
    }

    Array<Text> options(allocator_);
    auto added = options.TryPushBack(Text(field == NameField::SyncSlot ? FirstSlotText : NoneText));
    for (const Name& name : NamesOf(field)) {
        added = added ? options.TryPushBack(args_.edits->NameText(name)) : Move(added);
    }

    const Name current = shape_.values[static_cast<usize>(field)];
    if (added && !PlaceOfName(current, NamesOf(field))) {
        added = options.TryPushBack(args_.edits->NameText(current));
    }

    if (!added) {
        return ElementResult::Failure(added.Error());
    }

    const WeakPtr<AnimationCompositionDetails> weak = WeakFromThis();
    return args_.cells->MakeChoice(
        allocator, rowUi_,
        {.options = options.View(),
         .read = Delegate<Optional<uint32>()>::CreateLambda(
             [weak, field]() noexcept -> Optional<uint32> {
                 const SharedPtr<AnimationCompositionDetails> self = weak.Lock();
                 return self ? self->ReadName(field) : Optional<uint32>();
             }),
         .write = Delegate<void(uint32)>::CreateLambda([weak, field](uint32 choice) noexcept {
             if (const SharedPtr<AnimationCompositionDetails> self = weak.Lock()) {
                 self->WriteName(field, choice);
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationCompositionDetails> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

} // namespace rocks::editor
