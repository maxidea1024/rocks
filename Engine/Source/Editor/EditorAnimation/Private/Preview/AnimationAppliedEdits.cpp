#include "AnimationAppliedEdits.h"

#include "../EditorAnimationLog.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks::editor {

AnimationAppliedEdits::~AnimationAppliedEdits() noexcept {
    Stop();
}

Result<void> AnimationAppliedEdits::Start(const AnimationAppliedEditsArgs& args,
                                          const AnimationEditState& state) noexcept {
    if (args.asset.IsNull() || args.previewDomain.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!asset_.IsNull()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    asset_ = args.asset;
    preview_ = AssetId{DeriveGuid(args.previewDomain, args.asset.value, Guid{})};
    seenRevision_ = state.revision;
    if (args.edits == nullptr) {
        return Result<void>::Success();
    }

    auto held = args.edits->Hold(asset_, preview_, false);
    if (!held) {
        // NotReady는 사람 없는 실행이다.
        if (held.Error() != ErrorCode::NotReady) {
            Log::Error(LogEditorAnimation,
                       "The preview of {Asset} could not be separated from the level ({Error}); "
                       "changes show in the level at once",
                       asset_, ErrorCodeName(held.Error()));
        }

        return Result<void>::Success();
    }

    hold_ = Move(held.Value());
    hold_.UpdateOnRequestOnly();
    // 붙잡으며 쓴 사본은 지금 문서다. 문제가 있으면 고친 뒤에 다시 쓴다.
    hasPlayable_ = hold_.HasPreview() && state.isPlayable;
    needsPreview_ = !hasPlayable_;
    if (hasPlayable_) {
        writtenRevision_ = state.revision;
    }

    return Result<void>::Success();
}

void AnimationAppliedEdits::Update(const AnimationEditState& state) noexcept {
    if (asset_.IsNull()) {
        return;
    }

    if (seenRevision_ != state.revision) {
        seenRevision_ = state.revision;
        needsPreview_ = true;
    }

    UpdatePreview(state);
    // 쓰는 중에 처음 재생하면 읽고 나서 바로 다시 읽느라 기준 자세가 번쩍인다.
    isReady_ = isReady_ ||
               (state.isPlayable && (PlaysOriginal() || (hasPlayable_ && hold_.HasPreview() &&
                                                         !needsPreview_ && !hold_.IsUpdating())));
}

void AnimationAppliedEdits::UpdatePreview(const AnimationEditState& state) noexcept {
    // 쓸 수 없는 동안에는 적어 둔 채 기다린다. 처음 저장하면 쓴다.
    if (!needsPreview_ || !hold_.IsActive() || !state.isPlayable || state.isChanging ||
        hold_.WhyNoPreview() != UnshownEditsReason::None) {
        return;
    }

    auto updated = hold_.UpdatePreview(PreviewChange::Edited);
    if (!updated) {
        // 까닭은 셸이 남겼다. 다음 변경까지 되풀이하지 않는다.
        needsPreview_ = false;
        hasFailed_ = true;
        return;
    }

    // 거짓이면 아직 쓸 수 없다. 다음 프레임에 다시 부른다.
    if (updated.Value()) {
        needsPreview_ = false;
        hasPlayable_ = true;
        hasFailed_ = false;
        writtenRevision_ = state.revision;
    }
}

void AnimationAppliedEdits::Stop() noexcept {
    hold_.Reset();
    writtenRevision_ = NullOpt;
    asset_ = {};
    preview_ = {};
    needsPreview_ = false;
    hasPlayable_ = false;
    hasFailed_ = false;
    isReady_ = false;
}

bool AnimationAppliedEdits::PlaysOriginal() const noexcept {
    return !hold_.IsActive() ||
           (!hold_.HasPreview() && hold_.WhyNoPreview() == UnshownEditsReason::ReadOnly);
}

AssetId AnimationAppliedEdits::ShownAsset() const noexcept {
    if (!isReady_) {
        return {};
    }

    return PlaysOriginal() ? asset_ : preview_;
}

Optional<uint64> AnimationAppliedEdits::WrittenRevision() const noexcept {
    if (asset_.IsNull()) {
        return NullOpt;
    }

    // 원래 에셋에는 고치는 대로 들어간다.
    return PlaysOriginal() ? Optional<uint64>(seenRevision_) : writtenRevision_;
}

} // namespace rocks::editor
