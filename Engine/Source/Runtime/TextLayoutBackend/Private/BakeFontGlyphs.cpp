#include "FontRaster.h"
#include "FontShaping.h"
#include "FreeTypeErrors.h"
#include "FreeTypeLibrary.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <TextLayoutBackend/BakeFontGlyphs.h>

#include <freetype/ftoutln.h>
#include <freetype/ftsynth.h>

namespace rocks::text {

namespace {

inline constexpr LogCategory LogFontBake{"TextLayoutBackend"};

// 26.6 고정소수의 1과 정수 화소로의 자리 이동이다.
constexpr float BakePixelScale = 64.0f;
constexpr int BakePixelShift = 6;
constexpr FT_Pos BakePixelCeilBias = 63;
// 기호 글꼴이 문자를 두는 구간이다(freetype.h FT_ENCODING_MS_SYMBOL).
constexpr uint32 SymbolCharacterBase = 0xF000;
constexpr uint32 SymbolCharacterLimit = 0x100;
// 없는 문자를 그리는 자리다(UE NULLCHARACTER).
constexpr uint32 MissingCodePoint = 0x7F;

float ToBakePixels(FT_Pos value) noexcept {
    return static_cast<float>(value) / BakePixelScale;
}

// BGRA 비트맵의 알파만 남긴다. FreeType이 컬러를 회색으로 바꾸게 두면 알파가 아니라 어두운 정도가
// 되어 흰 글자가 사라진다.
Result<void> KeepAlpha(GlyphBitmap& bitmap) noexcept {
    const usize count = bitmap.pixels.Size() / ColorBytesPerPixel;
    for (usize index = 0; index < count; ++index) {
        bitmap.pixels[index] = bitmap.pixels[index * ColorBytesPerPixel + ColorBytesPerPixel - 1];
    }

    bitmap.content = FontAtlasContent::Alpha;
    return bitmap.pixels.TryResize(count);
}

// 굽기 한 번이다. face는 이 객체가 닫는다.
class GlyphBaker {
public:
    GlyphBaker(detail::FreeTypeLibrary& library, Allocator& allocator,
               const FontBakeRequest& request, FontBakeSink& sink,
               FontBakeFailure& failure) noexcept
        : library_(library), request_(request), sink_(sink), failure_(failure), bitmap_(allocator) {
    }

    ~GlyphBaker() {
        if (face_ != nullptr) {
            FT_Done_Face(face_);
        }
    }

    GlyphBaker(const GlyphBaker&) = delete;
    GlyphBaker& operator=(const GlyphBaker&) = delete;

    Result<void> Run(Span<const uint8> bytes) noexcept {
        if (auto opened = Open(bytes); !opened) {
            return opened;
        }

        if (auto chosen = ChooseCharacterMap(); !chosen) {
            return chosen;
        }

        if (auto sized = ChooseSize(); !sized) {
            return sized;
        }

        if (auto begun = sink_.Begin(Metrics()); !begun) {
            return begun;
        }

        for (usize index = 0; index < request_.codePoints.Size(); ++index) {
            const uint32 codePoint = request_.codePoints[index];
            const FT_UInt glyph = FindGlyph(codePoint);
            if (library_.FailedAllocations() != 0) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (glyph == 0) {
                continue;
            }

            if (auto baked = Bake(glyph, BakedGlyph{.codePoint = codePoint, .index = index});
                !baked) {
                return baked;
            }
        }

        return Bake(0, BakedGlyph{.codePoint = MissingCodePoint,
                                  .index = request_.codePoints.Size(),
                                  .isMissingGlyph = true});
    }

private:
    Result<void> Fail(FontBakeProblem problem, ErrorCode error, uint32 codePoint = 0) noexcept {
        if (library_.FailedAllocations() != 0) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        failure_.problem = problem;
        failure_.codePoint = codePoint;
        return Result<void>::Failure(error);
    }

