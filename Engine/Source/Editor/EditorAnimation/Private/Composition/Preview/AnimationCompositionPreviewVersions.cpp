#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionPreviewVersions.h"

#include "../AnimationCompositionEdits.h"

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>

namespace rocks::editor {

namespace animation_composition_preview_versions {

// name의 글이 text와 같은지다. None은 빈 글이다.
bool IsNamed(const Text& text, Name name, NamePool& names) noexcept {
    if (name.IsNone()) {
        return text.IsIdentical(Text());
    }

    const auto acquired = names.Acquire(name);
    return acquired && text.IsIdentical(Text::FromValue(acquired.Value().View()));
}

bool IsVersionOf(const AnimationCompositionPreviewVersion& version,
                 const AnimationCompositionData& data, NamePool& names) noexcept {
    if (version.sectionNames.Size() != data.sections.Size() ||
        version.slotNames.Size() != data.tracks.Size()) {
        return false;
    }

    for (usize index = 0; index < data.sections.Size(); ++index) {
        if (!IsNamed(version.sectionNames[index], data.sections[index].name, names)) {
            return false;
        }
    }

    for (usize index = 0; index < data.tracks.Size(); ++index) {
        if (!IsNamed(version.slotNames[index], data.tracks[index].slot, names)) {
            return false;
        }
    }

    return true;
}

} // namespace animation_composition_preview_versions

Result<void>
AnimationCompositionPreviewVersions::Add(const AnimationCompositionEdits& edits) noexcept {
    if (edits.IsEditing()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    AnimationCompositionPreviewVersion version(versions_.GetAllocator());
    const AnimationCompositionDraft& draft = edits.Stored();
    const Span<const AnimationCompositionSection> sections = draft.Sections();
    for (usize index = 0; index < sections.Size(); ++index) {
        auto named = version.sectionNames.TryPushBack(edits.NameText(sections[index].name));
        if (!named) {
            return Result<void>::Failure(named.Error());
        }

        auto numbered =
            version.sections.TryPushBack(edits.SectionNumber(static_cast<uint32>(index)));
        if (!numbered) {
            return Result<void>::Failure(numbered.Error());
        }
    }

    for (uint32 track = 0; track < draft.TrackCount(); ++track) {
        auto named = version.slotNames.TryPushBack(edits.NameText(draft.TrackSlot(track)));
        if (!named) {
            return Result<void>::Failure(named.Error());
        }

        auto numbered = version.tracks.TryPushBack(edits.TrackNumber(track));
        if (!numbered) {
            return Result<void>::Failure(numbered.Error());
        }
    }

    version.frameRate = edits.TimelineRate().AsDecimal();
    auto added = versions_.TryPushBack(Move(version));
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

const AnimationCompositionPreviewVersion*
AnimationCompositionPreviewVersions::Match(const AnimationCompositionData& data,
                                           NamePool& names) noexcept {
    using namespace animation_composition_preview_versions;
    usize found = versions_.Size();
    while (found > 0 && !IsVersionOf(versions_[found - 1], data, names)) {
        --found;
    }

    if (found == 0) {
        return nullptr;
    }

    // 앞의 판은 다시 오지 않는다.
    const Result<void> dropped = versions_.TryRemoveAt(0, found - 1);
    return dropped ? &versions_[0] : &versions_[found - 1];
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
