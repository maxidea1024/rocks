#include "AssetDatabaseInternal.h"
#include "IndexOrder.h"
#include "IndexPublishPlan.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>

// 색인의 게시다(Docs/Design/AssetSystem 7.1절 34). 바뀐 항목과, 그것과 id나 경로가 같은 무리만
// 본다. 준비는 지금 색인의 내용을 바꾸지 않고 확정은 실패하지 않는다.
namespace rocks {

using asset_index_detail::IndexFlagChange;
using asset_index_detail::IndexPublishPlan;
using asset_index_detail::IndexTableEdit;

namespace AssetIndexPublish_cpp {

namespace {

// 진단의 자리다. 마운트, 파일 이름, 코드, 칸 순이고 이 넷이 모두 같은 진단은 둘이 아니다.
struct DiagnosticPlace {
    AssetMount mount;
    StringView fileName;
    AssetDiagnosticCode code;
    uint32 section;
};

DiagnosticPlace PlaceOf(const AssetIndexDiagnostic& diagnostic) noexcept {
    return {diagnostic.mount, diagnostic.fileName.View(), diagnostic.code, diagnostic.section};
}

bool IsBefore(const DiagnosticPlace& left, const DiagnosticPlace& right) noexcept {
    if (left.mount != right.mount) {
        return static_cast<uint8>(left.mount) < static_cast<uint8>(right.mount);
    }

    const int name = StringView::CompareBytes(left.fileName, right.fileName);
    if (name != 0) {
        return name < 0;
    }

    if (left.code != right.code) {
        return static_cast<uint32>(left.code) < static_cast<uint32>(right.code);
    }

    return left.section < right.section;
}

// 같은 값을 가진 항목의 무리 하나를 보는 기준이다.
struct NeighborRule {
    IndexTableEdit::Compare compare;
    AssetDiagnosticCode code;
    bool AssetIndexEntry::* flag;
};

// 같은 id·경로 진단을 다시 정하는 데 쓰는 것이다.
struct NeighborContext {
    Allocator& allocator;
    // 지금 진단과, 뺄 것의 표시다(같은 첨자).
    Span<const AssetIndexDiagnostic> diagnostics;
    Span<uint8> dropped;
    IndexPublishPlan& plan;
};

// entry의 옛 진단을 뺀다.
Result<void> DropNeighbor(NeighborContext& context, const AssetIndexEntry& entry,
                          AssetDiagnosticCode code) noexcept {
    String name(context.allocator);
    if (auto assigned = asset_database_detail::AssignDisplayName(name, entry.fileName.View());
        !assigned) {
        return assigned;
    }

    const DiagnosticPlace place{entry.mount, name.View(), code, 0};
    const usize at = algo::LowerBound(
        context.diagnostics, place,
        [](const AssetIndexDiagnostic& diagnostic, const DiagnosticPlace& probe) noexcept {
            return IsBefore(PlaceOf(diagnostic), probe);
        });
    if (at != context.diagnostics.Size() && !IsBefore(place, PlaceOf(context.diagnostics[at]))) {
        context.dropped[at] = 1;
    }

    return Result<void>::Success();
}

Result<void> AddNeighbor(NeighborContext& context, const AssetIndexEntry& entry,
                         const AssetIndexEntry& partner, AssetDiagnosticCode code) noexcept {
    AssetIndexDiagnostic diagnostic(context.allocator);
    diagnostic.code = code;
    diagnostic.error = ErrorCode::AlreadyExists;
    diagnostic.asset = entry.id;
    diagnostic.mount = entry.mount;
    diagnostic.relatedMount = partner.mount;
    if (auto assigned =
            asset_database_detail::AssignDisplayName(diagnostic.fileName, entry.fileName.View());
        !assigned) {
        return assigned;
    }

    if (auto assigned =
            asset_database_detail::AssignDisplayName(diagnostic.related, partner.fileName.View());
        !assigned) {
        return assigned;
    }

    return context.plan.neighbors.TryPushBack(Move(diagnostic));
}

// 게시한 뒤의 무리 하나(경로 순)에 표시와 진단을 정한다. 겹친 상대는 앞 이웃이고, 처음 것만 뒤
// 이웃이다.
Result<void> PlanGroup(NeighborContext& context, Span<AssetIndexEntry* const> group,
                       const NeighborRule& rule) noexcept {
    const bool isDuplicate = group.Size() > 1;
    for (usize at = 0; at < group.Size(); ++at) {
        AssetIndexEntry* entry = group[at];
        if (entry->*rule.flag != isDuplicate) {
            if (auto pushed =
                    context.plan.flags.TryPushBack(IndexFlagChange{entry, rule.flag, isDuplicate});
                !pushed) {
                return pushed;
            }
        }

        if (isDuplicate) {
            const AssetIndexEntry& partner = *group[at != 0 ? at - 1 : 1];
            if (auto added = AddNeighbor(context, *entry, partner, rule.code); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 바뀐 항목과 같은 값을 가진 무리마다 표시와 진단을 다시 정한다. table은 게시하기 전의 것이다.
Result<void> PlanNeighbors(NeighborContext& context, Span<AssetIndexEntry* const> table,
                           const IndexTableEdit& edit, const NeighborRule& rule) noexcept {
    const Span<const usize> removedAt = edit.RemovedAt();
    const Span<AssetIndexEntry* const> added = edit.Added();
    Array<AssetIndexEntry*> group(context.allocator);
    usize removed = 0;
    usize next = 0;
    while (removed < removedAt.Size() || next < added.Size()) {
        const AssetIndexEntry* probe = next < added.Size() ? added[next] : nullptr;
        if (removed < removedAt.Size()) {
            const AssetIndexEntry* gone = table[removedAt[removed]];
            if (probe == nullptr || rule.compare(*gone, *probe) < 0) {
                probe = gone;
            }
        }

        group.Clear();
        usize at = algo::LowerBound(
            table, probe,
            [&rule](const AssetIndexEntry* entry, const AssetIndexEntry* value) noexcept {
                return rule.compare(*entry, *value) < 0;
            });
        for (; at < table.Size() && rule.compare(*table[at], *probe) == 0; ++at) {
            AssetIndexEntry* entry = table[at];
            if (entry->*rule.flag) {
                if (auto dropped = DropNeighbor(context, *entry, rule.code); !dropped) {
                    return dropped;
                }
            }

            if (removed < removedAt.Size() && removedAt[removed] == at) {
                ++removed;
            } else if (auto pushed = group.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }

        const usize kept = group.Size();
        for (; next < added.Size() && rule.compare(*added[next], *probe) == 0; ++next) {
            if (auto pushed = group.TryPushBack(added[next]); !pushed) {
                return pushed;
            }
        }

        if (kept != 0 && kept != group.Size()) {
            algo::Sort(group.View(),
                       [](const AssetIndexEntry* left, const AssetIndexEntry* right) noexcept {
                           return asset_index_detail::CompareIndexPath(*left, *right) < 0;
                       });
        }

        if (auto planned = PlanGroup(context, group.View(), rule); !planned) {
            return planned;
        }
    }

    return Result<void>::Success();
}

// 남길 진단과 새 진단을 새 차례로 모은다. 바뀌는 것이 없으면 아무것도 하지 않는다.
Result<void> PlanDiagnostics(Span<AssetIndexDiagnostic> current, Span<const uint8> dropped,
                             Span<AssetIndexDiagnostic> found, IndexPublishPlan& plan) noexcept {
    usize kept = 0;
    for (const uint8 drop : dropped) {
        kept += drop == 0 ? 1 : 0;
    }

    if (kept == current.Size() && found.IsEmpty() && plan.neighbors.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize count = kept + found.Size() + plan.neighbors.Size();
    if (auto reserved = plan.diagnosticOrder.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < current.Size(); ++at) {
        if (dropped[at] == 0) {
            (void)plan.diagnosticOrder.TryPushBack(&current[at]);
        }
    }

    for (AssetIndexDiagnostic& diagnostic : found) {
        (void)plan.diagnosticOrder.TryPushBack(&diagnostic);
    }

    for (AssetIndexDiagnostic& diagnostic : plan.neighbors) {
        (void)plan.diagnosticOrder.TryPushBack(&diagnostic);
    }

    algo::Sort(plan.diagnosticOrder.View(),
               [](const AssetIndexDiagnostic* left, const AssetIndexDiagnostic* right) noexcept {
                   return IsBefore(PlaceOf(*left), PlaceOf(*right));
               });
    plan.hasDiagnostics = true;
    return plan.diagnostics.TryReserve(count);
}

// 같은 항목을 한 번만 남긴다.
void KeepUnique(Array<AssetIndexEntry*>& entries) noexcept {
    algo::Sort(entries.View(),
               [](const AssetIndexEntry* left, const AssetIndexEntry* right) noexcept {
                   return reinterpret_cast<usize>(left) < reinterpret_cast<usize>(right);
               });
    usize kept = 0;
    for (AssetIndexEntry* entry : entries) {
        if (kept == 0 || entries[kept - 1] != entry) {
            entries[kept] = entry;
            ++kept;
        }
    }

    (void)entries.TryResize(kept);
}

} // namespace

} // namespace AssetIndexPublish_cpp

AssetIndexRefresh::AssetIndexRefresh(Allocator& allocator) noexcept
    : added_(allocator), fileDiagnostics_(allocator), foundFolders_(allocator),
      folders_(allocator) {
}

AssetIndexRefresh::~AssetIndexRefresh() = default;

void AssetIndexRefresh::Reset() noexcept {
    ready_ = false;
    index_ = nullptr;
    publish_.Reset();
    added_.Clear();
    fileDiagnostics_.Clear();
    foundFolders_.Clear();
    folders_.Clear();
    hasFolders_ = false;
}

Result<void> AssetIndex::PlanPublish(Array<AssetIndexEntry*>& removed,
                                     Array<AssetIndexEntry>& added, Array<uint8>& dropped,
                                     Array<AssetIndexDiagnostic>& found,
                                     AssetIndexRefresh& plan) noexcept {
    using namespace AssetIndexPublish_cpp;
    ROCKS_ASSERT(dropped.Size() == diagnostics_.Size());
    auto made = UniquePtr<IndexPublishPlan>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    IndexPublishPlan& publish = *made.Value();
    KeepUnique(removed);
    for (AssetIndexEntry& entry : added) {
        entry.duplicatePath = false;
        entry.duplicateId = false;
    }

    if (auto planned = tables_.Plan(removed.View(), added, publish.tables); !planned) {
        return planned;
    }

    NeighborContext context{*allocator_, diagnostics_.View(), dropped.View(), publish};
    if (auto planned =
            PlanNeighbors(context, tables_.ByPath(), publish.tables.byPath,
                          {&asset_index_detail::CompareIndexKey, AssetDiagnosticCode::DuplicatePath,
                           &AssetIndexEntry::duplicatePath});
        !planned) {
        return planned;
    }

    if (auto planned =
            PlanNeighbors(context, tables_.ById(), publish.tables.byId,
                          {&asset_index_detail::CompareIndexId,
                           AssetDiagnosticCode::DuplicateAssetId, &AssetIndexEntry::duplicateId});
        !planned) {
        return planned;
    }

    if (auto planned = PlanDiagnostics(diagnostics_.View(), dropped.View(), found.View(), publish);
        !planned) {
        return planned;
    }

    plan.publish_ = Move(made.Value());
    plan.index_ = this;
    plan.revision_ = revision_;
    plan.ready_ = true;
    return Result<void>::Success();
}

void AssetIndex::CommitPublish(AssetIndexRefresh& plan) noexcept {
    ROCKS_ASSERT(plan.ready_ && plan.index_ == this && plan.revision_ == revision_);
    IndexPublishPlan& publish = *plan.publish_;
    const bool isChanged = !publish.tables.removed.IsEmpty() || !publish.tables.added.IsEmpty() ||
                           publish.hasDiagnostics || plan.hasFolders_;
    for (const IndexFlagChange& change : publish.flags) {
        change.entry->*change.flag = change.value;
    }

    tables_.Apply(publish.tables);
    if (publish.hasDiagnostics) {
        for (AssetIndexDiagnostic* diagnostic : publish.diagnosticOrder) {
            (void)publish.diagnostics.TryPushBack(Move(*diagnostic));
        }

        diagnostics_ = Move(publish.diagnostics);
    }

    if (plan.hasFolders_) {
        folders_ = Move(plan.folders_);
        plan.hasFolders_ = false;
    }

    // 바뀐 것이 없으면 보는 쪽이 다시 모으지 않게 세대를 그대로 둔다.
    revision_ += isChanged ? 1 : 0;
    plan.ready_ = false;
}

} // namespace rocks
