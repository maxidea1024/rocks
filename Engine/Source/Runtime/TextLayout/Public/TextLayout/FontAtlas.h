#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <TextLayout/GlyphRaster.h>

// 글꼴 atlas 페이지(CPU 화소 + 칸 할당)다(Docs/Design/Font 6.6·6.8절 FT2d). 할당은 UE
// FSlateTextureAtlas::FindSlotForTexture와 같은 guillotine 분할이고 여백은 0으로 채운 1 px다.
//
// 사용 예:
//   auto page = text::FontAtlasPage::TryCreate(allocator, 1024, 1024, content);
//   text::AtlasRect slot;
//   auto added = page.Value()->Add(width, height, pixels, slot);
namespace rocks::text {

// 글리프 칸 둘레의 여백(화소)이다(UE PadWithZero — 1 px).
inline constexpr uint32 FontAtlasPadding = 1;

// 나누고 남은 조각의 최소 변(화소)이다. 더 좁은 조각은 버린다(UE MinSlotDim).
inline constexpr uint32 MinAtlasSlotDimension = 2;

// 화소 byte 수의 상한이다(RGBA 32bit float 한 화소).
inline constexpr uint32 MaxFontAtlasBytesPerPixel = 16;

struct AtlasRect {
    uint32 x = 0;
    uint32 y = 0;
    uint32 width = 0;
    uint32 height = 0;

    friend constexpr bool operator==(const AtlasRect&, const AtlasRect&) noexcept = default;
};

// 두 사각형이 한 화소라도 겹치는지다.
constexpr bool Overlaps(const AtlasRect& a, const AtlasRect& b) noexcept {
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height &&
           b.y < a.y + a.height;
}

class ROCKS_TEXTLAYOUT_API FontAtlasPage {
public:
    // width × height 페이지를 만든다(화소는 0). 크기가 0이면 InvalidArgument, 할당 실패는
    // OutOfMemory다.
    static Result<UniquePtr<FontAtlasPage>>
    TryCreate(Allocator& allocator, uint32 width, uint32 height, FontAtlasContent content) noexcept;

    // 화소 byte 수를 직접 주는 판이다(글꼴 밖 atlas — 예: UI 벡터 atlas의 R16Float 거리장 페이지는
    // 2). bytesPerPixel이 0이거나 MaxFontAtlasBytesPerPixel을 넘으면 InvalidArgument다.
    static Result<UniquePtr<FontAtlasPage>> TryCreate(Allocator& allocator, uint32 width,
                                                      uint32 height, uint32 bytesPerPixel) noexcept;

    // width × height 화소(페이지 화소 byte 수, 첫 행이 위)를 넣을 칸을 찾아 복사한다. 칸은 여백을
    // 포함한 사각형이다(UE와 같이 크기 0도 여백만 있는 칸을 받는다). 자리가 없으면 false, 화소
    // 수가 맞지 않으면 InvalidArgument, 할당 실패는 OutOfMemory(페이지는 그대로)다.
    Result<bool> Add(uint32 width, uint32 height, Span<const uint8> pixels,
                     AtlasRect& outSlot) noexcept;

    // 이미 받은 칸의 안쪽(여백 제외) 사각형 inner를 같은 크기 화소로 덮어쓴다(거리장 자리표시
    // 교체). 범위 밖이거나 화소 수가 맞지 않으면 InvalidArgument다.
    Result<void> Replace(const AtlasRect& inner, Span<const uint8> pixels) noexcept;

    // 마지막으로 가져간 뒤 바뀐 사각형을 out에 쓰고 비운다. 바뀐 것이 없으면 false다.
    bool TakeDirtyRegion(AtlasRect& out) noexcept;

    // TakeDirtyRegion이 줄 사각형이 있는지다.
    bool HasDirtyRegion() const noexcept {
        return hasDirty_;
    }

    // 그 사각형이 region과 겹치는지다.
    bool IsDirty(const AtlasRect& region) const noexcept {
        return hasDirty_ && Overlaps(dirty_, region);
    }

    // TakeDirtyRegion이 준 사각형을 올리지 못했을 때 되돌린다. 그 뒤에 바뀐 것과 합쳐져 다음
    // TakeDirtyRegion이 준다. 빈 사각형과 페이지를 넘는 사각형은 무시한다.
    void RestoreDirtyRegion(const AtlasRect& region) noexcept;

    uint32 Width() const noexcept {
        return width_;
    }

    uint32 Height() const noexcept {
        return height_;
    }

    uint32 BytesPerPixel() const noexcept {
        return bytesPerPixel_;
    }

    Span<const uint8> Pixels() const noexcept {
        return pixels_.View();
    }

    FontAtlasPage(Allocator& allocator, uint32 width, uint32 height, uint32 bytesPerPixel) noexcept;

private:
    struct FreeSlot {
        uint32 x = 0;
        uint32 y = 0;
        uint32 width = 0;
        uint32 height = 0;
    };

    Result<void> Initialize() noexcept;
    void MarkDirty(const AtlasRect& rect) noexcept;

    uint32 width_;
    uint32 height_;
    uint32 bytesPerPixel_;
    Array<uint8> pixels_;
    // 빈 칸 목록을 너비의 CeilLogTwo 구간마다 둔다(뒤가 최근 — UE LinkHead 순서).
    Array<Array<FreeSlot>> freeSlots_;
    AtlasRect dirty_ = {};
    bool hasDirty_ = false;
};

} // namespace rocks::text
