#include "PrebakedTextLine.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/Unicode.h>
#include <Font/PrebakedFontData.h>

// Docs/Design/Font 16.3·17.8절.
namespace rocks::editor {

namespace {

namespace prebaked_text_line_file {

// 없는 문자를 대신하는 칸이다.
constexpr uint32 MissingCodePoint = 0x7F;
// 글꼴의 metric이 쓰는 em의 크기다(16.3절).
constexpr float MetricEm = 1024.0f;

// 줄을 나누거나 띄우는 문자인지다(UE FChar::IsWhitespace).
bool IsSpace(char32_t codePoint) noexcept {
    if (codePoint >= 0x09 && codePoint <= 0x0D) {
        return true;
    }

    const GeneralCategory category = GetGeneralCategory(codePoint);
    return category == GeneralCategory::Zs || category == GeneralCategory::Zl ||
           category == GeneralCategory::Zp;
}

const FontCharacter* FindMapped(const PrebakedFontData& data, uint32 codePoint) noexcept {
    usize index = codePoint;
    if (!data.codePointMap.IsEmpty()) {
        const uint16* const mapped = data.codePointMap.Find(codePoint);
        if (mapped == nullptr) {
            return nullptr;
        }

        index = *mapped;
    }

    return index < data.characters.Size() ? &data.characters[index] : nullptr;
}

const FontCharacter* FindCharacter(const PrebakedFontData& data, char32_t codePoint) noexcept {
    const FontCharacter* const found = FindMapped(data, static_cast<uint32>(codePoint));
    const GeneralCategory category = GetGeneralCategory(codePoint);
    if (found != nullptr || category == GeneralCategory::Cc || category == GeneralCategory::Cf) {
        return found;
    }

    return FindMapped(data, MissingCodePoint);
}

bool IsDrawable(const PrebakedFontData& data, const FontCharacter& character) noexcept {
    return character.sizeU > 0 && character.sizeV > 0 && character.startU >= 0 &&
           character.startV >= 0 && character.pageIndex < data.pageInfos.Size() &&
           data.pageInfos[character.pageIndex].width > 0 &&
           data.pageInfos[character.pageIndex].height > 0;
}

PrebakedTextQuad MakeQuad(const PrebakedFontData& data, const FontCharacter& character,
                          float pen) noexcept {
    const FontPageInfo& page = data.pageInfos[character.pageIndex];
    const Vec2 scale(1.0f / static_cast<float>(page.width), 1.0f / static_cast<float>(page.height));
    const Vec2 start(static_cast<float>(character.startU), static_cast<float>(character.startV));
    const Vec2 size(static_cast<float>(character.sizeU), static_cast<float>(character.sizeV));
    return {.page = character.pageIndex,
            .position = {pen + static_cast<float>(character.horizontalOffset),
                         static_cast<float>(character.verticalOffset)},
            .size = size,
            .uv = {{start.x * scale.x, start.y * scale.y},
                   {(start.x + size.x) * scale.x, (start.y + size.y) * scale.y}}};
}

} // namespace prebaked_text_line_file

} // namespace

using namespace prebaked_text_line_file;

float PrebakedEmSize(const PrebakedFontData& data) noexcept {
    return math::IsFinite(data.emScale) && data.emScale > 0.0f ? MetricEm / data.emScale : 0.0f;
}

Result<void> LayPrebakedText(const PrebakedFontData& data, StringView text,
                             PrebakedTextLine& out) noexcept {
    out.quads.Clear();
    out.size = {};
    const auto points = text.TryCodePoints();
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    float pen = 0.0f;
    float bottom = 0.0f;
    bool isFirst = true;
    for (const char32_t point : points.Value()) {
        const FontCharacter* const character = FindCharacter(data, point);
        if (character == nullptr) {
            continue;
        }

        pen += isFirst || IsSpace(point) ? 0.0f : static_cast<float>(data.kerning);
        isFirst = false;
        if (IsDrawable(data, *character)) {
            const PrebakedTextQuad quad = MakeQuad(data, *character, pen);
            bottom = math::Max(bottom, quad.position.y + quad.size.y);
            if (auto added = out.quads.TryPushBack(quad); !added) {
                return added;
            }
        }

        // 잘못된 값은 검사가 알린다. 여기서는 뒤의 글자까지 사라지지 않게 건너뛴다.
        pen += math::IsFinite(character->advance) ? character->advance : 0.0f;
    }

    const float em = PrebakedEmSize(data);
    const float height = (data.ascent + data.descent + data.leading) / MetricEm * em;
    out.size = {math::Max(pen, 0.0f),
                math::IsFinite(height) && height > 0.0f ? height : math::Max(bottom, 0.0f)};
    return Result<void>::Success();
}

} // namespace rocks::editor
