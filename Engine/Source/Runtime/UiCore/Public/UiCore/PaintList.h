#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rect.h>
#include <UiCore/GlyphResolver.h>
#include <UiCore/VectorImageResolver.h>
#include <UiCore/Geometry.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/FrameTime.h>
#include <UiCore/GradientAxis.h>
#include <UiCore/GradientStop.h>
#include <UiCore/CubicSpline.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintBlend.h>
#include <UiCore/PaintBoxKind.h>
#include <UiCore/PaintMesh.h>
#include <UiCore/PaintPoint.h>
#include <UiCore/PaintRecordPools.h>
#include <UiCore/PixelSnapping.h>
#include <UiCore/Styles/BoxShadow.h>

namespace rocks::ui {

// 합성 시점이 중요한 효과는 일반 사각형과 다른 명령 경계를 갖는다.
enum class PaintOperation : uint8 {
    Draw,
    CopyBackdrop,
    BlurBackdrop,
    BlurToBuffer,
    // Liquid glass다(Docs/Design/UiToolkit 43장 — 값은 유리 풀의 glassIndex).
    Glass
};

// 선 기록 하나의 점 수 상한이다(Docs/Design/UiToolkit 30.2절 — 차트는 넘으면 마지막 점을 겹쳐
// 나눠 기록한다).
inline constexpr usize MaxPaintLinePoints = 65536;

// 창 좌표로 변환 가능한 사각형 하나다. 같은 layer에서는 추가 순서를 유지한다. 선·삼각형
// 기록(kind)은 같은 순서 규칙을 따르고 점은 PaintList 점 풀에 있다.
struct PaintBox {
    Geometry geometry;
    LinearColor color{1, 1, 1, 1};
    int32 layer = 0;
    bool hasClip = false;
    bool emptyClip = false;
    // clip 경계 상자다(scissor). clipZoneCount가 0이 아니면 축 정렬이 아닌 clip이고, 이 상자는
    // zone 목록이 겹친 영역의 경계 상자다.
    Box2<float> clip{};
    // stencil clip zone 목록이다(Docs/Design/UiToolkit 45.7절 SH-F4). 기록한 PaintList zone 풀의
    // [clipZoneFirst, clipZoneFirst + clipZoneCount)이고, 0개면 clip 상자(scissor)만 쓴다.
    uint32 clipZoneFirst = 0;
    uint32 clipZoneCount = 0;
    // 바깥 범위다(Docs/Design/UiToolkit 48.2.3절). 이 기록을 다른 목록에 붙일 때(TryAppendRecorded)
    // 참이면 받는 쪽 장벽(가장 가까운 always clip)만 입고, 거짓이면 받는 쪽 clip을 다 입는다.
    // 기록할 때 그 목록의 현재 clip 상태 값을 가져간다(교차 없는 clip 아래면 참 — 직접 정하지
    // 않는다).
    bool outerBarrierOnly = false;
    SlotHandle resource{};
    Vec2 uvStart{};
    Vec2 uvEnd{1, 1};
    PaintOperation operation = PaintOperation::Draw;
    // 흐림 세기(위젯 세기 × 알파)와 커널(위젯 blurRadius, 없으면 -1 — round(3 × 세기))이다
    // (Docs/Design/UiToolkit 18.9절 3).
    float blurStrength = 0;
    int32 blurKernel = -1;
    // 블러는 모서리 반경, 둥근 상자는 모서리 반경(왼쪽 위부터 시계 방향)이다.
    Vec4 cornerRadius{};
    // 둥근 상자다(UW3a). roundedSize는 잘라내기 전 상자 전체의 로컬 크기, UV는 그 안의 0..1이다.
    bool roundedBox = false;
    Vec2 roundedSize{};
    float outlineWidth = 0.0f;
    LinearColor outlineColor{0, 0, 0, 0};
    // 상자 그림자다(Docs/Design/UiToolkit 45.3절 — 둥근 상자 기록에만 쓴다). shadowSigma가 0보다
    // 크면 그림자 기록이다: roundedSize·cornerRadius는 그림자 상자(옮기고 키운 상자)이고, UV는 그
    // 상자 기준으로 0..1 밖까지 넓힌 사각형이다. 원래 상자(그림자 상자를 offset만큼 거꾸로 옮기고
    // spread만큼 줄인 상자)는 shadowSourceRadius 반경으로 덮임을 빼 그리지 않는다.
    float shadowSigma = 0.0f;
    Vec2 shadowOffset{};
    float shadowSpread = 0.0f;
    Vec4 shadowSourceRadius{};
    // 그라데이션이다(25.2절 — UE MakeGradient). None이면 color 단색이고, 아니면 축을 따라 color →
    // endColor로 정점 색을 보간한다(정점 수는 그대로 넷이다).
    GradientAxis gradientAxis = GradientAxis::None;
    LinearColor endColor{1, 1, 1, 1};
    // 선·삼각형 기록이다(30.2절). 점은 기록한 PaintList 점 풀의 [pointOffset, pointOffset +
    // pointCount)이고, color는 점 색에 곱하는 tint다.
    PaintBoxKind kind = PaintBoxKind::Box;
    uint32 pointOffset = 0;
    uint32 pointCount = 0;
    float lineThickness = 0.0f;
    bool lineAntialias = false;
    float dashLength = 0.0f;
    float dashOffset = 0.0f;
    // 머티리얼이다(41.4절 b2 — 있으면 resource 대신 쓴다). materialOrigin은 이 조각이 brush 전체
    // 안에서 시작하는 로컬 위치, materialSize는 brush 전체의 로컬 크기다(정점 material 칸의 로컬
    // uv· 픽셀 크기 — UE MaterialTexCoords·PixelSize). materialSize가 0이면 상자 자신이 전체다.
    SlotHandle material{};
    Vec2 materialOrigin{};
    Vec2 materialSize{};
    // 정점 색을 (rgb x a, a)로 쓴다(상속 불투명도를 곱한 뒤 — Docs/Design/UiToolkit 41.14절 5항).
    // premultiplied 보관 표면을 머티리얼로 합성할 때 정점 색도 premultiplied여야 효과 없는 합성과
    // 같은 값이다. 머티리얼 상자 전용이다(블러 상자의 인코딩 칸에 켜면 그 값도 곱한다).
    bool premultiplyVertexColor = false;
    // 머티리얼 결과를 대상 값 그대로 쓴다(UE ESlateDrawEffect::NoGamma — Docs/Design/UiToolkit
    // 53.8절 4항). 머티리얼이 보관 표면처럼 이미 대상 공간의 값을 읽어 내놓을 때 켠다. 끄면 감마
    // 대상에서 결과를 sRGB로 부호화한다. 머티리얼 상자 전용이다.
    bool noEncode = false;
    // 섞는 방법이다(Docs/Design/ScreenCanvas 5.3절). Translucent가 아닌 값은 텍스처나 단색의 상자와
    // 삼각형에만 쓴다. 둥근 상자, 선, 거리장 글자, 머티리얼, 흐림·유리면 기록이 InvalidArgument다.
    PaintBlend blend = PaintBlend::Translucent;
    // 유리 기록(operation Glass)이 가리키는 PaintList 유리 풀 칸이다(43.5절 1).
    uint32 glassIndex = 0;
    // 거리장 글자 상자다(49.2절 UO1a — mode가 None이 아니면 resource는 거리장 페이지다).
    PaintDistanceField distanceField{};
    // 꼭짓점을 픽셀에 맞추는지다(Docs/Design/UiToolkit 52.2절 — UE IsPixelSnapped). 기록할 때
    // 목록의 현재 값(PaintList::IsPixelSnapping)으로 채운다. 거리장 글리프·삼각형·흐림·유리·AA
    // 선·대시 선 기록은 목록 값과 관계없이 거짓이다(UE NoPixelSnapping처럼 요소 단위).
    bool pixelSnap = false;
    // 벡터 brush 래스터의 화소 크기다(52.2절 4 — 0이면 없음). 맞춤이 켜져 있고 렌더 변환이 축
    // 정렬이면 DrawBatch가 왼쪽 위 꼭짓점만 맞추고 크기를 이 값으로 둔다(텍셀 1:1).
    Vec2 snapSize{};
    bool operator==(const PaintBox&) const noexcept = default;
};

// 줄 배치와 bearing을 반영한 글리프다. 좌표는 Element 로컬 단위, UV는 페이지 정규 좌표다.
struct PaintGlyph {
    Vec2 position;
    Vec2 size;
    SlotHandle resource;
    Box2<float> uv;
    // 단색 텍스트는 흰색을 쓴다. 최종 색은 스타일 색과 레이블 색의 곱이다.
    LinearColor tint{1, 1, 1, 1};
    // 배율이 1이 아닌 변환으로 그릴 때 그 배율로 다시 래스터할 원본이다(비면 늘려 그린다).
    PaintGlyphSource source{};
    // 거리장 글리프다(49.2절 UO1a). mode가 None이 아니면 어느 변환에서도 화소에 맞추거나 다시
    // 래스터하지 않고 이 사각형을 그대로 그린다(거리장이 확대·회전을 맡는다).
    PaintDistanceField distanceField{};
};

// 외곽선 글리프가 없는 글리프(원본 없음·외곽선 미지원)를 외곽선 run에서 어떻게 할지다.
enum class GlyphOutlineMissing : uint8 {
    // 건너뛴다(글자 외곽선 — 채움이 위에 그대로 나온다).
    Skip,
    // 채움 글리프를 외곽선 색 실루엣으로 그린다(외곽선 그림자 — 그림자가 빠지지 않게).
    Fill
};

// UE 5.8 비활성 효과의 알파 배율이다(SlateElementPixelShader.usf 645행 OutColor.a *= .45f).
inline constexpr float DisabledEffectOpacity = 0.45f;

// 기록 공간을 곱한 2x2 성분 중 가장 큰 성분 대비 이 비율 이하인 성분은 0으로 맞춘다
// (PaintList::SetRecordSpace — float 회전과 그 역을 곱한 오차는 1e-6 안팎이다).
inline constexpr float SpaceAxisTolerance = 1e-5f;

class Element;

// Game lane에서 작성하는 CPU 그리기 목록이다. 현재 사각형만 기록하며 GPU 자원을 소유하지 않는다.
class ROCKS_UICORE_API PaintList {
public:
    explicit PaintList(Allocator& allocator) noexcept;

