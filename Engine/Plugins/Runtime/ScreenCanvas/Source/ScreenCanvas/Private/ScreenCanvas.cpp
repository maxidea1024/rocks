#include <ScreenCanvas/ScreenCanvas.h>

#include <Core/Math/MathUtility.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWorld/UiAssetBrushes.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include "ScreenCanvasDrawing.h"
#include "ScreenCanvasMaterialCopies.h"
#include "ScreenCanvasTarget.h"
#include "ScreenHitList.h"

// 화면에 바로 그리기다(Docs/Design/ScreenCanvas 4·5장).
namespace rocks {

namespace {

constexpr uint32 MinPolygonSides = 3;
// 채운 사각형으로 그리는 선의 가장 얇은 폭이다. 더 얇으면 픽셀에 맞출 때 폭이 0이 될 수 있다.
constexpr float MinSolidWidth = 1.0f;

Box2<float> RectOf(Vec2 min, Vec2 max) noexcept {
    return Box2<float>(min, max);
}

// 유한하고 뒤집히지 않은 사각형인지다.
bool IsRect(const Box2<float>& rect) noexcept {
    return rect.min.IsFinite() && rect.max.IsFinite() && rect.min.x <= rect.max.x &&
           rect.min.y <= rect.max.y;
}

} // namespace

ScreenCanvasScope::~ScreenCanvasScope() noexcept {
    canvas_.Restore(previous_);
}

ScreenCanvas::ScreenCanvas(const ScreenCanvasTarget& target) noexcept : target_(target) {
    const Vec2 origin = target.view.rectMin;
    transform_ = {1, 0, 0, 1, origin.x, origin.y};
}

Vec2 ScreenCanvas::Size() const noexcept {
    return target_.view.rectSize;
}

float ScreenCanvas::DpiScale() const noexcept {
    return target_.dpiScale;
}

ObjectHandle ScreenCanvas::Player() const noexcept {
    return target_.player;
}

uint32 ScreenCanvas::PlayerIndex() const noexcept {
    return target_.playerIndex;
}

Vec3d ScreenCanvas::ViewLocation() const noexcept {
    return target_.view.origin;
}

ScreenPoint ScreenCanvas::Project(const Vec3d& location) const noexcept {
    if (target_.drawing != nullptr) {
        return {};
    }

    const PlayerSceneView& view = target_.view;
    Vec2 pixel;
    if (!view.Project(location, pixel)) {
        return {};
    }

    // 직교 시점은 카메라 뒤의 자리도 투영된다. 가까운 면(깊이 1)과 견주어 뒤를 가린다.
    const Mat4d& matrix = view.viewProjection;
    const bool orthographic =
        matrix.At(0, 3) == 0.0 && matrix.At(1, 3) == 0.0 && matrix.At(2, 3) == 0.0;
    const Vec4d at = matrix.TransformVector4({location.x, location.y, location.z, 1.0});
    if (orthographic && at.z > at.w) {
        return {};
    }

    return {pixel - view.rectMin, true};
}

Result<ScreenRay> ScreenCanvas::Deproject(Vec2 pixel) const noexcept {
    if (target_.drawing != nullptr) {
        // 시점이 없다.
        return Result<ScreenRay>::Failure(ErrorCode::WrongContext);
    }

    const PlayerSceneView& view = target_.view;
    ScreenRay ray;
    return view.RayThrough(pixel + view.rectMin, ray.start, ray.direction)
               ? Result<ScreenRay>::Success(ray)
               : Result<ScreenRay>::Failure(ErrorCode::InvalidArgument);
}

bool ScreenCanvas::CanDraw() noexcept {
    if (hidden_ != 0 || error_ == ErrorCode::OutOfMemory) {
        return false;
    }

    if (target_.list.Boxes().Size() >= MaxShapes) {
        Note(ErrorCode::CapacityExceeded);
        return false;
    }

    return true;
}

void ScreenCanvas::Note(ErrorCode error) noexcept {
    // 할당 실패는 화면 전체를 비우므로 앞의 오류보다 먼저다.
    if (error_ == ErrorCode::None || error == ErrorCode::OutOfMemory) {
        error_ = error;
    }
}

void ScreenCanvas::Note(const Result<void>& result) noexcept {
    if (!result) {
        Note(result.Error());
    }
}

ScreenCanvasDrawing* ScreenCanvas::Recording() const noexcept {
    ScreenCanvasDrawing* const drawing = target_.drawing;
    return drawing != nullptr && drawing->IsRecording() ? drawing : nullptr;
}

void ScreenCanvas::Wait() noexcept {
    if (target_.drawing != nullptr) {
        target_.drawing->Wait();
    }
}

void ScreenCanvas::WaitForService() noexcept {
    if (target_.drawing != nullptr) {
        target_.drawing->WaitForService();
    }
}

void ScreenCanvas::Miss() noexcept {
    if (target_.drawing != nullptr) {
        Note(ErrorCode::DependencyFailed);
    }
}

ErrorCode ScreenCanvas::FirstError() const noexcept {
    return error_;
}

ui::Geometry ScreenCanvas::Ground() const noexcept {
    return ui::Geometry::Root(Size(), transform_);
}

ui::Geometry ScreenCanvas::PlaceOf(const Box2<float>& rect) const noexcept {
    return Ground().MakeChild(rect.max - rect.min, {1, 0, 0, 1, rect.min.x, rect.min.y}, {}, {});
}

usize ScreenCanvas::LabelOf(StringView text, const ScreenTextOptions& options) noexcept {
    if (!target_.labels.Shaper()) {
        // 글꼴 서비스가 아직 없다. 글자만 빠진다.
        WaitForService();
        return ui::ShapedLabelPool::None;
    }

    ui::ShapedLabelPool::Style style;
    style.font = options.font;
    style.font.size *= options.scale;
    style.wrapWidth = options.wrapWidth;
    style.shadowOffset = options.shadow ? options.shadowOffset : Vec2{};
    // 쓰지 않는 색으로 레이블이 나뉘지 않게 한다.
    style.shadowColor = options.shadow ? options.shadowColor : LinearColor{};
    if (!math::IsFinite(style.font.size) || style.font.size <= 0.0f) {
        Note(ErrorCode::InvalidArgument);
        return ui::ShapedLabelPool::None;
    }

    const usize found = target_.labels.Take(text, style);
    if (found != ui::ShapedLabelPool::None) {
        return found;
    }

    auto shaped = target_.labels.Shape(text, style);
    if (!shaped) {
        Note(shaped.Error());
        return ui::ShapedLabelPool::None;
    }

    return shaped.Value();
}

Vec2 ScreenCanvas::MeasureText(StringView text, const ScreenTextOptions& options) noexcept {
    if (ScreenCanvasFont* const font = text.IsEmpty() ? nullptr : FontOf(options)) {
        const bool laid =
            font->state == ScreenCanvasFontState::Prebaked && LayText(*font, text, options);
        return laid ? font->layout.size : Vec2{};
    }

    const usize slot = text.IsEmpty() ? ui::ShapedLabelPool::None : LabelOf(text, options);
    if (slot == ui::ShapedLabelPool::None) {
        return {};
    }

    const ui::TextLabel& label = target_.labels.LabelAt(slot);
    return label.IsTextPending() ? Vec2{} : label.ComputeDesiredSize(1.0f);
}

void ScreenCanvas::DrawText(StringView text, Vec2 position,
                            const ScreenTextOptions& options) noexcept {
    if (text.IsEmpty() || !CanDraw()) {
        return;
    }

    const LinearColor outline =
        options.font.outline.color.Resolve(target_.list.Theme(), target_.list.ColorContext());
    if (!position.IsFinite() || !options.color.IsFinite() || !outline.IsFinite() ||
        (options.shadow && (!options.shadowOffset.IsFinite() || !options.shadowColor.IsFinite()))) {
        Note(ErrorCode::InvalidArgument);
        return;
    }

    if (ScreenCanvasDrawing* const recording = Recording()) {
        Note(recording->AddText(transform_, text, position, options));
    }

    if (ScreenCanvasFont* const font = FontOf(options)) {
        if (font->state == ScreenCanvasFontState::Prebaked) {
            DrawPrebakedText(*font, text, position, options);
        } else if (font->state == ScreenCanvasFontState::Loading) {
            Wait();
        } else {
            Miss();
        }

        return;
    }

    const usize slot = LabelOf(text, options);
    if (slot == ui::ShapedLabelPool::None) {
        return;
    }

    ui::TextLabel& label = target_.labels.LabelAt(slot);
    if (label.IsTextPending()) {
        Wait();
        return;
    }

    const Vec2 size = label.ComputeDesiredSize(1.0f);
    position.x -= options.centerX ? size.x * 0.5f : 0.0f;
    position.y -= options.centerY ? size.y * 0.5f : 0.0f;
    label.SetColor(options.color);
    if (auto arranged = label.Arrange(PlaceOf(RectOf(position, position + size))); !arranged) {
        Note(arranged);
        return;
    }

    Note(label.OnPaint(target_.list, 0));
}

void ScreenCanvas::FillRect(const Box2<float>& rect, LinearColor color) noexcept {
    if (!CanDraw()) {
        return;
    }

    if (!IsRect(rect) || !color.IsFinite()) {
        Note(ErrorCode::InvalidArgument);
        return;
    }

    if (rect.min.x == rect.max.x || rect.min.y == rect.max.y) {
        return;
    }

    if (ScreenCanvasDrawing* const recording = Recording()) {
        Note(recording->AddRect(transform_, rect, color));
    }

    ui::PaintBox box;
    box.geometry = PlaceOf(rect);
    box.color = color;
    Note(target_.list.TryAddBox(box));
}

void ScreenCanvas::DrawStroke(Span<const Vec2> points, LinearColor color, float thickness,
                              float dashLength) noexcept {
    if (CanDraw()) {
        if (ScreenCanvasDrawing* const recording = Recording()) {
            Note(recording->AddStroke(transform_, points, color, thickness, dashLength));
        }

        ui::LineStyle style;
        style.color = color;
        style.thickness = thickness == 0.0f ? 1.0f : thickness;
        style.dashLength = dashLength;
        Note(target_.list.TryAddLines(Ground(), points, style, 0));
    }
}

void ScreenCanvas::DrawLine(Vec2 from, Vec2 to, LinearColor color, float thickness) noexcept {
    if (from == to) {
        return;
    }

    const bool straight = from.x == to.x || from.y == to.y;
    if (!straight || !math::IsFinite(thickness) || thickness < 0.0f) {
        const Vec2 points[] = {from, to};
        DrawStroke(Span<const Vec2>(points), color, thickness, 0.0f);
        return;
    }

    // 가로세로 선은 사각형으로 칠해 픽셀에 맞춘다.
    const float half = math::Max(thickness, MinSolidWidth) * 0.5f;
    const Vec2 side = from.x == to.x ? Vec2(half, 0.0f) : Vec2(0.0f, half);
    FillRect(RectOf(ComponentMin(from, to) - side, ComponentMax(from, to) + side), color);
}

void ScreenCanvas::DrawDashedLine(Vec2 from, Vec2 to, LinearColor color, float dashLength,
                                  float thickness) noexcept {
    if (!(from == to)) {
        const Vec2 points[] = {from, to};
        DrawStroke(Span<const Vec2>(points), color, thickness, dashLength);
    }
}

void ScreenCanvas::DrawPolyline(Span<const Vec2> points, LinearColor color,
                                float thickness) noexcept {
    DrawStroke(points, color, thickness, 0.0f);
}

void ScreenCanvas::DrawBox(const Box2<float>& rect, LinearColor color, float thickness,
                           float dashLength) noexcept {
    if (!IsRect(rect) || !math::IsFinite(thickness) || thickness < 0.0f ||
        !math::IsFinite(dashLength) || dashLength < 0.0f) {
        Note(ErrorCode::InvalidArgument);
        return;
    }

    if (dashLength >= ui::LineMinDashLength) {
        const Vec2 corners[] = {rect.min, Vec2(rect.max.x, rect.min.y), rect.max,
                                Vec2(rect.min.x, rect.max.y), rect.min};
        DrawStroke(Span<const Vec2>(corners), color, thickness, dashLength);
        return;
    }

    const float half = math::Max(thickness, MinSolidWidth) * 0.5f;
    const Box2<float> outer = RectOf(rect.min - Vec2(half, half), rect.max + Vec2(half, half));
    const Box2<float> inner = RectOf(rect.min + Vec2(half, half), rect.max - Vec2(half, half));
    if (inner.min.x >= inner.max.x || inner.min.y >= inner.max.y) {
        FillRect(outer, color);
        return;
    }

    // 반투명한 색이 모서리에서 겹치지 않게 네 조각으로 나눈다.
    FillRect(RectOf(outer.min, Vec2(outer.max.x, inner.min.y)), color);
    FillRect(RectOf(Vec2(outer.min.x, inner.max.y), outer.max), color);
    FillRect(RectOf(Vec2(outer.min.x, inner.min.y), Vec2(inner.min.x, inner.max.y)), color);
    FillRect(RectOf(Vec2(inner.max.x, inner.min.y), Vec2(outer.max.x, inner.max.y)), color);
}

void ScreenCanvas::FillTriangles(Span<const Vec2> vertices, LinearColor color) noexcept {
    if (!vertices.IsEmpty() && CanDraw()) {
        if (ScreenCanvasDrawing* const recording = Recording()) {
            Note(recording->AddTriangles(transform_, vertices, color));
        }

        Note(target_.list.TryAddTriangles(Ground(), vertices, color, 0));
    }
}

void ScreenCanvas::FillTriangles(Span<const ScreenVertex> vertices, ui::PaintBlend blend) noexcept {
    if (!vertices.IsEmpty() && CanDraw()) {
        if (ScreenCanvasDrawing* const recording = Recording()) {
            Note(recording->AddMesh(transform_, {}, vertices, blend));
        }

        DrawMesh(vertices, {.blend = blend});
    }
}

void ScreenCanvas::DrawMesh(Span<const ScreenVertex> vertices, const ui::PaintMesh& mesh) noexcept {
    // 기록 하나에 담는 가장 많은 점이다. 삼각형을 자르지 않는다.
    constexpr usize BatchPoints = ui::MaxPaintLinePoints / 3 * 3;
    if (vertices.Size() % 3 != 0) {
        Note(ErrorCode::InvalidArgument);
        return;
    }

    // 뒤 묶음이 잘못되어 앞 묶음만 남지 않게 먼저 모두 본다.
    if (vertices.Size() > BatchPoints) {
        for (const ScreenVertex& vertex : vertices) {
            if (!vertex.position.IsFinite() || !vertex.uv.IsFinite() || !vertex.color.IsFinite()) {
                Note(ErrorCode::InvalidArgument);
                return;
            }
        }
    }

    for (usize first = 0; first < vertices.Size(); first += BatchPoints) {
        const usize count = math::Min(vertices.Size() - first, BatchPoints);
        Note(target_.list.TryAddMesh(Ground(), vertices.Slice(first, count), mesh, 0));
    }
}

void ScreenCanvas::FillPolygon(Vec2 center, Vec2 radius, uint32 sides, LinearColor color) noexcept {
    // 한 번에 넘기는 삼각형 수다. 점 배열을 할당하지 않으려고 나눠 그린다.
    constexpr uint32 BatchTriangles = 32;
    // 원으로 보이기에 넉넉한 상한이다.
    constexpr uint32 MaxPolygonSides = 4096;
    if (sides < MinPolygonSides || sides > MaxPolygonSides) {
        Note(ErrorCode::InvalidArgument);
        return;
    }

    const auto corner = [&](uint32 index) noexcept {
        const float angle =
            2.0f * math::Pi<float> * static_cast<float>(index % sides) / static_cast<float>(sides);
        return center + Vec2(math::Cos(angle) * radius.x, math::Sin(angle) * radius.y);
    };
    Vec2 points[BatchTriangles * 3];
    uint32 used = 0;
    for (uint32 side = 0; side < sides; ++side) {
        points[used++] = center;
        points[used++] = corner(side);
        points[used++] = corner(side + 1);
        if (used == BatchTriangles * 3 || side + 1 == sides) {
            FillTriangles(Span<const Vec2>(points, used), color);
            used = 0;
        }
    }
}

void ScreenCanvas::DrawBrush(const ui::Brush& brush, const Box2<float>& rect,
                             LinearColor color) noexcept {
    if (!CanDraw()) {
        return;
    }

    if (!IsRect(rect)) {
        Note(ErrorCode::InvalidArgument);
        return;
    }

    if (ScreenCanvasDrawing* const recording = Recording()) {
        Note(recording->AddBrush(transform_, brush, rect, color));
    }

    Note(target_.list.TryAddBrush(PlaceOf(rect), brush, color, 0));
}

bool ScreenCanvas::FindImage(ui::UiAssetKey key, bool material, ui::UiAssetState& state) noexcept {
    auto used = target_.images.Use(key);
    if (!used) {
        if (target_.drawing != nullptr && used.Error() == ErrorCode::NotReady) {
            // 게임 화면이 아직 없어 에셋을 읽을 곳이 없다.
            WaitForService();
        } else {
            Note(used.Error());
        }

        return false;
    }

    state = used.Value();
    if (state.status != ui::UiAssetStatus::Ready) {
        // 실패는 해석기가 이미 알렸다.
        if (state.status == ui::UiAssetStatus::Loading) {
            Wait();
        } else {
            Miss();
        }

        return false;
    }

    if (state.kind != (material ? ui::UiAssetKind::Material : ui::UiAssetKind::Texture)) {
        Note(ErrorCode::InvalidArgument);
        return false;
    }

    return true;
}

void ScreenCanvas::DrawImageTriangles(ui::UiAssetKey key, bool material,
                                      Span<const ScreenVertex> vertices,
                                      ui::PaintBlend blend) noexcept {
    if (vertices.IsEmpty() || !CanDraw()) {
        return;
    }

    if (ScreenCanvasDrawing* const recording = Recording()) {
        Note(recording->AddMesh(transform_, {key, material}, vertices, blend));
    }

    ui::UiAssetState state;
    if (FindImage(key, material, state)) {
        DrawMesh(vertices, {.resource = state.texture, .material = state.material, .blend = blend});
    }
}

void ScreenCanvas::DrawImage(ui::UiAssetKey key, bool material, const Box2<float>& rect,
                             const ScreenImageOptions& options) noexcept {
    if (!CanDraw()) {
        return;
    }

    if (ScreenCanvasDrawing* const recording = Recording()) {
        Note(recording->AddImage(transform_, {key, material}, rect, options));
    }

    PaintImage(key, material, rect, options);
}

void ScreenCanvas::PaintImage(ui::UiAssetKey key, bool material, const Box2<float>& rect,
                              const ScreenImageOptions& options) noexcept {
    if (!IsRect(rect) || !options.uvStart.IsFinite() || !options.uvEnd.IsFinite() ||
        !math::IsFinite(options.rotation) || !options.pivot.IsFinite() ||
        !options.color.IsFinite()) {
        Note(ErrorCode::InvalidArgument);
        return;
    }

    ui::UiAssetState state;
    if (!FindImage(key, material, state)) {
        return;
    }

    ui::AffineTransform2D turn;
    if (options.rotation != 0.0f) {
        const float angle = math::DegreesToRadians(options.rotation);
        const float sine = math::Sin(angle);
        const float cosine = math::Cos(angle);
        turn = {cosine, -sine, sine, cosine, 0.0f, 0.0f};
    }

    ui::PaintBox box;
    box.geometry = Ground().MakeChild(rect.max - rect.min, {1, 0, 0, 1, rect.min.x, rect.min.y},
                                      turn, options.pivot);
    box.color = options.color;
    box.resource = state.texture;
    box.material = state.material;
    box.uvStart = options.uvStart;
    box.uvEnd = options.uvEnd;
    box.blend = options.blend;
    Note(target_.list.TryAddBox(box));
}

void ScreenCanvas::DrawTexture(AssetId texture, const Box2<float>& rect,
                               const ScreenImageOptions& options) noexcept {
    DrawImage(ui::UiAssetKey{texture.value}, false, rect, options);
}

void ScreenCanvas::DrawTexture(RuntimeRenderTargetId texture, const Box2<float>& rect,
                               const ScreenImageOptions& options) noexcept {
    DrawImage(ui::UiAssetKeyOf(texture), false, rect, options);
}

void ScreenCanvas::DrawTextureAtSize(AssetId texture, Vec2 position, float scale,
                                     LinearColor color) noexcept {
    if (!CanDraw()) {
        return;
    }

    if (ScreenCanvasDrawing* const recording = Recording()) {
        Note(recording->AddSizedTexture(transform_, texture, position, scale, color));
    }

    const ui::UiAssetKey key{texture.value};
    ui::UiAssetState state;
    if (FindImage(key, false, state)) {
        ScreenImageOptions options;
        options.color = color;
        PaintImage(key, false, RectOf(position, position + state.size * scale), options);
    }
}

void ScreenCanvas::DrawMaterial(AssetId material, const Box2<float>& rect,
                                const ScreenImageOptions& options) noexcept {
    DrawImage(ui::UiAssetKey{material.value}, true, rect, options);
}

ui::UiAssetKey ScreenCanvas::KeyOf(RuntimeMaterialId material) noexcept {
    if (Recording() == nullptr) {
        return ui::UiAssetKeyOf(material);
    }

    auto* const scene = target_.world->GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr) {
        Note(ErrorCode::Unsupported);
        return {};
    }

