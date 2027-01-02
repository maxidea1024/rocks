#include <AnimationTools/ChildAnimationComposition.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationCompositionSlotTrack.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>

// 파생 컴포지션을 부모와 합치는 계산이다(Docs/Design/AnimationComposition 14.2절).
namespace rocks {

namespace child_animation_composition {

using Issue = AnimationCompositionIssue;

// handle의 T를 빌려 body를 부른다. body는 Result<void>를 돌려준다.
template <class T, class Body>
Result<void> Read(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle handle,
                  Body&& body) noexcept {
    auto borrowed = registry.Resolve<T>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const T& read = *value.Value();
    return body(read);
}

template <class Body>
Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle handle,
                   Body&& body) noexcept {
    auto borrowed = registry.ResolveForWrite<AnimationComposition>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? body(*value.Value()) : Result<void>::Failure(value.Error());
}

// 블렌드의 값을 옮긴다. 커브의 참조는 Registry로 옮긴다.
Result<void> CopyBlend(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle owner, const AnimationCompositionBlend& from,
                       AnimationCompositionBlend& to) noexcept {
    to.time = from.time;
    to.easing = from.easing;
    to.mode = from.mode;
    to.boneProfile = from.boneProfile;
    return registry.SetReference(access, owner, to.customCurve, from.customCurve.Handle());
}

#if ROCKS_WITH_EDITOR_DATA

// 자식에서 읽은 바꾸기 하나다.
struct Replacement {
    AssetId source;
    ObjectHandle target{};
};

// 세그먼트를 환산하는 데 쓰는 클립의 값이다.
struct ClipTiming {
    double length = 0.0;
    double rateScale = 1.0;
};

// 부모의 클립 하나가 자식에서 무엇이 되는지다.
struct ClipChange {
    // 합친 clips의 번호다.
    uint32 number = 0;
    bool isReplaced = false;
    ClipTiming from;
    ClipTiming to;
};

struct ChildLink {
    explicit ChildLink(Allocator& allocator) noexcept : replacements(allocator) {
    }

