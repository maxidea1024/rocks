#include "FreeTypeFace.h"

#include "FontDistanceField.h"
#include "FontRaster.h"
#include "FontShaping.h"
#include "FreeTypeErrors.h"
#include "FreeTypeStream.h"

namespace rocks::text::detail {

namespace {

// 26.6 고정소수의 1이다.
constexpr float FaceMetricScale = 64.0f;

// 26.6 올림·내림 마스크다(UE FFreeTypeFace::GetAscender·GetDescender).
constexpr FT_Pos Fixed26Dot6FractionMask = 0b111111;

float ToPixels(FT_Pos value) noexcept {
    return static_cast<float>(value) / FaceMetricScale;
}

bool IsPositive(float size, float scale) noexcept {
    return size > 0.0f && scale > 0.0f;
}

} // namespace

void FreeTypeFace::CloseFace() noexcept {
    // HarfBuzz 글꼴이 face를 참조하므로 먼저 놓는다.
    if (hbFont_ != nullptr) {
        hb_font_destroy(hbFont_);
        hbFont_ = nullptr;
    }

    if (face_ != nullptr) {
        FT_Done_Face(face_);
        face_ = nullptr;
    }
}

Result<void> FreeTypeFace::Open() noexcept {
    auto opened = OpenFreeTypeFace(library_, *desc_.data, desc_.subFaceIndex, stream_);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    face_ = opened.Value();
    return Result<void>::Success();
}

Result<void> FreeTypeFace::Prepare() noexcept {
    if (failure_ != ErrorCode::None) {
        return Result<void>::Failure(failure_);
    }

    if (face_ != nullptr) {
        return desc_.data->BeginReads();
    }

    Result<void> opened = Open();
    if (!opened && !IsRetryableFontError(opened.Error())) {
        failure_ = opened.Error();
    }

    return opened;
}

template <typename Call>
auto FreeTypeFace::Use(Call&& call) noexcept -> decltype(call()) {
    using Outcome = decltype(call());
    if (auto ready = Prepare(); !ready) {
        return Outcome::Failure(ready.Error());
    }

    Outcome outcome = call();
    const ErrorCode error = desc_.data->ReadError();
    if (error == ErrorCode::None) {
        return outcome;
    }

    CloseFace();
    if (!IsRetryableFontError(error)) {
        failure_ = error;
    }

    return Outcome::Failure(error);
}

Result<void> FreeTypeFace::Info(FontFaceInfo& out) noexcept {
    return Use([&]() noexcept -> Result<void> {
        if (auto family = out.family.TryAssign(
                StringView(face_->family_name != nullptr ? face_->family_name : ""));
            !family) {
            return family;
        }

        if (auto style = out.style.TryAssign(
                StringView(face_->style_name != nullptr ? face_->style_name : ""));
            !style) {
            return style;
        }

        out.glyphCount = static_cast<uint32>(face_->num_glyphs);
        out.unitsPerEm = face_->units_per_EM;
        out.scalable = FT_IS_SCALABLE(face_) != 0;
        out.color = FT_HAS_COLOR(face_) != 0;
        out.fixedSizeCount = face_->num_fixed_sizes;
        out.bold = (face_->style_flags & FT_STYLE_FLAG_BOLD) != 0;
        out.italic = (face_->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
        return Result<void>::Success();
    });
}

Result<FontMetrics> FreeTypeFace::Metrics(float size, float scale) noexcept {
    if (!IsPositive(size, scale)) {
        return Result<FontMetrics>::Failure(ErrorCode::InvalidArgument);
    }

    return Use([&]() noexcept { return ReadMetrics(size, scale); });
}

Result<FontMetrics> FreeTypeFace::ReadMetrics(float size, float scale) noexcept {
    if (auto applied = ApplySize(ComputeFontPixelSize(size, scale)); !applied) {
        return Result<FontMetrics>::Failure(applied.Error());
    }

    const bool bounding = desc_.layoutMethod == FontLayoutMethod::BoundingBox;
    const FT_Fixed yScale = face_->size->metrics.y_scale;
    FT_Pos ascender = 0;
    FT_Pos descender = 0;
    FT_Pos height = 0;
    if (FT_IS_SCALABLE(face_)) {
        // 둥근 size metric 대신 글꼴 단위 값에 y_scale을 곱한다(UE와 같다).
        ascender = FT_MulFix(bounding ? face_->bbox.yMax : face_->ascender, yScale);
        descender = FT_MulFix(bounding ? face_->bbox.yMin : face_->descender, yScale);
        height = FT_MulFix(bounding ? face_->bbox.yMax - face_->bbox.yMin : face_->height, yScale);
    } else if (FT_HAS_FIXED_SIZES(face_)) {
        ascender = FT_MulFix(face_->size->metrics.ascender, yScale);
        descender = FT_MulFix(face_->size->metrics.descender, yScale);
        height = FT_MulFix(face_->size->metrics.height, yScale);
    }

    if (desc_.overrideAscent) {
        ascender = (FT_MulFix(desc_.ascentOverride, yScale) + Fixed26Dot6FractionMask) &
                   ~Fixed26Dot6FractionMask;
    }

    if (desc_.overrideDescent) {
        descender = FT_MulFix(desc_.descentOverride, yScale) & ~Fixed26Dot6FractionMask;
    }

    if (desc_.overrideAscent || desc_.overrideDescent) {
        height = ascender - descender;
    }

    FontMetrics metrics;
    metrics.ascender = ToPixels(ascender);
    metrics.descender = ToPixels(descender);
    metrics.lineHeight = ToPixels(height);
    metrics.underlinePosition = ToPixels(FT_MulFix(face_->underline_position, yScale));
    metrics.underlineThickness = ToPixels(FT_MulFix(face_->underline_thickness, yScale));
    return Result<FontMetrics>::Success(metrics);
}

Result<uint32> FreeTypeFace::GlyphIndex(uint32 codePoint) noexcept {
    return Use(
        [&]() noexcept { return Result<uint32>::Success(FT_Get_Char_Index(face_, codePoint)); });
}

Result<void> FreeTypeFace::Shape(const ShapeRunRequest& request, Array<ShapedGlyph>& out) noexcept {
    if (!IsPositive(request.size, request.scale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize before = out.Size();
    Result<void> shaped = Use([&]() noexcept -> Result<void> {
        if (auto applied = ApplySize(ComputeFontPixelSize(request.size, request.scale)); !applied) {
            return applied;
        }

        return ShapeRun(face_, hbFont_, desc_.hinting, request, out);
    });
    if (!shaped && out.Size() > before) {
        // 줄이기는 실패하지 않는다.
        (void)out.TryRemoveAt(before, out.Size() - before);
    }

    return shaped;
}

Result<void> FreeTypeFace::Rasterize(const GlyphRasterRequest& request, GlyphBitmap& out) noexcept {
    if (!IsPositive(request.size, request.scale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> made = Use([&]() noexcept -> Result<void> {
        if (auto applied = ApplySize(ComputeFontPixelSize(request.size, request.scale)); !applied) {
            return applied;
        }

        return RasterizeGlyph(library_, face_, *desc_.data, desc_.hinting, request, out);
    });
    if (!made) {
        out.pixels.Clear();
        out.width = 0;
        out.height = 0;
    }

    return made;
}

Result<void> FreeTypeFace::ExtractGeometry(uint32 glyphIndex, GlyphGeometry& out) noexcept {
    Result<void> made =
        Use([&]() noexcept { return ExtractGlyphGeometry(face_, glyphIndex, out); });
    if (!made) {
        out.Clear();
    }

    return made;
}

Result<void> FreeTypeFace::ApplySize(uint32 pixelSize) noexcept {
    if (FT_IS_SCALABLE(face_)) {
        const FT_Error error = FT_Set_Pixel_Sizes(face_, pixelSize, pixelSize);
        return error == FT_Err_Ok
                   ? Result<void>::Success()
                   : Result<void>::Failure(FreeTypeErrorCode(error, ErrorCode::InvalidArgument));
    }

    if (!FT_HAS_FIXED_SIZES(face_)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const FT_Pos required = static_cast<FT_Pos>(pixelSize) * static_cast<FT_Pos>(FaceMetricScale);
    int32 best = -1;
    FT_Pos bestHeight = 0;
    for (int32 index = 0; index < face_->num_fixed_sizes; ++index) {
        const FT_Pos height = face_->available_sizes[index].y_ppem;
        if (height == required) {
            best = index;
            break;
        }

        if (best < 0) {
            best = index;
            bestHeight = height;
            continue;
        }

        if (bestHeight < required) {
            if (height > bestHeight) {
                best = index;
                bestHeight = height;
            }

            continue;
        }

        if (bestHeight > required && height < bestHeight && height > required) {
            best = index;
            bestHeight = height;
        }
    }

    if (const FT_Error error = FT_Select_Size(face_, best); error != FT_Err_Ok) {
        return Result<void>::Failure(FreeTypeErrorCode(error, ErrorCode::InvalidArgument));
    }

    // 26.6을 16.16으로 옮겨 FT_DivFix로 strike → 요청 크기 배율을 구한다.
    const FT_Fixed strikeScale =
        FT_DivFix(required << 10, face_->available_sizes[best].y_ppem << 10);
    face_->size->metrics.x_scale = strikeScale;
    face_->size->metrics.y_scale = strikeScale;
    return Result<void>::Success();
}

} // namespace rocks::text::detail
