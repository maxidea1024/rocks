#include <PolyteData/PolyteAttachmentTable.h>

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Shared/PolyteLayout.h>

namespace rocks {

namespace {

namespace polyte_attachment_table {

// float가 정확히 나타내는 가장 큰 정수의 범위다.
constexpr float MaxExactInteger = 16777216.0f;
// 가중치를 나눠 적으며 생기는 오차까지 받는다.
constexpr double WeightTolerance = 0.001;

float FloatOf(uint32 word) noexcept {
    return platform::BitCast<float>(word);
}

uint32 WordOf(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

uint32 IntegerOf(uint32 word) noexcept {
    return static_cast<uint32>(FloatOf(word));
}

// 0 이상 limit 미만의 정수를 적은 word인지다. −0은 받지 않는다.
bool IsIntegerBelow(uint32 word, uint32 limit) noexcept {
    const float value = FloatOf(word);
    if (!(value >= 0.0f && value < MaxExactInteger)) {
        return false;
    }

    const uint32 integer = static_cast<uint32>(value);
    return integer < limit && WordOf(static_cast<float>(integer)) == word;
}

bool AreInfluencesValid(Span<const uint32> table, const PolyteAttachmentRecord& record,
                        uint32 firstRow, uint32 bones) noexcept {
    const uint64 rows = table.Size() / PolyteAttachmentRowWords;
    const uint32 count = record.influenceCount;
    if (count == 0 || count > polyte_layout::PolyteLayoutMaxInfluences ||
        record.firstInfluenceRow < firstRow ||
        uint64{record.firstInfluenceRow} +
                (count + PolyteInfluencesPerRow - 1) / PolyteInfluencesPerRow >
            rows) {
        return false;
    }

    double total = 0.0;
    float before = 1.0f;
    for (uint32 index = 0; index < count; ++index) {
        const usize word = usize{record.firstInfluenceRow} * PolyteAttachmentRowWords + index * 2;
        const float weight = FloatOf(table[word + 1]);
        // 큰 것부터 적는다.
        if (!IsIntegerBelow(table[word], bones) || !(weight > 0.0f && weight <= before)) {
            return false;
        }

        before = weight;
        total += weight;
    }

    return math::Abs(total - 1.0) <= WeightTolerance;
}

} // namespace polyte_attachment_table

} // namespace

void WritePolyteAttachment(const PolyteAttachmentRecord& record, Span<uint32> words) noexcept {
    using namespace polyte_attachment_table;
    const PolyteAttachmentTransform& transform = record.transform;
    const float values[PolyteAttachmentWords] = {
        transform.axisX.x,
        transform.axisY.x,
        transform.axisZ.x,
        transform.origin.x,
        transform.axisX.y,
        transform.axisY.y,
        transform.axisZ.y,
        transform.origin.y,
        transform.axisX.z,
        transform.axisY.z,
        transform.axisZ.z,
        transform.origin.z,
        record.mirrored ? -record.stretch : record.stretch,
        static_cast<float>(record.firstInfluenceRow),
        static_cast<float>(record.influenceCount),
        static_cast<float>(record.part),
    };
    for (uint32 index = 0; index < PolyteAttachmentWords; ++index) {
        words[index] = WordOf(values[index]);
    }
}

PolyteAttachmentRecord ReadPolyteAttachment(Span<const uint32> words) noexcept {
    using namespace polyte_attachment_table;
    PolyteAttachmentRecord record;
    record.transform.axisX = Vec3(FloatOf(words[0]), FloatOf(words[4]), FloatOf(words[8]));
    record.transform.axisY = Vec3(FloatOf(words[1]), FloatOf(words[5]), FloatOf(words[9]));
    record.transform.axisZ = Vec3(FloatOf(words[2]), FloatOf(words[6]), FloatOf(words[10]));
    record.transform.origin = Vec3(FloatOf(words[3]), FloatOf(words[7]), FloatOf(words[11]));
    const float stretch = FloatOf(words[12]);
    record.stretch = math::Abs(stretch);
    record.mirrored = stretch < 0.0f;
    record.firstInfluenceRow = IntegerOf(words[13]);
    record.influenceCount = IntegerOf(words[14]);
    record.part = IntegerOf(words[15]);
    return record;
}

PolyteAttachmentInfluence ReadPolyteAttachmentInfluence(Span<const uint32> table,
                                                        const PolyteAttachmentRecord& record,
                                                        uint32 index) noexcept {
    using namespace polyte_attachment_table;
    const usize word = usize{record.firstInfluenceRow} * PolyteAttachmentRowWords + index * 2;
    return {IntegerOf(table[word]), FloatOf(table[word + 1])};
}

bool IsPolyteAttachmentTableValid(Span<const uint32> table, uint32 attachments, uint32 parts,
                                  uint32 bones) noexcept {
    using namespace polyte_attachment_table;
    const uint64 firstRow = uint64{attachments} * PolyteAttachmentRows;
    if (attachments > PolyteMaxAttachments || table.Size() % PolyteAttachmentRowWords != 0 ||
        table.Size() / PolyteAttachmentRowWords < firstRow ||
        (bones == 0 && table.Size() / PolyteAttachmentRowWords != firstRow)) {
        return false;
    }

    for (uint32 number = 0; number < attachments; ++number) {
        const Span<const uint32> words =
            table.Slice(usize{number} * PolyteAttachmentWords, PolyteAttachmentWords);
        // float를 정수로 바꾸기 전에 범위를 본다.
        if (!IsIntegerBelow(words[13], static_cast<uint32>(MaxExactInteger)) ||
            !IsIntegerBelow(words[14], static_cast<uint32>(MaxExactInteger)) ||
            !IsIntegerBelow(words[15], parts)) {
            return false;
        }

        const PolyteAttachmentRecord record = ReadPolyteAttachment(words);
        if (!IsPolyteAttachmentValid(record.transform) ||
            WordOf(record.stretch) != WordOf(PolyteAttachmentStretch(record.transform)) ||
            record.mirrored != (PolyteAttachmentDeterminant(record.transform) < 0.0)) {
            return false;
        }

        if (bones == 0) {
            if (record.influenceCount != 0 || record.firstInfluenceRow != 0) {
                return false;
            }
        } else if (!AreInfluencesValid(table, record, static_cast<uint32>(firstRow), bones)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