    const auto copy = target_.materials->Capture(scene->RuntimeMaterials(), material);
    if (!copy) {
        // 없거나 놓은 머티리얼은 잘못된 값이다.
        Note(copy.Error() == ErrorCode::NotFound ? ErrorCode::InvalidArgument : copy.Error());
        return {};
    }

    return ui::UiAssetKeyOf(copy.Value());
}

void ScreenCanvas::DrawMaterial(RuntimeMaterialId material, const Box2<float>& rect,
                                const ScreenImageOptions& options) noexcept {
    if (!CanDraw()) {
        return;
    }

    if (const ui::UiAssetKey key = KeyOf(material); !key.IsNull()) {
        DrawImage(key, true, rect, options);
    }
}

void ScreenCanvas::DrawTriangles(AssetId texture, Span<const ScreenVertex> vertices,
                                 ui::PaintBlend blend) noexcept {
    DrawImageTriangles(ui::UiAssetKey{texture.value}, false, vertices, blend);
}

void ScreenCanvas::DrawTriangles(RuntimeRenderTargetId texture, Span<const ScreenVertex> vertices,
                                 ui::PaintBlend blend) noexcept {
    DrawImageTriangles(ui::UiAssetKeyOf(texture), false, vertices, blend);
}

void ScreenCanvas::DrawMaterialTriangles(AssetId material,
                                         Span<const ScreenVertex> vertices) noexcept {
    DrawImageTriangles(ui::UiAssetKey{material.value}, true, vertices, ui::PaintBlend::Translucent);
}

