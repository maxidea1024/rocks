#include "PolyteAssemblyTestData.h"

#include <Core/Math/MathUtility.h>
#include <PolyteData/PolytePageView.h>
#include <TestSupport/Test.h>

#include "../../../../Shaders/Shared/PolyteLayout.h"

namespace rocks::polyte_test {

namespace layout = polyte_layout;

PolyteAttachmentTransform RandomPlacement(RandomStream& random, float reach, PlacementShape shape) {
    const float angle = random.NextFloatInRange(0.0f, 2.0f * math::Pi<float>);
    const float tilt = random.NextFloatInRange(0.0f, 2.0f * math::Pi<float>);
    const Vec3 x(math::Cos(angle), math::Sin(angle), 0.0f);
    const Vec3 side(-math::Sin(angle), math::Cos(angle), 0.0f);
    const Vec3 y = side * math::Cos(tilt) + Vec3::UnitZ() * math::Sin(tilt);
    PolyteAttachmentTransform transform;
    transform.axisX = x;
    transform.axisY = y;
    transform.axisZ = Cross(x, y);
    transform.origin =
        Vec3(random.NextFloatInRange(-1.0f, 1.0f), random.NextFloatInRange(-1.0f, 1.0f),
             random.NextFloatInRange(-1.0f, 1.0f)) *
        reach;
    if (shape == PlacementShape::Any) {
        transform.axisX = transform.axisX * random.NextFloatInRange(0.5f, 1.5f);
        transform.axisY = transform.axisY * random.NextFloatInRange(-1.5f, -0.5f) +
                          transform.axisX * random.NextFloatInRange(-0.5f, 0.5f);
        transform.axisZ = transform.axisZ * random.NextFloatInRange(0.5f, 1.5f);
    }

    return transform;
}

PolyteAssemblyPartInput PartInputOf(const TestMesh& mesh) noexcept {
    const PolyteDagInput input = mesh.Input();
    PolyteAssemblyPartInput part;
    part.vertices = input.vertices;
    part.indices = input.indices;
    part.triangleSections = input.triangleSections;
    return part;
}

void TestTree::Attach(uint32 count, float reach, PlacementShape shape, uint64 seed) {
    CHECK(parts.TryPushBack(PartInputOf(branch)) && parts.TryPushBack(PartInputOf(leaves)) &&
          parts.TryPushBack(PartInputOf(card)));
    RandomStream random(seed);
    for (uint32 index = 0; index < count * 3; ++index) {
        PolyteAttachment attachment;
        attachment.part = index % 3;
        attachment.transform = RandomPlacement(random, reach, shape);
        CHECK(attachments.TryPushBack(attachment));
    }
}

void TestTree::Fill(uint32 count, PlacementShape shape, uint64 seed) {
    MakeTorus(trunk, 60, 40);
    MakeSphere(branch, 20, 40);
    MakeLeaves(leaves, 300, 30.0f, 6.0f);
    MakeCards(card, 1);
    Attach(count, 300.0f, shape, seed);
}

void TestTree::FillSmall(uint64 seed) {
    MakeSphere(trunk, 6, 12);
    MakeSphere(branch, 6, 12);
    MakeLeaves(leaves, 40, 30.0f, 6.0f);
    MakeCards(card, 1);
    Attach(3, 200.0f, PlacementShape::Any, seed);
}

void TestTree::FollowBones(uint32 trunkBones, uint32 sharing) {
    skin.Fill(trunk, 2, trunkBones);
    for (uint32 index = 0; index < attachments.Size(); ++index) {
        PolyteAttachment& attachment = attachments[index];
        attachment.influenceCount = 3;
        attachment.bones[0] = static_cast<uint16>(trunkBones + index / sharing);
        attachment.weights[0] = 3000;
        attachment.bones[1] = 1;
        attachment.weights[1] = 1000;
        // 무게가 없는 영향의 본 번호는 보지 않는다.
        attachment.bones[2] = 65535;
        skin.boneCount = attachment.bones[0] + 1u;
    }
}

PolyteAssemblyInput TestTree::Input() const noexcept {
    PolyteAssemblyInput input;
    input.mesh = skin.influences != 0 ? skin.InputOf(trunk) : trunk.Input();
    input.parts = parts.View();
    input.attachments = attachments.View();
    return input;
}

void EncodedCover::Build(const PolyteEncodedMesh& mesh, uint32 sectionCount) {
    mesh_ = &mesh;
    uint32 clusters = 0;
    for (const PolyteEncodedPage& page : mesh.pages) {
        REQUIRE(pageStarts_.TryPushBack(clusters));
        clusters += page.clusterCount;
        auto opened = PolytePageView::Open(mesh.PageWords(page), sectionCount, mesh.boneCount,
                                           !mesh.attachments.IsEmpty());
        REQUIRE(opened);
        for (uint32 index = 0; index < page.clusterCount; ++index) {
            const PolytePageCluster cluster = opened.Value().Cluster(index);
            REQUIRE(groupOf_.TryPushBack(cluster.group));
            REQUIRE(finest_.TryPushBack(static_cast<uint8>(cluster.finest ? 1 : 0)));
        }
    }

    // 부품의 트리는 메시와 문의 트리 뒤에 부품 차례로 있다.
    const auto parts = static_cast<uint32>(mesh.subtrees.Size());
    REQUIRE(partGroups_.TryResize(usize{parts} + 1));
    for (uint32 number = 0; number < mesh.groups.Size(); ++number) {
        const uint32 slot = mesh.parts[mesh.groups[number].firstPart].hierarchySlot;
        const uint32 node = slot / layout::PolyteNodeChildren;
        uint32 owner = parts;
        for (uint32 part = 0; part < parts; ++part) {
            owner = node >= mesh.subtrees[part].firstNode ? part : owner;
        }

        // 묶음도 부품의 것이 부품 차례로 먼저 온다.
        CHECK(number == 0 || owner >= partOf_[number - 1]);
        REQUIRE(partOf_.TryPushBack(owner));
        for (uint32 later = owner + 1; later <= parts; ++later) {
            partGroups_[later] = number + 1;
        }
    }

    const auto attachments = static_cast<uint32>(mesh.attachments.Size());
    REQUIRE(holders_.TryResize(attachments));
    REQUIRE(attachedParts_.TryResize(attachments));
    uint32 found = 0;
    for (uint32 number = 0; number < mesh.groups.Size(); ++number) {
        const PolyteGroupRecord& group = mesh.groups[number];
        if (group.gateSlot == PolyteNoGate) {
            continue;
        }

        uint32 end = group.gateChild + 1;
        for (uint32 node = group.gateChild; node < end; ++node) {
            const uint32* const words = &mesh.hierarchyWords[usize{node} * layout::PolyteNodeWords];
            for (uint32 slot = 0; slot < layout::PolyteNodeChildren; ++slot) {
                const uint32* const info =
                    words + layout::PolyteNodeChildInfo + slot * layout::PolyteNodeChildInfoWords;
                if (info[3] != 0) {
                    REQUIRE(info[3] <= attachments);
                    holders_[info[3] - 1] = number;
                    attachedParts_[info[3] - 1] =
                        ReadPolyteAttachment(
                            mesh.attachmentWords.View().Slice(
                                usize{info[3] - 1} * PolyteAttachmentWords, PolyteAttachmentWords))
                            .part;
                    ++found;
                } else if (info[1] != 0) {
                    ++end;
                }
            }
        }
    }

    CHECK(found == attachments);
    REQUIRE(drawn_.TryResize(usize{clusters} * (attachments + 1)));
}

uint32 EncodedCover::Row(uint32 attachment) const noexcept {
    return attachment == PolyteNoAttachment ? 0 : attachment + 1;
}

void EncodedCover::Draw(uint32 page, uint32 cluster, uint32 attachment) {
    REQUIRE(page < pageStarts_.Size() && cluster < mesh_->pages[page].clusterCount);
    const uint32 number = pageStarts_[page] + cluster;
    // 붙임에서는 그 붙임의 부품만, 붙임 밖에서는 메시의 것만 고른다.
    CHECK(partOf_[groupOf_[number]] == (attachment == PolyteNoAttachment
                                            ? static_cast<uint32>(mesh_->subtrees.Size())
                                            : attachedParts_[attachment]));
    ++drawn_[usize{Row(attachment)} * groupOf_.Size() + number];
    ++drawnCount_;
}

void EncodedCover::CountAbove(uint32 firstGroup, uint32 endGroup, uint32 row, uint32 above,
                              Array<uint32>& counts) const {
    // 부모의 묶음은 번호가 더 크다.
    for (uint32 number = endGroup; number-- > firstGroup;) {
        const PolyteGroupRecord& group = mesh_->groups[number];
        uint32 count = above;
        for (uint32 index = 0; index < group.parentCount; ++index) {
            const uint32 place = mesh_->groupParents[group.firstParent + index];
            const uint32 parent =
                pageStarts_[place >> PolytePlacePageShift] + (place & PolytePlaceClusterMask);
            REQUIRE(groupOf_[parent] > number && groupOf_[parent] < endGroup);
            const uint32 here =
                drawn_[usize{row} * groupOf_.Size() + parent] + counts[groupOf_[parent]];
            CHECK(index == 0 || here == count);
            count = here;
        }

        counts[number] = count;
    }
}

uint32 EncodedCover::CheckAndClear() {
    Array<uint32> counts(drawn_.GetAllocator());
    CHECK(counts.TryResize(mesh_->groups.Size()));
    const auto groups = static_cast<uint32>(mesh_->groups.Size());
    const auto parts = static_cast<uint32>(mesh_->subtrees.Size());
    const auto check = [&](uint32 owner, uint32 row) {
        uint32 wrong = 0;
        for (usize cluster = 0; cluster < groupOf_.Size(); ++cluster) {
            const uint32 group = groupOf_[cluster];
            wrong += partOf_[group] == owner && finest_[cluster] != 0 &&
                             drawn_[usize{row} * groupOf_.Size() + cluster] + counts[group] != 1
                         ? 1
                         : 0;
        }

        CHECK(wrong == 0);
    };
    CountAbove(partGroups_[parts], groups, 0, 0, counts);
    check(parts, 0);
    for (uint32 attachment = 0; attachment < holders_.Size(); ++attachment) {
        const uint32 part = attachedParts_[attachment];
        CountAbove(partGroups_[part], partGroups_[part + 1], attachment + 1,
                   counts[holders_[attachment]], counts);
        check(part, attachment + 1);
    }

    for (uint8& count : drawn_) {
        count = 0;
    }

    const uint32 drawn = drawnCount_;
    drawnCount_ = 0;
    return drawn;
}

} // namespace rocks::polyte_test
