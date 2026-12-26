#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/GlyphCache.h>
#include <TextLayout/LineBreaks.h>
#include <TextLayout/TextShaping.h>
#include <UiCore/GlyphResolver.h>
#include <UiCore/Style.h>
#include <UiFramework/Text/ParagraphShapeOptions.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiRender/GlyphCacheTextures.h>

// 글꼴 시스템으로 레이블 글자를 셰이핑·래스터한다(Docs/Design/UiToolkit 33.4절 — UiDemo
// DemoText에서 옮김). 호출자가 만든 text::TextBackend와 조합 글꼴 설정으로 ShapeText → GlyphCache를
// 거쳐 글리프를 GPU 텍스처(GlyphCacheTextures)에 두고, grapheme 클러스터·줄 경계·BiDi 수준을 붙여
// TextLabel::SetShapedText에 넘긴다. 어떤 글꼴 파일을 쓸지, ICU 데이터 읽기, backend 만들기는
// 호출자 몫이다(이 모듈이 ClientOnly인 TextLayoutBackend에 의존하지 않게 — 33.2절). 엔진 기본
// 글꼴 에셋(글꼴 설계 FT3)이 생기기 전에는 호출자가 저장소 시험 글꼴을 넘긴다.
//
// 사용 예:
//   FontText text(allocator, renderer);
//   if (!text.Initialize(Move(backend), spec)) { ... }
//   text.SetText(*label, "레이블 Label", 18);
//
// 레이블 글리프는 배율 1로 래스터하고, 그리는 변환의 배율이 다르면(Retina·고 DPI 창, 확대 층)
// 그리기 목록 기록 때 그 배율로 다시 래스터한다(GlyphResolver — UE FontScale, Docs/Design/UiToolkit
// 19.2절). 그렇게 넣은 글리프 화소는 그 프레임의 그리기 전에 Upload가 올린다(UiWindowSet::
// SetFontText를 주면 창 묶음이 부른다).
namespace rocks::ui {

class ROCKS_UIWINDOWHOST_API FontText final : public GlyphResolver {
public:
    // allocator는 거리장 생성 Task(작업 스레드)도 쓰므로 병행 Allocate·Deallocate를 지원해야
    // 한다(WorkerScheduler와 같은 요구 — 49.2절 UO1b4). allocator와 renderer는 이 객체보다 오래
    // 살아야 한다.
    FontText(Allocator& allocator, UiRenderer& renderer) noexcept;
    ~FontText() noexcept override;

    FontText(const FontText&) = delete;
    FontText& operator=(const FontText&) = delete;

    // backend(소유를 넘겨받는다)와 조합 글꼴 설정(spec — 호출 동안만 유효, face 데이터는 공유
    // 포인터로 붙잡는다)으로 조합 글꼴과 글리프 cache를 준비한다. 두 번 부르면 Busy, backend가 비면
    // InvalidArgument, 글꼴 오류는 그 오류다. 먼저 SetCulture로 정한 글꼴 언어가 있으면 조합 글꼴에
    // 넣는다(그 할당 실패는 OutOfMemory — 아무것도 준비하지 않은 상태로 남는다).
    Result<void> Initialize(UniquePtr<text::TextBackend> backend,
                            const text::CompositeFontSpec& spec) noexcept;

    // 글꼴 언어(조합 글꼴의 culture 우선 구간 — 예: "ja"면 한자를 일본어 글꼴로)를 정한다
    // (Docs/Design/Localization 9.3절 LZ3f1 — UiWindowSet이 공급자 문맥의 Culture()로 부른다).
    // 바뀌면 ShapingGeneration이 오르고, 같으면 아무것도 하지 않는다. Initialize 전에도 기억했다가
    // Initialize 때 넣는다. 오류: 할당 실패 OutOfMemory(이전 언어가 남는다).
    Result<void> SetCulture(StringView culture) noexcept;

    // 지금 글꼴 언어다(처음은 빈 문자열 — culture 우선 구간 없음).
    StringView Culture() const noexcept {
        return culture_.View();
    }

    // 글꼴 언어·래스터 정책·한글 줄바꿈 방식이 바뀐 횟수다(TextShaper::ShapingGeneration — 묶인
    // 레이블이 다시 셰이핑할지 본다).
    uint64 ShapingGeneration() const noexcept {
        return generation_;
    }