    ObjectHandle parent{};
    ObjectHandle skeleton{};
    Array<Replacement> replacements;
};

Result<void> AddIssue(Array<AnimationCompositionDiagnostic>& issues, Issue issue,
                      uint32 index = AnimationCompositionNoIndex,
                      uint32 related = AnimationCompositionNoIndex) noexcept {
    return issues.TryPushBack(AnimationCompositionDiagnostic{
        AssetDiagnosticCode::InvalidAnimationComposition, ErrorCode::InvalidArgument, issue,
        ClipIssue::None, index, related});
}

// 자식의 연결을 읽는다.
Result<void> ReadLink(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle child, ChildLink& link) noexcept {
    return Read<AnimationComposition>(
        registry, access, child, [&link](const AnimationComposition& value) noexcept {
            link.parent = value.parent.Handle();
            link.skeleton = value.skeleton.Handle();
            auto done = link.replacements.TryReserve(value.substitutions.Size());
            for (usize at = 0; done && at < value.substitutions.Size(); ++at) {
                const AnimationCompositionSubstitution& item = value.substitutions[at];
                done = link.replacements.TryPushBack({item.source.asset, item.target.Handle()});
            }

            return done;
        });
}

// 부모를 쓸 수 있는지다. 쓸 수 없으면 Parent 문제를 더하고 실패한다.
Result<void> CheckParent(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle child, const ChildLink& link,
                         Array<AnimationCompositionDiagnostic>& issues) noexcept {
    if (link.parent.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool isUsable = false;
    const auto read = Read<AnimationComposition>(
        registry, access, link.parent, [&](const AnimationComposition& parent) noexcept {
            isUsable = link.parent != child && parent.parent.Handle().IsNull() &&
                       parent.skeleton.Handle() == link.skeleton;
            return Result<void>::Success();
        });
    if (read && isUsable) {
        return Result<void>::Success();
    }

    const ErrorCode error = read ? ErrorCode::InvalidArgument : read.Error();
    auto added = AddIssue(issues, Issue::Parent);
    return added ? Result<void>::Failure(error) : Move(added);
}

// source를 쓰는 바꾸기의 번호다. 없으면 replacements의 수다.
usize FindReplacement(Span<const Replacement> replacements, AssetId source) noexcept {
    usize at = 0;
    while (at < replacements.Size() &&
           (replacements[at].source != source || replacements[at].target.IsNull())) {
        ++at;
    }

    return at;
}

bool IsUsable(const ClipTiming& timing) noexcept {
    return math::IsFinite(timing.length) && timing.length > 0.0 &&
           math::IsFinite(timing.rateScale) && timing.rateScale != 0.0;
}

// clip을 target으로 바꿀 수 있는지다. 바꿀 수 있으면 change에 두 클립의 값을 둔다.
Result<bool> ReadChange(ObjectRegistry& registry, const ObjectAccessContext& access,
                        const AnimationClip& source, ObjectHandle skeleton, ObjectHandle target,
                        ClipChange& change) noexcept {
    bool isMatched = false;
    auto read =
        Read<AnimationClip>(registry, access, target, [&](const AnimationClip& clip) noexcept {
            change.from = {AnimationClipLength(source), source.rateScale};
            change.to = {AnimationClipLength(clip), clip.rateScale};
            isMatched = clip.skeleton.Handle() == skeleton &&
                        (clip.additive.type == AdditiveType::None) ==
                            (source.additive.type == AdditiveType::None) &&
                        IsUsable(change.to);
            return Result<void>::Success();
        });
    return read ? Result<bool>::Success(isMatched) : Result<bool>::Failure(read.Error());
}

// 합친 클립의 목록이다. changes는 부모의 클립마다 하나다.
struct MergedClips {
    explicit MergedClips(Allocator& allocator) noexcept
        : clips(allocator), changes(allocator), hasReplaced(allocator) {
    }

    // handle을 넣고 번호를 준다. 바꾼 클립과 같은 것이 둘이 되면 하나로 합친다. 부모에 처음부터 둘
    // 있던 클립은 검증이 알리도록 그대로 둔다.
    Result<uint32> Add(ObjectHandle handle, bool isReplaced) noexcept {
        for (usize at = 0; !handle.IsNull() && at < clips.Size(); ++at) {
            if (clips[at] == handle && (isReplaced || hasReplaced[at])) {
                return Result<uint32>::Success(static_cast<uint32>(at));
            }
        }

        auto added = clips.TryPushBack(handle);
        added = added ? hasReplaced.TryPushBack(isReplaced) : Move(added);
        return added ? Result<uint32>::Success(static_cast<uint32>(clips.Size() - 1))
                     : Result<uint32>::Failure(added.Error());
    }

    Array<ObjectHandle> clips;
    Array<ClipChange> changes;
    Array<bool> hasReplaced;
};

// 부모의 클립 하나를 합친 목록에 넣는다.
Result<void> MergeClip(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const ChildLink& link, ObjectHandle handle, MergedClips& merged,
                       Array<AnimationCompositionDiagnostic>& issues) noexcept {
    ClipChange change;
    ObjectHandle used = handle;
    // 빈 참조와 풀리지 않는 클립은 그대로 넣는다. 검증이 알린다.
    auto read = Result<void>::Success();
    if (!handle.IsNull()) {
        (void)Read<AnimationClip>(
            registry, access, handle, [&](const AnimationClip& clip) noexcept {
                const usize at = FindReplacement(link.replacements.View(), clip.Id());
                if (at == link.replacements.Size()) {
                    return Result<void>::Success();
                }

                const ObjectHandle target = link.replacements[at].target;
                const auto matched =
                    ReadChange(registry, access, clip, link.skeleton, target, change);
                change.isReplaced = target != handle && matched && matched.Value();
                if (change.isReplaced) {
                    used = target;
                } else {
                    read = AddIssue(issues, Issue::Substitution, static_cast<uint32>(at));
                }

                return Result<void>::Success();
            });
    }

    if (!read) {
        return read;
    }

    const auto number = merged.Add(used, change.isReplaced);
    if (!number) {
        return Result<void>::Failure(number.Error());
    }

    change.number = number.Value();
    return merged.changes.TryPushBack(change);
}

// 같은 source의 바꾸기가 둘이면 뒤의 것이 문제다.
Result<void> CheckDuplicates(Span<const Replacement> replacements,
                             Array<AnimationCompositionDiagnostic>& issues) noexcept {
    for (usize at = 0; at < replacements.Size(); ++at) {
        const Replacement& item = replacements[at];
        if (item.source.IsNull() || item.target.IsNull()) {
            continue;
        }

        const usize first = FindReplacement(replacements, item.source);
        if (first == at) {
            continue;
        }

        if (auto added = AddIssue(issues, Issue::Substitution, static_cast<uint32>(at),
                                  static_cast<uint32>(first));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// segment를 바뀐 클립에 맞춘다. 타임라인의 길이는 그대로다(14.2절 3).
void ConvertSegment(const ClipChange& change, AnimationCompositionSegment& segment) noexcept {
    const double start = segment.clipStartTime;
    const double end = segment.clipEndTime;
    if (!IsUsable(change.from) || !(end > start) || !math::IsFinite(start) ||
        !math::IsFinite(end)) {
        // 옮길 수 없는 값은 그대로 두고 검증이 알린다.
        return;
    }

    const double scale = change.to.length / change.from.length;
    const float length = static_cast<float>(change.to.length);
    const float newStart = static_cast<float>(start * scale);
    float newEnd = static_cast<float>(end * scale);
    // 부모의 끝은 허용 오차만큼 클립을 넘을 수 있다. 그대로 늘리면 오차도 함께 늘어난다.
    if (newEnd > length ||
        math::Abs(end - change.from.length) <= AnimationCompositionTimeTolerance) {
        newEnd = length;
    }

    const double range = static_cast<double>(newEnd) - static_cast<double>(newStart);
    if (!(range > 0.0)) {
        return;
    }

    // float로 줄인 범위에서 구해 길이를 지킨다.
    segment.clipStartTime = newStart;
    segment.clipEndTime = newEnd;
    segment.playRate = static_cast<float>(static_cast<double>(segment.playRate) *
                                          math::Abs(change.from.rateScale / change.to.rateScale) *
                                          (range / (end - start)));
}

Result<void> CopyTracks(const AnimationComposition& parent, Span<const ClipChange> changes,
                        Array<AnimationCompositionSlotTrack>& out) noexcept {
    out.Clear();
    auto done = out.TryReserve(parent.slotTracks.Size());
    for (usize at = 0; done && at < parent.slotTracks.Size(); ++at) {
        AnimationCompositionSlotTrack track(out.GetAllocator());
        done = GeneratedType<AnimationCompositionSlotTrack>::CopyValue(track, parent.slotTracks[at],
                                                                       out.GetAllocator());
        for (AnimationCompositionSegment& segment : track.segments) {
            // 없는 번호는 합친 목록에서도 없는 번호로 남긴다.
            if (segment.clip >= changes.Size()) {
                segment.clip = AnimationCompositionNoIndex;
                continue;
            }

            const ClipChange& change = changes[segment.clip];
            segment.clip = change.number;
            if (change.isReplaced) {
                ConvertSegment(change, segment);
            }
        }

        done = done ? out.TryPushBack(Move(track)) : Move(done);
    }

    return done;
}

// 부모의 내용을 target에 쓴다. AnimationComposition에 필드를 더하면 여기와
// ClearMergedAnimationComposition에도 더한다(ChildComposition_CopiesEveryField 시험이 본다).
Result<void> WriteContent(ObjectRegistry& registry, const ObjectAccessContext& access,
                          const AnimationComposition& parent, const MergedClips& merged,
                          ObjectHandle handle, AnimationComposition& target) noexcept {
    target.eventTracks.Clear();
    target.sections.Clear();
    target.events.Clear();
    target.curves.Clear();
    auto done = CopyTracks(parent, merged.changes.View(), target.slotTracks);
    done = done ? target.eventTracks.TryAppend(parent.eventTracks.View()) : Move(done);
    done = done ? target.sections.TryAppend(parent.sections.View()) : Move(done);
    done = done ? CopyClipEvents(parent.events.View(), target.events) : Move(done);
    done = done ? CopyClipCurves(parent.curves.View(), target.curves) : Move(done);
    if (!done) {
        return done;
    }

    target.blendOutTriggerTime = parent.blendOutTriggerTime;
    target.autoBlendOut = parent.autoBlendOut;
    target.rateScale = parent.rateScale;
    target.timeStretchCurve = parent.timeStretchCurve;
    target.syncGroup = parent.syncGroup;
    target.syncSlot = parent.syncSlot;
    done = CopyBlend(registry, access, handle, parent.blendIn, target.blendIn);
    done =
        done ? CopyBlend(registry, access, handle, parent.blendOut, target.blendOut) : Move(done);
    return done ? registry.AssignReferences(access, handle, target.clips, merged.clips.View())
                : Move(done);
}

// 합친 내용을 잠깐 담는 컴포지션이다. 패키지 목록에 없으므로 저장과 쿠킹과 참조 찾기에 나오지
// 않는다.
class TemporaryComposition final {
public:
    TemporaryComposition(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : registry_(registry), access_(access) {
    }

    TemporaryComposition(const TemporaryComposition&) = delete;
    TemporaryComposition& operator=(const TemporaryComposition&) = delete;

    Result<void> Make(ObjectHandle skeleton) noexcept {
        const auto id = AssetId::TryNew();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        ConstructionContext transaction(registry_, access_);
        const auto package = NewPackage(transaction, id.Value(), PackageKind::Editor);
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        const auto object = NewRepresentativeAsset(transaction, package.Value(),
                                                   GeneratedType<AnimationComposition>::Id());
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        auto root = transaction.Commit();
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        package_ = Move(root.Value());
        object_ = object.Value();
        return Write(registry_, access_, object_, [&](AnimationComposition& value) noexcept {
            return registry_.SetReference(access_, object_, value.skeleton, skeleton);
        });
    }

    // 객체를 버린다. 버린 뒤에만 루트를 놓는다.
    Result<void> Discard() noexcept {
        if (package_.Handle().IsNull()) {
            return Result<void>::Success();
        }

        auto discarded = registry_.Discard(access_, package_.Handle());
        if (discarded) {
            package_ = {};
            object_ = {};
        }

        return discarded;
    }

    ObjectHandle Object() const noexcept {
        return object_;
    }

private:
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    RootRef<rocks::Object> package_;
    ObjectHandle object_{};
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace child_animation_composition

bool IsChildAnimationComposition(const AnimationComposition& composition) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return !composition.parent.Handle().IsNull();
#else
    (void)composition;
    return false;
#endif
}

Result<void>
MergeChildAnimationComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle child, ObjectHandle target,
                               Array<AnimationCompositionDiagnostic>& issues) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    using namespace child_animation_composition;
    Allocator& allocator = issues.GetAllocator();
    ChildLink link(allocator);
    auto done = ReadLink(registry, access, child, link);
    done = done ? CheckParent(registry, access, child, link, issues) : Move(done);
    done = done ? CheckDuplicates(link.replacements.View(), issues) : Move(done);
    if (!done) {
        return done;
    }

    return Read<AnimationComposition>(
        registry, access, link.parent, [&](const AnimationComposition& parent) noexcept {
            MergedClips merged(allocator);
            auto step = Result<void>::Success();
            for (usize at = 0; step && at < parent.clips.Size(); ++at) {
                step = MergeClip(registry, access, link, parent.clips.View()[at], merged, issues);
            }

            return step ? Write(registry, access, target,
                                [&](AnimationComposition& value) noexcept {
                                    return WriteContent(registry, access, parent, merged, target,
                                                        value);
                                })
                        : Move(step);
        });
#else
    (void)registry;
    (void)access;
    (void)child;
    (void)target;
    (void)issues;
    return Result<void>::Failure(ErrorCode::InvalidArgument);
#endif
}

Result<void> ClearMergedAnimationComposition(ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             ObjectHandle composition) noexcept {
    using namespace child_animation_composition;
    return Write(registry, access, composition, [&](AnimationComposition& value) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        value.eventTracks.Clear();
#endif
        value.slotTracks.Clear();
        value.sections.Clear();
        value.events.Clear();
        value.curves.Clear();
        value.blendOutTriggerTime = -1.0f;
        value.autoBlendOut = true;
        value.rateScale = 1.0f;
        value.timeStretchCurve = {};
        value.syncGroup = {};
        value.syncSlot = {};
        const AnimationCompositionBlend blend;
        auto done = CopyBlend(registry, access, composition, blend, value.blendIn);
        done = done ? CopyBlend(registry, access, composition, blend, value.blendOut) : Move(done);
        return done ? registry.ClearReferences(access, composition, value.clips) : Move(done);
    });
}

Result<void>
ReadMergedAnimationComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle composition, const AnimationCompositionReader& read,
                               Array<AnimationCompositionDiagnostic>* issues) noexcept {
    using namespace child_animation_composition;
    const auto run = [&read](const AnimationComposition& value) noexcept {
        return read.Execute(value);
    };
#if ROCKS_WITH_EDITOR_DATA
    bool isChild = false;
    ObjectHandle skeleton{};
    auto looked = Read<AnimationComposition>(registry, access, composition,
                                             [&](const AnimationComposition& value) noexcept {
                                                 isChild = IsChildAnimationComposition(value);
                                                 skeleton = value.skeleton.Handle();
                                                 return Result<void>::Success();
                                             });
    if (!looked) {
        return looked;
    }

    if (isChild) {
        Array<AnimationCompositionDiagnostic> ignored(registry.ObjectAllocator());
        TemporaryComposition temporary(registry, access);
        auto done = temporary.Make(skeleton);
        done =
            done ? MergeChildAnimationComposition(registry, access, composition, temporary.Object(),
                                                  issues != nullptr ? *issues : ignored)
                 : Move(done);
        done = done ? Read<AnimationComposition>(registry, access, temporary.Object(), run)
                    : Move(done);
        auto discarded = temporary.Discard();
        // 읽기의 오류가 먼저다.
        return done ? Move(discarded) : Move(done);
    }
#else
    (void)issues;
#endif
    return Read<AnimationComposition>(registry, access, composition, run);
}

} // namespace rocks
