#include "CookDependencyBudget.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace {

constexpr LogCategory LogCookBudget{"AssetCooker"};

// 로그에 적는 가장 큰 에셋 수다.
constexpr usize BudgetLargestCount = 5;
constexpr uint64 BudgetKb = 1024;

// 폐포를 걷는 상태다(항목 번호로 센다 — 뿌리마다 다시 쓴다).
struct BudgetWalk {
    explicit BudgetWalk(Allocator& allocator) noexcept : visited(allocator), work(allocator) {
    }

    // 항목마다 마지막으로 닿은 뿌리 번호 + 1이다(0은 아직).
    Array<usize> visited;
    Array<usize> work;
};

// root와 Hard 의존 폐포의 항목 번호를 walk.work에 모은다.
Result<void> WalkHardClosure(const CookedManifest& manifest, usize root,
                             BudgetWalk& walk) noexcept {
    walk.work.Clear();
    walk.visited[root] = root + 1;
    if (auto pushed = walk.work.TryPushBack(root); !pushed) {
        return pushed;
    }

    for (usize at = 0; at < walk.work.Size(); ++at) {
        const CookedManifestEntry& entry = manifest.entries[walk.work[at]];
        for (const CookedManifestDependency& dependency : entry.dependencies) {
            if (dependency.kind != PackageDependencyKind::Hard) {
                continue;
            }

            // 없는 Hard 대상은 매니페스트 쓰기가 거부한다.
            const CookedManifestEntry* found = manifest.Find(dependency.asset);
            if (found == nullptr) {
                continue;
            }

            const usize target = static_cast<usize>(found - manifest.entries.Data());
            if (walk.visited[target] == root + 1) {
                continue;
            }

            walk.visited[target] = root + 1;
            if (auto pushed = walk.work.TryPushBack(target); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// 예산을 넘은 root를 알린다. walk.work는 그 폐포이고 여기서 큰 순서로 정렬한다.
Result<void> ReportOverBudget(Allocator& allocator, const CookedManifest& manifest, usize root,
                              uint64 total, uint64 budget, BudgetWalk& walk,
                              Array<CookDiagnostic>& diagnostics) noexcept {
    algo::Sort(walk.work.View(), [&manifest](usize left, usize right) noexcept {
        const uint64 leftBytes = manifest.entries[left].packageBytes;
        const uint64 rightBytes = manifest.entries[right].packageBytes;
        return leftBytes == rightBytes ? left < right : leftBytes > rightBytes;
    });
    StringBuilder<256> largest(allocator);
    for (usize at = 0; at < walk.work.Size() && at < BudgetLargestCount; ++at) {
        const CookedManifestEntry& entry = manifest.entries[walk.work[at]];
        largest.AppendFormat("{}{} ({} KB)", at == 0 ? "" : ", ", entry.pathHint.View(),
                             (entry.packageBytes + BudgetKb - 1) / BudgetKb);
    }

    const CookedManifestEntry& entry = manifest.entries[root];
    Log::Error(LogCookBudget,
               "{Path} ({Id}) keeps {Total} KB of packages loaded through hard references, over "
               "the profile limit of {Budget} KB. {Count} assets; the largest are {Largest}. Use "
               "soft references for assets it does not always need",
               entry.pathHint.View(), entry.asset, (total + BudgetKb - 1) / BudgetKb,
               budget / BudgetKb, walk.work.Size(), largest.View());
    return diagnostics.TryPushBack(CookDiagnostic{AssetDiagnosticCode::HardDependencyBudgetExceeded,
                                                  false, entry.asset,
                                                  manifest.entries[walk.work[0]].asset});
}

} // namespace

Result<void> CheckHardDependencyBudget(Allocator& allocator, const CookedManifest& manifest,
                                       uint64 budgetBytes, const CookProcessorTable* processors,
                                       Array<CookDiagnostic>& diagnostics) noexcept {
    BudgetWalk walk(allocator);
    if (auto sized = walk.visited.TryResize(manifest.entries.Size()); !sized) {
        return sized;
    }

    for (usize root = 0; root < manifest.entries.Size(); ++root) {
        const CookedManifestEntry& entry = manifest.entries[root];
        bool budgeted = (entry.flags & static_cast<uint32>(CookedManifestFlags::PrimaryAsset)) != 0;
        if (!budgeted && processors != nullptr) {
            auto processor = processors->Find(entry.type);
            if (!processor) {
                Log::Error(LogCookBudget,
                           "The hard dependency budget of {Path} ({Id}) cannot be checked: its "
                           "asset type {Type} has no cook processor ({Error})",
                           entry.pathHint.View(), entry.asset, entry.type,
                           ErrorCodeName(processor.Error()));
                return Result<void>::Failure(processor.Error());
            }

            budgeted = processor.Value()->BudgetsHardDependencies();
        }

        if (!budgeted) {
            continue;
        }

        if (auto walked = WalkHardClosure(manifest, root, walk); !walked) {
            return walked;
        }

        uint64 total = 0;
        for (const usize member : walk.work) {
            total += manifest.entries[member].packageBytes;
        }

        if (total <= budgetBytes) {
            continue;
        }

        if (auto reported =
                ReportOverBudget(allocator, manifest, root, total, budgetBytes, walk, diagnostics);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
