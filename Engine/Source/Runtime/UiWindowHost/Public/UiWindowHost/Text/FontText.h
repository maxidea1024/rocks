#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/FontFaceCache.h>
#include <TextLayout/GlyphCache.h>
#include <TextLayout/LineBreaks.h>
#include <TextLayout/ParagraphRun.h>
#include <TextLayout/TextShaping.h>
#include <UiCore/GlyphResolver.h>
#include <UiCore/Style.h>
#include <UiFramework/Assets/UiFontSource.h>
#include <UiFramework/Text/ParagraphShapeOptions.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiRender/GlyphCacheTextures.h>
#include <UiWindowHost/Text/UiFontSourceId.h>

// 글꼴 시스템으로 레이블 글자를 셰이핑·래스터한다(Docs/Design/UiToolkit 33.4절 — UiDemo
// DemoText에서 옮김). 호출자가 만든 text::TextBackend와 조합 글꼴 설정으로 ShapeText → GlyphCache를
// 거쳐 글리프를 GPU 텍스처(GlyphCacheTextures)에 두고, grapheme 클러스터·줄 경계·BiDi 수준을 붙여
// TextLabel::SetShapedText에 넘긴다. 어떤 글꼴 파일을 쓸지, ICU 데이터 읽기, backend 만들기는
// 호출자 몫이다(이 모듈이 ClientOnly인 TextLayoutBackend에 의존하지 않게 — 33.2절). 게임은
// GameFontService가 엔진 글꼴 에셋을, 도구는 ToolFontSet의 파일을 넘긴다.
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
//
// 글꼴 face는 글자가 처음 필요로 할 때 연다(Docs/Design/Font 13.3절). 글꼴 파일이 늘 있어야 하는
// 호스트는 Initialize 뒤 OpenAllFaces로 오류를 미리 안다. 글리프가 atlas를 넘치면 cache가 비움을
// 요청하고, 호스트가 프레임 앞에서 부르는 BeginFrame이 비운다.
//
// 게임이 고른 글꼴 에셋(FontStyle::font)은 AddFontSource로 붙인 소스가 푼다(Docs/Design/UiToolkit
// 53.21.5절). 글꼴을 읽는 동안 그 글자는 준비 중이고(TextLabel::IsTextPending), 준비되면
// BeginFrame이 그 소스의 셰이퍼 세대만 올린다. 읽지 못하거나 face를 하나도 열지 못하면 호스트
// 기본 글꼴로 보인다.
namespace rocks::ui {

class FontSourceTable;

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
    // 넣는다(그 할당 실패는 OutOfMemory — 아무것도 준비하지 않은 상태로 남는다). cacheSettings는
    // atlas 크기 등이다(에디터는 더 큰 atlas를 쓴다). 글꼴 파일은 아직 읽지 않으므로 파일·형식
    // 오류는 여기서 나지 않는다(OpenAllFaces).
    Result<void> Initialize(UniquePtr<text::TextBackend> backend,
                            const text::CompositeFontSpec& spec,
                            const text::GlyphCacheSettings& cacheSettings = {}) noexcept;

    // 조합 글꼴의 모든 face를 지금 연다. 하나가 실패해도 나머지를 열고 첫 오류를 돌려준다.
    // Initialize 전이면 NotReady다.
    Result<void> OpenAllFaces() noexcept;

    // 호스트 기본 글꼴의 typeface 하나를 지금 연다. 글꼴 파일을 쓸 때 읽는 호스트가 시작할 때 기본
    // typeface로 불러 못 읽는 글꼴을 미리 안다. 오류: Initialize 전이면 NotReady, 그 이름의
    // typeface가 글꼴에 없으면 NotFound, 그 밖은 글꼴 파일을 읽고 여는 오류다.
    //
    // 사용 예:
    //   if (auto opened = text.OpenTypeface(Typeface::Regular); !opened) { ... }
    Result<void> OpenTypeface(Typeface typeface) noexcept;

    // 다음 BeginFrame이 글리프 cache를 비우게 한다(콘솔 명령 ui.font.flush_cache는 모든 FontText를
    // 비운다). Initialize 전이면 아무것도 하지 않는다.
    void RequestFlush() noexcept;

    // 지연 자료의 글꼴을 기다리지 않고 읽을지다(ui.font.async_lazy_load — 처음은 거짓, UE
    // Slate.Font.AsyncLazyLoad). 켜면 아직 읽지 못한 글꼴이 필요한 글은 글 전체가 준비 중이고
    // (TextLabel::SetPendingText), 다 읽은 뒤의 BeginFrame이 ShapingGeneration을 올린다. Initialize
    // 전에도 기억한다. 에디터처럼 처음부터 맞게 재야 하는 호스트는 부르지 않는다.
    void SetAsyncFaceLoading(bool enabled) noexcept;

