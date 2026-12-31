#include "BuildBakeCandidate.h"

#include "../../Extract/ExtractGameLane.h"
#include "../../Extract/ExtractScene.h"
#include "../../IgnisAllocator.h"
#include "../AssignAtlasGroups.h"
#include "../BakeSessionFolder.h"
#include "../IsBakeCurrent.h"

#include <IgnisCore/Scene/BakeSceneFile.h>

namespace rocks::bake_session {

namespace BuildBakeCandidate_cpp {

namespace {

using bake_extract::ExtractGame;
using bake_extract::ExtractGameLane;
using bake_extract::ExtractJobKind;

Result<void> CheckCurrent(ExtractGameLane& lane, StringView version,
                          BakeCandidateScene& out) noexcept {
    return lane.Run(ExtractJobKind::CheckCurrent, [&](ExtractGame& game) noexcept {
        auto current = IsSceneCurrent(game.world, game.packages, *out.extracted, version);
        out.isCurrent = current && current.Value();
        return current ? Result<void>::Success() : Result<void>::Failure(current.Error());
    });
}

// 장면의 byte와 revision을 만들고, 도는 시도와 다르면 새 폴더에 쓰고 미리보기를 준비한다.
Result<void> PackScene(const BakeCandidateDesc& desc, BakeCandidateScene& out) noexcept {
    Array<uint8> bytes(detail::IgnisAllocator());
    if (auto packed = WriteBakeScene(out.extracted->scene, bytes); !packed) {
        return packed;
    }

    auto revision = ReadBakeSceneRevision(bytes.View());
    if (!revision) {
        return Result<void>::Failure(revision.Error());
    }

    out.revision = revision.Value();
    if (desc.running.HasValue() && desc.running.Value() == out.revision) {
        out.extracted->scene = BakeScene(detail::IgnisAllocator());
        return Result<void>::Success();
    }

    if (auto opened = desc.folder->Open(out.revision, bytes.View(), desc.kept.View(), out.folder);
        !opened) {
        return opened;
    }

    // 그림은 클 수 있다. 버릴 장면이면 만들지 않는다.
    if (auto running = desc.extract.cancel.CheckCancelled(); !running) {
        return running;
    }

    if (desc.preparesPreview) {
        bake_preview::PrepareBakePreview(*out.extracted, desc.maximumPreviewBytes,
                                         desc.previewCancel, out.preview);
    }

    return Result<void>::Success();
}

Result<void> Build(ExtractGameLane& lane, const BakeCandidateDesc& desc,
                   BakeCandidateScene& out) noexcept {
    auto extracted = UniquePtr<BakeExtractResult>::TryMake(detail::IgnisAllocator());
    if (!extracted) {
        return Result<void>::Failure(extracted.Error());
    }

    out.extracted = Move(extracted.Value());
    BakeExtractResult& result = *out.extracted;
    if (auto ran = bake_extract::ExtractScene(lane, desc.extract, result); !ran) {
        return ran;
    }

    if (!desc.currentVersion.IsEmpty() && result.status != BakeExtractStatus::Blocked) {
        if (auto checked = CheckCurrent(lane, desc.currentVersion, out); !checked) {
            return checked;
        }
    }

    if (result.status != BakeExtractStatus::Ok || out.isCurrent) {
        return Result<void>::Success();
    }

    auto grouped = lane.Run(ExtractJobKind::AssignAtlasGroups, [&](ExtractGame& game) noexcept {
        return AssignAtlasGroups(game.world, game.packages, desc.streamingRows, result);
    });
    if (!grouped) {
        return grouped;
    }

    if (auto running = desc.extract.cancel.CheckCancelled(); !running) {
        return running;
    }

    return PackScene(desc, out);
}

} // namespace

} // namespace BuildBakeCandidate_cpp

BakeCandidateDesc::BakeCandidateDesc() noexcept : kept(detail::IgnisAllocator()) {
}

Result<void> BuildBakeCandidate(bake_extract::ExtractGameLane& lane, const BakeCandidateDesc& desc,
                                BakeCandidateScene& out) noexcept {
    out = BakeCandidateScene();
    auto built = BuildBakeCandidate_cpp::Build(lane, desc, out);
    if (!built) {
        out = BakeCandidateScene();
    }

    return built;
}

} // namespace rocks::bake_session
