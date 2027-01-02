#include <Plume/PlumeLinkMaterialCollection.h>

#include "PlumeMaterialCandidates.h"

#include <Core/Error.h>
#include <Material/ParameterCollectionFlatten.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

namespace {

Result<void> LinkIssue(Array<PlumeMaterialLinkIssue>* issues, PlumeMaterialLinkIssueKind kind,
                       Name name, bool vector, int32 entry) noexcept {
    if (issues == nullptr) {
        return Result<void>::Success();
    }

    return issues->TryPushBack(PlumeMaterialLinkIssue{kind, name, vector, entry});
}

} // namespace

Result<void> PlumeLinkMaterialCollection(const PlumeCollectionLayout& layout,
                                         const FlattenedParameterCollection& material,
                                         NamePool& names, Array<PlumeCollectionMaterialLink>& links,
                                         Array<PlumeMaterialLinkIssue>* issues) noexcept {
    links.Clear();
    if (issues != nullptr) {
        issues->Clear();
    }

    // 1) 이름마다 후보 하나(처음 나온 차례 — 깊은 base부터).
    Array<PlumeMaterialCandidate> candidates(links.GetAllocator());
    if (auto gathered = PlumeGatherMaterialCandidates(material, candidates); !gathered) {
        return gathered;
    }

    // 2) 후보마다 레이아웃 항목을 찾아 잇는다.
    const Span<const PlumeCollectionLayoutEntry> entries = layout.Entries();
    for (const PlumeMaterialCandidate& candidate : candidates) {
        auto text = names.Acquire(candidate.name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        const bool hasScalar = candidate.scalar >= 0;
        const bool hasVector = candidate.vector >= 0;
        const int32 entry = layout.Find(text.Value().View());
        if (entry < 0) {
            if (auto noted = LinkIssue(issues, PlumeMaterialLinkIssueKind::Missing, candidate.name,
                                       !hasScalar, -1);
                !noted) {
                return noted;
            }

            continue;
        }

        const PlumeTypeId type = entries[static_cast<usize>(entry)].type;
        const bool linkScalar = hasScalar && type == PlumeTypes::Float;
        const bool linkVector = !linkScalar && hasVector && type == PlumeTypes::Color;
        if (!linkScalar && !linkVector) {
            if (auto noted = LinkIssue(issues, PlumeMaterialLinkIssueKind::TypeMismatch,
                                       candidate.name, !hasScalar, entry);
                !noted) {
                return noted;
            }

            continue;
        }

        // 항목 순서로 넣는다(연결 표를 항목 번호로 훑는 쪽이 있다).
        const PlumeCollectionMaterialLink link{static_cast<uint32>(entry), candidate.name,
                                               linkVector};
        usize at = links.Size();
        while (at > 0 && links[at - 1].entry > link.entry) {
            --at;
        }

        if (auto inserted = links.TryInsert(link, at); !inserted) {
            return inserted;
        }

        if (hasScalar && hasVector) {
            if (auto noted = LinkIssue(issues, PlumeMaterialLinkIssueKind::BothKinds,
                                       candidate.name, linkVector, entry);
                !noted) {
                return noted;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeGatherMaterialCandidates(const FlattenedParameterCollection& material,
                                           Array<PlumeMaterialCandidate>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < material.names.Size(); ++index) {
        const Name name = material.names[index];
        PlumeMaterialCandidate* found = nullptr;
        for (PlumeMaterialCandidate& candidate : out) {
            if (candidate.name == name) {
                found = &candidate;
                break;
            }
        }

        if (found == nullptr) {
            if (auto added = out.TryPushBack(PlumeMaterialCandidate{name}); !added) {
                return added;
            }

            found = &out[out.Size() - 1];
        }

        const bool vector =
            material.entries[index].component == material::MaterialCollectionWholeVector;
        int32& slot = vector ? found->vector : found->scalar;
        if (slot < 0 || material.levels[index] > material.levels[static_cast<usize>(slot)]) {
            slot = static_cast<int32>(index);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
