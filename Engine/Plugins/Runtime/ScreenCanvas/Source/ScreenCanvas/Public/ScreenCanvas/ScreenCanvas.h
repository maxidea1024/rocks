#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <ScreenCanvas/ScreenCanvasScope.h>
#include <ScreenCanvas/ScreenImageOptions.h>
#include <ScreenCanvas/ScreenSelectOptions.h>
#include <ScreenCanvas/ScreenTextOptions.h>
#include <ScreenCanvas/ScreenVertex.h>
#include <ScreenCanvasBase/ScreenHitOptions.h>
#include <ScreenCanvasBase/ScreenPoint.h>
#include <ScreenCanvasBase/ScreenRay.h>
#include <UiCore/Brush.h>
#include <UiCore/GlyphResolver.h>
#include <UiCore/PaintMesh.h>
#include <UiCore/UiAssetKey.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

namespace ui {
struct UiAssetState;
} // namespace ui

class ScreenCanvasDrawing;
struct ScreenCanvasFont;
struct ScreenCanvasTarget;

// 플레이어 하나의 화면에 바로 그린다(Docs/Design/ScreenCanvas, UE UCanvas). 위젯을 만들지 않고
// 프레임마다 다시 그리는 조준선, 표적 표시, 이름표에 쓴다. ScreenCanvasSource::DrawScreen이 받고 그
// 안에서만 쓴다. 참조를 남기지 않는다.
//
// 사용 예:
//   void DrawScreen(ScreenCanvas& canvas) noexcept override {
//       const Vec2 center = canvas.Size() * 0.5f;
//       canvas.DrawLine(center - Vec2(12, 0), center + Vec2(12, 0), LinearColor::White(), 2.0f);
//       const ScreenPoint target = canvas.Project(target_);
//       if (target.inFront) {
//           canvas.DrawText("Target", target.position, {.centerX = true, .shadow = true});
//       }
//   }
//
// 좌표와 크기는 픽셀이고 원점은 그 플레이어 화면의 왼쪽 위다. UI 배율이 커져도 그림은 커지지
// 않는다. 크기를 맞추려면 DpiScale을 곱한다. 뒤에 그린 것이 위다. 화면 밖은 잘린다.
//
// 오류: 그리기 함수는 오류를 돌려주지 않는다. 잘못된 값(유한하지 않음, 음수 두께)이면 그 그림만
// 빠지고 소스마다 Warning을 한 번 남긴다. 메모리가 모자라면 그 프레임의 화면을 모두 비운다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_SCREENCANVAS_API ScreenCanvas {
public:
    // 한 화면에 그리는 도형과 글리프의 상한이다. 그리기를 시작할 때 보므로 마지막 글은 조금 넘을 수
    // 있다. 그 뒤의 것은 빠지고 Warning을 한 번 남긴다.
    static constexpr usize MaxShapes = 65536;

    explicit ScreenCanvas(const ScreenCanvasTarget& target) noexcept;
    ScreenCanvas(const ScreenCanvas&) = delete;
    ScreenCanvas& operator=(const ScreenCanvas&) = delete;

    // --- 화면 ---

    // 이 플레이어 화면의 크기다. 분할 화면이면 자기 몫이다.
    Vec2 Size() const noexcept;
    // UI 1 단위의 픽셀 수다.
    float DpiScale() const noexcept;
    // 그리는 플레이어와 그 번호다.
    ObjectHandle Player() const noexcept;
    uint32 PlayerIndex() const noexcept;
    // 카메라의 월드 위치다.
    Vec3d ViewLocation() const noexcept;

    // 월드 자리가 화면의 어디인지다(UE Project). Transform을 곱하지 않은 화면의 픽셀이다.
    ScreenPoint Project(const Vec3d& location) const noexcept;
    // 화면의 pixel에서 월드로 나가는 반직선이다(UE Deproject). 오류: 유한하지 않은 pixel이거나
    // 시점을 되돌릴 수 없으면 InvalidArgument, render target에 그리는 중이면 WrongContext.
    Result<ScreenRay> Deproject(Vec2 pixel) const noexcept;

    // from과 to가 만드는 화면의 사각형에 걸친 Actor를 actors에 담는다(UE
    // GetActorsInSelectionRectangle). 먼저 비우고, 순서는 정하지 않는다. Actor의 Primitive를 모두
    // 담는 월드 상자로 재므로 모양보다 조금 넓게 고른다. 가려진 것도 고른다. World의 모든 Actor를
    // 보므로 사각형을 끄는 동안이나 놓을 때만 부른다. 오류: 유한하지 않은 점 InvalidArgument, 할당
    // 실패 OutOfMemory(actors는 빈다).
    //
    // 사용 예:
    //   (void)canvas.SelectActorsInRectangle(dragStart_, cursor, selected_);
    Result<void> SelectActorsInRectangle(Vec2 from, Vec2 to, Array<ObjectHandle>& actors,
                                         const ScreenSelectOptions& options = {}) const noexcept;

    // --- 글자 ---

    // position에 글을 그린다. 번역할 문구는 Text를 풀어 준다. 글꼴 에셋을 읽는 동안에는 보이지
    // 않는다.
    void DrawText(StringView text, Vec2 position, const ScreenTextOptions& options = {}) noexcept;
    // DrawText로 그릴 글의 크기다. 글꼴을 읽는 중이거나 만들 수 없는 글이면 0이다. 이어서 같은
    // 글을 그려도 셰이핑은 한 번이다.
    Vec2 MeasureText(StringView text, const ScreenTextOptions& options = {}) noexcept;

    // --- 선과 도형 ---

    // 두 점을 잇는다. 두께가 0이면 1픽셀이다. 가로세로 선은 픽셀에 맞추고 1픽셀보다 얇아지지
    // 않으며, 기운 선은 가장자리를 부드럽게 한다.
    void DrawLine(Vec2 from, Vec2 to, LinearColor color, float thickness = 1.0f) noexcept;
    // 대시와 빈칸이 모두 dashLength인 선이다. 1보다 짧으면 실선이다.
    void DrawDashedLine(Vec2 from, Vec2 to, LinearColor color, float dashLength,
                        float thickness = 1.0f) noexcept;
    // 점들을 차례로 잇는다.
    void DrawPolyline(Span<const Vec2> points, LinearColor color, float thickness = 1.0f) noexcept;
    // 사각형을 채운다. 너비나 높이가 0이면 그리지 않는다.
    void FillRect(const Box2<float>& rect, LinearColor color) noexcept;
    // 사각형의 테두리다. 선의 가운데가 변이다. dashLength가 1 이상이면 점선이다.
    void DrawBox(const Box2<float>& rect, LinearColor color, float thickness = 1.0f,
                 float dashLength = 0.0f) noexcept;
    // 변이 sides개인 정다각형을 채운다. 첫 꼭짓점은 오른쪽이다. sides가 3보다 작으면 잘못된 값이다.
    void FillPolygon(Vec2 center, Vec2 radius, uint32 sides, LinearColor color) noexcept;
    // 점 셋마다 삼각형 하나를 채운다.
    void FillTriangles(Span<const Vec2> vertices, LinearColor color) noexcept;
    // 점마다 색이 다른 삼각형을 채운다. uv는 쓰지 않는다.
    void FillTriangles(Span<const ScreenVertex> vertices,
                       ui::PaintBlend blend = ui::PaintBlend::Translucent) noexcept;

    // --- 그림 ---
    //
    // 에셋은 처음 그릴 때 읽기 시작하고, 준비될 때까지 보이지 않는다. 처음부터 보여야 하면
    // Preload로 미리 읽는다. 한동안 그리지 않은 것은 놓는다.

    // 텍스처를 rect에 채운다.
    void DrawTexture(AssetId texture, const Box2<float>& rect,
                     const ScreenImageOptions& options = {}) noexcept;
    void DrawTexture(RuntimeRenderTargetId texture, const Box2<float>& rect,
                     const ScreenImageOptions& options = {}) noexcept;
    // 텍스처를 원래 크기 × scale로 position에 그린다.
    void DrawTextureAtSize(AssetId texture, Vec2 position, float scale = 1.0f,
                           LinearColor color = LinearColor{1, 1, 1, 1}) noexcept;
    // 머티리얼을 rect에 그린다. 영역이 UserInterface인 머티리얼만 그린다.
    void DrawMaterial(AssetId material, const Box2<float>& rect,
                      const ScreenImageOptions& options = {}) noexcept;
    // 실행 중에 값을 바꾸는 머티리얼이다(RuntimeMaterialStore). 화면에는 프레임 끝의 값으로
    // 그려지므로 한 프레임에 값을 바꿔 가며 여러 번 그려도 모두 마지막 값이다. render target에는
    // 부른 때의 값으로 그린다.
    //
    // 사용 예:
    //   auto& materials = world.GetSubsystem<RenderSceneSubsystem>()->RuntimeMaterials();
    //   (void)materials.SetScalar(gauge_, names.Health, health);
    //   canvas.DrawMaterial(gauge_, {Vec2{20, 20}, Vec2{220, 40}});
    void DrawMaterial(RuntimeMaterialId material, const Box2<float>& rect,
                      const ScreenImageOptions& options = {}) noexcept;
    // 점 셋마다 텍스처를 입힌 삼각형 하나를 그린다(UE K2_DrawTriangle).
    void DrawTriangles(AssetId texture, Span<const ScreenVertex> vertices,
                       ui::PaintBlend blend = ui::PaintBlend::Translucent) noexcept;
    void DrawTriangles(RuntimeRenderTargetId texture, Span<const ScreenVertex> vertices,
                       ui::PaintBlend blend = ui::PaintBlend::Translucent) noexcept;
    // 점 셋마다 머티리얼을 입힌 삼각형 하나를 그린다(UE K2_DrawMaterialTriangle). 영역이
    // UserInterface인 머티리얼만 그린다.
    void DrawMaterialTriangles(AssetId material, Span<const ScreenVertex> vertices) noexcept;
    void DrawMaterialTriangles(RuntimeMaterialId material,
                               Span<const ScreenVertex> vertices) noexcept;
    // UI brush(둥근 상자, 아홉 조각 테두리 등)를 rect에 그린다.
    void DrawBrush(const ui::Brush& brush, const Box2<float>& rect,
                   LinearColor color = LinearColor{1, 1, 1, 1}) noexcept;
    // 에셋을 읽기 시작하고, 그릴 수 있으면 참이다. 프레임마다 불러야 놓지 않는다.
    bool Preload(AssetId asset) noexcept;

    // --- 눌림 영역 ---

    // 마우스나 손가락으로 누를 수 있는 rect를 둔다(UE AddHitBox). 보이지 않으므로 단추 그림은 따로
    // 그린다. 결과는 ScreenCanvasSource::OnHitArea로 온다. 영역은 프레임마다 다시 넣는다. 넣지 않게
    // 되면 누르던 것은 cancelled인 놓음을 받는다. name은 한 소스 안에서 유일해야 한다. 지금의
    // Transform과 Clip을 따르고, 잘린 자리는 눌리지 않는다. 마우스는 PlayerController의 clickKeys로
    // 누르며 enableClickEvents는 보지 않는다. 커서가 숨어 있으면 마우스로 누르지 못한다.
    //
    // 오류: 빈 이름과 잘못된 rect, 이미 있는 이름, 한 화면에 1024개를 넘은 영역은 빠지고 소스마다
    // Warning을 한 번 남긴다.
    //
    // 사용 예:
    //   void DrawScreen(ScreenCanvas& canvas) noexcept override {
    //       canvas.FillRect(button_, hovered_ ? Bright : Dark);
    //       canvas.AddHitArea("Fire", button_);
    //   }
    //   void OnHitArea(const ScreenHitEvent& event) noexcept override {
    //       if (event.kind == ScreenHitEventKind::Released && event.inside && !event.cancelled) {
    //           Fire();
    //       }
    //   }
    void AddHitArea(StringView name, const Box2<float>& rect,
                    const ScreenHitOptions& options = {}) noexcept;

    // --- 범위 ---

    // 돌려준 값이 살아 있는 동안 rect 밖을 그리지 않는다. 겹치면 모두의 안쪽만 그린다.
    //
    // 사용 예:
    //   const auto clip = canvas.Clip(panel);
    //   canvas.DrawText(longText, panel.min);
    ScreenCanvasScope Clip(const Box2<float>& rect) noexcept;
    // 돌려준 값이 살아 있는 동안 좌표에 transform을 곱한다. 겹치면 안쪽부터 곱한다.
    ScreenCanvasScope Transform(const ui::AffineTransform2D& transform) noexcept;

    // 지금까지의 첫 오류다. 할당 실패면 그 프레임의 화면을 모두 비운다.
    ErrorCode FirstError() const noexcept;

