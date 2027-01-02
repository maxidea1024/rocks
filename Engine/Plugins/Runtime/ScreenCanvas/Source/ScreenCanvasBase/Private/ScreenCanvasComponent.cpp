#include <ScreenCanvasBase/ScreenCanvasComponent.h>

#include <Core/Diagnostics/Log.h>
#include <Object/ScriptOverridable.h>
#include <Object/ScriptProxy.h>
#include <ScreenCanvasBase/ScreenCanvasComponent.generated.h>
#include <ScreenCanvasBase/ScreenCanvasComponentList.h>
#include <ScreenCanvasBase/ScreenCanvasPainter.h>
#include <ScreenCanvasBase/ScreenTargetPainter.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogScreenCanvasComponent{"ScreenCanvas"};

} // namespace

// 중단한 재정의는 이 본문으로 떨어진다. 성공으로 보이지 않게 오류를 돌려준다. 재정의하지 않은
// 것은 HasScript가 먼저 거른다.
Result<void> ScreenCanvasComponent::ReceiveDrawScreen(const ScreenDrawInfo& info) noexcept {
    (void)info;
    return Result<void>::Failure(ErrorCode::DependencyFailed);
}

Result<void> ScreenCanvasComponent::ReceiveHitArea(const ScreenAreaHit& hit) noexcept {
    (void)hit;
    return Result<void>::Failure(ErrorCode::DependencyFailed);
}

Result<void> ScreenCanvasComponent::ReceivePaintRenderTarget(Vec2 size) noexcept {
    (void)size;
    return Result<void>::Failure(ErrorCode::DependencyFailed);
}

Result<void> ScreenCanvasComponent::DrawScreen(ScreenCanvasPainter& painter,
                                               const ScreenDrawInfo& info) noexcept {
    if (!HasScript("ReceiveDrawScreen")) {
        return Result<void>::Success();
    }

    painter_ = &painter;
    auto drawn = ReceiveDrawScreen(info);
    painter_ = nullptr;
    return drawn;
}

Result<void> ScreenCanvasComponent::DrawTarget(ScreenCanvasPainter& painter, Vec2 size) noexcept {
    ScreenCanvasPainter* const previous = painter_;
    painter_ = &painter;
    paintsTarget_ = true;
    auto drawn = ReceivePaintRenderTarget(size);
    paintsTarget_ = false;
    painter_ = previous;
    return drawn;
}

Result<void> ScreenCanvasComponent::TryPaintRenderTarget(const RenderTargetRef& target) noexcept {
    auto* const list = GetWorld().GetSubsystem<ScreenCanvasComponentList>();
    ScreenTargetPainter* const painter = list != nullptr ? list->TargetPainter() : nullptr;
    if (target.IsNull() || painter == nullptr) {
        return Result<void>::Success();
    }

    if (paintsTarget_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 부르면서 재정의하지 않은 것은 실수다.
    return HasScript("ReceivePaintRenderTarget") ? painter->PaintTarget(*this, target)
                                                 : Result<void>::Failure(ErrorCode::NotFound);
}

void ScreenCanvasComponent::PaintRenderTarget(const RenderTargetRef& target) noexcept {
    const auto painted = TryPaintRenderTarget(target);
    if (painted || warnedTarget_) {
        return;
    }

    warnedTarget_ = true;
    const StringView hint =
        painted.Error() == ErrorCode::NotFound
            ? "the component does not override ReceivePaintRenderTarget, or the render target is "
              "gone"
        : painted.Error() == ErrorCode::NotReady
            ? "the render target asset is still loading, wait for IsReady"
        : painted.Error() == ErrorCode::WrongContext
            ? "ReceivePaintRenderTarget cannot paint again or use the screen"
            : "nothing was drawn";
    Log::Warning(LogScreenCanvasComponent,
                 "World {World}: PaintRenderTarget of a screen canvas component failed: {Error} "
                 "({Hint})",
                 GetWorld().Name(), ErrorCodeName(painted.Error()), hint);
}

Result<void> ScreenCanvasComponent::NotifyHitArea(const ScreenAreaHit& hit) noexcept {
    return HasScript("ReceiveHitArea") ? ReceiveHitArea(hit) : Result<void>::Success();
}

void ScreenCanvasComponent::OnEnable() noexcept {
    Component::OnEnable();
    active_ = true;
    // 플러그인을 켜지 않은 World에는 목록이 없다.
    auto* const list = GetWorld().GetSubsystem<ScreenCanvasComponentList>();
    if (list == nullptr) {
        return;
    }

    if (auto added = list->Add(Handle()); !added) {
        Log::Error(LogScreenCanvasComponent,
                   "World {World}: a screen canvas component does not draw: {Error}",
                   GetWorld().Name(), ErrorCodeName(added.Error()));
    }
}

void ScreenCanvasComponent::OnDisable() noexcept {
    active_ = false;
    if (auto* const list = GetWorld().GetSubsystem<ScreenCanvasComponentList>(); list != nullptr) {
        list->Remove(Handle());
    }

    Component::OnDisable();
}

bool ScreenCanvasComponent::HasScript(StringView name) const noexcept {
    const auto id = FindScriptOverridable(GetWorld().Objects().Types(),
                                          TypeIdOf<ScreenCanvasComponent>(), name);
    return id && QueryScriptOverride(*this, id.Value()) == ScriptOverrideCheck::Overridden;
}

ScreenCanvasPainter* ScreenCanvasComponent::Painter(StringView function) noexcept {
    if (painter_ == nullptr && !warnedOutside_) {
        warnedOutside_ = true;
        Log::Warning(LogScreenCanvasComponent,
                     "{Function} of a screen canvas component is ignored outside its own "
                     "ReceiveDrawScreen and ReceivePaintRenderTarget",
                     function);
    }

    return painter_;
}

void ScreenCanvasComponent::DrawText(StringView text, Vec2 position,
                                     const ScreenTextStyle& style) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("DrawText"); painter != nullptr) {
        painter->DrawText(text, position, style);
    }
}