    // 기기 래스터 정책(ui.font.distance_field_* — UiWindowSet::SetFontRasterPolicySource가 창마다
    // 그리기 앞에서 넘긴다, Docs/Design/UiToolkit 49.2절 UO1b1)을 정한다. face의 거리장
    // 설정(FontFaceDesc:: distanceField)과 합쳐 글리프마다 비트맵·거리장을
    // 고른다(text::ResolveFontFaceRaster). 바뀌면 ShapingGeneration이 올라 레이블이 새 방식으로
    // 다시 셰이핑하고, 같으면 아무것도 하지 않는다. Initialize 전에도 부를 수 있다. 처음 값은
    // text::FontRasterPolicy 기본값(켜짐·Bitmap — UE 기본)이다.
    void SetRasterPolicy(const text::FontRasterPolicy& policy) noexcept;

    const text::FontRasterPolicy& RasterPolicy() const noexcept {
        return policy_;
    }

    // 한글 줄바꿈 방식(ui.text.hangul_wrapping — UiWindowSet::SetHangulWrappingSource가 창마다
    // 그리기 앞에서 넘긴다, Docs/Design/UiToolkit 20장)을 정한다. 줄 경계는 셰이핑할 때 찾으므로
    // 바뀌면 ShapingGeneration이 올라 레이블이 다시 셰이핑하고, 같으면 아무것도 하지 않는다. 처음
    // 값은 단어 단위(UE 기본)다. Initialize 전에도 부를 수 있다.
    void SetHangulWrapping(text::HangulWrapping wrapping) noexcept;

    text::HangulWrapping HangulWrappingMethod() const noexcept {
        return hangulWrapping_;
    }

    // value를 픽셀 높이 pixelHeight(96 DPI 기준 em 크기)로 shaping해 label에 넣는다. 실패하면
    // label은 이전 텍스트를 유지한다.
    Result<void> SetText(TextLabel& label, StringView value, int32 pixelHeight) noexcept;

    // value를 글꼴 지정(typeface·96 DPI 포인트 크기 — UE FSlateFontInfo)으로 shaping해 label에
    // 넣는다. 글자만 바꾸고 외곽선(font.outline)은 넣지 않는다(Docs/Design/UiToolkit 45.2절 3항 —
    // 크기만 받는 TextShaper::Shape도 이 함수를 부른다). 외곽선은 TextLabel::SetOutline이나
    // BindText로 준다. font.skew는 UE처럼 ±5로 잘라 글리프를 래스터하고 PaintGlyphSource::skew에
    // 넣는다(49.2절 UO1b3). size가 0 이하이거나 skew가 유한하지 않으면 InvalidArgument다.
    Result<void> SetText(TextLabel& label, StringView value, const FontStyle& font) noexcept;

    // 글꼴이 섞인 문단을 run대로 셰이핑해 label에 넣는다(Docs/Design/UiToolkit 27.6절 — 공용
    // text::ShapeParagraphRuns). 클러스터는 run 글꼴 기준선 값을 싣고, 장식에 클러스터 글꼴의
    // 밑줄 자리·두께를 채운다(다른 장식 칸은 비어 있다). 실패하면 label은 이전 텍스트를 유지한다.
    // run 글꼴의 skew는 SetText와 같이 다룬다(유한하지 않으면 InvalidArgument).
    // run마다 다른 외곽선은 아직 없어서, 보이는 외곽선이 든 run·기본 글꼴은 Unsupported다(45.2절
    // 12항 — 레이블 전체 외곽선은 TextLabel::SetOutline).
    Result<void> ShapeRuns(TextLabel& label, StringView plain, Span<const TextShapeRun> runs,
                           const ParagraphShapeOptions& options) noexcept;

    // utf8의 ICU 단어 경계를 글꼴 언어(Culture)의 규칙으로 out에 쓴다(0은 빼고 끝은 넣는다 —
    // text::TextBackend FindBoundaries(Word), 편집 텍스트 더블클릭·Ctrl 이동). Initialize 전이면
    // NotReady다. 줄 경계(SetText·ShapeRuns)도 같은 언어로 구한다(Docs/Design/UiToolkit 49.3절).
    Result<void> FindWordBoundaries(StringView utf8, Array<usize>& out) noexcept;

    // 그리기 목록 기록 때 래스터한 글리프의 cache 텍스처를 GPU에 맞춘다. 그 프레임의 모든 기록
    // 뒤, DrawWindows 전에 게임 lane에서 부른다(바뀐 것이 없으면 아무 일도 하지 않는다).
    Result<void> Upload() noexcept;

