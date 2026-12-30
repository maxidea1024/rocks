#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionPreviewVersions.h"

#include "../AnimationCompositionEdits.h"

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>

namespace rocks::editor {

namespace animation_composition_preview_versions {

// 문서와 재생 자료가 따로 계산한 길이의 차이다(초). 이보다 가까우면 같은 길이다.
constexpr float LengthTolerance = 0.001f;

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

// 이름이 모두 같은 version이 data의 연결, 시작 시간, 길이까지 같은지다.
bool HasSameLayout(const AnimationCompositionPreviewVersion& version,
                   const AnimationCompositionData& data, NamePool& names) noexcept {
    if (math::Abs(version.length - data.length) > LengthTolerance) {
        return false;
    }

    for (usize index = 0; index < data.sections.Size(); ++index) {
        const AnimationCompositionSection& section = data.sections[index];
        if (version.startTimes[index] != section.startTime ||
            !IsNamed(version.nextNames[index], section.nextSection, names)) {
            return false;
        }
    }

    return true;
}

bool AreSameTexts(const Array<Text>& left, const Array<Text>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!left[index].IsIdentical(right[index])) {
            return false;
        }
    }

    return true;
}

bool IsSameVersion(const AnimationCompositionPreviewVersion& left,
                   const AnimationCompositionPreviewVersion& right) noexcept {
    return left.sections == right.sections && left.startTimes == right.startTimes &&
           left.tracks == right.tracks && left.length == right.length &&
           left.frameRate == right.frameRate &&
           AreSameTexts(left.sectionNames, right.sectionNames) &&
           AreSameTexts(left.nextNames, right.nextNames) &&
           AreSameTexts(left.slotNames, right.slotNames);
}

} // namespace animation_composition_preview_versions

Result<void>
AnimationCompositionPreviewVersions::Add(const AnimationCompositionEdits& edits) noexcept {
    using namespace animation_composition_preview_versions;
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

        auto linked = version.nextNames.TryPushBack(edits.NameText(sections[index].nextSection));
        if (!linked) {
            return Result<void>::Failure(linked.Error());
        }

        auto timed = version.startTimes.TryPushBack(sections[index].startTime);
        if (!timed) {
            return Result<void>::Failure(timed.Error());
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

    version.length = static_cast<float>(draft.Length());
    version.frameRate = edits.TimelineRate().AsDecimal();
    if (!versions_.IsEmpty() && IsSameVersion(versions_.Last(), version)) {
        return Result<void>::Success();
    }

    if (versions_.Size() >= MaxVersions) {
        if (auto dropped = versions_.TryRemoveAt(0); !dropped) {
            return dropped;
        }
    }

    auto added = versions_.TryPushBack(Move(version));
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

const AnimationCompositionPreviewVersion*
AnimationCompositionPreviewVersions::Match(const AnimationCompositionData& data,
                                           NamePool& names) noexcept {
    using namespace animation_composition_preview_versions;
    isLatest_ = false;
    const AnimationCompositionPreviewVersion* named = nullptr;
    for (usize index = versions_.Size(); index > 0; --index) {
        const AnimationCompositionPreviewVersion& version = versions_[index - 1];
        if (!IsVersionOf(version, data, names)) {
            continue;
        }

        if (HasSameLayout(version, data, names)) {
            isLatest_ = index == versions_.Size();
            return &version;
        }

        named = named != nullptr ? named : &version;
    }

    return named;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