void ScreenCanvas::DrawMaterialTriangles(RuntimeMaterialId material,
                                         Span<const ScreenVertex> vertices) noexcept {
    if (vertices.IsEmpty() || !CanDraw()) {
        return;
    }

    if (const ui::UiAssetKey key = KeyOf(material); !key.IsNull()) {
        DrawImageTriangles(key, true, vertices, ui::PaintBlend::Translucent);
    }
}

bool ScreenCanvas::Preload(AssetId asset) noexcept {
    auto used = target_.images.Use(ui::UiAssetKey{asset.value});
    if (!used) {
        Note(used.Error());
        return false;
    }

    return used.Value().status == ui::UiAssetStatus::Ready;
}

void ScreenCanvas::AddHitArea(StringView name, const Box2<float>& rect,
                              const ScreenHitOptions& options) noexcept {
    if (hidden_ != 0 || error_ == ErrorCode::OutOfMemory) {
        return;
    }

    if (target_.hits == nullptr) {
        // 플레이어의 화면이 아니라 누를 수 없다.
        Note(ErrorCode::WrongContext);
        return;
    }

    if (name.IsEmpty() || !IsRect(rect)) {
        Note(ErrorCode::InvalidArgument);
        return;
    }

    Note(target_.hits->Add(name, PlaceOf(rect), clip_, options));
}

