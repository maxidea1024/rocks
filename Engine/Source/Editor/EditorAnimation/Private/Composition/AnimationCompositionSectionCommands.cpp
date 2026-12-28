#include "AnimationCompositionSectionCommands.h"

#include "../EditorAnimationLog.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineReveal.h"

#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TrackLaneView.h>

namespace rocks::editor {

namespace animation_composition_section_commands {

constexpr StringView AddTitle = "Add Section";
constexpr StringView RenameTitle = "Rename Section";
constexpr StringView MoveTitle = "Move Section";
constexpr StringView SetNextTitle = "Set Next Section";
constexpr StringView LinkTitle = "Create Default Section Order";
constexpr StringView ClearLinksTitle = "Clear Section Order";
constexpr StringView DeleteTitle = "Delete Section";
constexpr StringView DeleteManyTitle = "Delete Sections";

constexpr TextLiteral NoLengthText = Loc("AnimationCompositionEditor.Section.NoLength",
                                         "Add an animation to a slot before you add a section.");
constexpr TextLiteral TimeTakenText =
    Loc("AnimationCompositionEditor.Section.TimeTaken", "A section already starts at this time.");
constexpr TextLiteral NoNameText =
    Loc("AnimationCompositionEditor.Section.NoName", "Enter a name for the section.");
constexpr TextLiteral BadNameText =
    Loc("AnimationCompositionEditor.Section.BadName", "This name cannot be used.");
constexpr TextLiteral NameTakenText =
    Loc("AnimationCompositionEditor.Section.NameTaken", "A section already has this name.");

// 놓인 순서에서 section 바로 뒤에 있는 섹션의 이름이다. 마지막이면 None이다.
Name FollowingName(Span<const AnimationCompositionSection> sections, usize section) noexcept {
    const AnimationCompositionSection* following = nullptr;
    for (usize index = 0; index < sections.Size(); ++index) {
        const float time = sections[index].startTime;
        const bool isAfter = time > sections[section].startTime ||
                             (time == sections[section].startTime && index > section);
        if (isAfter && (following == nullptr || time < following->startTime)) {
            following = &sections[index];
        }
    }

    return following != nullptr ? following->name : Name{};
}

} // namespace animation_composition_section_commands

AnimationCompositionSectionCommands::AnimationCompositionSectionCommands(
    Allocator& allocator, const AnimationCompositionWorkspace& workspace) noexcept
    : allocator_(allocator), workspace_(workspace) {
}

AnimationCompositionSelection AnimationCompositionSectionCommands::Read() const noexcept {
    AnimationCompositionSelection picked(allocator_);
    // 다시 읽어야 번호가 지금 에셋의 자리를 가리킨다.
    (void)workspace_.edits->Revision();
    if (auto read = ReadAnimationCompositionSelection(workspace_.timeline->Lanes(),
                                                      *workspace_.edits, picked);
        !read) {
        Log::Warning(LogEditorAnimation, "The selected timeline items could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        picked.sections.Clear();
        picked.segments.Clear();
    }

    return picked;
}

double AnimationCompositionSectionCommands::FrameLength() const noexcept {
    return 1.0 / workspace_.edits->TimelineRate().AsDecimal();
}

// ---- 새 섹션 ----

double AnimationCompositionSectionCommands::NewTime(double time) const noexcept {
    const double last = math::Max(workspace_.edits->Draft().Length() - FrameLength(), 0.0);
    return math::Clamp(workspace_.timeline->Scale().Snap(time), 0.0, last);
}

Text AnimationCompositionSectionCommands::AddProblem(double time) const noexcept {
    using namespace animation_composition_section_commands;
    (void)workspace_.edits->Revision();
    if (!workspace_.edits->CanEdit()) {
        return AnimationCompositionEditErrorText(ErrorCode::PermissionDenied);
    }

    const AnimationCompositionDraft& draft = workspace_.edits->Draft();
    if (!(draft.Length() > 0.0)) {
        return Text(NoLengthText);
    }

    const double at = NewTime(time);
    for (const AnimationCompositionSection& section : draft.Sections()) {
        if (math::Abs(section.startTime - at) <= AnimationCompositionTimeTolerance) {
            return Text(TimeTakenText);
        }
    }

    return Text();
}

Text AnimationCompositionSectionCommands::NameProblem(StringView name,
                                                      const Optional<uint32>& self) const noexcept {
    using namespace animation_composition_section_commands;
    const auto interned = workspace_.packages->Registry().Names()->TryIntern(name);
    if (!interned) {
        return Text(BadNameText);
    }

    if (interned.Value().IsNone()) {
        return Text(NoNameText);
    }

    (void)workspace_.edits->Revision();
    const Optional<uint32> own = self ? workspace_.edits->FindSection(*self) : Optional<uint32>();
    const Span<const AnimationCompositionSection> sections = workspace_.edits->Draft().Sections();
    for (uint32 index = 0; index < sections.Size(); ++index) {
        if (sections[index].name == interned.Value() && !(own == Optional<uint32>(index))) {
            return Text(NameTakenText);
        }
    }

    return Text();
}

void AnimationCompositionSectionCommands::Add(StringView name, double time) noexcept {
    // 이름을 묻는 동안 에셋이 바뀌었을 수 있다.
    Text problem = NameProblem(name, {});
    problem = problem.IsEmpty() ? AddProblem(time) : Move(problem);
    const auto interned = workspace_.packages->Registry().Names()->TryIntern(name);
    if (!problem.IsEmpty() || !interned) {
        workspace_.onNotice.ExecuteIfBound(problem);
        return;
    }

    AnimationCompositionEdits& edits = *workspace_.edits;
    const double at = NewTime(time);
    ui::TrackItemId added = ui::TrackItemId::None;
    const auto done = edits.Edit(
        animation_composition_section_commands::AddTitle,
        AnimationCompositionDraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            const auto section = draft.AddSection(interned.Value(), at);
            if (!section) {
                return Result<void>::Failure(section.Error());
            }

            added = ToTrackItemId(AnimationTimelineItemKind::Section,
                                  edits.Numbers().SectionNumber(draft.SectionId(section.Value())));
            return Result<void>::Success();
        }));
    if (done && workspace_.IsReady()) {
        SelectAnimationTimelineItems(*workspace_.timeline, *workspace_.rows,
                                     Span<const ui::TrackItemId>(&added, 1));
    }
}