    // 거리장 글리프의 생성 일정을 한 번 진행한다(Docs/Design/UiToolkit 49.2절 UO1b4 — UiWindowSet이
    // Step 맨 앞에서 부른다). 끝난 생성 Task를 거두고, 만든 거리장을 자리표시 칸에 반영하고, 남은
    // 작업이 있으면 다음 Task(worker 하나 — 한 번에 하나)를 띄운다. 반영한 글리프가 있으면 참이다:
    // 자리와 metric이 같으므로 다시 셰이핑하지 않고 다시 그리기만 하면 된다(그 그리기의 Upload가
    // 바뀐 페이지를 올린다). Task는 생성만 하고 끝나면 게임 lane 대기를 깨운다
    // (platform::WakeMessageWait). Task가 실패하면(생성 중 할당 실패) Error로 남기고 다음 Pump가
    // 다시 띄운다. 게임 lane에서 부른다. Initialize 전이면 거짓이다. 오류: Task 띄우기 실패(그 오류
    // — 글리프는 자리표시로 남고 다음 Pump가 다시 시도한다). 실패한 호출이 반영한 글리프가 있으면
    // 다음에 성공한 호출이 참을 낸다.
    //
    // 사용 예:
    //   if (auto pumped = font.PumpDistanceFields(); pumped && pumped.Value()) { /* 다시 그린다 */
    //   }
    Result<bool> PumpDistanceFields() noexcept;

    // 남은 거리장 생성을 모두 끝내고 바뀐 페이지를 올린다(명시 gate — 스냅샷·픽셀 비교가 캡처 전에
    // Upload 대신 부른다). 진행 중 Task가 있으면 그 완료를 기다리고(시간 대기 없음), 남은 작업을
    // PendingDistanceFieldCount() == 0까지 호출 스레드에서 한 뒤 Upload한다. 게임 lane에서 부른다.
    // 오류: 생성 중 할당 실패 OutOfMemory, Task 대기 실패·업로드 실패는 그 오류다.
    Result<void> FinishPendingDistanceFields() noexcept;

    // 진행 중인 거리장 생성 Task가 끝날 때까지 기다린다(거두거나 반영하지 않는다 — 다음
    // PumpDistanceFields가 한다). 시험·도구가 Pump의 반영을 결정적으로 보려고 부르는 gate다(시간
    // 대기 없음). Task가 없으면 바로 돌아온다. 게임 lane에서 부른다. 오류: Task 대기 실패는 그
    // 오류다.
    Result<void> WaitDistanceFieldTask() noexcept;

    // 생성 대기·생성 중·반영 대기 거리장 작업 수다(Initialize 전이면 0).
    uint32 PendingDistanceFieldCount() const noexcept;

    // GlyphResolver: source 글리프를 scale 배율로 cache에 넣은 자리다. Initialize 전이면
    // NotReady다.
    Result<ResolvedGlyph> Resolve(const PaintGlyphSource& source, float scale,
                                  const PaintGlyphOutline& outline) noexcept override;

private:
    // skew는 자른 값이다.
    Result<void> Shape(TextLabel& label, StringView value, float size, StringView typeface,
                       int32 letterSpacing, float skew) noexcept;

    // 텍스처를 올리기 전 글리프다.
    struct PendingGlyph {
        LabelGlyph glyph;
        uint32 texture = 0;
    };

    // glyph를 cache에 넣고 보이는 글리프면 out에 클러스터 위 기준 상자를 만든다(top = 클러스터
    // 위에서 기준선까지 — 그 글꼴 ascender). skew는 자른 값이다. 그릴 것이 없으면(공백) 거짓이다.
    Result<bool> RasterGlyph(const text::ShapedGlyph& glyph, float size, float skew, float penX,
                             float top, usize cluster, PendingGlyph& out) noexcept;
    // cache 텍스처를 GPU에 맞추고 브러시 handle을 채워 클러스터 순(안정)으로 out에 둔다.
    Result<void> PublishGlyphs(Span<PendingGlyph> pending, Array<LabelGlyph>& out) noexcept;
    // face의 cache 키다(face 거리장 설정과 정책으로 래스터 방식을 고른다).
    text::GlyphKey MakeKey(text::BackendFace* face, uint32 glyphIndex, float size, float skew,
                           float scale, const text::GlyphOutline& outline) const noexcept;

    // 거리장 생성 worker다(Task 모듈 형을 공개 헤더에 드러내지 않게 감춘다).
    struct DistanceFieldWorker;

    // worker를 멈춘다(실행 중 Task는 끝날 때까지 기다린다 — cache보다 먼저).
    void StopDistanceFieldWorker() noexcept;

    Allocator& allocator_;
    GlyphCacheTextures textures_;
    UniquePtr<text::TextBackend> backend_;
    UniquePtr<text::ResolvedCompositeFont> font_;
    UniquePtr<text::GlyphCache> cache_;
    UniquePtr<DistanceFieldWorker> worker_;
    String culture_;
    uint64 generation_ = 0;
    text::FontRasterPolicy policy_{};
    text::HangulWrapping hangulWrapping_ = text::HangulWrapping::Word;
    // 반영한 거리장이 있는데 아직 PumpDistanceFields가 참으로 알리지 못했다.
    bool distanceFieldsReplaced_ = false;
};

} // namespace rocks::ui