    // 기록 공간이다(Docs/Design/UiToolkit 45.7절 SH-F2 — 보관 표면 좌표 기록). 아래 TryAdd*·
    // PushClip이 받은 geometry(유리 그룹은 GlassPaint::space도)에 이 변환을 한 번 곱한 뒤
    // 기록한다. 그래서 clip 축 정렬 판정, 글리프 화소 맞춤, 벡터·거리장 래스터 크기가 이 공간의
    // 화소로 계산된다. 기본은 항등(창 좌표)이다. Clear는 공간을 유지한다. 곱한 결과에서 다른
    // 성분 대비 SpaceAxisTolerance 이하인 성분은 0으로 맞춘다(회전한 요소의 역을 곱해 상쇄한
    // 회전이 실수 오차로 남지 않게).
    //
    // 사용 예(요소 사각형 왼쪽 위를 원점으로 배율 2 표면에 기록):
    //   AffineTransform2D inverse;
    //   (void)geometry.render.TryInverse(inverse);
    //   list.SetRecordSpace(AffineTransform2D{2, 0, 0, 2, 0, 0}.Compose(inverse));
    void SetRecordSpace(const AffineTransform2D& space) noexcept;
    const AffineTransform2D& RecordSpace() const noexcept;
    // transform에 기록 공간을 곱한 값이다(기록이 쓰는 것과 같은 규칙 — 작은 성분 정리 포함).
    // 요소가 직접 화소에 맞추는 값(그림자 원점 등)은 창 render가 아니라 이것으로 계산해야 보관
    // 표면 안에서도 표면 화소에 맞는다.
    AffineTransform2D SpacedTransform(const AffineTransform2D& transform) const noexcept;