// ---- 고치기 ----

void AnimationCompositionSectionCommands::Rename(uint32 number, StringView name) noexcept {
    AnimationCompositionEdits& edits = *workspace_.edits;
    if (const Text problem = NameProblem(name, Optional<uint32>(number)); !problem.IsEmpty()) {
        workspace_.onNotice.ExecuteIfBound(problem);
        return;
    }

    const Optional<uint32> section = edits.FindSection(number);
    const auto interned = workspace_.packages->Registry().Names()->TryIntern(name);
    if (!section || !interned) {
        return;
    }

    (void)edits.Edit(
        animation_composition_section_commands::RenameTitle,
        AnimationCompositionDraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            AnimationCompositionSection value = draft.Sections()[*section];
            value.name = interned.Value();
            return draft.SetSection(*section, value);
        }));
}

void AnimationCompositionSectionCommands::SetTime(uint32 number, double time) noexcept {
    AnimationCompositionEdits& edits = *workspace_.edits;
    (void)edits.Revision();
    const Optional<uint32> section = edits.FindSection(number);
    if (!section) {
        return;
    }

    const uint32 index = *section;
    (void)edits.Edit(animation_composition_section_commands::MoveTitle,
                     AnimationCompositionDraftEdit::CreateLambda(
                         [index, time](AnimationCompositionDraft& draft) noexcept {
                             return draft.MoveSections(Span<const uint32>(&index, 1),
                                                       time - draft.Sections()[index].startTime);
                         }));
}

