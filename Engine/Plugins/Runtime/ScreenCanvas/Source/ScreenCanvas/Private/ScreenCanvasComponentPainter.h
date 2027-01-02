#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <ScreenCanvas/ScreenCanvas.h>
#include <ScreenCanvas/ScreenCanvasScope.h>
#include <ScreenCanvasBase/ScreenCanvasPainter.h>

namespace rocks {

// ScreenCanvasComponent의 그리기를 canvas로 옮긴다(Docs/Design/ScreenCanvas 12.3절). 컴포넌트를 한
// 번 그리는 동안만 산다.
class ROCKS_SCREENCANVAS_API ScreenCanvasComponentPainter final : public ScreenCanvasPainter {
public:
    ScreenCanvasComponentPainter(ScreenCanvas& canvas, Allocator& allocator) noexcept
        : canvas_(canvas), allocator_(allocator), scopes_(allocator) {
    }

    // 남은 범위를 끝낸다. 남은 것이나 짝이 없는 Pop이 있었으면 거짓이다.
    bool Finish() noexcept;

    void DrawText(StringView text, Vec2 position, const ScreenTextStyle& style) noexcept override;
    Vec2 MeasureText(StringView text, const ScreenTextStyle& style) noexcept override;
    void DrawLine(Vec2 from, Vec2 to, LinearColor color, float thickness) noexcept override;
    void DrawDashedLine(Vec2 from, Vec2 to, LinearColor color, float dashLength,
                        float thickness) noexcept override;
    void DrawPolyline(Span<const Vec2> points, LinearColor color,
                      float thickness) noexcept override;
    void FillRect(Vec2 position, Vec2 size, LinearColor color) noexcept override;
    void DrawBox(Vec2 position, Vec2 size, LinearColor color, float thickness,
                 float dashLength) noexcept override;
    void FillPolygon(Vec2 center, Vec2 radius, int32 sides, LinearColor color) noexcept override;
    void FillTriangles(Span<const ScreenTrianglePoint> points, ScreenBlend blend) noexcept override;
    void DrawTexture(const SoftObjectRef<Texture>& texture, Vec2 position, Vec2 size,
                     const ScreenImageStyle& style) noexcept override;
    void DrawMaterial(const SoftObjectRef<MaterialBase>& material, Vec2 position, Vec2 size,
                      const ScreenImageStyle& style) noexcept override;
    void DrawTriangles(const SoftObjectRef<Texture>& texture,
                       Span<const ScreenTrianglePoint> points, ScreenBlend blend) noexcept override;
    void DrawMaterialTriangles(const SoftObjectRef<MaterialBase>& material,
                               Span<const ScreenTrianglePoint> points) noexcept override;
    void DrawRenderTarget(const RenderTargetRef& target, Vec2 position, Vec2 size,
                          const ScreenImageStyle& style) noexcept override;
    void DrawDynamicMaterial(RuntimeMaterialId material, Vec2 position, Vec2 size,
                             const ScreenImageStyle& style) noexcept override;
    void DrawRenderTargetTriangles(const RenderTargetRef& target,
                                   Span<const ScreenTrianglePoint> points,
                                   ScreenBlend blend) noexcept override;
    void DrawDynamicMaterialTriangles(RuntimeMaterialId material,
                                      Span<const ScreenTrianglePoint> points) noexcept override;
    bool Preload(const SoftObjectRef<Texture>& texture) noexcept override;
    bool PreloadMaterial(const SoftObjectRef<MaterialBase>& material) noexcept override;
    ScreenPoint Project(const Vec3d& location) noexcept override;
    Result<ScreenRay> Deproject(Vec2 pixel) noexcept override;
    void SelectActors(Vec2 from, Vec2 to, TypeId type, bool fullyEnclosed, bool collidingOnly,
                      Array<WeakObjectRef<Actor>>& actors) noexcept override;
    void AddHitArea(StringView name, Vec2 position, Vec2 size,
                    const ScreenHitOptions& options) noexcept override;
    void PushClip(Vec2 position, Vec2 size) noexcept override;
    void PushTransform(Vec2 offset, float rotation, Vec2 scale) noexcept override;
    void Pop() noexcept override;

private:
    // style을 canvas의 옵션으로 바꾼다. 쓸 수 없으면 오류를 적고 거짓이다.
    bool ToOptions(const ScreenTextStyle& style, ScreenTextOptions& options) noexcept;
    // 그릴 에셋이 있는지다. 에셋 안의 객체를 가리키면 잘못된 값이다.
    template <class T>
    bool HasAsset(const SoftObjectRef<T>& asset) noexcept;
    // 점들을 canvas의 점으로 바꿔 body(vertices)를 부른다.
    template <class Body>
    void WithVertices(Span<const ScreenTrianglePoint> points, Body&& body) noexcept;
    void Push(const ScreenCanvasState& previous) noexcept;

    ScreenCanvas& canvas_;
    Allocator& allocator_;
    Array<ScreenCanvasState> scopes_;
    bool popsTooMany_ = false;
};

} // namespace rocks
