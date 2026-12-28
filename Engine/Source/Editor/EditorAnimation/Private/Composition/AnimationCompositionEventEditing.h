#pragma once

#include "../Events/AnimationEventEditing.h"

namespace rocks::editor {

class AnimationCompositionEdits;

// 컴포지션의 이벤트를 이벤트의 화면에 준다(Docs/Design/AnimationComposition 13.16.7절). 값도 묶음도
// edits의 것이다. edits가 이 객체보다 오래 산다. UI 스레드 전용이다.
class AnimationCompositionEventEditing final : public AnimationEventEditing {
public:
    explicit AnimationCompositionEventEditing(AnimationCompositionEdits& edits) noexcept
        : edits_(edits) {
    }

    uint64 Revision() noexcept override;
    bool CanEdit() const noexcept override;
    bool IsEditing() const noexcept override;
    Allocator& GetAllocator() const noexcept override;
    NamePool* Names() const noexcept override;
    AssetId Asset() const noexcept override;
    ObjectHandle Skeleton() const noexcept override;
    bool UsesLinks() const noexcept override;
    Result<void> ReadLinkSlots(Array<Name>& out) const noexcept override;

    const AnimationEventDraft& Draft() const noexcept override;
    const AnimationEventDraft& Stored() const noexcept override;
    Interval<double> ShownTime(uint32 event) const noexcept override;
    double Length() const noexcept override;
    FrameRate TimelineRate() const noexcept override;
    Text NameText(Name name) const noexcept override;
    Text NoLengthText() const noexcept override;
    Text IssueText(uint32 event) const noexcept override;

    uint32 EventNumber(uint32 event) const noexcept override;
    uint32 TrackNumber(uint32 track) const noexcept override;
    Optional<uint32> FindEvent(uint32 number) const noexcept override;
    Optional<uint32> FindTrack(uint32 number) const noexcept override;
    Optional<uint32> FindStoredEvent(uint32 number) const noexcept override;
    uint32 NewEventNumber(uint32 id) const noexcept override;
    uint32 NewTrackNumber(uint32 id) const noexcept override;

    Result<void> Edit(StringView title, const AnimationEventEdit& edit) noexcept override;
    Result<void> Preview(StringView title, const AnimationEventEdit& edit) noexcept override;

private:
    AnimationCompositionEdits& edits_;
};

} // namespace rocks::editor
