// 시험용 Actor의 그림과 글자다(Docs/Design/Navigation 10.4절의 표, UE FNavTestSceneProxy).
#include "../NavDebugUnits.h"
#include "NavTestRun.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/LineBatcher.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/World.h>

namespace rocks::navigation {

namespace {

constexpr Color WallColor(255, 128, 0);
constexpr Color OtherLayerColor(255, 128, 0);
constexpr Color OpenSetColor(255, 128, 0);
constexpr Color ClosedSetColor(255, 196, 0);
constexpr Color ClosedTextColor(64, 64, 64);
// showChanges일 때 바뀌지 않은 node의 진하기다.
constexpr uint8 UnchangedAlpha = 64;

constexpr double ActorBoxHalf = 20.0;        // cm
constexpr float ProjectedRadius = 20.0f;     // cm
constexpr float ProjectedArrowHead = 20.0f;  // cm
constexpr float PathArrowHead = 25.0f;       // cm
constexpr float RaycastHitRadius = 25.0f;    // cm
constexpr double LinkBoxHalf = 10.0;         // cm
constexpr double ChangeMarkBottom = 10.0;    // cm
constexpr double ChangeMarkTop = 100.0;      // cm
constexpr double ReadyCylinderHalf = 1000.0; // cm
// 결과 글자를 캡슐의 꼭대기에서 띄우는 높이(cm)다.
constexpr double StatusTextGap = 20.0;
constexpr float QueryThickness = 2.5f;
constexpr float PathThickness = 2.0f;
constexpr int32 RoundSides = 32;
constexpr int32 SphereSegments = 10;
// 글자 하나가 넉넉히 드는 크기다.
constexpr usize NavTestTextBytes = 192;
constexpr double NanosecondsPerMicrosecond = NanosecondsPerMillisecond / 1000.0;

// 촉의 크기가 length(cm)인 화살표다. LineBatcher가 받는 값은 촉 길이의 제곱이다.
void DrawNavTestArrow(LineBatcher& out, const Vec3d& start, const Vec3d& end, float length,
                      Color color, float thickness) noexcept {
    out.DrawDirectionalArrow(start, end, length * length, color, 0.0f, DebugDepthGroup::World,
                             thickness);
}

Color ReadyColor(bool ready) noexcept {
    return ready ? Color::Green() : Color::Red();
}

const char* StatusText(NavTestStatus status) noexcept {
    switch (status) {
    case NavTestStatus::Idle:
        break;
    case NavTestStatus::NoNavMesh:
        return "No navmesh";
    case NavTestStatus::NoPartner:
        return "No partner";
    case NavTestStatus::NoStart:
        return "No start on the navmesh";
    case NavTestStatus::NoPath:
        return "No path";
    case NavTestStatus::PartialPath:
        return "Partial path";
    case NavTestStatus::Path:
        return "Path";
    }

    return "";
}

double ShownCost(const NavSearchNode& node, NavTestCostDisplay display) noexcept {
    switch (display) {
    case NavTestCostDisplay::Total:
        return node.totalCost;
    case NavTestCostDisplay::Heuristic:
        return node.totalCost - node.cost;
    case NavTestCostDisplay::Travelled:
        return node.cost;
    }

    return node.totalCost;
}

} // namespace

void NavTestRun::Draw(LineBatcher& out) const noexcept {
    DrawActor(out);
    DrawTargetQueries(out);
    // 단계를 그리면서 가장 좋은 길도 그리면 경로와 겹친다(UE).
    if (!showBestPath_ || step_.nodes.IsEmpty()) {
        DrawPath(out);
    }

    DrawStep(out);
}

void NavTestRun::DrawActor(LineBatcher& out) const noexcept {
    const Vec3d& location = inputs_.location;
    if (inputs_.agentRadius > 0.0f && inputs_.agentHeight > 0.0f) {
        out.DrawCapsule(location, math::Max(inputs_.agentHeight * 0.5f, inputs_.agentRadius),
                        inputs_.agentRadius, Quatd::Identity(), ShapeComponent::DefaultShapeColor,
                        0.0f, DebugDepthGroup::World, 0.0f);
    }

    out.DrawBox(location, Vec3d(ActorBoxHalf, ActorBoxHalf, ActorBoxHalf), Color::White(), 0.0f,
                DebugDepthGroup::World, 0.0f);
    out.DrawBox(location, inputs_.queryExtent, Color::Blue(), 0.0f, DebugDepthGroup::World, 0.0f);
    if (projected_.HasValue()) {
        const Vec3d ground = projected_.Value() + lift_;
        out.DrawSphere(ground, ProjectedRadius, SphereSegments, Color::Green(), 0.0f,
                       DebugDepthGroup::World, 0.0f);
        DrawNavTestArrow(out, location, ground, ProjectedArrowHead, Color::Green(), QueryThickness);
    } else {
        DrawNavTestArrow(out, location, location - Vec3d(0.0, 0.0, inputs_.queryExtent.z),
                         ProjectedArrowHead, Color::Red(), QueryThickness);
    }

    if (wall_.HasValue()) {
        out.DrawLine(location, wall_.Value() + lift_, WallColor, DebugDepthGroup::World,
                     QueryThickness);
    }

    if (showDataReadyInRadius_ && dataReadyRadius_ > 0.0) {
        const Vec3d half(0.0, 0.0, ReadyCylinderHalf);
        out.DrawCylinder(location - half, location + half, static_cast<float>(dataReadyRadius_),
                         RoundSides, ReadyColor(readyInRadius_), 0.0f, DebugDepthGroup::World,
                         0.0f);
    }
}

void NavTestRun::DrawTargetQueries(LineBatcher& out) const noexcept {
    if (inputs_.target.IsNull()) {
        return;
    }

    const Vec3d& from = inputs_.location;
    const Vec3d& to = inputs_.targetLocation;
    if (showDataReadyToTarget_) {
        const Vec3d span = to - from;
        const double length = span.Length();
        const Quatd rotation = length > 0.0
                                   ? math::FindBetweenNormals(Vec3d(0.0, 0.0, 1.0), span / length)
                                   : Quatd::Identity();
        out.DrawCapsule((from + to) * 0.5, static_cast<float>(length * 0.5 + dataReadyRadius_),
                        static_cast<float>(dataReadyRadius_), rotation, ReadyColor(readyToTarget_),
                        0.0f, DebugDepthGroup::World, 0.0f);
    }

    if (!inputs_.showRaycastToTarget || inputs_.buildSerial == 0) {
        return;
    }

    if (raycastHit_.HasValue()) {
        out.DrawLine(from, to, Color::Red(), DebugDepthGroup::World, QueryThickness);
        out.DrawSphere(raycastHit_.Value(), RaycastHitRadius, SphereSegments, Color::Red(), 0.0f,
                       DebugDepthGroup::World, 0.0f);
        return;
    }

    out.DrawLine(from, to, raycastReachedTarget_ ? Color::Green() : OtherLayerColor,
                 DebugDepthGroup::World, QueryThickness);
}

void NavTestRun::DrawPath(LineBatcher& out) const noexcept {
    for (usize i = 1; i < path_.points.Size(); ++i) {
        DrawNavTestArrow(out, path_.points[i - 1].location + lift_,
                         path_.points[i].location + lift_, PathArrowHead, Color::Red(),
                         PathThickness);
    }
}

void NavTestRun::DrawStep(LineBatcher& out) const noexcept {
    for (const NavSearchNode& node : step_.nodes) {
        const Span<const Vec3d> corners = step_.VerticesOf(node);
        if (showSearchedPolygons_) {
            const Color fill = node.open ? OpenSetColor : ClosedSetColor;
            for (usize i = 2; i < corners.Size(); ++i) {
                out.DrawTriangle(corners[0] + lift_, corners[i - 1] + lift_, corners[i] + lift_,
                                 fill, DebugDepthGroup::World, 0.0f, LineBatcherNoBatchId);
            }
        }

        const bool faded = showChanges_ && !node.changed;
        Color color = showBestPath_ && node.bestPath ? Color::Red() : Color::Blue();
        color.a = faded ? UnchangedAlpha : color.a;
        const Vec3d at = node.position + lift_;
        if (node.parent >= 0) {
            out.DrawLine(at, step_.nodes[static_cast<usize>(node.parent)].position + lift_, color,
                         DebugDepthGroup::World, faded ? 0.0f : PathThickness);
        }

        if (node.link) {
            out.DrawBox(at, Vec3d(LinkBoxHalf, LinkBoxHalf, LinkBoxHalf), color, 0.0f,
                        DebugDepthGroup::World, 0.0f);
        }

        if (showChanges_ && node.changed) {
            out.DrawLine(at + Vec3d(0.0, 0.0, ChangeMarkBottom),
                         at + Vec3d(0.0, 0.0, ChangeMarkTop), Color::Green(),
                         DebugDepthGroup::World);
        }
    }
}

void NavTestRun::DrawText(World& world, NavigationWorldSubsystem& navigation,
                          DebugTextBatch& out) const noexcept {
    AddStatusText(out);
    if (!step_.nodes.IsEmpty()) {
        AddStepText(out);
        return;
    }

    // 다시 지은 navmesh면 다음 frame에 다시 찾는다. 옛 경로의 다각형은 뜻이 없다.
    if (path_.points.IsEmpty() || inputs_.agentIndex >= navigation.AgentCount()) {
        return;
    }

    const NavMesh& navMesh = navigation.AgentNavMesh(inputs_.agentIndex);
    if (navMesh.BuildSerial() != inputs_.buildSerial) {
        return;
    }

    NamePool* const names = world.Objects().Names();
    const NavAreaTable& areas = navMesh.Areas();
    for (usize i = 0; i < path_.points.Size(); ++i) {
        char buffer[NavTestTextBytes];
        FixedStringBuilder text(buffer);
        text.AppendFormat("{}", i);
        const Result<uint8> area = navMesh.PolyArea(path_.points[i].polyRef);
        if (area && names != nullptr && areas.IsDefined(area.Value()) &&
            !areas.Definition(area.Value()).name.IsNone()) {
            if (Result<NameLease> name = names->Acquire(areas.Definition(area.Value()).name)) {
                text.AppendFormat(" {}", name.Value().View());
            }
        }

        out.AddLabel(path_.points[i].location + lift_, text.View());
    }
}

void NavTestRun::AddStatusText(DebugTextBatch& out) const noexcept {
    if (status_ == NavTestStatus::Idle) {
        return;
    }

    char buffer[NavTestTextBytes];
    FixedStringBuilder text(buffer);
    text.Append(StatusText(status_));
    if (status_ == NavTestStatus::Path || status_ == NavTestStatus::PartialPath) {
        text.AppendFormat(": cost {:.2f}, {} steps, {:.1f} us", path_.cost, step_.stepCount,
                          static_cast<double>(pathNanoseconds_) / NanosecondsPerMicrosecond);
    }

    if (outOfNodes_) {
        text.Append(" (out of search nodes)");
    }

    const double top =
        static_cast<double>(math::Max(inputs_.agentHeight * 0.5f, inputs_.agentRadius));
    out.AddLabel(inputs_.location + Vec3d(0.0, 0.0, math::Max(top, 0.0) + StatusTextGap),
                 text.View(), Color::White(), DebugTextAnchor::BottomCenter);
}

void NavTestRun::AddStepText(DebugTextBatch& out) const noexcept {
    for (usize i = 0; i < step_.nodes.Size(); ++i) {
        const NavSearchNode& node = step_.nodes[i];
        char buffer[NavTestTextBytes];
        FixedStringBuilder text(buffer);
        text.AppendFormat("{:.2f}", ShownCost(node, costDisplay_));
        if (node.link) {
            text.Append(" [link]");
        }

        Color color = node.open ? Color::White() : ClosedTextColor;
        // 길을 그리지 않으면 가장 좋은 node를 글자로 가린다.
        if (!showBestPath_ && static_cast<int32>(i) == step_.best) {
            color = Color::Red();
        }

        color.a = showChanges_ && !node.changed ? UnchangedAlpha : color.a;
        out.AddLabel(node.position + lift_, text.View(), color);
    }
}

} // namespace rocks::navigation