Vec2 ScreenCanvasComponent::MeasureText(StringView text, const ScreenTextStyle& style) noexcept {
    ScreenCanvasPainter* const painter = Painter("MeasureText");
    return painter != nullptr ? painter->MeasureText(text, style) : Vec2{};
}

void ScreenCanvasComponent::DrawLine(Vec2 from, Vec2 to, LinearColor color,
                                     float thickness) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("DrawLine"); painter != nullptr) {
        painter->DrawLine(from, to, color, thickness);
    }
}

void ScreenCanvasComponent::DrawDashedLine(Vec2 from, Vec2 to, LinearColor color, float dashLength,
                                           float thickness) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("DrawDashedLine"); painter != nullptr) {
        painter->DrawDashedLine(from, to, color, dashLength, thickness);
    }
}

void ScreenCanvasComponent::DrawPolyline(const Array<Vec2>& points, LinearColor color,
                                         float thickness) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("DrawPolyline"); painter != nullptr) {
        painter->DrawPolyline(points.View(), color, thickness);
    }
}

void ScreenCanvasComponent::FillRect(Vec2 position, Vec2 size, LinearColor color) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("FillRect"); painter != nullptr) {
        painter->FillRect(position, size, color);
    }
}

void ScreenCanvasComponent::DrawBox(Vec2 position, Vec2 size, LinearColor color, float thickness,
                                    float dashLength) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("DrawBox"); painter != nullptr) {
        painter->DrawBox(position, size, color, thickness, dashLength);
    }
}

void ScreenCanvasComponent::FillPolygon(Vec2 center, Vec2 radius, int32 sides,
                                        LinearColor color) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("FillPolygon"); painter != nullptr) {
        painter->FillPolygon(center, radius, sides, color);
    }
}

void ScreenCanvasComponent::FillTriangles(const Array<ScreenTrianglePoint>& points,
                                          ScreenBlend blend) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("FillTriangles"); painter != nullptr) {
        painter->FillTriangles(points.View(), blend);
    }
}

void ScreenCanvasComponent::DrawTexture(const SoftObjectRef<Texture>& texture, Vec2 position,
                                        Vec2 size, const ScreenImageStyle& style) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("DrawTexture"); painter != nullptr) {
        painter->DrawTexture(texture, position, size, style);
    }
}

void ScreenCanvasComponent::DrawMaterial(const SoftObjectRef<MaterialBase>& material, Vec2 position,
                                         Vec2 size, const ScreenImageStyle& style) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("DrawMaterial"); painter != nullptr) {
        painter->DrawMaterial(material, position, size, style);
    }
}

void ScreenCanvasComponent::DrawTriangles(const SoftObjectRef<Texture>& texture,
                                          const Array<ScreenTrianglePoint>& points,
                                          ScreenBlend blend) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("DrawTriangles"); painter != nullptr) {
        painter->DrawTriangles(texture, points.View(), blend);
    }
}