    Result<void> Open(Span<const uint8> bytes) noexcept {
        FT_Open_Args arguments{};
        arguments.flags = FT_OPEN_MEMORY;
        arguments.memory_base = bytes.Data();
        arguments.memory_size = static_cast<FT_Long>(bytes.Size());
        // 번호가 음수면 하위 face의 수만 읽는다.
        FT_Face probe = nullptr;
        FT_Error error = FT_Open_Face(library_.Get(), &arguments, -1, &probe);
        const FT_Long faces = error == FT_Err_Ok ? probe->num_faces : 0;
        if (error == FT_Err_Ok) {
            FT_Done_Face(probe);
            if (request_.subFaceIndex < 0 || request_.subFaceIndex >= faces) {
                Log::Warning(LogFontBake,
                             "The font file has {Count} sub-faces; there is no {Index}",
                             static_cast<int64>(faces), request_.subFaceIndex);
                return Fail(FontBakeProblem::SubFaceOutOfRange, ErrorCode::InvalidArgument);
            }

            error = FT_Open_Face(library_.Get(), &arguments, request_.subFaceIndex, &face_);
        }

        if (error != FT_Err_Ok) {
            face_ = nullptr;
            Log::Warning(LogFontBake, "Cannot open the font: {Error}",
                         detail::FreeTypeErrorText(error));
            return Fail(FontBakeProblem::UnreadableFont,
                        detail::FreeTypeErrorCode(error, ErrorCode::CorruptData));
        }

        if (face_->num_glyphs <= 0 || (FT_IS_SCALABLE(face_) != 0 && face_->units_per_EM == 0)) {
            Log::Warning(LogFontBake, "The font has no glyphs or its units per em is zero");
            return Fail(FontBakeProblem::UnreadableFont, ErrorCode::CorruptData);
        }

        if (FT_HAS_MULTIPLE_MASTERS(face_)) {
            Log::Info(LogFontBake, "The font is a variable font; its default instance is baked");
        }

        // 도중에 메모리가 모자라면 FreeType이 일부를 뺀 채 열기도 한다.
        return library_.FailedAllocations() != 0 ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                                 : Result<void>::Success();
    }

    Result<void> ChooseCharacterMap() noexcept {
        if (request_.symbolCharacters) {
            return FT_Select_Charmap(face_, FT_ENCODING_MS_SYMBOL) == FT_Err_Ok
                       ? Result<void>::Success()
                       : Fail(FontBakeProblem::NoSymbolCharacterMap, ErrorCode::Unsupported);
        }

        // 여는 때에 유니코드 문자 맵을 골랐다. 없으면 비어 있다.
        return face_->charmap != nullptr && face_->charmap->encoding == FT_ENCODING_UNICODE
                   ? Result<void>::Success()
                   : Fail(FontBakeProblem::NoUnicodeCharacterMap, ErrorCode::Unsupported);
    }

