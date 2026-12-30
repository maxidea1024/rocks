#include <Renderer/DebugPrint.h>

#include <Platform/PlatformMath.h>
#include <Shared/DebugPrintLayout.h>

// 셰이더 print 크기·숫자 펼치기다(Docs/Design/Renderer 52.12절 TLV7b1).
namespace rocks::render {

static_assert(DebugPrintBufferLineCount == DebugPrintLineCountWord &&
                  DebugPrintBufferTriangleCount == DebugPrintTriangleCountWord &&
                  DebugPrintBufferCharacterCount == DebugPrintCharacterCountWord &&
                  DebugPrintBufferGlyphCount == DebugPrintGlyphCountWord &&
                  DebugPrintBufferHeaderSize == DebugPrintHeaderWords &&
                  DebugPrintBufferCharacterSize == DebugPrintCharacterWords &&
                  DebugPrintBufferLineSize == DebugPrintLineWords &&
                  DebugPrintBufferTriangleSize == DebugPrintTriangleWords &&
                  DebugPrintGlyphLimit == DebugPrintGlyphsPerCharacter &&
                  DebugPrintDecimalLimit == DebugPrintMaxDecimals,
              "the public buffer layout must match Shared/DebugPrintLayout.h");

namespace {

uint32 DebugPrintCapacity(int32 configured, uint64 requested, uint32 limit) noexcept {
    const uint64 base = configured > 0 ? static_cast<uint64>(configured) : 0;
    // 요청이 큰 값이어도 더하기 전에 잘라 넘치지 않는다.
    const uint64 sum = base + (requested < limit ? requested : limit);
    return static_cast<uint32>(sum < limit ? sum : limit);
}

// 줄여야 할 words를 항목 하나 wordsPerEntry인 count에서 뺀다(모자라면 0까지).
void DebugPrintShrink(uint32& count, uint32 wordsPerEntry, uint64& excess) noexcept {
    const uint64 needed = (excess + wordsPerEntry - 1) / wordsPerEntry;
    const uint32 removed = needed < count ? static_cast<uint32>(needed) : count;
    count -= removed;
    const uint64 freed = uint64{removed} * wordsPerEntry;
    excess = freed < excess ? excess - freed : 0;
}

// 글자를 자리가 있을 때만 쓰고 수를 센다.
struct DebugPrintCharacterWriter {
    Span<char> out;
    uint32 count = 0;

    void Add(char value) noexcept {
        if (count < out.Size()) {
            out[count] = value;
        }

        ++count;
    }

    void AddUint(uint32 value) noexcept {
        uint32 digits = 1;
        uint32 divisor = 1;
        for (uint32 rest = value / 10; rest > 0; rest /= 10) {
            ++digits;
            divisor *= 10;
        }

        for (uint32 index = 0; index < digits; ++index) {
            const uint32 digit = value / divisor;
            Add(static_cast<char>('0' + digit));
            value -= digit * divisor;
            divisor /= 10;
        }
    }
};

void DebugPrintClampSetting(int32& value, int32 minimum, int32 maximum, bool& changed) noexcept {
    const int32 clamped = value < minimum ? minimum : (value > maximum ? maximum : value);
    changed = changed || clamped != value;
    value = clamped;
}

} // namespace

bool ClampDebugPrintSettings(DebugPrintSettings& settings) noexcept {
    constexpr int32 characterLimit = static_cast<int32>(DebugPrintCharacterLimit);
    constexpr int32 primitiveLimit = static_cast<int32>(DebugPrintPrimitiveLimit);
    bool changed = false;
    DebugPrintClampSetting(settings.fontSize, 1, DebugPrintFontLimit, changed);
    DebugPrintClampSetting(settings.fontSpacingX, 0, DebugPrintFontLimit, changed);
    DebugPrintClampSetting(settings.fontSpacingY, 0, DebugPrintFontLimit, changed);
    DebugPrintClampSetting(settings.maxCharacters, 0, characterLimit, changed);
    DebugPrintClampSetting(settings.maxLines, 0, primitiveLimit, changed);
    DebugPrintClampSetting(settings.maxTriangles, 0, primitiveLimit, changed);
    return changed;
}

DebugPrintLayout MakeDebugPrintLayout(const DebugPrintSettings& settings,
                                      const DebugPrintRequest& request, uint32 maxWords) noexcept {
    DebugPrintLayout layout;
    layout.maxCharacters =
        DebugPrintCapacity(settings.maxCharacters, request.characters, DebugPrintCharacterLimit);
    layout.maxLines =
        DebugPrintCapacity(settings.maxLines, request.lines, DebugPrintPrimitiveLimit);
    layout.maxTriangles =
        DebugPrintCapacity(settings.maxTriangles, request.triangles, DebugPrintPrimitiveLimit);
    if (maxWords != 0 && layout.WordCount() > maxWords) {
        uint64 excess = layout.WordCount() - maxWords;
        DebugPrintShrink(layout.maxLines, DebugPrintLineWords, excess);
        DebugPrintShrink(layout.maxTriangles, DebugPrintTriangleWords, excess);
        DebugPrintShrink(layout.maxCharacters,
                         DebugPrintCharacterWords * (1 + DebugPrintGlyphsPerCharacter), excess);
    }

    return layout;
}

Vec2 DebugPrintFontSize(const DebugPrintSettings& settings, const IntVec2& outputSize) noexcept {
    const float size = static_cast<float>(settings.fontSize);
    return Vec2(size / static_cast<float>(outputSize.x), size / static_cast<float>(outputSize.y));
}

Vec2 DebugPrintFontSpacing(const DebugPrintSettings& settings, const IntVec2& outputSize) noexcept {
    return Vec2(static_cast<float>(settings.fontSize + settings.fontSpacingX) /
                    static_cast<float>(outputSize.x),
                static_cast<float>(settings.fontSize + settings.fontSpacingY) /
                    static_cast<float>(outputSize.y));
}

uint32 DebugPrintFormatUint(uint32 value, Span<char> out) noexcept {
    DebugPrintCharacterWriter writer{out};
    writer.AddUint(value);
    return writer.count;
}

uint32 DebugPrintFormatFloat(float value, uint32 decimals, Span<char> out) noexcept {
    // 셰이더 상한(2^31 바로 아래 float)이다.
    constexpr float MaxInteger = 2147483520.0f;
    DebugPrintCharacterWriter writer{out};
    if (platform::PlatformMath::IsNaN(value)) {
        writer.Add('N');
        writer.Add('A');
        writer.Add('N');
        return writer.count;
    }

    const float magnitude = value < 0.0f ? -value : value;
    if (!platform::PlatformMath::IsFinite(value)) {
        writer.Add('I');
        writer.Add('N');
        writer.Add('F');
        return writer.count;
    }

    if (value < 0.0f) {
        writer.Add('-');
    }

    writer.AddUint(static_cast<uint32>(magnitude < MaxInteger ? magnitude : MaxInteger));
    writer.Add('.');
    float rest = magnitude;
    const uint32 count = decimals < DebugPrintMaxDecimals ? decimals : DebugPrintMaxDecimals;
    for (uint32 index = 0; index < count; ++index) {
        rest -= platform::PlatformMath::Floor(rest);
        if (rest > 0.0f) {
            rest *= 10.0f;
            const uint32 digit = static_cast<uint32>(rest);
            writer.Add(static_cast<char>('0' + (digit < 9 ? digit : 9)));
        }
    }

    return writer.count;
}

} // namespace rocks::render