    // 할당에 실패하면 기존 목록을 유지한다. box.geometry에 기록 공간을 곱한다. box에 직접 넣은
    // clip(hasClip — 창 좌표 사각형)도 공간으로 옮긴다. 목록 clip이 있으면 사각형 clip은 목록
    // clip과 교차한다(목록 clip 밖으로 넓힐 수 없다). 공간이 축 정렬이 아니면 옮긴 clip은 zone
    // 하나이고(45.7절 SH-F4 1항), 목록 clip 목록 뒤에 붙는다(목록 clip이 scissor면 [그 사각형,
    // 직접 clip]). box의 clipZoneFirst·Count는 무시한다.
    Result<void> TryAddBox(const PaintBox& box) noexcept;

    // 글리프 왼쪽 위를 창 픽셀에 맞춘다. 축 정렬 변환의 배율이 1이 아니고 글리프에 원본(source)이
    // 있으면 그 배율로 다시 래스터한 자리를 그린다(UE FontScale — Retina·고 DPI에서 늘린 글자가
    // 뿌옇게 보이지 않게, Docs/Design/UiToolkit 19.2절). 다시 래스터하지 못한 글리프는 늘려 그린다.
    // 거리장 글리프는 source.skew만큼 펜 위치 기준선을 축으로 상자를 shear한다(49.2절 UO1b3).
    // 실패하면 이 run의 글리프는 하나도 기록되지 않는다(글리프 값 오류·resolver가 그릴 수 없는
    // 거리장을 줌 InvalidArgument, 할당 실패).
    Result<void> TryAddGlyphRun(const Geometry& geometry, Span<const PaintGlyph> glyphs,
                                LinearColor color, int32 layer, bool useGlyphColor = true) noexcept;
    // 글리프 텍스처를 비운 뒤 다시 찾지 못해 그리지 않은 글리프의 프로세스 누계다(진단·시험 —
    // Docs/Design/Font 13.3절). 첫 실패만 Warning을 남긴다.
    static uint64 GlyphResolveFailures() noexcept;
    // glyphs의 외곽선 글리프를 color 한 색으로 기록한다(Docs/Design/UiToolkit 45.2절 6항 — UE
    // 외곽선 pass). 원본(source.resolver)이 있는 글리프마다 outline으로 resolve한다. 배율 규칙은
    // TryAddGlyphRun과 같다: 축 정렬 등배율 변환이고 1/16 단위로 맞춘 배율이 1이 아니면 그
    // 배율로 래스터해 창 픽셀에 맞추고, 아니면 배율 1 래스터를 그린다(배율이 1이 아니면 늘려).
    // 원본이 없거나 외곽선을 지원하지 않는 글리프는 missing대로 건너뛰거나 채움 글리프를 color
    // 알파 실루엣으로 그린다(외곽선 그림자 — 45.2절 9항). resolve 실패는 GlyphOutlineFailures()에
    // 세고(프로세스 첫 실패만 Warning) missing대로 건너뛰거나 실루엣으로 그린다.
    // outline.size가 0이거나 color 알파가 0이면 아무것도 기록하지 않는다. 색·두께·글리프 값이
    // 그릴 수 없는 값이면 InvalidArgument다. 실패하면 이 run의 글리프는 하나도 기록되지 않는다.
    //
    // 사용 예(외곽선 → 채움 순):
    //   (void)list.TryAddGlyphOutlineRun(area, glyphs, {.size = 2}, outlineColor, layer);
    //   (void)list.TryAddGlyphRun(area, glyphs, textColor, layer);
    Result<void>
    TryAddGlyphOutlineRun(const Geometry& geometry, Span<const PaintGlyph> glyphs,
                          const PaintGlyphOutline& outline, LinearColor color, int32 layer,
                          GlyphOutlineMissing missing = GlyphOutlineMissing::Skip) noexcept;
    // 프로세스에서 외곽선 글리프 resolve가 실패한 누계다(진단·시험).
    static uint64 GlyphOutlineFailures() noexcept;

