#include <PolyteBuild/PolyteEncode.h>

namespace rocks {

PolyteTableCounts PolyteTableCountsOf(const PolyteEncodedMesh& mesh) noexcept {
    PolyteTableCounts counts;
    counts.pages = static_cast<uint32>(mesh.pages.Size());
    counts.rootPages = mesh.rootPageCount;
    counts.parts = static_cast<uint32>(mesh.parts.Size());
    counts.groups = static_cast<uint32>(mesh.groups.Size());
    counts.dependencies = static_cast<uint32>(mesh.pageDependencies.Size());
    counts.parents = static_cast<uint32>(mesh.groupParents.Size());
    counts.nodes = static_cast<uint32>(mesh.hierarchyWords.Size() / PolyteHierarchyNodeWords);
    counts.bones = mesh.boneCount;
    counts.nodeBoneWords = static_cast<uint32>(mesh.nodeBones.Size());
    counts.subtrees = static_cast<uint32>(mesh.subtrees.Size());
    counts.attachments = static_cast<uint32>(mesh.attachments.Size());
    counts.influenceRows =
        static_cast<uint32>(mesh.attachmentWords.Size() / PolyteAttachmentRowWords) -
        counts.attachments * PolyteAttachmentRows;
    return counts;
}

Result<void> AppendPolyteTables(const PolyteEncodedMesh& mesh, Array<uint32>& out) noexcept {
    const uint64 words = PolyteTableCountsOf(mesh).Words();
    if (auto reserved = out.TryReserve(out.Size() + static_cast<usize>(words)); !reserved) {
        return reserved;
    }

    const auto put = [&](uint32 word) noexcept { (void)out.TryPushBack(word); };
    for (const PolyteEncodedPage& page : mesh.pages) {
        put(page.clusterCount);
        put(page.firstPart);
        put(page.partCount);
        put(page.firstDependency);
        put(page.dependencyCount);
    }

    for (const PolytePartRecord& part : mesh.parts) {
        put(part.group);
        put(part.page);
        put(part.firstCluster);
        put(part.clusterCount);
        put(part.hierarchySlot);
    }

    for (const PolyteGroupRecord& group : mesh.groups) {
        put(group.firstPart);
        put(group.partCount);
        put(group.firstParent);
        put(group.parentCount);
        put(group.gateSlot);
        put(group.gateChild);
    }

    (void)out.TryAppend(mesh.pageDependencies.View());
    (void)out.TryAppend(mesh.groupParents.View());
    (void)out.TryAppend(mesh.hierarchyWords.View());
    (void)out.TryAppend(mesh.nodeBones.View());
    for (const PolyteSubtreeRecord& subtree : mesh.subtrees) {
        put(subtree.firstNode);
        put(subtree.depth);
    }

    (void)out.TryAppend(mesh.attachmentWords.View());
    return Result<void>::Success();
}

} // namespace rocks
