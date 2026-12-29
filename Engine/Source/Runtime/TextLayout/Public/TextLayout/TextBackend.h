#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <TextLayout/FontDistanceFieldSettings.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/FontTypes.h>
#include <TextLayout/GlyphGeometry.h>
#include <TextLayout/GlyphRaster.h>
#include <TextLayout/TextShaping.h>

// 글꼴 라이브러리 backend 계약이다(Docs/Design/Font 3장·6.8절). 구현은 ClientOnly 모듈
// TextLayoutBackend(FreeType·HarfBuzz·ICU·msdfgen)가 하고, 호스트(UI 앱·도구·시험)가 만들어
// 주입한다. 서버 타깃에는 구현이 없으므로 이 계약을 쓰는 쪽은 backend 없이 Unsupported로 끝난다.
//
// 사용 예:
//   auto face = backend.OpenFace({.data = data, .hinting = text::FontHinting::Default});
//   auto metrics = face.Value()->Metrics(24.0f, 1.0f);
namespace rocks::text {

// 열 face의 기술이다(4.2절 FontFace 설정의 실행 쪽).
struct FontFaceDesc {
    SharedPtr<const FontFaceData> data = {};
    // TTC·OTC의 하위 face 번호다.
    int32 subFaceIndex = 0;
    FontHinting hinting = FontHinting::Default;
    FontLayoutMethod layoutMethod = FontLayoutMethod::Metrics;
    // ascent·descent 재정의(글꼴 단위)다. 재정의하면 줄 높이 = ascent − descent다.
    bool overrideAscent = false;
    int32 ascentOverride = 0;
    bool overrideDescent = false;
    int32 descentOverride = 0;
    // 거리장 래스터 설정이다(4.2절 — 조합 글꼴이 face마다 들고 글자 경로가 기기 정책과 합친다).
    // backend는 보지 않는다.
    FontDistanceFieldSettings distanceField = {};

    // 모든 값이 같으면 같은 face다 — 조합 글꼴이 face를 함께 쓴다. data는 포인터로 비교하므로 같은
    // 파일을 따로 읽은 FontFaceData 둘은 공유되지 않는다: 공유하려면 같은 data 객체를 넘긴다(UE
    // FFontData ==는 파일 이름으로 비교한다 — 글꼴 에셋(FT3)이 파일마다 data 하나를 둔다).
    friend bool operator==(const FontFaceDesc&, const FontFaceDesc&) noexcept = default;
};

// 열린 face 하나다. 스레드 안전하지 않다 — 한 번에 한 호출자가 쓴다(6.2절 face 잠금은 호출자 몫).
//
// 원본을 필요할 때 읽는 face(FontFaceDataKind::Stream)는 모든 호출이 읽기 오류로 실패할 수 있다.
// 그때 호출은 소스의 오류 코드를 주고, 출력은 비운다(Shape는 부르기 전 그대로 둔다). 다시 시도할 수
// 있는 오류 (IsRetryableFontError)면 다음 호출이 원본을 다시 열고, 아니면 face를 잃는다 — 그 뒤의
// 모든 호출이 같은 오류로 실패하고 Failure가 그 오류다.
class ROCKS_TEXTLAYOUT_API BackendFace {
public:
    virtual ~BackendFace() = default;

    // face를 잃은 오류다(멀쩡하면 None). FontFaceCache가 보고 다른 face로 넘어가게 한다.
    virtual ErrorCode Failure() const noexcept {
        return ErrorCode::None;
    }

    // face 정보를 out에 쓴다. 할당 실패는 OutOfMemory다.
    virtual Result<void> Info(FontFaceInfo& out) noexcept = 0;

    // 크기(96 DPI 포인트)·배율의 줄 metric이다(UE FFreeTypeFace와 같은 계산). 크기·배율이 0 이하면
    // InvalidArgument다.
    virtual Result<FontMetrics> Metrics(float size, float scale) noexcept = 0;

    // code point의 글리프 번호다(없으면 0 = .notdef).
    virtual Result<uint32> GlyphIndex(uint32 codePoint) noexcept = 0;