    // 원래 크기로 만든 이미지나 9분할 브러시에서 로컬 사각형만 기록한다. 위젯 회전과 반전 UV를
    // 보존한다.
    Result<void> TryAddBrushRegion(const Geometry& geometry, const Brush& brush, LinearColor color,
                                   int32 layer, Box2<float> localRegion) noexcept;
    // brush 전체를 그린다. brush에 그림자가 있으면 그림자를 먼저 그린다(45.3절 5항 — 둥근
    // 상자·알약은 그 반경, 다른 모드는 각진 사각형). 조각 그리기 TryAddBrushRegion은 그림자를
    // 그리지 않는다.
    Result<void> TryAddBrush(const Geometry& geometry, const Brush& brush, LinearColor color,
                             int32 layer) noexcept;
    // 상자 그림자를 기록한다(Docs/Design/UiToolkit 45.3절 — CSS box-shadow). geometry 사각형을
    // shadow.offset만큼 옮기고 spread만큼 키운 둥근 상자(radii는 원래 상자의 모서리 반경, 왼쪽
    // 위부터 시계 방향)를 σ = blur / 2로 흐리고, 원래 상자 안은 그리지 않는다. 그림자 모서리
    // 반경은 CSS spread 반경식이다. 그리는 사각형은 그림자 상자를 사방 ceil(3σ)만큼 넓힌다. 색
    // 알파가 0이거나 그림자 상자 크기가 0 이하이면 아무것도 기록하지 않는다(성공). 값이 유한하지
    // 않거나 blur·반경이 음수이거나 geometry 크기가 음수면 InvalidArgument이고 목록은 그대로다.
    // 상속 불투명도는 색 알파에 곱한다.
    //
    // 사용 예(카드 아래 그림자 → 카드):
    //   (void)list.TryAddBoxShadow(geometry, {8, 8, 8, 8}, {.offset = {0, 4}, .blur = 12,
    //                              .color = {0, 0, 0, 0.35f}}, layer);
    //   (void)list.TryAddBrush(geometry, card, {1, 1, 1, 1}, layer);
    Result<void> TryAddBoxShadow(const Geometry& geometry, Vec4 radii, const PaintBoxShadow& shadow,
                                 int32 layer) noexcept;
    // 그라데이션을 기록한다(25.2절 — UE FSlateDrawElement::MakeGradient). 스톱 N개를 N − 1칸으로
    // 나눠 칸마다 앞 색 → 뒤 색이다. cornerRadius가 0이 아니면 모든 칸이 그라데이션 전체 크기의
    // 둥근 상자이고 UV는 칸의 부분 구간이다(칸 경계에 이음새가 없고 명령이 하나로 묶인다). 스톱이
    // 둘보다 적거나, 위치가 0..1 밖이거나 줄어들거나, 축이 None이거나, 색·크기가 유한하지 않으면
    // InvalidArgument다. 길이 0인 칸은 기록하지 않는다.
    //
    // 사용 예:
    //   const GradientStop stops[] = {{0, LinearColor::Black()}, {1, LinearColor::White()}};
    //   (void)list.TryAddGradient(geometry, stops, GradientAxis::Horizontal, {4, 4, 4, 4}, layer);
    Result<void> TryAddGradient(const Geometry& geometry, Span<const GradientStop> stops,
                                GradientAxis axis, Vec4 cornerRadius, int32 layer) noexcept;
    // 꺾은선을 기록한다(Docs/Design/UiToolkit 30.2절 — UE FSlateDrawElement::MakeLines). 점은
    // geometry 로컬 좌표다. 점이 둘보다 적으면 기록하지 않는다(성공). 점·두께·대시 값이 유한하지
    // 않거나 두께·대시가 음수이거나, 점별 색 수가 점 수와 다르거나, 점이 MaxPaintLinePoints를
    // 넘으면 InvalidArgument다. 메모리가 모자라면 OutOfMemory이고 목록은 그대로다.
    Result<void> TryAddLines(const Geometry& geometry, Span<const Vec2> points,
                             const LineStyle& style, int32 layer) noexcept;
    // 3차 Bezier 곡선을 기록한다(Docs/Design/UiToolkit 53.12.3절 — UE FSlateDrawElement::
    // MakeCubicBezierSpline). 창에서 SplineFlatnessPixels 안에 들 때까지 선분으로 나눠
    // TryAddLines로 넣는다. style.pointColors는 쓸 수 없다. 오류: 비유한 점·pointColors가 있으면
    // InvalidArgument, 그 밖은 TryAddLines와 같다.
    Result<void> TryAddSpline(const Geometry& geometry, const CubicSpline& spline,
                              const LineStyle& style, int32 layer) noexcept;
    // 삼각형 목록(세 점마다 하나 — geometry 로컬 좌표)을 단색으로 채운다(영역 차트). 점 수가 3의
    // 배수가 아니거나 유한하지 않거나 MaxPaintLinePoints를 넘으면 InvalidArgument다.
    Result<void> TryAddTriangles(const Geometry& geometry, Span<const Vec2> vertices,
                                 LinearColor color, int32 layer) noexcept;
    // 점마다 색과 uv를 가진 삼각형 목록이다(세 점마다 하나 — geometry 로컬 좌표). 점은 픽셀에
    // 맞추지 않는다. 점이 없으면 기록하지 않는다(성공). 점 수가 3의 배수가 아니거나
    // MaxPaintLinePoints를 넘거나, 유한하지 않은 값이 있거나, mesh가 텍스처와 머티리얼을 함께
    // 주거나, 머티리얼에 다른 섞는 방법을 주면 InvalidArgument다. 메모리가 모자라면 OutOfMemory이고
    // 목록은 그대로다.
    Result<void> TryAddMesh(const Geometry& geometry, Span<const PaintPoint> points,
                            const PaintMesh& mesh, int32 layer) noexcept;
    // Liquid glass 하나를 기록한다(Docs/Design/UiToolkit 43장). 뒤에 그려진 화면을 흐리고
    // 가장자리에서 굴절해 합성한다. 혼자인 유리(paint.group 0)는 geometry 사각형이 모양이고
    // shape.rect· space를 여기서 채운다. 그룹 멤버는 그룹 공간의 shape.rect와 space를 주고, batch가
    // 같은 그룹을 한 명령으로 합친다(43.7절). paint.opacity에 상속 불투명도(비활성이면 비활성 효과
    // 배율도)를 곱한다. 스타일이 IsValidGlassStyle이 아니거나, 반경이 음수·유한하지 않거나,
    // opacity· shape.opacity가 [0, 1] 밖이거나, 크기가 유한하지 않거나, 멤버의 rect·space가
    // 유효하지 않으면 InvalidArgument이고 목록은 그대로다.
    //
    // shape.fieldImage가 있으면 그 벡터 이미지 덮임의 거리장이 모양이다(43.8절 4). 화소 크기는
    // rect 크기 x 공간 render 두 열 길이를 반올림해 GlassFieldSizeStepPixels 배수로 올린 값
    // (GlassFieldSizeStepPixels..MaxVectorImagePixels - 2 x spread)이고 spread는 합칠 거리에서
    // 정한다(43.10절 8·9). 반경이 0이 아니면 InvalidArgument, resolver가 없거나
    // 거리장을 만들지 않으면 Unsupported, 모르는 키는 NotFound, 풀기 실패는 그 오류이고 목록은
    // 그대로다.
    //
    // shape.fieldTexture가 있으면 그 쿠킹 거리장 텍스처의 안쪽(여백 spread를 뺀 contentSize)을
    // rect에 이은 것이 모양이다(43.8절 16 — resolver를 부르지 않는다). 반경이 0이 아니거나,
    // contentSize·spread가 0 이하·유한하지 않으면 InvalidArgument다. fieldImage와 함께 주면
    // InvalidArgument다(출처는 하나).
    //
    // 사용 예:
    //   GlassPaint glass;
    //   glass.shape.cornerRadius = {16, 16, 16, 16};
    //   (void)list.TryAddGlass(geometry, glass, layer);
    Result<void> TryAddGlass(const Geometry& geometry, const GlassPaint& paint,
                             int32 layer) noexcept;