// ---- 연결 ----

void AnimationCompositionSectionCommands::SetNext(uint32 number,
                                                  const Optional<uint32>& next) noexcept {
    AnimationCompositionEdits& edits = *workspace_.edits;
    (void)edits.Revision();
    const Optional<uint32> section = edits.FindSection(number);
    const Optional<uint32> target = next ? edits.FindSection(*next) : Optional<uint32>();
    if (!section || (next && !target)) {
        return;
    }

    (void)edits.Edit(
        animation_composition_section_commands::SetNextTitle,
        AnimationCompositionDraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            AnimationCompositionSection value = draft.Sections()[*section];
            value.nextSection = target ? draft.Sections()[*target].name : Name{};
            return draft.SetSection(*section, value);
        }));
}

bool AnimationCompositionSectionCommands::CanLinkInOrder() const noexcept {
    (void)workspace_.edits->Revision();
    const Span<const AnimationCompositionSection> sections = workspace_.edits->Draft().Sections();
    for (usize index = 0; index < sections.Size(); ++index) {
        if (!(sections[index].nextSection ==
              animation_composition_section_commands::FollowingName(sections, index))) {
            return workspace_.edits->CanEdit();
        }
    }

    return false;
}

void AnimationCompositionSectionCommands::LinkInOrder() noexcept {
    (void)workspace_.edits->Edit(
        animation_composition_section_commands::LinkTitle,
        AnimationCompositionDraftEdit::CreateLambda(
            [](AnimationCompositionDraft& draft) noexcept { return draft.LinkSectionsInOrder(); }));
}

bool AnimationCompositionSectionCommands::CanClearLinks() const noexcept {
    (void)workspace_.edits->Revision();
    for (const AnimationCompositionSection& section : workspace_.edits->Draft().Sections()) {
        if (!section.nextSection.IsNone()) {
            return workspace_.edits->CanEdit();
        }
    }

    return false;
}

void AnimationCompositionSectionCommands::ClearLinks() noexcept {
    (void)workspace_.edits->Edit(
        animation_composition_section_commands::ClearLinksTitle,
        AnimationCompositionDraftEdit::CreateLambda([](AnimationCompositionDraft& draft) noexcept {
            draft.ClearSectionLinks();
            return Result<void>::Success();
        }));
}

// ---- 고른 것 ----

Optional<uint32> AnimationCompositionSectionCommands::OnlySelected() const noexcept {
    const AnimationCompositionSelection picked = Read();
    return picked.sections.Size() == 1 && picked.segments.IsEmpty()
               ? Optional<uint32>(workspace_.edits->SectionNumber(picked.sections[0]))
               : Optional<uint32>();
}

bool AnimationCompositionSectionCommands::CanRemove() const noexcept {
    return workspace_.edits->CanEdit() && !Read().sections.IsEmpty() &&
           workspace_.edits->Draft().Sections().Size() > 1;
}

void AnimationCompositionSectionCommands::Remove() noexcept {
    using namespace animation_composition_section_commands;
    if (!CanRemove()) {
        return;
    }

    AnimationCompositionSelection picked = Read();
    const AnimationCompositionDraft& draft = workspace_.edits->Draft();
    if (picked.sections.Size() == draft.Sections().Size()) {
        // 자리의 순서이므로 첫 섹션의 자리가 번호와 같다.
        (void)picked.sections.TryRemoveAt(draft.FirstSection());
    }

    (void)workspace_.edits->Edit(picked.sections.Size() > 1 ? DeleteManyTitle : DeleteTitle,
                                 AnimationCompositionDraftEdit::CreateLambda(
                                     [&picked](AnimationCompositionDraft& value) noexcept {
                                         return value.RemoveSections(picked.sections.View());
                                     }));
}

} // namespace rocks::editor