void ScreenCanvasComponent::DrawMaterialTriangles(
    const SoftObjectRef<MaterialBase>& material,
    const Array<ScreenTrianglePoint>& points) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("DrawMaterialTriangles"); painter != nullptr) {
        painter->DrawMaterialTriangles(material, points.View());
    }
}

void ScreenCanvasComponent::DrawRenderTarget(const RenderTargetRef& target, Vec2 position,
                                             Vec2 size, const ScreenImageStyle& style) noexcept {
    ScreenCanvasPainter* const painter = Painter("DrawRenderTarget");
    if (painter != nullptr && !target.IsNull()) {
        painter->DrawRenderTarget(target, position, size, style);
    }
}

void ScreenCanvasComponent::DrawDynamicMaterial(RuntimeMaterialId material, Vec2 position,
                                                Vec2 size, const ScreenImageStyle& style) noexcept {
    ScreenCanvasPainter* const painter = Painter("DrawDynamicMaterial");
    if (painter != nullptr && !material.IsNull()) {
        painter->DrawDynamicMaterial(material, position, size, style);
    }
}

void ScreenCanvasComponent::DrawRenderTargetTriangles(const RenderTargetRef& target,
                                                      Span<const ScreenTrianglePoint> points,
                                                      ScreenBlend blend) noexcept {
    ScreenCanvasPainter* const painter = Painter("DrawRenderTargetTriangles");
    if (painter != nullptr && !target.IsNull()) {
        painter->DrawRenderTargetTriangles(target, points, blend);
    }
}

void ScreenCanvasComponent::DrawDynamicMaterialTriangles(
    RuntimeMaterialId material, Span<const ScreenTrianglePoint> points) noexcept {
    ScreenCanvasPainter* const painter = Painter("DrawDynamicMaterialTriangles");
    if (painter != nullptr && !material.IsNull()) {
        painter->DrawDynamicMaterialTriangles(material, points);
    }
}

bool ScreenCanvasComponent::Preload(const SoftObjectRef<Texture>& texture) noexcept {
    ScreenCanvasPainter* const painter = Painter("Preload");
    return painter != nullptr ? painter->Preload(texture) : false;
}

bool ScreenCanvasComponent::PreloadMaterial(const SoftObjectRef<MaterialBase>& material) noexcept {
    ScreenCanvasPainter* const painter = Painter("PreloadMaterial");
    return painter != nullptr ? painter->PreloadMaterial(material) : false;
}

ScreenPoint ScreenCanvasComponent::Project(const Vec3d& location) noexcept {
    ScreenCanvasPainter* const painter = Painter("Project");
    return painter != nullptr ? painter->Project(location) : ScreenPoint{};
}

Result<ScreenRay> ScreenCanvasComponent::Deproject(Vec2 pixel) noexcept {
    ScreenCanvasPainter* const painter = Painter("Deproject");
    return painter != nullptr ? painter->Deproject(pixel)
                              : Result<ScreenRay>::Failure(ErrorCode::WrongContext);
}

Array<WeakObjectRef<Actor>> ScreenCanvasComponent::SelectActors(Vec2 from, Vec2 to,
                                                                ClassRef<Actor> type,
                                                                bool fullyEnclosed,
                                                                bool collidingOnly) noexcept {
    Array<WeakObjectRef<Actor>> actors(*allocator_);
    if (ScreenCanvasPainter* const painter = Painter("SelectActors"); painter != nullptr) {
        painter->SelectActors(from, to, type.Id(), fullyEnclosed, collidingOnly, actors);
    }

    return actors;
}

void ScreenCanvasComponent::AddHitArea(StringView name, Vec2 position, Vec2 size,
                                       const ScreenHitOptions& options) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("AddHitArea"); painter != nullptr) {
        painter->AddHitArea(name, position, size, options);
    }
}

void ScreenCanvasComponent::PushClip(Vec2 position, Vec2 size) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("PushClip"); painter != nullptr) {
        painter->PushClip(position, size);
    }
}

void ScreenCanvasComponent::PushTransform(Vec2 offset, float rotation, Vec2 scale) noexcept {
    if (ScreenCanvasPainter* const painter = Painter("PushTransform"); painter != nullptr) {
        painter->PushTransform(offset, rotation, scale);
    }
}

void ScreenCanvasComponent::Pop() noexcept {
    if (ScreenCanvasPainter* const painter = Painter("Pop"); painter != nullptr) {
        painter->Pop();
    }
}

} // namespace rocks