    // geometry 사각형으로 자른다. 기록 공간을 곱한 뒤 네 꼭짓점이 축 정렬(ClipAxisTolerancePixels
    // 안)이면 scissor 사각형이고 부모와 교차한다. 축 정렬이 아니면 stencil zone
    // 목록이다(Docs/Design/ UiToolkit 45.7절 SH-F4 — UE
    // FSlateClippingManager::CreateClippingState): 부모가 scissor면 [부모 사각형, 새 zone], 부모가
    // zone 목록이면 그 뒤에 새 사각형을 붙인다(축 정렬이어도 붙인다). zone 상태의 경계 상자는
    // 마지막 zone 경계 상자와 부모 경계의 교집합이다. 크기가 음수·유한하지 않으면 InvalidArgument,
    // zone이 MaxClipZones를 넘으면 Overflow이고 clip은 쌓이지 않는다.
    //
    // options(48.2.2절 — UE FSlateClippingZone의 bIntersect·bAlwaysClip):
    //   - intersect가 거짓이면 부모 대신 가장 가까운 장벽(always로 쌓은 clip)과만 교차한다. 장벽이
    //     없으면 자기 사각형만 쓴다. 조상 clip 밖으로 나가야 하는 장식에 쓴다.
    //   - always가 참이면 이 clip이 위에 쌓이는 clip의 장벽이 된다(교차 없는 clip도 이 밖으로
    //     나가지 못한다).
    //
    // 사용 예(회전한 패널 안의 자식을 패널 경계로 자른다):
    //   if (auto clipped = list.PushClip(geometry); clipped) {
    //       (void)PaintChildren(list, layer);
    //       list.PopClip();
    //   }
    struct ClipOptions {
        bool intersect = true;
        bool always = false;
    };
    Result<void> PushClip(const Geometry& geometry) noexcept;
    Result<void> PushClip(const Geometry& geometry, ClipOptions options) noexcept;
    void PopClip() noexcept;
    // stencil clip zone 풀이다(PaintBox::clipZoneFirst·clipZoneCount가 가리킨다).
    Span<const ClipZone> ClipZones() const noexcept;

    // 현재 그리는 위젯과 조상의 누적 불투명도다. 사용자 정의 효과의 강도 계산에도 쓴다.
    float InheritedOpacity() const noexcept;
    Span<const PaintBox> Boxes() const noexcept;
    // 선·삼각형 기록의 점 풀이다(PaintBox::pointOffset·pointCount가 가리킨다).
    Span<const PaintPoint> Points() const noexcept;
    // 유리 기록의 값 풀이다(PaintBox::glassIndex가 가리킨다 — 43.5절 1).
    Span<const GlassPaint> Glass() const noexcept;
    // 이 목록의 점·유리·zone 풀이다(TryAppendRecorded에 기록과 함께 넘긴다).
    PaintRecordPools Pools() const noexcept;
    // 이미 잘린 목록을 현재 clip과 교차시켜 원래 그리기 순서대로 붙인다. 바깥 범위가 "장벽만"인
    // 기록(PaintBox::outerBarrierOnly — 교차 없는 clip 아래)은 현재 clip 대신 현재 장벽과만
    // 교차한다(48.2.3절). 선·삼각형·유리 기록이
    // 있으면 pools는 그 기록을 만든 목록의 풀이다(점·유리 값을 이 목록 풀로 옮기고 위치를 다시
    // 맞춘다 — 범위를 벗어나면 InvalidArgument). 유리 값의 opacity에는 지금 불투명도를 곱한다.
    // stencil clip 기록의 zone은 pools.clipZones에서 이 목록 풀로 옮긴다. 현재 clip이 zone 목록이면
    // 그 목록 뒤에 기록의 zone을 붙인다(합쳐 MaxClipZones를 넘으면 Overflow). boxes·pools가 이
    // 목록의 배열을 가리키면 InvalidArgument다(붙이는 동안 재할당될 수 있다). 실패하면 목록은
    // 부르기 전 그대로다(앞 기록만 붙은 채 남지 않는다).
    // 기록 공간을 곱하지 않는다: boxes는 이 목록과 같은 기록 공간에서 기록한 것이어야 한다.
    Result<void> TryAppendRecorded(Span<const PaintBox> boxes,
                                   const PaintRecordPools& pools = {}) noexcept;

