#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Math/VectorUtility.h>
#include <Platform/Memory.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/ViewDesc.h>
#include <World/Component.generated.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/RenderVisualizerLines.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/ArrowComponent.generated.h>
#include <WorldIntegration/Components/ArrowComponent.h>
#include <WorldIntegration/Components/BillboardComponent.generated.h>
#include <WorldIntegration/Components/BillboardComponent.h>
#include <WorldIntegration/Components/DrawFrustumComponent.generated.h>
#include <WorldIntegration/Components/DrawFrustumComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 렌더 장면의 단순 요소다(Docs/Design/Renderer 39.5d절 RS13d1 World 디버그 그리기, 39.5e절 RS13d2
// 시각화 컴포넌트): 프레임마다 line batcher와 보이는 시각화 컴포넌트에서 다시 만든다.
namespace rocks {

namespace {

// Arrow 기하(UE ArrowComponent.cpp:20–23 ARROW_SCALE·ARROW_RADIUS_FACTOR·ARROW_HEAD_FACTOR·
// ARROW_HEAD_ANGLE, 원뿔 변 32·원기둥 변 16)다.
constexpr double VisualizerArrowScale = 80.0;
constexpr double VisualizerArrowRadiusFactor = 0.03;
constexpr double VisualizerArrowHeadFactor = 0.2;
constexpr double VisualizerArrowHeadAngleDegrees = 20.0;
constexpr uint32 VisualizerArrowConeSides = 32;
constexpr uint32 VisualizerArrowShaftSides = 16;
// UE CalcConeVert 각 자르기다.
constexpr double VisualizerConeAngleMargin = 0.01;
// 절두체 꼭짓점 수다.
constexpr uint32 VisualizerFrustumCorners = 8;
// 고르지 않은 모양 선의 선형 밝기 배율이다(UE PrimitiveDrawingUtils.cpp ApplySelectionIntensity —
// BaseIntensity 0.5의 2.2 제곱, 고르면 0.5 + 0.5 = 1이라 그대로다).
constexpr float VisualizerUnselectedIntensity = 0.2176376f;

#if ROCKS_WITH_EDITOR_DATA
// 에디터 액터 아이콘 값이다(UE SceneComponent.cpp CreateSpriteComponent — 상대 scale 0.5,
// ScreenSize 기본 0.0025, OpacityMaskRefVal 0.3).
constexpr double EditorSpriteScale = 0.5;
constexpr float EditorSpriteScreenSize = 0.0025f;
constexpr float EditorSpriteMaskReference = 0.3f;
#endif

uint32 VisualizerPacked(Color color) noexcept {
    return render::RenderSimpleColor(color.r, color.g, color.b, color.a);
}

// 모양 선에 쓰는 선택 색이다(view의 편집 선택색 — 선형).
struct VisualizerSelectionColors {
    LinearColor selected;
    LinearColor subdued;
};

// 모양 선 색이다(UE GetViewSelectionColor): 고르지 않으면 모양 색 × 배율, 고르면 선택색,
// 하위 선택이면 하위 선택색이다.
Color VisualizerShapeColor(Color base, EditorSelectionMark mark,
                           const VisualizerSelectionColors& colors) noexcept {
    if (mark == EditorSelectionMark::Selected || mark == EditorSelectionMark::SelectedComponent) {
        return colors.selected.ToSRGB();
    }

    if (mark == EditorSelectionMark::Subdued) {
        return colors.subdued.ToSRGB();
    }

    const LinearColor linear = LinearColor::FromSRGB(base);
    return (linear * VisualizerUnselectedIntensity).WithAlpha(linear.a).ToSRGB();
}

// 화면 크기 배율이다(UE ArrowComponent.cpp:122–136, BillboardComponent.cpp:131–145): 원근 view에서
// Radius = |W| × screenSize / min(투영 [0][0], [1][1])이 1보다 작으면 그 값, 아니면 1이다.
double VisualizerScreenScale(const render::ViewDesc* view, const Vec3d& origin,
                             float screenSize) noexcept {
    if (view == nullptr || view->projection != render::ViewProjection::Perspective) {
        return 1.0;
    }

    const double tangent = math::Tan(view->horizontalFov * 0.5);
    if (!(tangent > 0.0)) {
        return 1.0;
    }

    const double xScale = 1.0 / tangent;
    const double aspect = view->renderSize.x > 0 && view->renderSize.y > 0
                              ? static_cast<double>(view->renderSize.x) / view->renderSize.y
                              : 1.0;
    const double zoom = math::Min(xScale, xScale * aspect);
    const Vec3d forward = view->cameraRotation.ToQuaternion().GetAxisX();
    const double w = Dot(origin - view->cameraLocation, forward);
    const double radius = math::Abs(w) * screenSize / zoom;
    return radius < 1.0 ? radius : 1.0;
}

// 화살표 하나의 모양이다(크기 1의 기본 길이는 80 cm).
struct VisualizerArrow {
    double size = ArrowComponent::DefaultArrowSize;
    double length = ArrowComponent::DefaultArrowLength;
    Color color = ArrowComponent::DefaultArrowColor;
};

// Arrow 메시(UE BuildConeVerts + BuildCylinderVerts)를 world 삼각형으로 붙인다. 오류: 할당 실패.
Result<void> VisualizerAppendArrow(const VisualizerArrow& arrow, const Mat4d& toWorld,
                                   double viewScale,
                                   Array<render::RenderSimpleTriangle>& out) noexcept {
    const double size = arrow.size;
    const double headAngle =
        math::Clamp(math::DegreesToRadians(VisualizerArrowHeadAngleDegrees),
                    VisualizerConeAngleMargin, math::Pi<double> - VisualizerConeAngleMargin);
    const double defaultLength = size * VisualizerArrowScale;
    const double totalLength = size * arrow.length;
    const double headLength = defaultLength * VisualizerArrowHeadFactor;
    const double shaftRadius = defaultLength * VisualizerArrowRadiusFactor;
    const double shaftLength = totalLength - headLength * 0.5;
    const uint32 color = VisualizerPacked(arrow.color);
    const auto world = [&](const Vec3d& local) noexcept {
        return toWorld.TransformPoint(local * viewScale);
    };
    const usize needed = out.Size() + VisualizerArrowConeSides +
                         (VisualizerArrowShaftSides - 1) * 2 + VisualizerArrowShaftSides * 2;
    if (auto reserved = out.TryEnsureCapacity(needed); !reserved) {
        return reserved;
    }

    const auto push = [&](const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept {
        (void)out.TryPushBack(
            render::RenderSimpleTriangle::Solid(world(a), world(b), world(c), color));
    };
    // 머리: 꼭짓점 (totalLength, 0, 0), 단위 원뿔 × (−headLength) + offset.
    const Vec3d apex(totalLength, 0.0, 0.0);
    for (uint32 side = 0; side < VisualizerArrowConeSides; ++side) {
        const double azimuth0 = math::TwoPi<double> * side / VisualizerArrowConeSides;
        const double azimuth1 = math::TwoPi<double> * ((side + 1) % VisualizerArrowConeSides) /
                                VisualizerArrowConeSides;
        push(apex, math::ConeVertex(headAngle, headAngle, azimuth0) * -headLength + apex,
             math::ConeVertex(headAngle, headAngle, azimuth1) * -headLength + apex);
    }

    // 몸통: 중심 (shaftLength / 2, 0, 0), 축 x(0, 0, 1)·y(0, 1, 0)·z(1, 0, 0), 반 높이 shaftLength
    // / 2.
    const Vec3d base(0.5 * shaftLength, 0.0, 0.0);
    const Vec3d axisX(0.0, 0.0, 1.0);
    const Vec3d axisY(0.0, 1.0, 0.0);
    const Vec3d offset = Vec3d(1.0, 0.0, 0.0) * (0.5 * shaftLength);
    Vec3d bottom[VisualizerArrowShaftSides];
    Vec3d top[VisualizerArrowShaftSides];
    const double step = math::TwoPi<double> / VisualizerArrowShaftSides;
    for (uint32 side = 0; side < VisualizerArrowShaftSides; ++side) {
        const double angle = step * (side + 1);
        const Vec3d rim =
            base + (axisX * math::Cos(angle) + axisY * math::Sin(angle)) * shaftRadius;
        bottom[side] = rim - offset;
        top[side] = rim + offset;
    }

    for (uint32 side = 1; side < VisualizerArrowShaftSides; ++side) {
        const uint32 next = (side + 1) % VisualizerArrowShaftSides;
        push(bottom[0], bottom[side], bottom[next]);
        push(top[next], top[side], top[0]);
    }

    for (uint32 side = 0; side < VisualizerArrowShaftSides; ++side) {
        const uint32 next = (side + 1) % VisualizerArrowShaftSides;
        push(bottom[side], top[side], bottom[next]);
        push(top[side], top[next], bottom[next]);
    }

    return Result<void>::Success();
}

// 절두체 모서리 12개다(UE DrawFrustumComponent.cpp:50–118). 오류: 할당 실패.
Result<void> VisualizerAppendFrustum(const DrawFrustumComponent& frustum, const Mat4d& toWorld,
                                     Array<render::RenderSimpleLine>& out) noexcept {
    const Vec3d direction(1.0, 0.0, 0.0);
    const Vec3d left(0.0, 1.0, 0.0);
    const Vec3d up(0.0, 0.0, 1.0);
    const double angle = frustum.FrustumAngle();
    const double aspect = frustum.FrustumAspectRatio();
    const double start = frustum.FrustumStartDistance();
    const double end = frustum.FrustumEndDistance();
    const double halfAngle = math::DegreesToRadians(angle * 0.5);
    double horizontal = 0.0;
    if (angle > 0.0) {
        horizontal = start * math::Tan(halfAngle);
    } else {
        const double orthoWidth =
            angle == 0.0 ? static_cast<double>(DrawFrustumComponent::DefaultOrthoWidth) : -angle;
        horizontal = orthoWidth * 0.5;
    }

    double vertical = horizontal / aspect;
    Vec3d corners[VisualizerFrustumCorners];
    const auto plane = [&](uint32 first, double distance) noexcept {
        corners[first] = direction * distance + up * vertical + left * horizontal;
        corners[first + 1] = direction * distance + up * vertical - left * horizontal;
        corners[first + 2] = direction * distance - up * vertical - left * horizontal;
        corners[first + 3] = direction * distance - up * vertical + left * horizontal;
    };
    plane(0, start);
    if (angle > 0.0) {
        horizontal = end * math::Tan(halfAngle);
        vertical = horizontal / aspect;
    }

    plane(4, end);
    for (Vec3d& corner : corners) {
        corner = toWorld.TransformPoint(corner);
    }

    const uint32 edges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                                 {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    if (auto reserved = out.TryEnsureCapacity(out.Size() + 12); !reserved) {
        return reserved;
    }

    const uint32 color = VisualizerPacked(frustum.FrustumColor());
    for (const auto& edge : edges) {
        (void)out.TryPushBack(
            render::RenderSimpleLine{corners[edge[0]], corners[edge[1]], color, 0.0f});
    }

    return Result<void>::Success();
}

// 렌더 장면 로그 범주다(RenderSceneSubsystem.cpp와 같은 범주 — 유니티 묶음 안 이름은 다르게).
inline constexpr LogCategory LogRenderSceneVisualizers{"WorldIntegration.RenderScene"};

// 행렬의 가장 큰 축 scale이다(UE GetMaximumAxisScale).
double VisualizerMaxAxisScale(const Mat4d& matrix) noexcept {
    return math::Max(matrix.GetScaledAxis(0).Length(),
                     math::Max(matrix.GetScaledAxis(1).Length(), matrix.GetScaledAxis(2).Length()));
}

// Billboard sprite다(UE BillboardComponent.cpp:60–195 — 반 크기 = 최대 축 scale × 0.25 × UL·VL,
// 화면 크기 배율, 색 흰색). info는 Ready 텍스처다.
render::RenderSimpleSprite VisualizerBillboardSprite(const BillboardComponent& billboard,
                                                     const TextureRenderInfo& info,
                                                     const render::ViewDesc* view) noexcept {
    const Mat4d toWorld = billboard.WorldMatrix();
    const Vec3d origin = toWorld.TransformPoint(Vec3d());
    const double width = info.width > 0 ? static_cast<double>(info.width) : 1.0;
    const double height = info.height > 0 ? static_cast<double>(info.height) : 1.0;
    const double ul = billboard.Ul() == 0.0f ? width : static_cast<double>(billboard.Ul());
    const double vl = billboard.Vl() == 0.0f ? height : static_cast<double>(billboard.Vl());
    double scale = VisualizerMaxAxisScale(toWorld) * BillboardComponent::SpriteTexelScale;
    if (billboard.IsScreenSizeScaled()) {
        scale *= VisualizerScreenScale(view, origin, billboard.ScreenSize());
    }

    render::RenderSimpleSprite sprite;
    sprite.position = origin;
    sprite.texture = render::RenderTextureRef{info.handle.slot};
    sprite.u0 = static_cast<float>(billboard.U() / width);
    sprite.u1 = static_cast<float>((billboard.U() + ul) / width);
    sprite.v0 = static_cast<float>(billboard.V() / height);
    sprite.v1 = static_cast<float>((billboard.V() + vl) / height);
    sprite.sizeX = static_cast<float>(scale * ul);
    sprite.sizeY = static_cast<float>(scale * vl);
    sprite.color = render::RenderSimpleColor(255, 255, 255);
    sprite.maskReference = billboard.OpacityMaskReference();
    return sprite;
}

#if ROCKS_WITH_EDITOR_DATA
// 에디터 액터 아이콘이다(Docs/Design/RocksStrata 45.4절 — UE CreateSpriteComponent의 billboard 값):
// 상대 scale 0.5, 절대 scale(컴포넌트·부모 scale을 쓰지 않는다), 화면 크기 배율, 기준 0.3, 색 tint.
render::RenderSimpleSprite VisualizerEditorSprite(const Vec3d& origin, Color tint,
                                                  const TextureRenderInfo& info,
                                                  const render::ViewDesc* view) noexcept {
    const double scale = EditorSpriteScale * BillboardComponent::SpriteTexelScale *
                         VisualizerScreenScale(view, origin, EditorSpriteScreenSize);
    render::RenderSimpleSprite sprite;
    sprite.position = origin;
    sprite.texture = render::RenderTextureRef{info.handle.slot};
    sprite.u0 = 0.0f;
    sprite.u1 = 1.0f;
    sprite.v0 = 0.0f;
    sprite.v1 = 1.0f;
    sprite.sizeX = static_cast<float>(scale * info.width);
    sprite.sizeY = static_cast<float>(scale * info.height);
    sprite.color = render::RenderSimpleColor(tint.r, tint.g, tint.b);
    sprite.maskReference = EditorSpriteMaskReference;
    return sprite;
}
#endif

// 컴포넌트가 담는 요소를 받을 목록이다.
struct VisualizerElementLists {
    Array<render::RenderSimpleLine>& lines;
    Array<render::RenderSimplePoint>& points;
    Array<render::RenderSimpleTriangle>& triangles;
    Array<render::RenderSimpleSprite>& sprites;
};

// 컴포넌트가 담는 요소를 단순 요소로 받는다(39.5e절 RS13d2d, RS13d2e). texture는 준비된 그림
// 텍스처고, null이면 그림을 버린다.
class VisualizerLineSink final : public RenderVisualizerLines {
public:
    VisualizerLineSink(const VisualizerElementLists& lists, const TextureRenderInfo* texture,
                       Color selection) noexcept
        : lines_(lists.lines), points_(lists.points), triangles_(lists.triangles),
          sprites_(lists.sprites), texture_(texture), selection_(selection) {
    }

    Result<void> AddLine(const Vec3d& start, const Vec3d& end, Color color, float thickness,
                         float depthBias) noexcept override {
        render::RenderSimpleLine line{start, end, VisualizerPacked(color), thickness};
        line.depthBias = depthBias;
        return lines_.TryPushBack(line);
    }

    Result<void> AddPoint(const Vec3d& position, Color color, float size) noexcept override {
        return points_.TryPushBack(
            render::RenderSimplePoint{position, VisualizerPacked(color), size});
    }

    Result<void> AddTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c,
                             Color color) noexcept override {
        return triangles_.TryPushBack(
            render::RenderSimpleTriangle::Solid(a, b, c, VisualizerPacked(color)));
    }

    Result<void> AddSprite(const Vec3d& position, double halfSize, Color color,
                           float maskReference) noexcept override {
        if (texture_ == nullptr) {
            return Result<void>::Success();
        }

        render::RenderSimpleSprite sprite;
        sprite.position = position;
        sprite.texture = render::RenderTextureRef{texture_->handle.slot};
        sprite.sizeX = static_cast<float>(halfSize);
        sprite.sizeY = static_cast<float>(halfSize);
        sprite.color = VisualizerPacked(color);
        sprite.maskReference = maskReference;
        return sprites_.TryPushBack(sprite);
    }

    Color SelectionColor() const noexcept override {
        return selection_;
    }

private:
    Array<render::RenderSimpleLine>& lines_;
    Array<render::RenderSimplePoint>& points_;
    Array<render::RenderSimpleTriangle>& triangles_;
    Array<render::RenderSimpleSprite>& sprites_;
    const TextureRenderInfo* texture_;
    Color selection_;
};

Vec3d VisualizerUnitAxis(const Mat4d& matrix, int axis) noexcept {
    return matrix.GetScaledAxis(axis).NormalizedOr(Vec3d());
}

// 모양 컴포넌트의 선이다. mark는 그 컴포넌트의 편집 선택 표시다.
void VisualizerAppendShape(World& world, ObjectHandle component, RenderVisualizerKind kind,
                           EditorSelectionMark mark, const VisualizerSelectionColors& colors,
                           ShapeLineList& out) noexcept {
    const auto colorOf = [&](const ShapeComponent& shape) noexcept {
        return VisualizerShapeColor(shape.ShapeColor(), mark, colors);
    };
    if (kind == RenderVisualizerKind::Box) {
        (void)world.With<BoxComponent>(component, [&](BoxComponent& box) noexcept {
            if (box.IsVisible()) {
                out.AddBox(box.WorldMatrix(), box.UnscaledBoxExtent(), colorOf(box),
                           box.LineThickness());
            }
        });
    } else if (kind == RenderVisualizerKind::Sphere) {
        (void)world.With<SphereComponent>(component, [&](SphereComponent& sphere) noexcept {
            if (!sphere.IsVisible()) {
                return;
            }

            const Mat4d matrix = sphere.WorldMatrix();
            const double minScale = math::Min(
                matrix.GetScaledAxis(0).Length(),
                math::Min(matrix.GetScaledAxis(1).Length(), matrix.GetScaledAxis(2).Length()));
            const ShapeAxes axes{VisualizerUnitAxis(matrix, 0) * minScale,
                                 VisualizerUnitAxis(matrix, 1) * minScale,
                                 VisualizerUnitAxis(matrix, 2) * minScale};
            out.AddSphere(matrix.TransformPoint(Vec3d()), axes, sphere.UnscaledSphereRadius(),
                          colorOf(sphere), sphere.LineThickness());
        });
    } else if (kind == RenderVisualizerKind::Capsule) {
        (void)world.With<CapsuleComponent>(component, [&](CapsuleComponent& capsule) noexcept {
            if (!capsule.IsVisible()) {
                return;
            }

            const Mat4d matrix = capsule.WorldMatrix();
            const ShapeAxes axes{VisualizerUnitAxis(matrix, 0), VisualizerUnitAxis(matrix, 1),
                                 VisualizerUnitAxis(matrix, 2)};
            out.AddCapsule(matrix.TransformPoint(Vec3d()), axes, capsule.ScaledCapsuleRadius(),
                           capsule.ScaledCapsuleHalfHeight(), colorOf(capsule),
                           capsule.LineThickness());
        });
    }
}

// 모은 선을 렌더 장면의 선으로 옮긴다. 가리지 않는 선은 foreground에 간다. 오류: 할당 실패.
Result<void> VisualizerMoveLines(const ShapeLineList& lines, Array<render::RenderSimpleLine>& out,
                                 Array<render::RenderSimpleLine>& foreground) noexcept {
    if (lines.HasFailed()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ShapeLine& line : lines.Lines()) {
        const render::RenderSimpleLine moved{line.start, line.end, VisualizerPacked(line.color),
                                             line.thickness};
        if (auto pushed = (line.isForeground ? foreground : out).TryPushBack(moved); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<SlotHandle> RenderSceneSubsystem::AddVisualizer(ObjectHandle component,
                                                       RenderVisualizerKind kind) noexcept {
    if (connection_ == nullptr) {
        return Result<SlotHandle>::Success(SlotHandle{});
    }

    uint32 index = 0;
    if (!freeVisualizers_.IsEmpty()) {
        index = freeVisualizers_[freeVisualizers_.Size() - 1];
        (void)freeVisualizers_.TryPopBack();
    } else {
        if (auto added = visualizers_.TryPushBack(Visualizer{}); !added) {
            return Result<SlotHandle>::Failure(added.Error());
        }

        index = static_cast<uint32>(visualizers_.Size() - 1);
    }

    Visualizer& visualizer = visualizers_[index];
    visualizer.component = component;
    visualizer.kind = kind;
    visualizer.live = true;
    ++visualizer.generation;
    visualizersChanged_ = true;
    return Result<SlotHandle>::Success(SlotHandle{index, visualizer.generation});
}

void RenderSceneSubsystem::RemoveVisualizer(SlotHandle visualizer) noexcept {
    if (visualizer.IsNull() || visualizer.index >= visualizers_.Size()) {
        return;
    }

    Visualizer& entry = visualizers_[visualizer.index];
    if (!entry.live || entry.generation != visualizer.generation) {
        return;
    }

    UpdateVisualizerTexture(entry.texture, AssetId{});
    UpdateVisualizerTexture(entry.nextTexture, AssetId{});
    entry.waitsForTexture = false;
    entry.live = false;
    entry.component = ObjectHandle{};
    visualizersChanged_ = true;
    // 빈 칸 목록 할당이 실패하면 그 칸은 다시 쓰지 않는다(새 칸을 늘린다 — 동작은 같다).
    (void)freeVisualizers_.TryPushBack(visualizer.index);
}

uint32 RenderSceneSubsystem::LiveVisualizers() const noexcept {
    uint32 count = 0;
    for (const Visualizer& visualizer : visualizers_) {
        count += visualizer.live ? 1u : 0u;
    }

    return count;
}

render::RenderSimpleElementCollection RenderSceneSubsystem::VisualizerCollection() const noexcept {
    // 게임·Tryout World는 장면 pass, 편집·미리보기 World는 편집 합성(PC9a — UE
    // UseEditorCompositing: 에디터이고 게임 view가 아님)이다.
    const bool game = world_ != nullptr &&
                      (world_->Kind() == WorldKind::Game || world_->Kind() == WorldKind::Tryout);
    return game ? render::RenderSimpleElementCollection::Normal
                : render::RenderSimpleElementCollection::Editor;
}

void RenderSceneSubsystem::UpdateVisualizerTexture(VisualizerTexture& texture,
                                                   AssetId wanted) noexcept {
    if (wanted == texture.id || connection_ == nullptr) {
        return;
    }

    // 렌더러는 sprite 텍스처를 프레임마다만 쓴다 — 연결은 사용자 0이 된 텍스처를 다음 받아들여진
    // packet의 lane 표지 뒤에 놓으므로 지금 놓아도 이미 만든 packet은 안전하다.
    if (texture.used) {
        connection_->UnuseTexture(texture.id);
    }

    texture = VisualizerTexture{};
    texture.id = wanted;
    if (wanted.IsNull()) {
        return;
    }

    if (auto used = connection_->UseTexture(wanted); !used) {
        texture.reported = true;
        Log::Warning(LogRenderSceneVisualizers,
                     "Sprite texture {Asset} could not be requested ({Error}); the sprite is not "
                     "drawn",
                     wanted, ErrorCodeName(used.Error()));
        return;
    }

    texture.used = true;
}

bool RenderSceneSubsystem::IsVisualizerTextureReady(
    const VisualizerTexture& texture) const noexcept {
    TextureRenderInfo info;
    return texture.used && connection_ != nullptr && connection_->FindTexture(texture.id, info) &&
           info.state == TextureRenderState::Ready;
}

bool RenderSceneSubsystem::IsVisualizerTextureSettled(
    const VisualizerTexture& texture) const noexcept {
    if (!texture.used || connection_ == nullptr) {
        return true;
    }

    TextureRenderInfo info;
    return connection_->FindTexture(texture.id, info) &&
           info.state != TextureRenderState::Loading && info.state != TextureRenderState::Uploading;
}

bool RenderSceneSubsystem::TakeVisualizersChanged() noexcept {
    if (visualizersWaiting_) {
        visualizersWaiting_ = false;
        for (Visualizer& visualizer : visualizers_) {
            if (!visualizer.live || !visualizer.waitsForTexture) {
                continue;
            }

            if (IsVisualizerTextureSettled(visualizer.texture) &&
                IsVisualizerTextureSettled(visualizer.nextTexture)) {
                visualizer.waitsForTexture = false;
                visualizersChanged_ = true;
            } else {
                visualizersWaiting_ = true;
            }
        }
    }

    const bool changed = visualizersChanged_;
    visualizersChanged_ = false;
    return changed;
}

bool RenderSceneSubsystem::ResolveVisualizerSprite(Visualizer& visualizer, AssetId sprite,
                                                   bool visible, TextureRenderInfo& info) noexcept {
    // 그리던 그림이 있으면 새 그림이 올라올 때까지 그것을 그린다. 숨어 있어도 텍스처는 미리
    // 잡는다(보이면 바로 그린다).
    VisualizerTexture& shown = visualizer.texture;
    VisualizerTexture& next = visualizer.nextTexture;
    const bool replaces = sprite != shown.id && !sprite.IsNull() && IsVisualizerTextureReady(shown);
    UpdateVisualizerTexture(next, replaces ? sprite : AssetId{});
    if (!replaces) {
        UpdateVisualizerTexture(shown, sprite);
    } else if (IsVisualizerTextureSettled(next)) {
        UpdateVisualizerTexture(shown, AssetId{});
        shown = next;
        next = VisualizerTexture{};
    }

    const bool waits = !IsVisualizerTextureSettled(shown) || !IsVisualizerTextureSettled(next);
    // 기다림이 끝난 것을 여기서 먼저 보면, 이번에 그리지 않는 같은 장면의 화면은 모른다.
    // visualizersWaiting_은 TakeVisualizersChanged가 알릴 때까지 둔다.
    visualizersChanged_ = visualizersChanged_ || (visualizer.waitsForTexture && !waits);
    visualizer.waitsForTexture = waits;
    visualizersWaiting_ = visualizersWaiting_ || waits;
    if (!visible || !shown.used || connection_ == nullptr ||
        !connection_->FindTexture(shown.id, info)) {
        return false;
    }

    if (info.state == TextureRenderState::Failed ||
        info.state == TextureRenderState::CpuPlaceholder || !ReadsAsFloat(info)) {
        if (!shown.reported) {
            shown.reported = true;
            Log::Warning(
                LogRenderSceneVisualizers,
                "Sprite texture {Asset} is not drawable ({State}); the sprite is not drawn",
                shown.id, TextureRenderStateName(info.state));
        }

        return false;
    }

    return info.state == TextureRenderState::Ready;
}

void RenderSceneSubsystem::ReleaseVisualizers() noexcept {
    for (Visualizer& visualizer : visualizers_) {
        if (visualizer.live) {
            UpdateVisualizerTexture(visualizer.texture, AssetId{});
            UpdateVisualizerTexture(visualizer.nextTexture, AssetId{});
        }

        visualizer.waitsForTexture = false;
        visualizer.live = false;
        visualizer.component = ObjectHandle{};
    }

    visualizersWaiting_ = false;
    freeVisualizers_.Clear();
    for (uint32 index = 0; index < visualizers_.Size(); ++index) {
        // 할당이 실패하면 그 칸은 다시 쓰지 않는다(새 칸을 늘린다 — 동작은 같다).
        (void)freeVisualizers_.TryPushBack(index);
    }
}

Result<void> RenderSceneSubsystem::BuildVisualizerElements(const render::ViewDesc* view) noexcept {
    visualizerLines_.Clear();
    visualizerForegroundLines_.Clear();
    visualizerPoints_.Clear();
    visualizerTriangles_.Clear();
    visualizerSprites_.Clear();
    visualizerBuiltComponents_.Clear();
    if (world_ == nullptr) {
        return Result<void>::Success();
    }

    const usize pickable = visualizers_.Size() < render::EditorPickMaxElementProxies
                               ? visualizers_.Size()
                               : render::EditorPickMaxElementProxies;
    if (auto resized = visualizerBuiltComponents_.TryResize(pickable); !resized) {
        return resized;
    }

    // view가 없으면 ViewDesc 기본 선택색이다(UE 편집기 스타일 SelectionColor).
    const render::ViewDesc defaultView;
    const render::ViewDesc& colorView = view != nullptr ? *view : defaultView;
    const VisualizerSelectionColors selectionColors{colorView.editorSelectionColor,
                                                    colorView.editorSubduedSelectionColor};
    Result<void> result = Result<void>::Success();
    for (uint32 slot = 0; slot < visualizers_.Size(); ++slot) {
        Visualizer& visualizer = visualizers_[slot];
        if (!visualizer.live || !result) {
            continue;
        }

        const usize firstLine = visualizerLines_.Size();
        const usize firstPoint = visualizerPoints_.Size();
        const usize firstTriangle = visualizerTriangles_.Size();
        const usize firstSprite = visualizerSprites_.Size();

        if (visualizer.kind == RenderVisualizerKind::Arrow) {
            (void)world_->With<ArrowComponent>(
                visualizer.component, [&](ArrowComponent& arrow) noexcept {
                    if (!arrow.IsVisible()) {
                        return;
                    }

                    const Mat4d toWorld = arrow.WorldMatrix();
                    const double scale =
                        arrow.IsScreenSizeScaled()
                            ? VisualizerScreenScale(view, toWorld.TransformPoint(Vec3d()),
                                                    arrow.ScreenSize())
                            : 1.0;
                    const VisualizerArrow shape{arrow.ArrowSize(), arrow.ArrowLength(),
                                                arrow.ArrowColor()};
                    result = VisualizerAppendArrow(shape, toWorld, scale, visualizerTriangles_);
                });
        } else if (visualizer.kind == RenderVisualizerKind::DrawFrustum) {
            (void)world_->With<DrawFrustumComponent>(
                visualizer.component, [&](DrawFrustumComponent& frustum) noexcept {
                    if (frustum.IsVisible() && frustum.IsFrustumEnabled()) {
                        result = VisualizerAppendFrustum(frustum, frustum.WorldMatrix(),
                                                         visualizerLines_);
                    }
                });
        } else if (visualizer.kind == RenderVisualizerKind::Box ||
                   visualizer.kind == RenderVisualizerKind::Sphere ||
                   visualizer.kind == RenderVisualizerKind::Capsule) {
            visualizerShapeLines_.Clear();
            VisualizerAppendShape(*world_, visualizer.component, visualizer.kind,
                                  EditorSelectionOf(visualizer.component), selectionColors,
                                  visualizerShapeLines_);
            result = VisualizerMoveLines(visualizerShapeLines_, visualizerLines_,
                                         visualizerForegroundLines_);
        } else if (visualizer.kind == RenderVisualizerKind::Lines) {
            (void)world_->With<PrimitiveComponent>(
                visualizer.component, [&](PrimitiveComponent& component) noexcept {
                    TextureRenderInfo info;
                    const bool hasTexture = ResolveVisualizerSprite(
                        visualizer, component.VisualizerSprite(), component.IsVisible(), info);
                    if (component.IsVisible()) {
                        VisualizerLineSink sink({visualizerLines_, visualizerPoints_,
                                                 visualizerTriangles_, visualizerSprites_},
                                                hasTexture ? &info : nullptr,
                                                selectionColors.selected.ToSRGB());
                        result = component.CollectVisualizerLines(sink);
                    }
                });
        } else if (visualizer.kind == RenderVisualizerKind::Billboard) {
            (void)world_->With<BillboardComponent>(
                visualizer.component, [&](BillboardComponent& billboard) noexcept {
                    TextureRenderInfo info;
                    if (!ResolveVisualizerSprite(visualizer, billboard.Sprite().asset,
                                                 billboard.IsVisible(), info)) {
                        return;
                    }

                    result = visualizerSprites_.TryPushBack(
                        VisualizerBillboardSprite(billboard, info, view));
                });
        } else if (visualizer.kind == RenderVisualizerKind::EditorSprite) {
#if ROCKS_WITH_EDITOR_DATA
            (void)world_->With<SceneComponent>(
                visualizer.component, [&](SceneComponent& component) noexcept {
                    const Vec3d origin = component.WorldMatrix().TransformPoint(Vec3d());
                    const Optional<Color> arrowColor = component.DisplayedEditorArrowColor();
                    if (component.IsVisible() && arrowColor.HasValue()) {
                        // 화살표는 scale을 쓰지 않는다(UE bLightAttachment·절대 scale).
                        Transform unscaled;
                        unscaled.translation = origin;
                        unscaled.rotation = component.WorldQuaternion();
                        VisualizerArrow shape;
                        shape.color = arrowColor.Value();
                        result = VisualizerAppendArrow(
                            shape, unscaled.ToMatrix(),
                            VisualizerScreenScale(view, origin, EditorSpriteScreenSize),
                            visualizerTriangles_);
                    }

                    TextureRenderInfo info;
                    if (!ResolveVisualizerSprite(visualizer, component.DisplayedEditorSprite(),
                                                 component.IsVisible(), info) ||
                        !result) {
                        return;
                    }

                    result = visualizerSprites_.TryPushBack(
                        VisualizerEditorSprite(origin, component.EditorSpriteTint(), info, view));
                });
#endif
        }

        // 이 칸이 만든 요소의 편집 hit proxy id(칸 + 1 — 49.8절 SP-RN2c)다.
        const bool appended = visualizerLines_.Size() != firstLine ||
                              visualizerPoints_.Size() != firstPoint ||
                              visualizerTriangles_.Size() != firstTriangle ||
                              visualizerSprites_.Size() != firstSprite;
        uint32 id = slot + 1;
#if ROCKS_WITH_EDITOR_DATA
        // 끌어 놓기의 미리보기는 고르지 않는다(RocksStrata 42.10절 6).
        const bool pickable =
            !world_->IsEditorPreviewActor(world_->GetOwningActor(visualizer.component));
#else
        constexpr bool pickable = true;
#endif
        if (!pickable) {
            id = 0;
        } else if (id > render::EditorPickMaxElementProxies) {
            id = 0;
            if (appended && !visualizerIdLimitReported_) {
                visualizerIdLimitReported_ = true;
                Log::Warning(LogRenderSceneVisualizers,
                             "More than {Limit} visualizer components; the rest cannot be picked "
                             "in the editor (reported once)",
                             render::EditorPickMaxElementProxies);
            }
        }

        if (appended && id != 0) {
            visualizerBuiltComponents_[slot] = visualizer.component;
        }

        for (usize index = firstLine; index < visualizerLines_.Size(); ++index) {
            visualizerLines_[index].hitProxy = id;
        }

        for (usize index = firstPoint; index < visualizerPoints_.Size(); ++index) {
            visualizerPoints_[index].hitProxy = id;
        }

        for (usize index = firstTriangle; index < visualizerTriangles_.Size(); ++index) {
            visualizerTriangles_[index].hitProxy = id;
        }

        for (usize index = firstSprite; index < visualizerSprites_.Size(); ++index) {
            visualizerSprites_[index].hitProxy = id;
        }

#if ROCKS_WITH_EDITOR_DATA
        // 고른 컴포넌트의 선이다(Docs/Design/AudioSystem 3.63.13절). id를 매긴 뒤에 넣는다: 큰
        // 모양의 선이 뒤에 있는 물체의 클릭을 가로채면 안 된다.
        if (result && visualizer.kind == RenderVisualizerKind::EditorSprite &&
            EditorSelectionOf(visualizer.component) != EditorSelectionMark::None) {
            visualizerShapeLines_.Clear();
            (void)world_->With<SceneComponent>(
                visualizer.component, [&](SceneComponent& component) noexcept {
                    if (component.IsVisible()) {
                        component.AppendEditorSelectionLines(visualizerShapeLines_);
                    }
                });
            result = VisualizerMoveLines(visualizerShapeLines_, visualizerLines_,
                                         visualizerForegroundLines_);
        }
#endif
    }

#if ROCKS_WITH_EDITOR_DATA
    if (result) {
        result = AppendPlainSelectionLines();
    }
#endif

    return result;
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> RenderSceneSubsystem::AppendPlainSelectionLines() noexcept {
    // SceneComponent의 칸도 편집 World에만 있다. Tryout World를 골라도 그리지 않는다.
    if (editorSelections_.IsEmpty() || world_->Kind() != WorldKind::Editor) {
        return Result<void>::Success();
    }

    visualizerShapeLines_.Clear();
    editorSelections_.ForEach(
        [this](const ObjectHandle& component, const EditorSelection& selection) noexcept {
            if (!selection.drawsLines) {
                return;
            }

            (void)world_->With<Component>(component, [this](const Component& value) noexcept {
                if (value.IsRegistered() &&
                    !world_->IsActorTemporarilyHiddenInEditor(value.GetOwner())) {
                    value.AppendEditorSelectionLines(visualizerShapeLines_);
                }
            });
        });
    return VisualizerMoveLines(visualizerShapeLines_, visualizerLines_, visualizerForegroundLines_);
}
#endif

Result<void> RenderSceneSubsystem::NoteEditorPickFrame(uint64 frame) noexcept {
    if (frame == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    VisualizerPickFrame* entry = nullptr;
    if (visualizerPickFrames_.Size() < VisualizerPickFrameCount) {
        if (auto added = visualizerPickFrames_.TryPushBack(VisualizerPickFrame(allocator_));
            !added) {
            return added;
        }

        entry = &visualizerPickFrames_[visualizerPickFrames_.Size() - 1];
    } else {
        // 차면 가장 오래된 칸을 덮는다.
        entry = &visualizerPickFrames_[visualizerPickNext_];
        visualizerPickNext_ = (visualizerPickNext_ + 1) % VisualizerPickFrameCount;
    }

    // 마지막 빌드가 id를 매긴 때의 표를 찍는다(빌드 뒤 칸이 다시 쓰여도 id는 빌드 때 컴포넌트다).
    entry->frame = 0;
    const usize count = visualizerBuiltComponents_.Size();
    if (auto resized = entry->components.TryResize(count); !resized) {
        return resized;
    }

    for (usize index = 0; index < count; ++index) {
        entry->components[index] = visualizerBuiltComponents_[index];
    }

    entry->frame = frame;
    entry->build = changesBuilt_;
    return Result<void>::Success();
}

const RenderSceneSubsystem::VisualizerPickFrame*
RenderSceneSubsystem::FindPickFrame(uint64 frame) const noexcept {
    // 0은 적지 못한 칸이다.
    if (frame == 0) {
        return nullptr;
    }

    for (const VisualizerPickFrame& entry : visualizerPickFrames_) {
        if (entry.frame == frame) {
            return &entry;
        }
    }

    return nullptr;
}

Optional<ObjectHandle>
RenderSceneSubsystem::FindVisualizerComponent(uint64 frame, uint32 element) const noexcept {
    const VisualizerPickFrame* entry = FindPickFrame(frame);
    if (entry == nullptr || element == 0 || element > entry->components.Size() ||
        entry->components[element - 1].IsNull()) {
        return NullOpt;
    }

    return Optional<ObjectHandle>(entry->components[element - 1]);
}

Result<void> RenderSceneSubsystem::BuildSimpleElements(
    FrameArena& arena, const render::ViewDesc* view,
    Span<const render::RenderSimpleElementSet>& out) noexcept {
    out = Span<const render::RenderSimpleElementSet>();
    if (auto built = BuildVisualizerElements(view); !built) {
        return built;
    }

    LineBatchSubsystem* lines =
        world_ != nullptr ? world_->GetSubsystem<LineBatchSubsystem>() : nullptr;
    if (lines != nullptr) {
        const DebugDrawView debugView{view != nullptr ? view->cameraLocation : Vec3d()};
        lines->DrawSources(view != nullptr ? &debugView : nullptr);
    }

    const bool hasLines =
        lines != nullptr && (!lines->IsEmpty() || !lines->SourceBatcher().IsEmpty());
    const bool hasVisualizers = !visualizerLines_.IsEmpty() || !visualizerPoints_.IsEmpty() ||
                                !visualizerTriangles_.IsEmpty() || !visualizerSprites_.IsEmpty();
    if (!hasLines && !hasVisualizers && visualizerForegroundLines_.IsEmpty()) {
        return Result<void>::Success();
    }

    constexpr uint32 groupCount = render::RenderDepthGroupCount;
    const auto groupOf = [](DebugDepthGroup group) noexcept {
        return static_cast<uint32>(group == DebugDepthGroup::Foreground
                                       ? render::RenderDepthGroup::Foreground
                                       : render::RenderDepthGroup::World);
    };
    const auto packed = [](Color color) noexcept {
        return render::RenderSimpleColor(color.r, color.g, color.b, color.a);
    };
    usize lineCounts[groupCount] = {};
    usize pointCounts[groupCount] = {};
    usize triangleCounts[groupCount] = {};
    // World batcher 넷 다음에 공급자가 이 view로 그린 것이다.
    const auto batcherAt = [lines](uint32 index) noexcept -> const LineBatcher& {
        return index < LineBatcherTypeCount ? lines->Batcher(static_cast<LineBatcherType>(index))
                                            : lines->SourceBatcher();
    };
    const uint32 batcherCount = hasLines ? LineBatcherTypeCount + 1 : 0;
    for (uint32 index = 0; index < batcherCount; ++index) {
        const LineBatcher& batcher = batcherAt(index);
        for (const BatchedLine& line : batcher.Lines()) {
            ++lineCounts[groupOf(line.depthGroup)];
        }

        for (const BatchedPoint& point : batcher.Points()) {
            ++pointCounts[groupOf(point.depthGroup)];
        }

        for (const BatchedTriangle& triangle : batcher.Triangles()) {
            ++triangleCounts[groupOf(triangle.depthGroup)];
        }
    }

    // 깊이 그룹마다 디버그 그리기 집합 하나, 시각화 집합 하나, 시각화의 가리지 않는 선 집합
    // 하나다.
    auto sets = arena.TryNewArray<render::RenderSimpleElementSet>(groupCount + 2);
    if (!sets) {
        return Result<void>::Failure(sets.Error());
    }

    Span<render::RenderSimpleLine> lineItems[groupCount];
    Span<render::RenderSimplePoint> pointItems[groupCount];
    Span<render::RenderSimpleTriangle> triangleItems[groupCount];
    for (uint32 group = 0; group < groupCount; ++group) {
        auto groupLines = arena.TryNewArray<render::RenderSimpleLine>(lineCounts[group]);
        auto groupPoints = arena.TryNewArray<render::RenderSimplePoint>(pointCounts[group]);
        auto groupTriangles =
            arena.TryNewArray<render::RenderSimpleTriangle>(triangleCounts[group]);
        if (!groupLines || !groupPoints || !groupTriangles) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        lineItems[group] = groupLines.Value();
        pointItems[group] = groupPoints.Value();
        triangleItems[group] = groupTriangles.Value();
    }

    usize lineFill[groupCount] = {};
    usize pointFill[groupCount] = {};
    usize triangleFill[groupCount] = {};
    for (uint32 index = 0; index < batcherCount; ++index) {
        const LineBatcher& batcher = batcherAt(index);
        for (const BatchedLine& line : batcher.Lines()) {
            const uint32 group = groupOf(line.depthGroup);
            lineItems[group][lineFill[group]++] =
                render::RenderSimpleLine{line.start, line.end, packed(line.color), line.thickness};
        }

        for (const BatchedPoint& point : batcher.Points()) {
            const uint32 group = groupOf(point.depthGroup);
            pointItems[group][pointFill[group]++] =
                render::RenderSimplePoint{point.position, packed(point.color), point.size};
        }

        for (const BatchedTriangle& triangle : batcher.Triangles()) {
            const uint32 group = groupOf(triangle.depthGroup);
            triangleItems[group][triangleFill[group]++] = render::RenderSimpleTriangle::Solid(
                triangle.a, triangle.b, triangle.c, packed(triangle.color));
        }
    }

    // 디버그 그리기 빌드면 디버그 수집(PC9b 합성), 아니면 일반 수집이다(UE LineBatchComponent.cpp
    // GetDynamicMeshElements).
    const render::RenderSimpleElementCollection collection =
        ROCKS_DEBUG_DRAWING ? render::RenderSimpleElementCollection::Debug
                            : render::RenderSimpleElementCollection::Normal;
    usize setCount = 0;
    for (uint32 group = 0; group < groupCount; ++group) {
        if (lineCounts[group] + pointCounts[group] + triangleCounts[group] == 0) {
            continue;
        }

        render::RenderSimpleElementSet& set = sets.Value()[setCount++];
        set.collection = collection;
        set.group = static_cast<render::RenderDepthGroup>(group);
        set.lines = lineItems[group];
        set.points = pointItems[group];
        set.triangles = triangleItems[group];
    }

    if (hasVisualizers) {
        auto visualizerLines = arena.TryNewArray<render::RenderSimpleLine>(visualizerLines_.Size());
        auto visualizerPoints =
            arena.TryNewArray<render::RenderSimplePoint>(visualizerPoints_.Size());
        auto visualizerTriangles =
            arena.TryNewArray<render::RenderSimpleTriangle>(visualizerTriangles_.Size());
        auto visualizerSprites =
            arena.TryNewArray<render::RenderSimpleSprite>(visualizerSprites_.Size());
        if (!visualizerLines || !visualizerPoints || !visualizerTriangles || !visualizerSprites) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        platform::MemoryCopy(visualizerLines.Value().Data(), visualizerLines_.Data(),
                             visualizerLines_.Size() * sizeof(render::RenderSimpleLine));
        platform::MemoryCopy(visualizerPoints.Value().Data(), visualizerPoints_.Data(),
                             visualizerPoints_.Size() * sizeof(render::RenderSimplePoint));
        platform::MemoryCopy(visualizerTriangles.Value().Data(), visualizerTriangles_.Data(),
                             visualizerTriangles_.Size() * sizeof(render::RenderSimpleTriangle));
        platform::MemoryCopy(visualizerSprites.Value().Data(), visualizerSprites_.Data(),
                             visualizerSprites_.Size() * sizeof(render::RenderSimpleSprite));
        render::RenderSimpleElementSet& set = sets.Value()[setCount++];
        set.collection = VisualizerCollection();
        set.group = render::RenderDepthGroup::World;
        set.lines = visualizerLines.Value();
        set.points = visualizerPoints.Value();
        set.triangles = visualizerTriangles.Value();
        set.sprites = visualizerSprites.Value();
    }

    if (!visualizerForegroundLines_.IsEmpty()) {
        auto foregroundLines =
            arena.TryNewArray<render::RenderSimpleLine>(visualizerForegroundLines_.Size());
        if (!foregroundLines) {
            return Result<void>::Failure(foregroundLines.Error());
        }

        platform::MemoryCopy(foregroundLines.Value().Data(), visualizerForegroundLines_.Data(),
                             visualizerForegroundLines_.Size() * sizeof(render::RenderSimpleLine));
        render::RenderSimpleElementSet& set = sets.Value()[setCount++];
        set.collection = VisualizerCollection();
        set.group = render::RenderDepthGroup::Foreground;
        set.lines = foregroundLines.Value();
    }

    out = Span<const render::RenderSimpleElementSet>(sets.Value().Data(), setCount);
    // 일시 항목은 이 packet에 한 번 실린다(UE는 view를 그린 뒤 일시 batcher를 비운다).
    if (hasLines) {
        lines->FlushTransient();
    }

    return Result<void>::Success();
}

} // namespace rocks