    // 글자가 아직 바뀔지다(캡처가 기다린다): 읽는 중이거나 읽고 나서 아직 BeginFrame이 반영하지
    // 않은 글꼴이 있거나, 잠깐의 실패로 다음 BeginFrame 뒤에 다시 셰이핑할 글자가 있다.
    bool IsLoadingFaces() const noexcept;

    // 읽는 중인 글꼴을 모두 기다린다(캡처·시험). 반영은 다음 BeginFrame이 하고, 다시 셰이핑하면서
    // 다른 글꼴의 읽기가 시작될 수 있으므로 IsLoadingFaces가 거짓일 때까지 되풀이한다.
    void FinishPendingFaces() noexcept;

    // 비울 때 앞 비움 뒤로 쓰지 않은 face를 닫을지다(ui.font.unload_face_data_on_flush — 기본 참,
    // UE Slate.UnloadFreeTypeDataOnFlush).
    void SetUnloadFacesOnFlush(bool unload) noexcept {
        unloadFacesOnFlush_ = unload;
    }

    // 연 face 수다(진단·시험). Initialize 전이면 0이다.
    usize OpenFaceCount() const noexcept {
        return faces_.Get() != nullptr ? faces_->OpenFaceCount() : 0;
    }

    // 글꼴 에셋을 푸는 소스를 붙이고 번호를 준다. 그 번호로 만든 FontTextShaper의 글자만 이 소스를
    // 쓴다. 번호는 다시 쓰지 않는다. 한 소스를 여러 FontText에 붙여도 된다. source는
    // RemoveFontSource나 이 객체의 소멸까지 살아 있어야 한다. 오류: Initialize 전이면 NotReady,
    // 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   auto id = font.AddFontSource(fonts);
    //   auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, font, id.Value());
    Result<UiFontSourceId> AddFontSource(UiFontSource& source) noexcept;

    // 소스를 떼고 그 글꼴을 모두 놓는다. 뒤에 그 번호로 에셋 글꼴을 셰이핑하면 Destroyed다. 이미
    // 만든 글리프는 다음 비움까지 그려지지만 다른 크기로는 그려지지 않을 수 있으므로, 이 소스를
    // 쓰는 화면을 먼저 없앤다. 없는 번호와 이미 뗀 번호는 아무 일도 없다.
    void RemoveFontSource(UiFontSourceId source) noexcept;

    // 쓰는 레이블이 없는 글꼴 에셋을 지금 놓는다(레벨을 바꾼 뒤처럼). 부르지 않아도 다음 비움이
    // 놓는다. 숨기거나 배치하지 않은 레이블의 글꼴은 놓지 않는다.
    void ReleaseUnusedFonts() noexcept;

    // 지금 쥔 글꼴 에셋 수다(읽는 중과 실패한 것 포함 — 진단·시험).
    usize AssetFontCount() const noexcept;

    // 프레임 경계다. 붙인 소스가 바뀌었는지 보고, 준비된 글꼴을 쓰는 글자를 다시 셰이핑하게 한다.
    // 쓰던 글꼴이 새 판이 되었으면 비움을 요청한다. 요청된 비움이 있으면 글리프 cache와 GPU
    // 텍스처를 비우고 쓰지 않는 face를 닫은 뒤 참을 돌려준다 — ShapingGeneration과
    // ResourceRevision이 오르므로 부른 쪽이 이 글꼴을 쓰는 모든 화면에
    // Application::InvalidateTextShaping을 부른다. 앞에서 기록하고 아직 제출하지 않은 그리기 목록이
    // 없는 자리에서, 이 글꼴을 쓰는 화면을 배치하기 전에 프레임마다 한 번 부른다 (UiWindowSet은
    // Step이 부른다). 콘솔 명령 ui.font.dump_cache_stats의 로그도 여기서 남긴다. 앞 프레임에 원본을
    // 읽지 못해 잃은 face가 있으면 비우지 않고 ShapingGeneration만 올린 뒤 참을 돌려준다 — 다시
    // 셰이핑한 글자가 다른 face를 고른다. Initialize 전이면 거짓이다.
    //
    // 사용 예(창 묶음 없이 화면을 그리는 호스트):
    //   if (font.BeginFrame()) { app.InvalidateTextShaping(); }
    bool BeginFrame() noexcept;

    // 글꼴 언어(조합 글꼴의 culture 우선 구간 — 예: "ja"면 한자를 일본어 글꼴로)를 정한다
    // (Docs/Design/Localization 9.3절 LZ3f1 — UiWindowSet이 공급자 문맥의 Culture()로 부른다).
    // 바뀌면 ShapingGeneration이 오르고, 같으면 아무것도 하지 않는다. Initialize 전에도 기억했다가
    // Initialize 때 넣는다. 오류: 할당 실패 OutOfMemory(이전 언어가 남는다).
    Result<void> SetCulture(StringView culture) noexcept;