    // 위젯이 스타일 색(ColorRef)을 풀 테마다(UW3b). nullptr이면 DefaultThemeColors()다. 목록은
    // 테마를 빌리므로 소유자(ui::Application)가 목록보다 오래 살아야 한다. Clear는 테마를 유지한다.
    // revision은 같은 테마 객체의 값이 바뀔 때마다 늘린다(지역 캐시가 주소만으로는 바뀐 것을
    // 모른다).
    void SetTheme(const ThemeColors* theme, uint64 revision = 0) noexcept;
    // 이제 그릴 루트가 물려받는 전경색이다(창 전경색 — Docs/Design/UiToolkit 53.16.2절). Clear가
    // 흰색으로 돌리므로 Clear 뒤, 루트를 그리기 전에 부른다.
    void SetRootForeground(LinearColor color) noexcept;
    const ThemeColors& Theme() const noexcept;

    // 벡터 brush를 래스터 자리로 바꿀 resolver다(Docs/Design/UiToolkit 17.2절). nullptr이면 벡터
    // brush는 아무것도 그리지 않는다(창·GPU 없는 시험 — UE null renderer와 같다). 목록은 resolver를
    // 빌리므로 소유자가 목록보다 오래 살아야 한다. Clear는 resolver를 유지한다.
    void SetVectorImageResolver(VectorImageResolver* resolver) noexcept;
    VectorImageResolver* GetVectorImageResolver() const noexcept;

    // 이번 프레임 UI 시각이다(UE FPaintArgs — Docs/Design/UiToolkit 20.3절). 애니메이션 부품은
    // OnPaint에서 이것으로 위상을 계산한다. Clear는 시각을 유지한다.
    void SetFrameTime(const FrameTime& time) noexcept;
    const FrameTime& GetFrameTime() const noexcept;
    uint64 ThemeRevision() const noexcept;

    // 지금 그리는 요소가 물려받은 전경색이다(UE FWidgetStyle::GetForegroundColor). 루트는 흰색이다.
    // 텍스트처럼 ColorSource::Foreground 색을 쓰는 요소는 ColorContext()로 푼다.
    LinearColor ForegroundColor() const noexcept;
    StyleColorContext ColorContext() const noexcept;

    // 지금 그리는 요소나 조상이 비활성인지다. 비활성 하위 트리는 UE 5.8 비활성 효과처럼 알파에
    // DisabledEffectOpacity를 곱해 그린다(SlateElementPixelShader.usf 645행 — 레거시 탈색은 UE도
    // 끈다).
    bool IsDisabledEffect() const noexcept;
    // 비활성 효과 예외와 무관하게, 지금 그리는 요소나 조상이 비활성인지다(UE ShouldBeEnabled의
    // 반대).
    bool IsDisabled() const noexcept;

    // 비활성 전용 brush를 그리는 요소(UE SButton의 bShowDisabledEffect가 false인 경우)가 자기
    // 그림에서만 비활성 효과를 뺀다. 범위가 끝나면 되돌린다. 자식에는 효과가 그대로 간다.
    class DisabledEffectExemption {
    public:
        explicit DisabledEffectExemption(PaintList& list) noexcept
            : list_(list), previous_(list.disabledExempt_) {
            list_.disabledExempt_ = true;
        }

        ~DisabledEffectExemption() noexcept {
            list_.disabledExempt_ = previous_;
        }

        DisabledEffectExemption(const DisabledEffectExemption&) = delete;
        DisabledEffectExemption& operator=(const DisabledEffectExemption&) = delete;

    private:
        PaintList& list_;
        bool previous_;
    };

    // 지금 기록하는 상자가 꼭짓점 픽셀 맞춤을 받는지다(Docs/Design/UiToolkit 52.2절 1). 뿌리는
    // 참이고, 요소의 PixelSnapping(Element::SetPixelSnapping)이 자기와 자손에 바꾼다. Clear가
    // 참으로 되돌린다.
    bool IsPixelSnapping() const noexcept;

    // 범위 안에서 기록하는 상자의 픽셀 맞춤을 바꾸고 범위가 끝나면 되돌린다(UE
    // FSlateWindowElementList::PushPixelSnappingMethod·Pop). Inherit면 지금 값을 그대로 둔다.
    // 그리는 부품이 기록 일부만 끌 때 쓴다(AA를 끈 곡선 — AA·대시 선은 이미 맞추지 않는다, 52.2절
    // 3). 요소별 예외(거리장·삼각형·흐림·AA 선)는 SnapToPixel 범위로 다시 켜지지 않는다.
    //
    // 사용 예(AA를 끈 곡선):
    //   PaintList::PixelSnappingScope smooth{list, PixelSnapping::Disabled};
    //   (void)list.TryAddLines(geometry, curve, style, layer);
    class PixelSnappingScope {
    public:
        PixelSnappingScope(PaintList& list, PixelSnapping snapping) noexcept
            : list_(list), previous_(list.pixelSnap_) {
            if (snapping != PixelSnapping::Inherit) {
                list_.pixelSnap_ = snapping == PixelSnapping::SnapToPixel;
            }
        }

