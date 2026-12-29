#pragma once

#include "FreeTypeLibrary.h"

#include <TextLayout/TextBackend.h>
#include <freetype/freetype.h>
#include <freetype/ftsystem.h>
#include <hb.h>

namespace rocks::text::detail {

// FreeType face와 그 위의 HarfBuzz 글꼴이다(Docs/Design/Font 6.2·13.4절). metric 계산은 UE
// FFreeTypeFace·FreeTypeUtils(FontCacheFreeType.cpp 142–297행, FontCacheFreeType.h 269–293행)와
// 같다.
//
// FreeType과 HarfBuzz는 원본을 읽지 못해도 성공할 수 있다(폭 0, 빈 표). 그래서 모든 호출을 Use로
// 감싸 읽기 오류를 확인하고, 있었으면 오류가 스며든 face와 HarfBuzz 글꼴을 버린다.
class FreeTypeFace final : public BackendFace {
public:
    // library는 이 객체보다 오래 산다. 만든 뒤 Open을 한 번 부른다.
    FreeTypeFace(FreeTypeLibrary& library, const FontFaceDesc& desc) noexcept
        : library_(library), desc_(desc) {
    }

    ~FreeTypeFace() override {
        CloseFace();
    }

    FreeTypeFace(const FreeTypeFace&) = delete;
    FreeTypeFace& operator=(const FreeTypeFace&) = delete;

    // face를 연다. 오류는 TextBackend::OpenFace와 같다.
    Result<void> Open() noexcept;

    ErrorCode Failure() const noexcept override {
        return failure_;
    }

    Result<void> Info(FontFaceInfo& out) noexcept override;
    Result<FontMetrics> Metrics(float size, float scale) noexcept override;
    Result<uint32> GlyphIndex(uint32 codePoint) noexcept override;
    Result<void> Shape(const ShapeRunRequest& request, Array<ShapedGlyph>& out) noexcept override;
    Result<void> Rasterize(const GlyphRasterRequest& request, GlyphBitmap& out) noexcept override;
    Result<void> ExtractGeometry(uint32 glyphIndex, GlyphGeometry& out) noexcept override;

private:
    // face_를 쓸 수 있게 한다: 잃은 face면 그 오류고, 버린 face면 다시 연다.
    Result<void> Prepare() noexcept;
    void CloseFace() noexcept;

    // face_를 쓰는 call을 부른다. 부르는 동안 읽기 오류나 FreeType의 메모리 부족이 있었으면 call의
    // 결과와 무관하게 그 오류로 실패하고 face를 버린다. FreeType은 할당 실패를 다른 오류로 바꾸거나
    // 일부를 뺀 채 성공하기도 한다.
    template <typename Call>
    auto Use(Call&& call) noexcept -> decltype(call());

    Result<FontMetrics> ReadMetrics(float size, float scale) noexcept;
    // UE ApplySizeAndScale과 같다: scalable은 픽셀 크기를 정하고, 비트맵 글꼴은 가장 알맞은
    // strike를 골라 그 strike에서 요청 크기로의 배율을 x_scale·y_scale에 둔다.
    Result<void> ApplySize(uint32 pixelSize) noexcept;

    FreeTypeLibrary& library_;
    FontFaceDesc desc_;
    // Stream 자료를 읽는 자리다. face_가 가리키므로 face_보다 오래 살아야 한다.
    FT_StreamRec stream_{};
    FT_Face face_ = nullptr;
    hb_font_t* hbFont_ = nullptr;
    ErrorCode failure_ = ErrorCode::None;
};

} // namespace rocks::text::detail