    // 지금 글꼴 언어다(처음은 빈 문자열 — culture 우선 구간 없음).
    StringView Culture() const noexcept {
        return culture_.View();
    }

    // 글꼴 언어·래스터 정책·한글 줄바꿈 방식이 바뀌거나, 글리프 cache를 비우거나, face를 잃은
    // 횟수다(TextShaper::ShapingGeneration — 묶인 레이블이 다시 셰이핑할지 본다).
    uint64 ShapingGeneration() const noexcept {
        return generation_;
    }

    // source로 만든 글자의 세대다. 공통 세대에 그 소스의 글꼴이 준비되거나 바뀐 횟수를 더한 값이라,
    // 다른 소스의 글꼴이 바뀌어도 그대로다. 글꼴 에셋을 쓰는 화면은 이것을 본다
    // (FontTextShaper::ShapingGeneration).
    uint64 ShapingGeneration(UiFontSourceId source) const noexcept;

    // 다음 BeginFrame이 source의 세대를 한 번 올리게 한다(TextShaper::RequestReshape). 없는 번호와
    // 뗀 번호, Initialize 전에는 아무 일도 없다.
    void RequestReshape(UiFontSourceId source) noexcept;

    // label을 셰이핑하기 전에 error로 실패한 셰이퍼가 부른다. 보이는 글자가 없고 다시 하면 될 수
    // 있는 오류(메모리 부족 등)면 RequestReshape와 같고, 아니면 아무 일도 없다. SetText와
    // ShapeRuns의 실패는 이미 이렇게 한다.
    void RetryBlankText(const TextLabel& label, UiFontSourceId source, ErrorCode error) noexcept;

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
    // BindText로 준다. font.font가 있으면 source가 푼 글꼴이고, 아직 읽는 중이면 label을 준비
    // 중으로 두고 성공이다. 소스 없이(None) 부른 에셋 글꼴은 호스트 기본 글꼴로 보이고 키마다
    // Warning을 한 번 남긴다. 뗀 소스면 Destroyed다. font.skew는 UE처럼 ±5로 잘라 글리프를
    // 래스터하고 PaintGlyphSource::skew에 넣는다(49.2절 UO1b3). size가 0 이하이거나 skew가 유한하지
    // 않으면 InvalidArgument다.
    Result<void> SetText(TextLabel& label, StringView value, const FontStyle& font,
                         UiFontSourceId source = UiFontSourceId::None) noexcept;

    // 글꼴이 섞인 문단을 run대로 셰이핑해 label에 넣는다(Docs/Design/UiToolkit 27.6절 — 공용
    // text::ShapeParagraphRuns). 클러스터는 run 글꼴 기준선 값을 싣고, 장식에 클러스터 글꼴의
    // 밑줄 자리·두께를 채운다(다른 장식 칸은 비어 있다). 실패하면 label은 이전 텍스트를 유지한다.
    // run 글꼴의 skew는 SetText와 같이 다룬다(유한하지 않으면 InvalidArgument).
    // run마다 다른 외곽선은 아직 없어서, 보이는 외곽선이 든 run·기본 글꼴은 Unsupported다(45.2절
    // 12항 — 레이블 전체 외곽선은 TextLabel::SetOutline). 글꼴 에셋은 SetText와 같이 다룬다.
    // 하나라도 읽는 중이면 문단 전체가 준비 중이고, 나머지 글꼴도 함께 읽기 시작한다.
    Result<void> ShapeRuns(TextLabel& label, StringView plain, Span<const TextShapeRun> runs,
                           const ParagraphShapeOptions& options,
                           UiFontSourceId source = UiFontSourceId::None) noexcept;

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

    // boxes가 그리는 글리프에 아직 만들지 않은 거리장이나 Upload하지 않은 화소가 있는지다
    // (Initialize 전이면 거짓). 이 글꼴의 텍스처를 쓰지 않는 상자는 보지 않는다.
    bool HasPendingGlyphs(Span<const PaintBox> boxes) const noexcept;

    // GlyphResolver: source 글리프를 scale 배율로 cache에 넣은 자리다. Initialize 전이면
    // NotReady다.
    Result<ResolvedGlyph> Resolve(const PaintGlyphSource& source, float scale,
                                  const PaintGlyphOutline& outline) noexcept override;