    // 윤곽이 있으면 em의 크기를 정하고, 비트맵만 있으면 요청 이상의 가장 작은 strike를 고른다.
    Result<void> ChooseSize() noexcept {
        const bool scalable = FT_IS_SCALABLE(face_) != 0;
        flags_ = detail::LoadFlags(request_.hinting ? FontHinting::Default : FontHinting::None,
                                   request_.antialiasing, scalable);
        embolden_ = request_.bold && (face_->style_flags & FT_STYLE_FLAG_BOLD) == 0;
        slant_ = request_.italic && (face_->style_flags & FT_STYLE_FLAG_ITALIC) == 0;
        if (scalable) {
            // 컬러 레이어 대신 윤곽을 그린다. 페이지는 마스크다.
            flags_ &= ~FT_LOAD_COLOR;
            const FT_Error error = FT_Set_Pixel_Sizes(face_, 0, request_.pixelHeight);
            return error == FT_Err_Ok
                       ? Result<void>::Success()
                       : Fail(FontBakeProblem::UnreadableFont,
                              detail::FreeTypeErrorCode(error, ErrorCode::CorruptData));
        }

        if (slant_) {
            return Fail(FontBakeProblem::NeedsOutlines, ErrorCode::Unsupported);
        }

        const FT_Pos wanted = static_cast<FT_Pos>(request_.pixelHeight) << BakePixelShift;
        FT_Int best = -1;
        FT_Pos largest = 0;
        for (FT_Int index = 0; index < face_->num_fixed_sizes; ++index) {
            const FT_Pos height = face_->available_sizes[index].y_ppem;
            largest = height > largest ? height : largest;
            if (height >= wanted && (best < 0 || height < face_->available_sizes[best].y_ppem)) {
                best = index;
            }
        }

        if (best < 0) {
            Log::Warning(LogFontBake,
                         "The font has only bitmaps and the largest one is {Largest} pixels high; "
                         "{Wanted} was asked for",
                         static_cast<int64>(largest >> BakePixelShift), request_.pixelHeight);
            return Fail(FontBakeProblem::StrikesTooSmall, ErrorCode::Unsupported);
        }

        strikeScale_ =
            static_cast<float>(wanted) / static_cast<float>(face_->available_sizes[best].y_ppem);
        const FT_Error error = FT_Select_Size(face_, best);
        return error == FT_Err_Ok ? Result<void>::Success()
                                  : Fail(FontBakeProblem::UnreadableFont,
                                         detail::FreeTypeErrorCode(error, ErrorCode::CorruptData));
    }

    FontBakeMetrics Metrics() const noexcept {
        float ascender = 0.0f;
        float descender = 0.0f;
        float height = 0.0f;
        if (FT_IS_SCALABLE(face_) != 0) {
            // 둥근 size metric 대신 글꼴 단위의 값에 배율을 곱한다(FreeTypeFace::Metrics와 같다).
            const FT_Fixed scale = face_->size->metrics.y_scale;
            ascender = ToBakePixels(FT_MulFix(face_->ascender, scale));
            descender = ToBakePixels(FT_MulFix(face_->descender, scale));
            height = ToBakePixels(FT_MulFix(face_->height, scale));
        } else {
            ascender = ToBakePixels(face_->size->metrics.ascender) * strikeScale_;
            descender = ToBakePixels(face_->size->metrics.descender) * strikeScale_;
            height = ToBakePixels(face_->size->metrics.height) * strikeScale_;
        }

        FontBakeMetrics metrics;
        metrics.ascender = ascender;
        metrics.descender = -descender;
        metrics.lineGap = height - (ascender - descender);
        if (face_->units_per_EM != 0) {
            const float unit =
                static_cast<float>(request_.pixelHeight) / static_cast<float>(face_->units_per_EM);
            metrics.underlineCenter = -static_cast<float>(face_->underline_position) * unit;
            metrics.underlineThickness = static_cast<float>(face_->underline_thickness) * unit;
        }

        return metrics;
    }

    FT_UInt FindGlyph(uint32 codePoint) const noexcept {
        if (request_.symbolCharacters && codePoint < SymbolCharacterLimit) {
            const FT_UInt glyph = FT_Get_Char_Index(face_, SymbolCharacterBase + codePoint);
            if (glyph != 0) {
                return glyph;
            }
        }

        return FT_Get_Char_Index(face_, codePoint);
    }

    // 그리기 전에 비트맵의 크기를 본다. FreeType의 래스터는 큰 윤곽에서 할당이 아니라 형식의 한계로
    // 실패해, 까닭을 가릴 수 없다.
    bool IsTooLarge() const noexcept {
        if (face_->glyph->format != FT_GLYPH_FORMAT_OUTLINE) {
            return false;
        }

        FT_BBox box;
        FT_Outline_Get_CBox(&face_->glyph->outline, &box);
        const int64 width = ((int64{box.xMax} + BakePixelCeilBias) >> BakePixelShift) -
                            (box.xMin >> BakePixelShift);
        const int64 height = ((int64{box.yMax} + BakePixelCeilBias) >> BakePixelShift) -
                             (box.yMin >> BakePixelShift);
        return width > int64{MaxBakedGlyphSide} || height > int64{MaxBakedGlyphSide} ||
               static_cast<uint64>(width) * static_cast<uint64>(height) > MaxBakedGlyphPixels;
    }

