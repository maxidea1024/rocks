#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>

namespace rocks::ui {

class GlyphResolver;

// 글리프를 그려지는 배율로 다시 래스터할 원본이다(UE FSlateFontCache 키의 FontScale — Docs/Design/
// UiToolkit 19.2절 DPI). 글자 셰이핑 쪽(UiWindowHost FontText)이 배율 1 글리프와 함께 채운다.
// resolver가 비면 배율 1 글리프를 늘려 그린다(이미지 글리프·시험 글리프).
struct PaintGlyphSource {
    // 이 글리프를 래스터한 쪽이다. 글리프를 그리는 동안 살아 있어야 한다(글리프 텍스처와 같은
    // 수명 — 렌더러 텍스처를 그것이 쥔다).
    GlyphResolver* resolver = nullptr;
    // resolver가 아는 글꼴 face 번호다(UiCore는 해석하지 않는다 — text::FontFaceId).
    SlotHandle face{};
    uint32 glyphIndex = 0;
    // 96 DPI 포인트 크기다(배율 전).
    float size = 0.0f;
    // 글리프 position에서 펜 위치(기준선 위 원점)까지의 거리다(Element 로컬 단위, 배율 1 bearing의
    // 반대). 줄 배치가 position을 옮겨도 펜 위치가 같이 옮겨진다.
    Vec2 penOffset{};
    // 래스터 기울임이다(FontStyle::skew를 자른 값 — Docs/Design/UiToolkit 49.2절 UO1b3). 비트맵
    // 글리프는 이 값으로 래스터되어 오고, 거리장 글리프는 PaintList가 상자를 펜 위치 기준선
    // (position + penOffset의 y)으로 shear한다. 그래서 skew ≠ 0인 거리장 글리프를 만드는 쪽은
    // penOffset에 펜 위치를 넣어야 한다(비워 두면 글리프 위 끝이 기준선이 되어 아래만 기운다).
    // 유한하지 않으면 기록이 InvalidArgument로 거절한다.
    float skew = 0.0f;
    // 글리프의 resource를 받은 때의 GlyphResolver::ResourceRevision이다. 지금 값과 다르면 그
    // resource는 이미 비운 텍스처이므로 기록이 배율 1이어도 다시 찾는다.
    uint64 resourceRevision = 0;
};

// 거리장 글자의 픽셀 모드다(Docs/Design/UiToolkit 49.2절 — UE ESlateShader SdfFont·MsdfFont).
enum class PaintDistanceFieldMode : uint8 {
    // 거리장이 아니다(비트맵·이미지).
    None,
    // 한 채널 거리장이다. multichannel이면 MTSDF의 실제 거리 채널(a)을, 아니면 Alpha 페이지의 r을
    // 읽는다(UE ShaderParams2.x로 고르는 것과 같다).
    Sdf,
    // MTSDF의 rgb 중앙값이다(multichannel 텍스처에만).
    Msdf
};

// 거리장 글리프를 그릴 값이다(Docs/Design/UiToolkit 49.2절 UO1a — UE ElementBatcher 3447–3461·
// 3586–3599행). 글자 쪽(UiWindowHost FontText)이 글리프 캐시 값에서 채워 PaintGlyph·ResolvedGlyph에
// 싣는다. 셰이더 값이 같은 그리기 명령끼리만 묶인다(명령 단위 상수).
//
// 사용 예(em 안 0.1·바깥 0.15 spread, 거리장 ppem 32, 외곽선 없음, MTSDF):
//   PaintDistanceField field;
//   field.mode = PaintDistanceFieldMode::Msdf;
//   field.multichannel = true;
//   field.emSpread = 0.25f;                 // 안 + 바깥
//   field.pixelSpread = 0.25f * 32;         // emSpread × 거리장 ppem
//   field.bias = 0.15f / 0.25f;             // (바깥 − 외곽선 em) ÷ emSpread
//   field.emSize = 16;                      // 로컬 단위 em 크기(외곽선 bias 계산용)
//
// 잘못된 값(유한하지 않음, spread·emSize가 0 이하, bias가 (0, 1) 밖, 모드 범위 밖, Msdf인데
// multichannel 아님)은 PaintList 기록(글리프 run·TryAddBox)이 InvalidArgument로 거절한다.
struct PaintDistanceField {
    PaintDistanceFieldMode mode = PaintDistanceFieldMode::None;
    // 텍스처 내용이 MTSDF(linear RGBA8)인지다. 거짓이면 Alpha 페이지(R8) 한 채널 거리장이다.
    bool multichannel = false;
    // 거리장 텍셀로 잰 전체 spread다(emSpread × 거리장 ppem).
    float pixelSpread = 0.0f;
    // em 단위 전체 spread다(안 + 바깥).
    float emSpread = 0.0f;
    // 거리 0(가장자리)의 정규 값이다. 외곽선은 이 값을 외곽선 em ÷ emSpread만큼 낮춘다.
    float bias = 0.0f;
    // 글리프 em 크기(Element 로컬 단위 — 래스터 목표 ppem ÷ 래스터 배율)다. 외곽선 두께를 em으로
    // 바꿀 때 쓴다.
    float emSize = 0.0f;
    bool operator==(const PaintDistanceField&) const noexcept = default;
};

// 글리프를 화소 배율로 래스터한 자리다. offset·size는 창 화소다.
struct ResolvedGlyph {
    SlotHandle resource{};
    Box2<float> uv{{0, 0}, {1, 1}};
    // 펜 위치에서 왼쪽 위 화소까지의 거리다(y는 아래가 양수).
    Vec2 offset{};
    // 화소 크기다. 0이면 그릴 화소가 없다(공백).
    Vec2 size{};
    // 거리장 글리프면 그 값이다(None이면 비트맵 — Docs/Design/UiToolkit 49.2절 UO1b2). 거리장
    // 글리프의 offset·size는 화소에 맞추지 않은 목표 크기 값이다.
    PaintDistanceField distanceField{};
};

// 글리프 외곽선 래스터 설정이다(UE FFontOutlineSettings의 cache 키 부분 — Docs/Design/UiToolkit
// 45.2절 5항). 색은 그릴 때 정하므로 없다. size가 0이면 외곽선 없는 채움 글리프다.
struct PaintGlyphOutline {
    // 외곽선 두께(UI 단위, 배율 전)다.
    float size = 0.0f;
    bool mitered = false;
    bool separateFillAlpha = false;
    bool operator==(const PaintGlyphOutline&) const noexcept = default;
};

// 글리프를 그리기 목록에 기록할 때 누적 배율로 래스터한 자리로 바꾸는 쪽이다(VectorImageResolver와
// 같은 자리 — PaintList::TryAddGlyphRun이 그리는 스레드에서 부른다). 화소 업로드는 구현이 그
// 프레임의 그리기 전에 한다(UiWindowSet::UploadPaintResources).
class ROCKS_UICORE_API GlyphResolver {
public:
    virtual ~GlyphResolver() noexcept = default;

    // source 글리프를 scale 배율로 래스터한 자리다. 같은 (글리프, skew, 배율, 외곽선)은 같은 자리를
    // 돌려준다. outline.size > 0이면 그 외곽선 글리프다(bearing은 외곽선만큼 바깥 — 펜 위치
    // 기준으로 놓으면 채움과 맞는다). 외곽선을 지원하지 않는 글리프(비트맵 strike·색 글리프)는 크기
    // 0이다(UE SupportsOutline 거짓 — 외곽선 pass가 건너뛴다). 배율이 0 이하이거나 유한하지 않거나
    // 외곽선 두께가 음수·비유한이면 InvalidArgument, 래스터·atlas 실패는 그 오류다.
    virtual Result<ResolvedGlyph> Resolve(const PaintGlyphSource& source, float scale,
                                          const PaintGlyphOutline& outline) noexcept = 0;

    // 글리프 텍스처를 모두 비운 횟수다. 글리프를 만드는 쪽이 PaintGlyphSource::resourceRevision에
    // 싣는다. 비우지 않는 구현은 늘 0이다.
    virtual uint64 ResourceRevision() const noexcept {
        return 0;
    }
};

} // namespace rocks::ui
