#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Unicode.h>
#include <Font/PrebakedFontData.h>
#include <Font/PrebakedFontMetrics.h>

// Docs/Design/Font 16.3·18.4절.
namespace rocks {

namespace {

namespace prebaked_font_metrics_file {

// 없는 문자를 대신하는 칸이다.
constexpr uint32 MissingCodePoint = 0x7F;
// 글꼴의 metric이 쓰는 em의 크기다(16.3절).
constexpr float MetricEm = 1024.0f;

float PositiveOrZero(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f ? value : 0.0f;
}

} // namespace prebaked_font_metrics_file

} // namespace

using namespace prebaked_font_metrics_file;

PrebakedFontMetrics::PrebakedFontMetrics(Allocator& allocator) noexcept
    : characters_(allocator), pages_(allocator), codePoints_(allocator) {
}

Result<void> PrebakedFontMetrics::Assign(const PrebakedFontData& data) noexcept {
    Array<FontCharacter> characters(characters_.GetAllocator());
    if (auto copied = characters.TryAppend(data.characters.View()); !copied) {
        return copied;
    }

    Array<FontPageInfo> pages(pages_.GetAllocator());
    if (auto copied = pages.TryAppend(data.pageInfos.View()); !copied) {
        return copied;
    }

    OrderedMap<uint32, uint16> codePoints(codePoints_.GetAllocator());
    if (auto reserved = codePoints.Reserve(data.codePointMap.Count()); !reserved) {
        return reserved;
    }

    for (const auto& entry : data.codePointMap) {
        if (auto inserted = codePoints.Insert(entry.key, entry.value); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    characters_ = Move(characters);
    pages_ = Move(pages);
    codePoints_ = Move(codePoints);
    kerning_ = data.kerning;
    emSize_ = PositiveOrZero(data.emScale) > 0.0f ? PositiveOrZero(MetricEm / data.emScale) : 0.0f;
    distanceFieldRadius_ = PositiveOrZero(data.distanceFieldRadius);
    leading_ = PositiveOrZero(data.leading / MetricEm * emSize_);
    height_ = PositiveOrZero((data.ascent + data.descent) / MetricEm * emSize_);
    for (const FontCharacter& character : characters_) {
        if (PageOf(character) != nullptr) {
            height_ = math::Max(height_, static_cast<float>(character.verticalOffset) +
                                             static_cast<float>(character.sizeV));
        }
    }

    return Result<void>::Success();
}

const FontCharacter* PrebakedFontMetrics::FindMapped(uint32 codePoint) const noexcept {
    usize index = codePoint;
    if (!codePoints_.IsEmpty()) {
        const uint16* const mapped = codePoints_.Find(codePoint);
        if (mapped == nullptr) {
            return nullptr;
        }

        index = *mapped;
    }

    return index < characters_.Size() ? &characters_[index] : nullptr;
}

const FontCharacter* PrebakedFontMetrics::Find(char32_t codePoint) const noexcept {
    const FontCharacter* const found = FindMapped(static_cast<uint32>(codePoint));
    if (found != nullptr) {
        return found;
    }

    const GeneralCategory category = GetGeneralCategory(codePoint);
    return category == GeneralCategory::Cc || category == GeneralCategory::Cf
               ? nullptr
               : FindMapped(MissingCodePoint);
}

const FontPageInfo* PrebakedFontMetrics::PageOf(const FontCharacter& character) const noexcept {
    if (character.sizeU <= 0 || character.sizeV <= 0 || character.startU < 0 ||
        character.startV < 0 || character.pageIndex >= pages_.Size()) {
        return nullptr;
    }

    const FontPageInfo& page = pages_[character.pageIndex];
    const int64 right = int64{character.startU} + character.sizeU;
    const int64 bottom = int64{character.startV} + character.sizeV;
    return right <= int64{page.width} && bottom <= int64{page.height} ? &page : nullptr;
}

} // namespace rocks