    // run을 shaping해 글리프를 out 뒤에 붙인다(FullShaping은 HarfBuzz, KerningOnly는 advance +
    // kerning). RTL이면 글리프를 시각 순서로 낸다. 실패하면 out은 부르기 전 그대로다. 크기·배율이 0
    // 이하면 InvalidArgument, 할당 실패는 OutOfMemory다.
    virtual Result<void> Shape(const ShapeRunRequest& request,
                               Array<ShapedGlyph>& out) noexcept = 0;

    // 글리프 하나를 래스터해 out에 쓴다(UE FSlateFontRenderer::GetRenderData와 같다 — 6.8절
    // FT2d). 크기·배율이 0 이하이거나 글리프 번호가 범위 밖이면 InvalidArgument, FreeType 래스터
    // 실패는 Unsupported(원본 오류를 로그), 할당 실패는 OutOfMemory다.
    virtual Result<void> Rasterize(const GlyphRasterRequest& request,
                                   GlyphBitmap& out) noexcept = 0;

    // 글리프 윤곽을 글꼴 단위 그대로(hinting·변환 없음) out에 쓴다(UE FFreeTypeShapeBuilder와 같은
    // 판정 — 6.8절 FT2e). 거리장을 만들 수 없는 face·글리프(비 scalable, 윤곽 아님, 크기 0 —
    // 공백)는 Unsupported, 글리프 번호가 범위 밖이면 InvalidArgument, 할당 실패는 OutOfMemory다.
    virtual Result<void> ExtractGeometry(uint32 glyphIndex, GlyphGeometry& out) noexcept = 0;
};

class ROCKS_TEXTLAYOUT_API TextBackend {
public:
    virtual ~TextBackend() = default;

    // 글꼴 파일의 하위 face 수다(TTC·OTC면 여럿, 아니면 1). 글꼴이 아니거나 손상이면
    // InvalidArgument, 할당 실패는 OutOfMemory, 원본을 읽지 못하면 그 오류다(원본이 없는 자료는
    // Unsupported).
    virtual Result<int32> CountSubFaces(const FontFaceData& data) noexcept = 0;

    // face를 연다. data가 없거나 글꼴이 아니거나 하위 face 번호가 범위 밖이면 InvalidArgument,
    // 할당 실패는 OutOfMemory, 원본을 읽지 못하면 그 오류다. face는 desc.data를 붙잡는다.
    virtual Result<UniquePtr<BackendFace>> OpenFace(const FontFaceDesc& desc) noexcept = 0;

    // utf8의 경계 byte 위치를 out에 쓴다(0은 빼고 끝은 넣는다, 오름차순). culture는 경계 규칙
    // 로캘이다 (예 "th", 비면 root). 줄을 나누는 쪽은 한글 줄바꿈 방식까지 반영하는
    // FindLineBreaks(TextLayout/LineBreaks.h)를 쓴다. 잘못된 UTF-8은 InvalidArgument다.
    virtual Result<void> FindBoundaries(TextBoundaryKind kind, StringView utf8, StringView culture,
                                        Array<usize>& out) noexcept = 0;

    // utf8의 방향 run을 시각 순서(왼쪽부터)로 out에 쓰고, 문단 기본 방향을 rightToLeft에 쓴다(UAX
    // #9, ICU ubidi_getVisualRun·ubidi_getParaLevel — Auto면 첫 강한 문자, 없으면 LTR). 빈 문자열은
    // run이 없고 방향은 base가 RightToLeft일 때만 참이다. 잘못된 UTF-8은 InvalidArgument다.
    virtual Result<void> ResolveBidi(StringView utf8, TextBaseDirection base, Array<BidiRun>& out,
                                     bool& rightToLeft) noexcept = 0;

    // geometry로 거리장을 만들어 out에 쓴다(UE FSlateSdfGenerator — MTSDF는 DistanceField 4채널,
    // 단일 채널은 Alpha, 첫 행이 위, bearing은 화소 경계). face를 쓰지 않으므로 여러 스레드에서
    // 동시에 불러도 된다. geometry가 비었거나 크기가 상한을 넘으면 Unsupported, ppem·spread가 0
    // 이하이면 InvalidArgument, 할당 실패는 OutOfMemory다.
    virtual Result<void> GenerateDistanceField(const GlyphGeometry& geometry,
                                               const DistanceFieldRequest& request,
                                               GlyphBitmap& out) const noexcept = 0;
};

} // namespace rocks::text