private:
    friend class ScreenCanvasComponentPainter;
    friend class ScreenCanvasDrawing;
    friend class ScreenCanvasScope;

    // Clip과 Transform의 범위를 시작하고, Restore로 되돌릴 상태를 준다. 나중에 시작한 것부터
    // 되돌린다.
    ScreenCanvasState BeginClip(const Box2<float>& rect) noexcept;
    ScreenCanvasState BeginTransform(const ui::AffineTransform2D& transform) noexcept;
    void Restore(const ScreenCanvasState& state) noexcept;

    // 더 그릴 수 있는지다(잘라내지 못한 범위나 상한을 넘은 뒤에는 거짓).
    bool CanDraw() noexcept;
    void Note(ErrorCode error) noexcept;
    void Note(const Result<void>& result) noexcept;
    // render target에 그릴 때 부른 그리기를 적는 곳이다. 적지 않으면 null이다.
    ScreenCanvasDrawing* Recording() const noexcept;
    // 에셋을 읽는 중이라 빠진 것이 있다. 화면은 다음 프레임에 다시 그린다.
    void Wait() noexcept;
    // 글꼴 서비스나 에셋을 읽는 곳이 아직 없어 빠진 것이 있다.
    void WaitForService() noexcept;
    // 에셋을 읽지 못해 빠진 것이 있다. 화면은 그대로 두고 render target은 오류로 끝낸다.
    void Miss() noexcept;
    // 지금 변환에서 rect를 차지하는 자리다.
    ui::Geometry PlaceOf(const Box2<float>& rect) const noexcept;
    ui::Geometry Ground() const noexcept;
    // 글의 레이블 번호다. 만들 수 없으면 ShapedLabelPool::None이다.
    usize LabelOf(StringView text, const ScreenTextOptions& options) noexcept;
    // 그릴 수 있는 에셋의 상태다. 읽는 중이거나, 실패했거나, 종류가 다르면 거짓이다.
    bool FindImage(ui::UiAssetKey key, bool material, ui::UiAssetState& state) noexcept;
    // 런타임 머티리얼을 그릴 키다. render target에 적는 중이면 지금 값의 사본이다. 그릴 수 없으면
    // 오류를 적고 null이다.
    ui::UiAssetKey KeyOf(RuntimeMaterialId material) noexcept;
    void DrawMesh(Span<const ScreenVertex> vertices, const ui::PaintMesh& mesh) noexcept;
    void DrawImageTriangles(ui::UiAssetKey key, bool material, Span<const ScreenVertex> vertices,
                            ui::PaintBlend blend) noexcept;
    // options의 글꼴을 이 canvas가 읽는다. null이면 UI 글꼴 서비스가 그리는 글꼴이다.
    ScreenCanvasFont* FontOf(const ScreenTextOptions& options) noexcept;
    // 글을 font.layout에 놓는다. 그릴 수 있으면 참이다.
    bool LayText(ScreenCanvasFont& font, StringView text,
                 const ScreenTextOptions& options) noexcept;
    // 놓은 글이 쓰는 페이지를 찾는다. 모두 준비되었으면 참이다.
    bool FindPages(ScreenCanvasFont& font) noexcept;
    // margin은 거리장 글자의 칸을 사방으로 넓히는 픽셀 수다.
    void DrawQuads(const ScreenCanvasFont& font, Vec2 position, LinearColor color,
                   const ui::PaintDistanceField& field, float margin) noexcept;
    void DrawPrebakedText(ScreenCanvasFont& font, StringView text, Vec2 position,
                          const ScreenTextOptions& options) noexcept;
    void DrawImage(ui::UiAssetKey key, bool material, const Box2<float>& rect,
                   const ScreenImageOptions& options) noexcept;
    void PaintImage(ui::UiAssetKey key, bool material, const Box2<float>& rect,
                    const ScreenImageOptions& options) noexcept;
    void DrawStroke(Span<const Vec2> points, LinearColor color, float thickness,
                    float dashLength) noexcept;

    const ScreenCanvasTarget& target_;
    ui::AffineTransform2D transform_{};
    ErrorCode error_ = ErrorCode::None;
    uint32 hidden_ = 0;
    // 눌림 영역을 자르는 자리의 번호다(ScreenHitList).
    uint32 clip_ = 0;
};

} // namespace rocks