    Result<void> FailGlyph(FT_Error error, const BakedGlyph& glyph) noexcept {
        if (FT_ERROR_BASE(error) == FT_Err_Raster_Overflow) {
            return FailTooLarge(glyph);
        }

        const ErrorCode code = detail::FreeTypeErrorCode(error, ErrorCode::CorruptData);
        if (code != ErrorCode::OutOfMemory && library_.FailedAllocations() == 0) {
            Log::Warning(LogFontBake, "Cannot draw character {CodePoint}: {Error}", glyph.codePoint,
                         detail::FreeTypeErrorText(error));
        }

        return Fail(FontBakeProblem::UnreadableGlyph, code, glyph.codePoint);
    }

    Result<void> FailTooLarge(const BakedGlyph& glyph) noexcept {
        Log::Warning(LogFontBake, "Character {CodePoint} is too large to draw at {Height} pixels",
                     glyph.codePoint, request_.pixelHeight);
        return Fail(FontBakeProblem::GlyphTooLarge, ErrorCode::CapacityExceeded, glyph.codePoint);
    }

    Result<void> Bake(FT_UInt index, BakedGlyph glyph) noexcept {
        if (const FT_Error error = FT_Load_Glyph(face_, index, flags_); error != FT_Err_Ok) {
            return FailGlyph(error, glyph);
        }

        const FT_GlyphSlot slot = face_->glyph;
        if (embolden_) {
            FT_GlyphSlot_Embolden(slot);
        }

        if (slant_) {
            FT_GlyphSlot_Oblique(slot);
        }

        if (IsTooLarge()) {
            return FailTooLarge(glyph);
        }

        const FT_Render_Mode mode =
            request_.antialiasing ? FT_RENDER_MODE_NORMAL : FT_RENDER_MODE_MONO;
        glyph.advance = ToBakePixels(slot->advance.x) * strikeScale_;
        if (const FT_Error error = FT_Render_Glyph(slot, mode); error != FT_Err_Ok) {
            return FailGlyph(error, glyph);
        }

        if (auto read = detail::ReadRenderedGlyph(library_.Get(), slot, strikeScale_, bitmap_);
            !read) {
            return read;
        }

        if (bitmap_.pixels.IsEmpty()) {
            bitmap_.width = 0;
            bitmap_.height = 0;
        }

        if (bitmap_.content == FontAtlasContent::Color) {
            if (auto kept = KeepAlpha(bitmap_); !kept) {
                return kept;
            }
        }

        if (library_.FailedAllocations() != 0) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return sink_.Add(glyph, bitmap_);
    }

    detail::FreeTypeLibrary& library_;
    const FontBakeRequest& request_;
    FontBakeSink& sink_;
    FontBakeFailure& failure_;
    GlyphBitmap bitmap_;
    FT_Face face_ = nullptr;
    FT_Int32 flags_ = 0;
    // 고른 strike에서 요청한 크기로 줄이는 배율이다. 윤곽 글꼴은 1이다.
    float strikeScale_ = 1.0f;
    bool embolden_ = false;
    bool slant_ = false;
};

} // namespace

Result<void> BakeFontGlyphs(Allocator& allocator, Span<const uint8> bytes,
                            const FontBakeRequest& request, FontBakeSink& sink,
                            FontBakeFailure& failure) noexcept {
    failure = {};
    if (request.pixelHeight == 0 || request.pixelHeight > MaxBakedPixelHeight) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (bytes.Size() > static_cast<usize>(NumericLimits<int32>::Max())) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    detail::FreeTypeLibrary library(allocator);
    if (auto created = library.Create(); !created) {
        return created;
    }

    GlyphBaker baker(library, allocator, request, sink, failure);
    return baker.Run(bytes);
}

} // namespace rocks::text
