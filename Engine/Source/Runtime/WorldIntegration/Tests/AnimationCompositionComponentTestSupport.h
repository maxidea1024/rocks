#pragma once

#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Core/Containers/Array.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/AnimationCompositionChange.generated.h>
#include <WorldIntegration/Components/AnimationCompositionChange.h>
#include <WorldIntegration/Components/AnimationCompositionChangeKind.generated.h>
#include <WorldIntegration/Components/AnimationCompositionNotStartedReason.generated.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ClipEventPhase.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshClipEvent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <Base/InitializerList.h>

// 컴포지션 컴포넌트 시험이 함께 쓰는 기록기다(Docs/Design/AnimationComposition 6.9, 11.2절).
namespace rocks::test::composition_component_fixture {

using Kind = AnimationCompositionChangeKind;
using Reason = AnimationCompositionNotStartedReason;
using Handle = AnimationCompositionHandle;

// 처리기 호출 하나다.
struct Seen {
    enum class Source : uint8 {
        Change,
        Event,
        AllEnded
    };

    Source source = Source::Change;
    uint64 handle = 0;
    // Change의 값이다. name은 SectionChanged의 섹션이다.
    Kind kind = Kind::Started;
    Reason reason = Reason::None;
    bool interrupted = false;
    // Event의 값이다. name은 이벤트 이름이다.
    ClipEventPhase phase = ClipEventPhase::Triggered;
    bool immediate = false;
    Name name{};

    friend bool operator==(const Seen& left, const Seen& right) noexcept {
        return left.source == right.source && left.handle == right.handle &&
               left.kind == right.kind && left.reason == right.reason &&
               left.interrupted == right.interrupted && left.phase == right.phase &&
               left.immediate == right.immediate && left.name == right.name;
    }
};

inline Seen Change(Handle handle, Kind kind, bool interrupted = false) noexcept {
    Seen seen;
    seen.handle = handle.id;
    seen.kind = kind;
    seen.interrupted = interrupted;
    return seen;
}

inline Seen Entered(Handle handle, Name section) noexcept {
    Seen seen = Change(handle, Kind::SectionChanged);
    seen.name = section;
    return seen;
}

inline Seen NotStarted(Handle handle, Reason reason) noexcept {
    Seen seen = Change(handle, Kind::NotStarted);
    seen.reason = reason;
    return seen;
}

// handle이 null이면 단일 클립의 이벤트다.
inline Seen Fired(Handle handle, ClipEventPhase phase, Name name, bool immediate = false) noexcept {
    Seen seen;
    seen.source = Seen::Source::Event;
    seen.handle = handle.id;
    seen.phase = phase;
    seen.name = name;
    seen.immediate = immediate;
    return seen;
}

inline Seen AllEnded() noexcept {
    Seen seen;
    seen.source = Seen::Source::AllEnded;
    return seen;
}

// 컴포넌트 하나의 이벤트와 통지를 부른 순서대로 적는다. 컴포넌트보다 오래 살아야 한다.
struct Recorder {
    static constexpr usize NotFound = ~usize{0};

    explicit Recorder(Allocator& allocator) noexcept : seen(allocator) {
    }

    bool Attach(SkeletalMeshComponent& component) noexcept {
        return component.animationCompositionChanged
                   .TryAddLambda([this](WeakObjectRef<SkeletalMeshComponent>,
                                        const AnimationCompositionChange& change) noexcept {
                       Seen entry = Change(change.handle, change.kind, change.interrupted);
                       entry.reason = change.reason;
                       entry.name = change.section;
                       Add(entry);
                   })
                   .IsOk() &&
               component.clipEvent
                   .TryAddLambda([this](WeakObjectRef<SkeletalMeshComponent>,
                                        const SkeletalMeshClipEvent& event) noexcept {
                       Add(Fired(event.composition, event.phase, event.name, event.immediate));
                   })
                   .IsOk() &&
               component.allAnimationCompositionsEnded
                   .TryAddLambda(
                       [this](WeakObjectRef<SkeletalMeshComponent>) noexcept { Add(AllEnded()); })
                   .IsOk();
    }

    void Add(const Seen& entry) noexcept {
        ready = seen.TryPushBack(entry).IsOk() && ready;
    }

    bool Are(std::initializer_list<Seen> expected) const noexcept {
        if (!ready || seen.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const Seen& entry : expected) {
            if (!(seen[index] == entry)) {
                return false;
            }

            ++index;
        }

        return true;
    }

    usize Find(const Seen& entry) const noexcept {
        for (usize index = 0; index < seen.Size(); ++index) {
            if (seen[index] == entry) {
                return index;
            }
        }

        return NotFound;
    }

    bool Has(const Seen& entry) const noexcept {
        return Find(entry) != NotFound;
    }

    // 둘 다 있고 first가 먼저인지다.
    bool IsBefore(const Seen& first, const Seen& second) const noexcept {
        return Has(first) && Has(second) && Find(first) < Find(second);
    }

    usize Count(Kind kind) const noexcept {
        usize count = 0;
        for (const Seen& entry : seen) {
            count += entry.source == Seen::Source::Change && entry.kind == kind ? 1 : 0;
        }

        return count;
    }

    void Clear() noexcept {
        seen.Clear();
    }

    Array<Seen> seen;
    bool ready = true;
};

} // namespace rocks::test::composition_component_fixture
