#include "../AssetObject.h"
#include "AnimationCompositionEdits.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationTools/ChildAnimationComposition.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/ObjectRegistry.h>

// 파생 컴포지션에서 클립을 바꾸고 부모에서 떼는 편집이다(Docs/Design/AnimationComposition 14.5절).
namespace rocks::editor {

// ---- 바꿀 수 있는지 ----

bool AnimationCompositionEdits::CanSubstitute() const noexcept {
    return args_.document != nullptr && !args_.document->IsReadOnly() && hasRead_ &&
           isParentUsable_ && IsWritableObject(*args_.packages, args_.composition);
}

bool AnimationCompositionEdits::CanReplaceClip(uint32 track, uint32 segment) const noexcept {
    return IsChild() ? CanSubstitute() && !ParentClip(track, segment).IsNull() : CanEdit();
}

bool AnimationCompositionEdits::IsSubstituted(uint32 track, uint32 segment) const noexcept {
    const AssetId source = ParentClip(track, segment);
    return !source.IsNull() && !(SegmentClip(track, segment) == source);
}

bool AnimationCompositionEdits::FitsSubstitution(AssetId source,
                                                 AdditiveType additiveType) const noexcept {
    for (uint32 track = 0; track < read_.TrackCount(); ++track) {
        bool usesSource = false;
        bool fits = true;
        for (uint32 segment = 0; segment < read_.SegmentCount(track); ++segment) {
            const uint32 clip = read_.FindSegmentValue(track, segment)->clip;
            const Optional<AdditiveType> known =
                clip < additiveTypes_.Size() ? additiveTypes_[clip] : Optional<AdditiveType>();
            const bool isSource = ParentClip(track, segment) == source;
            usesSource = usesSource || isSource;
            if (!known) {
                continue;
            }

            // 함께 바뀌는 세그먼트는 가산인지만 같으면 된다. 나머지와는 종류가 같아야 한다.
            fits = fits && (isSource ? (*known == AdditiveType::None) ==
                                           (additiveType == AdditiveType::None)
                                     : *known == additiveType);
        }

        if (usesSource && !fits) {
            return false;
        }
    }

    return true;
}

// ---- 편집 ----

Result<void> AnimationCompositionEdits::WriteSubstitution(AssetId source,
                                                          ObjectHandle target) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ObjectRegistry& registry = args_.packages->Registry();
    const ObjectAccessContext access = args_.packages->Access();
    return WriteObject<AnimationComposition>(
        registry, access, args_.composition, [&](AnimationComposition& child) noexcept {
            auto& items = child.substitutions;
            auto done = Result<void>::Success();
            // 겹친 것이 있어도 하나만 남긴다.
            for (usize at = items.Size(); done && at > 0; --at) {
                if (items[at - 1].source.asset == source) {
                    done = registry.RemoveElementAt(access, args_.composition, items, at - 1);
                }
            }

            if (!done || target.IsNull()) {
                return done;
            }

            const auto added = registry.AddElement(access, args_.composition, items);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            AnimationCompositionSubstitution& item = items[added.Value()];
            done = item.source.TryAssign(source, StringView());
            return done ? registry.SetElementReference(access, args_.composition, items,
                                                       added.Value(), item.target, target)
                        : Move(done);
        });
#else
    (void)source;
    (void)target;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> AnimationCompositionEdits::Substitute(StringView title, AssetId source,
                                                   AssetId target) noexcept {
    (void)Revision();
    if (isEditing_ || !CanSubstitute()) {
        return Result<void>::Failure(
            Fail(title, isEditing_ ? ErrorCode::Busy : ErrorCode::PermissionDenied));
    }

    const bool removes = target == source;
    usize same = 0;
    usize others = 0;
    for (const AnimationCompositionParentLink::Substitution& item : parent_.Substitutions()) {
        if (item.source == source) {
            ++(item.target == target ? same : others);
        }
    }

    // 이미 그 값이다.
    if (others == 0 && same == (removes ? 0u : 1u)) {
        return Result<void>::Success();
    }

    ObjectHandle clip;
    if (!removes) {
        const auto opened = OpenAssetObject(*args_.packages, target);
        if (!opened) {
            return Result<void>::Failure(Fail(title, opened.Error()));
        }

        clip = opened.Value();
    }

    return Record(title, RecordedWrite::CreateLambda(
                             [&]() noexcept { return WriteSubstitution(source, clip); }));
}

Result<void> AnimationCompositionEdits::WriteDetached() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ObjectRegistry& registry = args_.packages->Registry();
    const ObjectAccessContext access = args_.packages->Access();
    // 쓸 수 없는 바꾸기는 부모의 클립으로 남는다. 창이 이미 문제로 보이고 있다.
    Array<AnimationCompositionDiagnostic> issues(allocator_);
    if (auto merged = MergeChildAnimationComposition(registry, access, args_.composition,
                                                     args_.composition, issues);
        !merged) {
        return merged;
    }

    return WriteObject<AnimationComposition>(
        registry, access, args_.composition, [&](AnimationComposition& child) noexcept {
            auto done =
                registry.SetReference(access, args_.composition, child.parent, ObjectHandle{});
            return done ? registry.ClearElements(access, args_.composition, child.substitutions)
                        : Move(done);
        });
#else
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> AnimationCompositionEdits::Detach(StringView title) noexcept {
    (void)Revision();
    if (isEditing_ || !CanSubstitute()) {
        return Result<void>::Failure(
            Fail(title, isEditing_ ? ErrorCode::Busy : ErrorCode::PermissionDenied));
    }

    return Record(title,
                  RecordedWrite::CreateLambda([this]() noexcept { return WriteDetached(); }));
}

} // namespace rocks::editor
