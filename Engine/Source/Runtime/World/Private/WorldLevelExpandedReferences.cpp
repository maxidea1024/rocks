#include "LevelReferenceRows.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Guid.h>
#include <Object/ObjectAccessContext.h>
#include <Object/PropertyPath.h>
#include <Platform/Fatal.h>
#include <World/Level.generated.h>
#include <World/LevelExpandedReference.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 펼친 노드 참조 행(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절)이다: 레벨 인코딩 동안 행을
// Level 필드에 넣는 맞바꾸기와, 편입·배치 펼치기 뒤 weak 값 되살리기.
namespace rocks {

namespace level_expanded_references {

// 행 경로를 표시용 텍스트로 쓴다(referrer 타입으로 — 쓰지 못하면 "?").
void FormatRowPath(ObjectRegistry& registry, const ObjectAccessContext& access,
                   ObjectHandle referrer, Span<const PathStep> steps, String& out) noexcept {
    out.Clear();
    if (!referrer.IsNull() && !steps.IsEmpty() &&
        FormatPropertyPath(registry, access, PathTarget(referrer), PropertyPath{steps}, out)) {
        return;
    }

    out.Clear();
    (void)out.TryAppend(StringView("?"));
}

// 대상 subPath의 표시 접미사다(비면 빈 문자열, 아니면 구분자 + 경로).
void FormatSubPath(StringView subPath, String& out) noexcept {
    out.Clear();
    if (subPath.IsEmpty()) {
        return;
    }

    (void)out.TryAppend(World::EntityRefPathSeparator);
    (void)out.TryAppend(subPath);
}

} // namespace level_expanded_references

LevelExpandedReferenceSwap::~LevelExpandedReferenceSwap() {
    End();
}

Result<void> LevelExpandedReferenceSwap::Begin(ObjectRegistry& registry,
                                               const ObjectAccessContext& access,
                                               ObjectHandle level,
                                               Array<LevelExpandedReference>& rows) noexcept {
    if (rows_ != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed = registry.Resolve<Level>(access, level);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto owner = borrowed.Value().Get();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    Array<LevelExpandedReference> held(Move(owner.Value()->expandedReferences_));
    owner.Value()->expandedReferences_ = Move(rows);
    rows = Move(held);
    registry_ = &registry;
    access_ = &access;
    level_ = level;
    rows_ = &rows;
    return Result<void>::Success();
}

void LevelExpandedReferenceSwap::End() noexcept {
    if (rows_ == nullptr) {
        return;
    }

    auto borrowed = registry_->Resolve<Level>(*access_, level_);
    if (!borrowed) {
        platform::Fatal("LevelExpandedReferenceSwap could not reach its level to restore the rows");
    }

    auto owner = borrowed.Value().Get();
    if (!owner) {
        platform::Fatal(
            "LevelExpandedReferenceSwap could not borrow its level to restore the rows");
    }

    Array<LevelExpandedReference> held(Move(owner.Value()->expandedReferences_));
    owner.Value()->expandedReferences_ = Move(*rows_);
    *rows_ = Move(held);
    rows_ = nullptr;
}

Result<LevelExpandedReferenceResult> World::ApplyLevelExpandedReferences(ObjectHandle level,
                                                                         bool cooked) noexcept {
    if (auto checked = CheckPlacementLevel(level); !checked) {
        return Result<LevelExpandedReferenceResult>::Failure(checked.Error());
    }

    // 행을 꺼낸다(되살리기가 referrer를 빌리므로 Level borrow 밖에서 쓴다). 오류면 되돌려 놓는다.
    Array<LevelExpandedReference> rows(allocator_);
    auto taken =
        With<Level>(level, [&](Level& owner) noexcept { rows = Move(owner.expandedReferences_); });
    if (!taken) {
        return Result<LevelExpandedReferenceResult>::Failure(taken.Error());
    }

    auto giveBack = [&](ErrorCode error) noexcept {
        (void)With<Level>(level,
                          [&](Level& owner) noexcept { owner.expandedReferences_ = Move(rows); });
        return Result<LevelExpandedReferenceResult>::Failure(error);
    };

    LogContextScope context("World", Name());
    LevelExpandedReferenceResult result;
    ObjectAccessScope scope(Access());
    // 보관할 행의 번호와 배열 원소 수다.
    struct Kept {
        uint32 row = 0;
        Array<uint32> counts;
    };
    Array<Kept> kept(allocator_);
    const bool keeps = !cooked && kind_ == WorldKind::Editor;
    const auto keep = [&](uint32 index) noexcept {
        Kept entry{index, Array<uint32>(allocator_)};
        auto noted = NoteOrphanedReference(rows[index], entry.counts);
        if (!noted || !noted.Value()) {
            return noted ? Result<void>::Success() : Result<void>::Failure(noted.Error());
        }

        return kept.TryPushBack(Move(entry));
    };
    String pathText(allocator_);
    String subPathText(allocator_);
    PathStep steps[MaxPropertyPathSteps];
    for (uint32 index = 0; index < rows.Size(); ++index) {
        const LevelExpandedReference& row = rows[index];
        const ObjectHandle referrer = row.referrer.Handle();
        const Span<const PathStep> path = level_reference_rows::LoadPath(row.path.View(), steps);
        const bool validPath = !path.IsEmpty();
        // 표시 텍스트는 고아·실패 갈래에서만 만든다(되살린 행은 로그가 없다).
        auto describe = [&]() noexcept {
            level_expanded_references::FormatRowPath(objects_, Access(), referrer, path, pathText);
            level_expanded_references::FormatSubPath(row.target.subPath.View(), subPathText);
        };
        if (referrer.IsNull() || !validPath) {
            describe();
            Log::Error(LogWorld,
                       "Level slot {Level} reference row to expanded prefab node {Entity}{SubPath} "
                       "has {Problem}; dropping it (PrefabPlacementReferenceOrphaned)",
                       level.slot, row.target.entity, subPathText.View(),
                       referrer.IsNull() ? StringView("no referrer")
                                         : StringView("an invalid path"));
            ++result.orphaned;
            continue;
        }

        // 행은 정의상 같은 Level이다 — World 전체 색인으로 넘어가지 않는다(같은 레벨을 레벨
        // 인스턴스와 보통 Level로 함께 올렸을 때 다른 Level의 Actor에 묶이지 않는다).
        const ObjectHandle actor = FindLevelEntity(row.target.entity, level);
        const ObjectHandle target =
            actor.IsNull() ? ObjectHandle{} : DescendEntityPath(actor, row.target.subPath.View());
        if (target.IsNull()) {
            if (auto noted = keeps ? keep(index) : Result<void>::Success(); !noted) {
                return giveBack(noted.Error());
            }

            describe();
            if (cooked) {
                Log::Error(LogWorld,
                           "Level slot {Level} reference from {Referrer} at {Path} to expanded "
                           "prefab node {Entity}{SubPath} was not found; leaving it null "
                           "(PrefabPlacementReferenceOrphaned)",
                           level.slot, referrer.slot, pathText.View(), row.target.entity,
                           subPathText.View());
            } else {
                Log::Warning(LogWorld,
                             "Level slot {Level} reference from {Referrer} at {Path} to expanded "
                             "prefab node {Entity}{SubPath} was not found; leaving it null "
                             "(PrefabPlacementReferenceOrphaned)",
                             level.slot, referrer.slot, pathText.View(), row.target.entity,
                             subPathText.View());
            }

            ++result.orphaned;
            continue;
        }

        if (auto restored =
                PathRestoreWeakReference(objects_, Access(), referrer, PropertyPath{path}, target);
            !restored) {
            if (restored.Error() == ErrorCode::OutOfMemory) {
                return giveBack(restored.Error());
            }

            if (auto noted = keeps ? keep(index) : Result<void>::Success(); !noted) {
                return giveBack(noted.Error());
            }

            describe();
            Log::Error(LogWorld,
                       "Level slot {Level} reference from {Referrer} at {Path} to expanded prefab "
                       "node {Entity}{SubPath} could not be restored ({Error}); leaving it "
                       "unchanged (PrefabPlacementReferenceOrphaned)",
                       level.slot, referrer.slot, pathText.View(), row.target.entity,
                       subPathText.View(), ErrorCodeName(restored.Error()));
            ++result.orphaned;
            continue;
        }

        ++result.applied;
    }

    if (!kept.IsEmpty()) {
        auto made = UniquePtr<detail::KeptLevelReferences>::TryMake(allocator_, allocator_);
        if (!made) {
            return giveBack(made.Error());
        }

        detail::KeptLevelReferences& held = *made.Value();
        if (auto reserved = held.entries.TryReserve(rows.Size()); !reserved) {
            return giveBack(reserved.Error());
        }

        // 이은 행도 저장한 순서를 알기 위해 함께 둔다. 여기부터는 실패하지 않는다.
        for (LevelExpandedReference& row : rows) {
            detail::KeptLevelReference entry(allocator_);
            entry.row = Move(row);
            (void)held.entries.TryPushBack(Move(entry));
        }

        for (Kept& entry : kept) {
            held.entries[entry.row].counts = Move(entry.counts);
            held.entries[entry.row].kept = true;
        }

        held.count = static_cast<uint32>(kept.Size());
        result.kept = held.count;
        FindLevelRecord(level)->keptReferences = Move(made.Value());
    }

    return Result<LevelExpandedReferenceResult>::Success(result);
}

} // namespace rocks