        ~PixelSnappingScope() noexcept {
            list_.pixelSnap_ = previous_;
        }

        PixelSnappingScope(const PixelSnappingScope&) = delete;
        PixelSnappingScope& operator=(const PixelSnappingScope&) = delete;

    private:
        PaintList& list_;
        bool previous_;
    };

    // 요소를 창 그리기 끝에 그리도록 넣는다(UE FSlateWindowElementList::QueueDeferredPainting —
    // Docs/Design/UiToolkit 48.3절). 지금 clip은 옮기지 않는다. 풀 때 요소는 자기 geometry로
    // 그리고, 상속 그리기 상태(불투명도·전경색·비활성)는 조상 사슬로 다시 구한다. 요소의 지연
    // 단계(Element::SetPaintDeferral)에 맞는 목록 끝에 넣는다. 그리기가 지연 요소를 만나면 대신
    // 부르므로 직접 부를 일은 드물다(안쪽 cache 주인은 Element::QueueDeferredDescendants). 푸는
    // 쪽은 창 그리기 진입(Element::Paint)과 창 CacheRoot다. 목록은 요소를 소유하지 않으므로 넣은
    // 요소는 같은 그리기 안에서만 유효하다(넣고 풀기 전에 트리를 바꾸지 않는다). 지연 표시가 없는
    // 요소는 InvalidArgument다(받으면 제자리와 창 끝에 두 번 그려진다). 메모리가 없으면 실패한다.
    //   if (auto queued = list.QueueDeferredPaint(*marker); !queued) { return queued; }
    Result<void> QueueDeferredPaint(const Element& element) noexcept;
    // 아직 풀지 않은 내용 단계 지연 요소다(넣은 순서).
    Span<const Element* const> DeferredPaints() const noexcept;
    // 아직 풀지 않은 팝업 층 단계 지연 요소다(넣은 순서 — 내용 항목을 다 푼 뒤 하나씩 푼다).
    Span<const Element* const> DeferredPopupLayers() const noexcept;
    // 이 목록에 자기 OnPaint로 상자를 하나 이상 낸 Element 수다(Docs/Design/UiToolkit 50.2절 — 예산
    // 장면의 "보이는 Element 수"). 캐시 없이 기록한 Element만 센다: 지역 CachePanel·창 cache root가
    // 붙인 기록 안의 Element는 세지 않는다. Clear가 0으로 되돌린다.
    usize PaintingElements() const noexcept;

    void Clear() noexcept;

private:
    friend class CacheRoot;
    friend class Element;
    float opacity_ = 1;
    AffineTransform2D recordSpace_{};
    const ThemeColors* theme_ = nullptr;
    VectorImageResolver* vectorImages_ = nullptr;
    FrameTime frameTime_{};
    uint64 themeRevision_ = 0;
    LinearColor foreground_{1, 1, 1, 1};
    bool disabled_ = false;
    bool disabledExempt_ = false;
    bool pixelSnap_ = true;
    // clip 상태 하나다. zoneCount가 0이면 scissor 사각형(bounds)이고, 아니면 zones_의 [zoneFirst,
    // zoneFirst + zoneCount) 목록과 그 경계 상자(bounds)다(45.7절 SH-F4 1항).
    //
    // 장벽(48.2.2절)은 이 상태에서 본 가장 가까운 always 상태의 영역이다. 상태마다 푼 값을 들고
    // 있어 교차 없는 push가 stack을 거슬러 찾지 않는다. outerBarrierOnly는 이 상태 아래 상자를
    // 다른 목록에 붙일 때 받는 쪽의 장벽만 입히는지(바깥 범위 — 48.2.3절)이고,
    // barrierOuterBarrierOnly는 장벽 상태의 그 값이다(교차 없는 push가 물려받는다).
    struct ClipRegion {
        Box2<float> bounds;
        bool empty = false;
        uint32 zoneFirst = 0;
        uint32 zoneCount = 0;
    };
    struct ClipState {
        Box2<float> bounds;
        bool empty = false;
        uint32 zoneFirst = 0;
        uint32 zoneCount = 0;
        bool always = false;
        bool hasBarrier = false;
        bool outerBarrierOnly = false;
        bool barrierOuterBarrierOnly = false;
        ClipRegion barrier;
    };