    // GlyphResolver: 글리프 텍스처를 비운 횟수다(BeginFrame).
    uint64 ResourceRevision() const noexcept override {
        return resourceRevision_;
    }

private:
    // 글자 하나를 셰이핑하는 동안 모은 글꼴 에셋이다.
    struct AssetFonts {
        explicit AssetFonts(Allocator& allocator) noexcept : uses(allocator) {
        }

        // 성공하면 레이블에 줄 사용권이다.
        Array<SharedPtr<FontUse>> uses;
        // 글꼴 에셋을 고른 글자다.
        bool requested = false;
        // 읽는 중인 글꼴이 있다.
        bool pending = false;
    };

    // font가 쓸 조합 글꼴이다(에셋이 없거나 쓸 수 없으면 호스트 기본 글꼴). 사용권과 준비 상태를
    // assets에 더한다.
    Result<text::ResolvedCompositeFont*> FindFont(UiFontSourceId source, const FontStyle& font,
                                                  AssetFonts& assets) noexcept;
    // 셰이핑이 끝난 label에 사용권을 준다. 글꼴 파일을 읽는 중이라 실패했으면 label을 준비 중인
    // text로 두고 성공이다. 보이던 글자가 없는 label이 잠깐의 오류로 실패했으면 다음
    // BeginFrame이 다시 셰이핑하게 한다. 호스트 기본 글꼴도 파일에서 읽으므로 글꼴 에셋을 골랐는지
    // 가리지 않는다.
    Result<void> FinishAssetText(TextLabel& label, StringView text, UiFontSourceId source,
                                 AssetFonts& assets, Result<void> shaped) noexcept;

    // 에셋 글꼴을 쓴 셰이핑이 다시 해도 같은 오류로 실패했는지다. 그러면 호스트 기본 글꼴로 한다.
    static bool NeedsHostFont(const AssetFonts& assets, const Result<void>& shaped) noexcept;

    // skew는 자른 값이다.
    Result<void> Shape(TextLabel& label, text::ResolvedCompositeFont& font, StringView value,
                       float size, StringView typeface, int32 letterSpacing, float skew) noexcept;
    // Shape·ShapeRuns의 한 번이다. 도중에 face를 잃어 실패하면 부른 쪽이 다시 부른다.
    Result<void> ShapeOnce(TextLabel& label, text::ResolvedCompositeFont& font, StringView value,
                           float size, StringView typeface, int32 letterSpacing,
                           float skew) noexcept;
    Result<void> ShapeRunsOnce(TextLabel& label, text::ResolvedCompositeFont& font,
                               StringView plain, Span<const TextShapeRun> runs,
                               Span<const text::ParagraphRun> paragraphRuns,
                               const ParagraphShapeOptions& options) noexcept;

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
    text::GlyphKey MakeKey(text::FontFaceId face, uint32 glyphIndex, float size, float skew,
                           float scale, const text::GlyphOutline& outline) const noexcept;

    // 거리장 생성 worker다(Task 모듈 형을 공개 헤더에 드러내지 않게 감춘다).
    struct DistanceFieldWorker;

    // cache 내용을 Info 로그로 남긴다(ui.font.dump_cache_stats).
    void LogCacheStats() const noexcept;

    // worker를 멈춘다(실행 중 Task는 끝날 때까지 기다린다 — cache보다 먼저).
    void StopDistanceFieldWorker() noexcept;

    Allocator& allocator_;
    GlyphCacheTextures textures_;
    // backend와 연 face를 쥔다. font_·sources_·cache_가 가리키므로 먼저 두고 나중에 부순다.
    UniquePtr<text::FontFaceCache> faces_;
    // 호스트 기본 글꼴이다.
    UniquePtr<text::ResolvedCompositeFont> font_;
    // 붙인 소스와 그 글꼴 에셋이다.
    UniquePtr<FontSourceTable> sources_;
    UniquePtr<text::GlyphCache> cache_;
    UniquePtr<DistanceFieldWorker> worker_;
    String culture_;
    uint64 generation_ = 0;
    uint64 resourceRevision_ = 0;
    // BeginFrame이 마지막으로 본 FontFaceCache::LostFaceCount다.
    uint64 lostFacesSeen_ = 0;
    // 마지막으로 본 콘솔 명령 횟수다(만들기 전의 명령은 이 cache와 상관없다).
    uint64 flushCommandsSeen_ = 0;
    uint64 statCommandsSeen_ = 0;
    bool unloadFacesOnFlush_ = true;
    bool asyncFaceLoading_ = false;
    text::FontRasterPolicy policy_{};
    text::HangulWrapping hangulWrapping_ = text::HangulWrapping::Word;
    // 반영한 거리장이 있는데 아직 PumpDistanceFields가 참으로 알리지 못했다.
    bool distanceFieldsReplaced_ = false;
};

} // namespace rocks::ui
