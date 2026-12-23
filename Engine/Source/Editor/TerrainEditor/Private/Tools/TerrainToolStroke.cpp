// 도구 누름 하나의 진행(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainTool.h"
#include "TerrainToolStroke.h"
#include "TerrainToolTarget.h"
#include "TerrainToolTransaction.h"

#include <Core/Assert.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainComponentStroke.h>

namespace rocks {

TerrainToolStroke::TerrainToolStroke(TerrainToolTarget& target) noexcept : target_(target) {
}

TerrainToolStroke::~TerrainToolStroke() {
    if (IsActive()) {
        End();
    }
}

bool TerrainToolStroke::Begin(TerrainTool& tool, const TerrainToolHit& hit,
                              int32 brushSize) noexcept {
    ROCKS_ASSERT(!IsActive());
    auto transaction = UniquePtr<TerrainToolTransaction>::TryMake(TerrainAllocator(), target_,
                                                                  tool.TransactionTitle());
    Result<void> begun =
        transaction ? tool.Begin(target_, hit) : Result<void>::Failure(transaction.Error());
    if (!begun) {
        Log::Error(LogTerrainEditor, "\"{Title}\" could not start: {Error}",
                   tool.TransactionTitle(), ErrorCodeName(begun.Error()));
        return false;
    }

    transaction_ = Move(transaction.Value());
    tool_ = &tool;
    brushSize_ = brushSize;
    keys_.Clear();
    Result<void> applied = AddSegment(hit.position, hit.position);
    if (applied) {
        last_ = hit.position;
        applied = tool_->Apply(target_, *transaction_, keys_.View());
    }

    if (!applied) {
        Fail(applied.Error());
    }

    return true;
}

void TerrainToolStroke::AddRay(const Ray<double>& ray) noexcept {
    if (!IsActive()) {
        return;
    }

    if (auto added = rays_.TryPushBack(ray); !added) {
        Fail(added.Error());
    }
}

Result<void> TerrainToolStroke::AddSegment(const Vec2d& from, const Vec2d& to) noexcept {
    if (auto covered = TerrainComponentStrokeKeys(from, to, target_.ComponentSizeQuads(),
                                                  brushSize_, segment_);
        !covered) {
        return covered;
    }

    return keys_.TryAppend(segment_.View());
}

Result<void> TerrainToolStroke::GatherKeys() noexcept {
    keys_.Clear();
    for (const Ray<double>& ray : rays_) {
        const Optional<TerrainToolHit> hit = tool_->Locate(target_, ray);
        if (!hit) {
            last_.Reset();
            continue;
        }

        if (auto added = AddSegment(last_ ? *last_ : hit->position, hit->position); !added) {
            return added;
        }

        last_ = hit->position;
    }

    // 선분마다 겹치는 칸을 뺀다(먼저 지나간 자리를 남긴다).
    HashSet<uint64> seen(TerrainAllocator());
    if (auto reserved = seen.Reserve(keys_.Size()); !reserved) {
        return reserved;
    }

    usize kept = 0;
    for (usize index = 0; index < keys_.Size(); ++index) {
        const uint64 packed = TerrainComponentKeys::Pack(keys_[index]);
        if (seen.Contains(packed)) {
            continue;
        }

        if (auto added = seen.Add(packed); !added) {
            return Result<void>::Failure(added.Error());
        }

        keys_[kept++] = keys_[index];
    }

    return keys_.TryResize(kept);
}

Result<void> TerrainToolStroke::ApplyPending() noexcept {
    if (rays_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto gathered = GatherKeys();
    rays_.Clear();
    if (!gathered || keys_.IsEmpty()) {
        return gathered;
    }

    return tool_->Apply(target_, *transaction_, keys_.View());
}

void TerrainToolStroke::Apply() noexcept {
    if (!IsActive()) {
        return;
    }

    if (auto applied = ApplyPending(); !applied) {
        Fail(applied.Error());
    }
}

void TerrainToolStroke::End() noexcept {
    if (!IsActive()) {
        return;
    }

    Result<void> ended = ApplyPending();
    if (ended) {
        ended = tool_->End(target_, *transaction_);
    }

    if (!ended) {
        Fail(ended.Error());
        return;
    }

    transaction_->Close();
    Clear();
}

void TerrainToolStroke::Cancel() noexcept {
    if (!IsActive()) {
        return;
    }

    if (transaction_->IsOpen()) {
        tool_->Cancel(target_);
        transaction_->Cancel();
    }

    Clear();
}

void TerrainToolStroke::Fail(ErrorCode error) noexcept {
    Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}",
               tool_->TransactionTitle(), ErrorCodeName(error));
    Cancel();
}

void TerrainToolStroke::Clear() noexcept {
    transaction_.Reset();
    tool_ = nullptr;
    rays_.Clear();
    last_.Reset();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