    // 기록을 그대로(clip을 다시 입히지 않고) 붙이고 점·유리·zone 값을 옮긴다(CacheRoot 조립은
    // glassOpacity 1). 유리 값의 opacity에는 glassOpacity를 곱한다. zonesInPlace면 기록의 zone
    // 범위가 이미 이 목록 풀을 가리킨다(옮기지 않는다).
    Result<void> AppendBoxesWithPools(Span<const PaintBox> boxes, const PaintRecordPools& pools,
                                      float glassOpacity, bool zonesInPlace = false) noexcept;
    // zones_ 끝에 [zones_[ownFirst, ownFirst + ownCount)..., extra...] 목록을 만들고 그 범위를
    // 돌려준다. 앞 목록이 이미 풀 끝에 있으면 extra만 붙인다. 합이 MaxClipZones를 넘으면
    // Overflow다. extra는 이 목록 풀 밖의 값이어야 한다.
    Result<void> AppendZoneList(uint32 ownFirst, uint32 ownCount, Span<const ClipZone> extra,
                                uint32& first, uint32& count) noexcept;
    // 부모(지금 clip 상태 — 없으면 nullptr) 아래에 zone 하나를 더한 stencil clip 상태다.
    Result<ClipState> MakeZoneState(const ClipState* parent, const ClipZone& zone) noexcept;
    // CacheRoot가 기록해 둔 clip 상태를 zone 값과 함께 다시 쌓는다(dirty 재기록).
    // 장벽 zone 값(barrierZones)도 이 목록 풀로 옮긴다. 장벽·바깥 범위 값은 기록한 그대로다(같은
    // 기록 목록에 다시 쌓는다 — 48.2.2절).
    Result<void> PushRecordedClip(const ClipState& state, Span<const ClipZone> zones,
                                  Span<const ClipZone> barrierZones) noexcept;
    // 기록 배열들의 크기다. 여러 기록을 붙이다 실패하면 Rewind로 부르기 전 크기로 되돌린다.
    struct RecordMark {
        usize boxes = 0;
        usize points = 0;
        usize glass = 0;
        usize zones = 0;
    };

    RecordMark Mark() const noexcept;
    void Rewind(const RecordMark& mark) noexcept;
    // TryAppendRecorded의 몸체다(실패 되돌림은 부르는 쪽이 한다).
    Result<void> AppendRecorded(Span<const PaintBox> boxes, const PaintRecordPools& pools) noexcept;
    // 거리장 모양(paint.shape.fieldImage)의 거리장 자리를 푼다(43.8절 4). paint의 rect·space는
    // 채운 값이다.
    Result<GlassShapeField> ResolveGlassField(const GlassPaint& paint) noexcept;
    // 기록 공간을 곱한 geometry다. 공간이 항등이면 geometry를 그대로 돌려주고, 아니면 spaced에
    // 채워 돌려준다.
    const Geometry& Spaced(const Geometry& geometry, Geometry& spaced) const noexcept;

    // 공개 기록 함수의 몸체다. geometry는 이미 기록 공간 좌표다(서로 부를 때 두 번 곱하지
    // 않는다). RecordBox의 directZone은 축 정렬이 아닌 직접 clip이다(TryAddBox).
    Result<void> RecordBox(const PaintBox& box, const ClipZone* directZone = nullptr) noexcept;
    Result<void> RecordGlyphRun(const Geometry& geometry, Span<const PaintGlyph> glyphs,
                                LinearColor color, int32 layer, bool useGlyphColor) noexcept;
    Result<void> RecordGlyphOutlineRun(const Geometry& geometry, Span<const PaintGlyph> glyphs,
                                       const PaintGlyphOutline& outline, LinearColor color,
                                       int32 layer, GlyphOutlineMissing missing) noexcept;
    Result<void> RecordBrushRegion(const Geometry& geometry, const Brush& brush, LinearColor color,
                                   int32 layer, Box2<float> localRegion) noexcept;
    Result<void> RecordBrush(const Geometry& geometry, const Brush& brush, LinearColor color,
                             int32 layer) noexcept;
    Result<void> RecordBoxShadow(const Geometry& geometry, Vec4 radii, const PaintBoxShadow& shadow,
                                 int32 layer) noexcept;
    Result<void> RecordGradient(const Geometry& geometry, Span<const GradientStop> stops,
                                GradientAxis axis, Vec4 cornerRadius, int32 layer) noexcept;
    Result<void> RecordLines(const Geometry& geometry, Span<const Vec2> points,
                             const LineStyle& style, int32 layer) noexcept;
    Result<void> RecordTriangles(const Geometry& geometry, Span<const Vec2> vertices,
                                 LinearColor color, int32 layer) noexcept;
    Result<void> RecordMesh(const Geometry& geometry, Span<const PaintPoint> points,
                            const PaintMesh& mesh, int32 layer) noexcept;
    // paint.space는 그룹 멤버면 이미 기록 공간 좌표다.
    Result<void> RecordGlass(const Geometry& geometry, const GlassPaint& paint,
                             int32 layer) noexcept;
    Result<void> RecordClip(const Geometry& geometry, ClipOptions options) noexcept;

    // 선·삼각형 기록 하나를 점 풀과 함께 넣는다.
    Result<void> AddPointRecord(const Geometry& geometry, Span<const Vec2> points,
                                Span<const LinearColor> colors, PaintBox&& record) noexcept;
    // 점 풀의 offset부터 끝까지를 기록 하나로 넣는다. 실패하면 그 점들을 뺀다.
    Result<void> AddPooledRecord(const Geometry& geometry, usize offset,
                                 PaintBox&& record) noexcept;

    Array<PaintBox> boxes_;
    Array<ClipState> clips_;
    Array<ClipZone> zones_;
    Array<PaintPoint> points_;
    Array<GlassPaint> glass_;
    // 지연 그리기 대기열(단계별 — 내용·팝업 층)과 지금 푸는 요소다(48.3절 — 그 요소의
    // PaintSubtree는 다시 넣지 않고 그린다).
    Array<const Element*> deferred_;
    Array<const Element*> deferredPopups_;
    const Element* resolvingDeferred_ = nullptr;
    // 자기 그리기를 낸 Element 수다(PaintingElements).
    usize paintingElements_ = 0;
};

} // namespace rocks::ui