ScreenCanvasState ScreenCanvas::BeginClip(const Box2<float>& rect) noexcept {
    ScreenCanvasState previous;
    previous.transform = transform_;
    previous.clip = clip_;
    Result<void> pushed = IsRect(rect) ? target_.list.PushClip(PlaceOf(rect))
                                       : Result<void>::Failure(ErrorCode::InvalidArgument);
    const bool clipped = pushed.IsOk();
    if (ScreenCanvasDrawing* const recording = clipped ? Recording() : nullptr) {
        Note(recording->PushClip(transform_, rect));
    }

    if (clipped && target_.hits != nullptr) {
        if (const auto added = target_.hits->AddClip(clip_, PlaceOf(rect)); added) {
            clip_ = added.Value();
        } else {
            pushed = Result<void>::Failure(added.Error());
        }
    }

    // 자르지 못하면 범위 밖으로 넘치게 그리지 않고 그 범위를 그리지 않는다.
    Note(pushed);
    hidden_ += pushed ? 0 : 1;
    previous.clipped = clipped;
    previous.hides = !pushed;
    return previous;
}

ScreenCanvasState ScreenCanvas::BeginTransform(const ui::AffineTransform2D& transform) noexcept {
    ScreenCanvasState previous;
    previous.transform = transform_;
    previous.clip = clip_;
    transform_ = transform_.Compose(transform);
    return previous;
}

void ScreenCanvas::Restore(const ScreenCanvasState& state) noexcept {
    transform_ = state.transform;
    clip_ = state.clip;
    if (state.clipped) {
        target_.list.PopClip();
        if (ScreenCanvasDrawing* const recording = Recording()) {
            Note(recording->PopClip());
        }
    }

    hidden_ -= state.hides ? 1 : 0;
}

ScreenCanvasScope ScreenCanvas::Clip(const Box2<float>& rect) noexcept {
    return ScreenCanvasScope(*this, BeginClip(rect));
}

ScreenCanvasScope ScreenCanvas::Transform(const ui::AffineTransform2D& transform) noexcept {
    return ScreenCanvasScope(*this, BeginTransform(transform));
}

} // namespace rocks
