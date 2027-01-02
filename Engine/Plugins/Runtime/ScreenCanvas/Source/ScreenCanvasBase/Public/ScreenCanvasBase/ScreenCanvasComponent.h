#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <ScreenCanvasBase/ScreenAreaHit.h>
#include <ScreenCanvasBase/ScreenBlend.h>
#include <ScreenCanvasBase/ScreenDrawInfo.h>
#include <ScreenCanvasBase/ScreenHitOptions.h>
#include <ScreenCanvasBase/ScreenImageStyle.h>
#include <ScreenCanvasBase/ScreenPoint.h>
#include <ScreenCanvasBase/ScreenRay.h>
#include <ScreenCanvasBase/ScreenTextStyle.h>
#include <ScreenCanvasBase/ScreenTrianglePoint.h>
#include <Texture/Texture.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

class ScreenCanvasPainter;

// Sparks가 플레이어의 화면에 바로 그리는 기반이다(Docs/Design/ScreenCanvas 12장, UE 블루프린트
// HUD의 ReceiveDrawHUD). 프레임마다 다시 그리는 조준선, 표적 표시, 이름표에 쓴다. C++는
// ScreenCanvasSource를 쓴다. 이 클래스를 C++에서 상속해 그리는 것은 지원하지 않는다.
//
// 사용 예(Sparks):
//   class TargetMark : ScreenCanvasComponent {
//       override fn ReceiveDrawScreen(_: ScreenDrawInfo): Result<void> {
//           let at = Project(Owner.Location);
//           if (at.InFront) {
//               DrawText("Target", at.Position, ScreenTextStyle(CenterX: true, Shadow: true));
//           }
//       }
//   }
//
// 그리기 함수는 자기 ReceiveDrawScreen과 ReceivePaintRenderTarget 안에서만 듣는다. 밖에서 부르면
// 아무것도 하지 않고 Warning을 한 번 남긴다. 자리와 크기는 픽셀이고 원점은 플레이어 화면의 왼쪽
// 위다. 뒤에 그린 것이 위다. 잘못된 값(유한하지 않음, 음수 크기)이면 그 그림만 빠지고 Warning을 한
// 번 남긴다. 에셋은 처음 쓸 때 읽기 시작하고 준비될 때까지 보이지 않는다. null이면 그리지 않는다.
//
// 전용 서버에도 있지만 거기서는 그리지 않는다. 쓰는 게임은 ScreenCanvas 플러그인을 서버 타깃에도
// 켠다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly, ScriptType, ScriptExtensible, Abstract, HiddenInPicker)
class ROCKS_SCREENCANVASBASE_API ScreenCanvasComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit ScreenCanvasComponent(Allocator& allocator) noexcept
        : Component(allocator), allocator_(&allocator) {
    }

    // 작은 것부터 그린다. C++ 소스의 priority와 같은 차례다. 바꾸면 다음 그리기부터 따른다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Screen Canvas",
                   Help = "Components with a larger priority draw on top.")
    int32 priority = 0;

    // --- Sparks가 재정의하는 함수 ---

    // 플레이어의 화면마다 한 번 그린다. 시작한 뒤부터 켜져 있는 동안 불리고, World가 멈춰 있어도
    // 불린다. 짧은 사이에 여러 번 중단하면 런타임이 이 컴포넌트의 스크립트를 모두 멈추므로, 계속할
    // 수 있는 잘못은 Error를 돌려준다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<void> ReceiveDrawScreen(const ScreenDrawInfo& info) noexcept;
    // AddHitArea로 넣은 영역을 누르거나 놓거나, 포인터가 들어오거나 나갔다. 꺼진 컴포넌트에는 오지
    // 않으므로 누름을 기억하면 on Disable에서 지운다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<void> ReceiveHitArea(const ScreenAreaHit& hit) noexcept;

    // PaintRenderTarget이 부른다. 그동안의 그리기가 그 render target으로 간다. size는 대상의 픽셀
    // 크기다. 대상에 이미 있는 그림 위에 그린다. Error를 돌려주거나 중단하면 아무것도 그리지
    // 않는다. Project, Deproject, SelectActors, AddHitArea는 쓸 수 없다.
    //
    // 사용 예(Sparks):
    //   on Start() {
    //       Sign = World.Rendering.CreateRenderTarget(256, 64,
    //                                                 RenderTargetTextureFormat.RGBA8Srgb);
    //       PaintRenderTarget(Sign);
    //   }
    //   override fn ReceivePaintRenderTarget(size: vec2): Result<void> {
    //       FillRect(vec2(0.0, 0.0), size, Color(A: 1.0));
    //       DrawText("Gate 7", size * 0.5, ScreenTextStyle(CenterX: true, CenterY: true));
    //   }
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<void> ReceivePaintRenderTarget(Vec2 size) noexcept;

    // --- 글자 ---

    // position에 글을 그린다. 번역할 문구는 Text를 글로 풀어 준다.
    ROCKS_FUNCTION(ScriptCallable)
    void DrawText(StringView text, Vec2 position, const ScreenTextStyle& style) noexcept;
    // DrawText로 그릴 글의 크기다. 글꼴을 읽는 중이면 0이다.
    ROCKS_FUNCTION(ScriptCallable)
    Vec2 MeasureText(StringView text, const ScreenTextStyle& style) noexcept;

    // --- 선과 도형 ---

    // 두께가 0이면 1픽셀이다.
    ROCKS_FUNCTION(ScriptCallable)
    void DrawLine(Vec2 from, Vec2 to, LinearColor color, float thickness) noexcept;
    // 대시와 빈칸이 모두 dashLength인 선이다. 1보다 짧으면 실선이다.
    ROCKS_FUNCTION(ScriptCallable)
    void DrawDashedLine(Vec2 from, Vec2 to, LinearColor color, float dashLength,
                        float thickness) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void DrawPolyline(const Array<Vec2>& points, LinearColor color, float thickness) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void FillRect(Vec2 position, Vec2 size, LinearColor color) noexcept;
    // 사각형의 테두리다. dashLength가 1 이상이면 점선이다.
    ROCKS_FUNCTION(ScriptCallable)
    void DrawBox(Vec2 position, Vec2 size, LinearColor color, float thickness,
                 float dashLength) noexcept;
    // 변이 sides개(3 이상)인 정다각형을 채운다. 첫 꼭짓점은 오른쪽이다.
    ROCKS_FUNCTION(ScriptCallable)
    void FillPolygon(Vec2 center, Vec2 radius, int32 sides, LinearColor color) noexcept;
    // 점 셋마다 삼각형 하나를 채운다. uv는 쓰지 않는다.
    ROCKS_FUNCTION(ScriptCallable)
    void FillTriangles(const Array<ScreenTrianglePoint>& points, ScreenBlend blend) noexcept;

    // --- 그림 ---

    // 2D 텍스처나 render target 에셋을 그린다.
    ROCKS_FUNCTION(ScriptCallable)
    void DrawTexture(const SoftObjectRef<Texture>& texture, Vec2 position, Vec2 size,
                     const ScreenImageStyle& style) noexcept;
    // 영역이 UserInterface인 머티리얼만 그린다.
    ROCKS_FUNCTION(ScriptCallable)
    void DrawMaterial(const SoftObjectRef<MaterialBase>& material, Vec2 position, Vec2 size,
                      const ScreenImageStyle& style) noexcept;
    // 점 셋마다 텍스처를 입힌 삼각형 하나를 그린다.
    ROCKS_FUNCTION(ScriptCallable)
    void DrawTriangles(const SoftObjectRef<Texture>& texture,
                       const Array<ScreenTrianglePoint>& points, ScreenBlend blend) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void DrawMaterialTriangles(const SoftObjectRef<MaterialBase>& material,
                               const Array<ScreenTrianglePoint>& points) noexcept;
    // 읽기 시작하고, 그릴 수 있으면 참이다. 프레임마다 불러야 놓지 않는다.
    ROCKS_FUNCTION(ScriptCallable) bool Preload(const SoftObjectRef<Texture>& texture) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool PreloadMaterial(const SoftObjectRef<MaterialBase>& material) noexcept;

    // --- 월드와 화면 ---

    // 월드 자리(cm)가 화면의 어디인지다. PushTransform을 곱하지 않은 화면의 픽셀이다.
    ROCKS_FUNCTION(ScriptCallable) ScreenPoint Project(const Vec3d& location) noexcept;
    // 오류: 유한하지 않은 pixel InvalidArgument, ReceiveDrawScreen 밖 WrongContext.
    ROCKS_FUNCTION(ScriptCallable) Result<ScreenRay> Deproject(Vec2 pixel) noexcept;
    // 두 점이 만드는 사각형에 걸친 Actor다(순서는 정하지 않는다). type이 null이면 모든 Actor다.
    // World의 모든 Actor를 보므로 사각형을 끄는 동안이나 놓을 때만 부른다. 실패하면 비고 Warning을
    // 한 번 남긴다.
    ROCKS_FUNCTION(ScriptCallable)
    Array<WeakObjectRef<Actor>> SelectActors(Vec2 from, Vec2 to, ClassRef<Actor> type,
                                             bool fullyEnclosed, bool collidingOnly) noexcept;

    // --- 눌림 영역 ---

    // 마우스나 손가락으로 누를 수 있는 자리다. 보이지 않으므로 그림은 따로 그린다. 프레임마다 다시
    // 넣는다. name은 이 컴포넌트 안에서 유일해야 한다. 결과는 ReceiveHitArea로 온다.
    ROCKS_FUNCTION(ScriptCallable)
    void AddHitArea(StringView name, Vec2 position, Vec2 size,
                    const ScreenHitOptions& options) noexcept;

    // --- 범위 ---

    // Pop까지 사각형 밖을 그리지 않는다. 겹치면 모두의 안쪽만 그린다.
    ROCKS_FUNCTION(ScriptCallable) void PushClip(Vec2 position, Vec2 size) noexcept;
    // Pop까지 좌표를 늘리고(scale), 돌리고(rotation — 시계 방향 도), 옮긴다(offset). 겹치면
    // 안쪽부터 곱한다.
    ROCKS_FUNCTION(ScriptCallable)
    void PushTransform(Vec2 offset, float rotation, Vec2 scale) noexcept;
    // 마지막 PushClip이나 PushTransform을 끝낸다. ReceiveDrawScreen이 끝날 때 남은 것은 대신 끝내고
    // Warning을 한 번 남긴다.
    ROCKS_FUNCTION(ScriptCallable) void Pop() noexcept;

    // --- Sparks bridge가 부르는 함수(ScreenCanvasScript, Docs/Design/ScreenCanvas 12.4절) ---
    //
    // Sparks에는 같은 이름으로 보인다. 없는 target과 material이면 그리지 않는다.

    void DrawRenderTarget(const RenderTargetRef& target, Vec2 position, Vec2 size,
                          const ScreenImageStyle& style) noexcept;
    void DrawDynamicMaterial(RuntimeMaterialId material, Vec2 position, Vec2 size,
                             const ScreenImageStyle& style) noexcept;
    void DrawRenderTargetTriangles(const RenderTargetRef& target,
                                   Span<const ScreenTrianglePoint> points,
                                   ScreenBlend blend) noexcept;
    void DrawDynamicMaterialTriangles(RuntimeMaterialId material,
                                      Span<const ScreenTrianglePoint> points) noexcept;
    // ReceivePaintRenderTarget을 그 자리에서 한 번 부르고, 그린 것을 target에 남긴다. 꺼져 있거나
    // 시작하기 전에도, ReceiveDrawScreen 안에서도 된다. 하지 못하면 컴포넌트마다 Warning을 한 번
    // 남긴다. 그리는 쪽이 없는 서버에서는 재정의를 부르지 않고 조용히 끝난다.
    void PaintRenderTarget(const RenderTargetRef& target) noexcept;

    // --- ScreenCanvas 모듈이 부르는 함수 ---

    // 지금 그리고 사건을 받는지다: 시작했고, 소유 Actor까지 켜져 있고, 파괴를 기다리지 않는다.
    bool IsDrawable() const noexcept {
        return active_ && GetState() == ComponentState::Playing;
    }

    // ReceiveDrawScreen을 재정의했으면 부른다. 그동안 그리기 함수가 painter로 간다. 오류: 재정의가
    // 돌려준 것, 중단했으면 DependencyFailed.
    Result<void> DrawScreen(ScreenCanvasPainter& painter, const ScreenDrawInfo& info) noexcept;
    // ReceivePaintRenderTarget을 부른다. 그동안 그리기 함수가 painter로 가고, 끝나면 앞의 받는
    // 쪽으로 돌아간다. 오류는 DrawScreen과 같다.
    Result<void> DrawTarget(ScreenCanvasPainter& painter, Vec2 size) noexcept;
    // ReceiveHitArea를 재정의했으면 부른다. 오류는 DrawScreen과 같다.
    Result<void> NotifyHitArea(const ScreenAreaHit& hit) noexcept;

protected:
    void OnEnable() noexcept override;
    void OnDisable() noexcept override;

private:
    bool HasScript(StringView name) const noexcept;
    Result<void> TryPaintRenderTarget(const RenderTargetRef& target) noexcept;
    // 그리는 중이면 받는 쪽이다. 아니면 function을 알리고 null이다.
    ScreenCanvasPainter* Painter(StringView function) noexcept;

    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() ScreenCanvasPainter* painter_ = nullptr;
    ROCKS_NATIVE() bool active_ = false;
    ROCKS_NATIVE() bool warnedOutside_ = false;
    // ReceivePaintRenderTarget을 부르는 중이다.
    ROCKS_NATIVE() bool paintsTarget_ = false;
    ROCKS_NATIVE() bool warnedTarget_ = false;
};

} // namespace rocks
