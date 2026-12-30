#include "PolyteAttachmentCode.h"

#include <Core/Algorithms.h>
#include <Platform/Memory.h>

#include "PolyteAttachedRoots.h"
#include "PolyteInfluenceCode.h"

namespace rocks::polyte_build {

namespace {

namespace polyte_attachment_code {

struct AttachedInfluences {
    VertexInfluences influences;
    // 적는 차례의 붙임 번호다.
    uint32 attachment = 0;
};

// 영향의 내용만 견준다. 음수면 a가 앞이다.
int32 Compare(const VertexInfluences& a, const VertexInfluences& b) noexcept {
    if (a.count != b.count) {
        return a.count < b.count ? -1 : 1;
    }

    for (uint32 index = 0; index < a.count; ++index) {
        const InfluenceCode& left = a.items[index];
        const InfluenceCode& right = b.items[index];
        if (left.bone != right.bone) {
            return left.bone < right.bone ? -1 : 1;
        }

        if (left.weight != right.weight) {
            return left.weight < right.weight ? -1 : 1;
        }
    }

    return 0;
}

} // namespace polyte_attachment_code

} // namespace

Result<void> WriteAttachments(const PolyteDag& dag, uint32 weightBits,
                              PolyteEncodedMesh& out) noexcept {
    using namespace polyte_attachment_code;
    const auto count = static_cast<uint32>(out.attachments.Size());
    if (auto sized = out.attachmentWords.TryResize(usize{count} * PolyteAttachmentWords); !sized) {
        return sized;
    }

    Allocator& scratch = out.attachmentWords.GetAllocator();
    Array<PolyteAttachmentRecord> records(scratch);
    if (auto sized = records.TryResize(count); !sized) {
        return sized;
    }

    for (uint32 number = 0; number < count; ++number) {
        const PolyteAttachment& attachment = dag.attachments[out.attachments[number]];
        PolyteAttachmentRecord& record = records[number];
        record.transform = attachment.transform;
        record.stretch = PolyteAttachmentStretch(attachment.transform);
        record.mirrored = PolyteAttachmentDeterminant(attachment.transform) < 0.0;
        record.part = attachment.part;
    }

    if (weightBits != 0) {
        Array<AttachedInfluences> sorted(scratch);
        Array<float> row(scratch);
        if (!sorted.TryResize(count) || !row.TryResize(dag.set.format.Stride())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 number = 0; number < count; ++number) {
            WriteAttachmentInfluences(dag.attachments[out.attachments[number]], dag.set.format,
                                      row.View());
            sorted[number].influences = QuantizeInfluences(row.Data(), dag.set.format, weightBits);
            sorted[number].attachment = number;
        }

        algo::Sort(sorted.View(),
                   [](const AttachedInfluences& a, const AttachedInfluences& b) noexcept {
                       const int32 order = Compare(a.influences, b.influences);
                       return order != 0 ? order < 0 : a.attachment < b.attachment;
                   });
        const float unit = 1.0f / static_cast<float>((1u << weightBits) - 1u);
        for (uint32 index = 0; index < count; ++index) {
            const VertexInfluences& influences = sorted[index].influences;
            if (index == 0 || Compare(sorted[index - 1].influences, influences) != 0) {
                const usize first = out.attachmentWords.Size();
                const uint32 rows =
                    (influences.count + PolyteInfluencesPerRow - 1) / PolyteInfluencesPerRow;
                if (auto grown =
                        out.attachmentWords.TryResize(first + rows * PolyteAttachmentRowWords);
                    !grown) {
                    return grown;
                }

                for (uint32 influence = 0; influence < influences.count; ++influence) {
                    const InfluenceCode& item = influences.items[influence];
                    // 하나뿐이면 꼭 1이다.
                    const float weight =
                        influences.count == 1 ? 1.0f : static_cast<float>(item.weight) * unit;
                    out.attachmentWords[first + influence * 2] =
                        platform::BitCast<uint32>(static_cast<float>(item.bone));
                    out.attachmentWords[first + influence * 2 + 1] =
                        platform::BitCast<uint32>(weight);
                }

                records[sorted[index].attachment].firstInfluenceRow =
                    static_cast<uint32>(first / PolyteAttachmentRowWords);
            } else {
                records[sorted[index].attachment].firstInfluenceRow =
                    records[sorted[index - 1].attachment].firstInfluenceRow;
            }

            records[sorted[index].attachment].influenceCount = influences.count;
        }
    }

    for (uint32 number = 0; number < count; ++number) {
        WritePolyteAttachment(
            records[number], out.attachmentWords.View().Slice(usize{number} * PolyteAttachmentWords,
                                                              PolyteAttachmentWords));
    }

    return Result<void>::Success();
}

} // namespace rocks::polyte_build
