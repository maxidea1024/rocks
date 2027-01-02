#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Material/MaterialBase.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <ScreenCanvasBase/ScreenBlend.h>
#include <ScreenCanvasBase/ScreenHitOptions.h>
#include <ScreenCanvasBase/ScreenImageStyle.h>
#include <ScreenCanvasBase/ScreenPoint.h>
#include <ScreenCanvasBase/ScreenRay.h>
#include <ScreenCanvasBase/ScreenTextStyle.h>
#include <ScreenCanvasBase/ScreenTrianglePoint.h>
#include <Texture/Texture.h>
#include <World/Actor.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

// ScreenCanvasComponent의 그리기를 받는 쪽이다(Docs/Design/ScreenCanvas 12.1절). ScreenCanvas
// 모듈이 구현한다. 서버에는 그 모듈이 없어 구현도 없다. 함수의 뜻은 ScreenCanvasComponent의 같은
// 이름과 같다. 스레드: World의 게임 스레드.
class ScreenCanvasPainter {
public:
    virtual void DrawText(StringView text, Vec2 position,
                          const ScreenTextStyle& style) noexcept = 0;
    virtual Vec2 MeasureText(StringView text, const ScreenTextStyle& style) noexcept = 0;
    virtual void DrawLine(Vec2 from, Vec2 to, LinearColor color, float thickness) noexcept = 0;
    virtual void DrawDashedLine(Vec2 from, Vec2 to, LinearColor color, float dashLength,
                                float thickness) noexcept = 0;
    virtual void DrawPolyline(Span<const Vec2> points, LinearColor color,
                              float thickness) noexcept = 0;
    virtual void FillRect(Vec2 position, Vec2 size, LinearColor color) noexcept = 0;
    virtual void DrawBox(Vec2 position, Vec2 size, LinearColor color, float thickness,
                         float dashLength) noexcept = 0;
    virtual void FillPolygon(Vec2 center, Vec2 radius, int32 sides, LinearColor color) noexcept = 0;
    virtual void FillTriangles(Span<const ScreenTrianglePoint> points,
                               ScreenBlend blend) noexcept = 0;
    virtual void DrawTexture(const SoftObjectRef<Texture>& texture, Vec2 position, Vec2 size,
                             const ScreenImageStyle& style) noexcept = 0;
    virtual void DrawMaterial(const SoftObjectRef<MaterialBase>& material, Vec2 position, Vec2 size,
                              const ScreenImageStyle& style) noexcept = 0;
    virtual void DrawTriangles(const SoftObjectRef<Texture>& texture,
                               Span<const ScreenTrianglePoint> points,
                               ScreenBlend blend) noexcept = 0;
    virtual void DrawMaterialTriangles(const SoftObjectRef<MaterialBase>& material,
                                       Span<const ScreenTrianglePoint> points) noexcept = 0;
    virtual void DrawRenderTarget(const RenderTargetRef& target, Vec2 position, Vec2 size,
                                  const ScreenImageStyle& style) noexcept = 0;
    virtual void DrawDynamicMaterial(RuntimeMaterialId material, Vec2 position, Vec2 size,
                                     const ScreenImageStyle& style) noexcept = 0;
    virtual void DrawRenderTargetTriangles(const RenderTargetRef& target,
                                           Span<const ScreenTrianglePoint> points,
                                           ScreenBlend blend) noexcept = 0;
    virtual void DrawDynamicMaterialTriangles(RuntimeMaterialId material,
                                              Span<const ScreenTrianglePoint> points) noexcept = 0;
    virtual bool Preload(const SoftObjectRef<Texture>& texture) noexcept = 0;
    virtual bool PreloadMaterial(const SoftObjectRef<MaterialBase>& material) noexcept = 0;
    virtual ScreenPoint Project(const Vec3d& location) noexcept = 0;
    virtual Result<ScreenRay> Deproject(Vec2 pixel) noexcept = 0;
    // type이 비면 모든 Actor다. actors는 먼저 비운다.
    virtual void SelectActors(Vec2 from, Vec2 to, TypeId type, bool fullyEnclosed,
                              bool collidingOnly, Array<WeakObjectRef<Actor>>& actors) noexcept = 0;
    virtual void AddHitArea(StringView name, Vec2 position, Vec2 size,
                            const ScreenHitOptions& options) noexcept = 0;
    virtual void PushClip(Vec2 position, Vec2 size) noexcept = 0;
    virtual void PushTransform(Vec2 offset, float rotation, Vec2 scale) noexcept = 0;
    virtual void Pop() noexcept = 0;

protected:
    ~ScreenCanvasPainter() = default;
};

} // namespace rocks
