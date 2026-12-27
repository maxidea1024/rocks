#include "NavLinkDefinitionDraw.h"

#include "NavDebugColors.h"
#include "NavValidation.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavLink.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <Navigation/NavLinkSourceComponent.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationSettings.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// link 정의 그리기다(Docs/Design/Navigation 10.5절). 색·굵기·모양은 UE
// NavLinkRenderingComponent.cpp의 값과 식이다.
namespace rocks::navigation {

namespace {

constexpr Color LinkSnapColor(150, 160, 150, 48);
constexpr float LinkDefinitionThickness = 3.5f;
constexpr int LinkSnapSides = 10;
// 호의 조각 하나의 길이(cm)와 조각 수의 범위다. 긴 link도 선이 끝없이 늘지 않는다.
constexpr double LinkArcSegmentLength = 25.0;
constexpr int LinkArcMinSegments = 8;
constexpr int LinkArcMaxSegments = 64;

int LinkArcSegmentCount(double length) noexcept {
    const double wanted =
        math::Clamp(length / LinkArcSegmentLength, static_cast<double>(LinkArcMinSegments),
                    static_cast<double>(LinkArcMaxSegments));
    return static_cast<int>(wanted);
}

// 컴포넌트 하나의 link를 그린다.
class LinkDefinitionPainter {
public:
    LinkDefinitionPainter(const NavAreaTable& areas, Span<const NavAgentConfig> agents,
                          const Transform& toWorld, LineBatcher& out) noexcept
        : areas_(areas), agents_(agents), toWorld_(toWorld), out_(out) {
    }

    void Draw(const NavLink& link) noexcept {
        const Vec3d left = toWorld_.TransformPoint(link.left);
        const Vec3d right = toWorld_.TransformPoint(link.right);
        if (!IsFiniteVector(left) || !IsFiniteVector(right) || !AnyAgentSupports(link)) {
            return;
        }

        const int area = link.area.IsNone() ? -1 : areas_.Find(link.area);
        const Color color = areas_.DrawColor(area < 0 ? NavAreaDefault : static_cast<usize>(area));
        DrawArc(left, right, color);
        const Vec3d lift(0.0, 0.0, (right - left).Length() * NavLinkArrowLift);
        if (link.direction != NavLinkDirection::RightToLeft) {
            DrawArrowHead(right, left + lift, color);
        }

        if (link.direction != NavLinkDirection::LeftToRight) {
            DrawArrowHead(left, right + lift, color);
        }

        DrawSnapRanges(link, left, right);
    }

private:
    bool Supports(const NavLink& link, usize agent) const noexcept {
        return agent < NavMaxSupportedAgents && (link.supportedAgents & (1u << agent)) != 0;
    }

    bool AnyAgentSupports(const NavLink& link) const noexcept {
        for (usize agent = 0; agent < agents_.Size(); ++agent) {
            if (Supports(link, agent)) {
                return true;
            }
        }

        return false;
    }

    void DrawArc(const Vec3d& start, const Vec3d& end, Color color) noexcept {
        const int segments = LinkArcSegmentCount((end - start).Length());
        Vec3d previous = start;
        for (int i = 1; i <= segments; ++i) {
            const Vec3d point =
                NavLinkArcPoint(start, end, static_cast<double>(i) / static_cast<double>(segments));
            Line(previous, point, color);
            previous = point;
        }
    }

    void DrawArrowHead(const Vec3d& tip, const Vec3d& from, Color color) noexcept {
        const NavLinkArrowHead head = NavLinkArrowHeadAt(tip, from);
        Line(tip, head.left, color);
        Line(tip, head.right, color);
    }

    // 두 끝이 navmesh에 붙을 범위다. 높이는 agent마다 다르므로 서로 다른 높이마다 그린다.
    void DrawSnapRanges(const NavLink& link, const Vec3d& left, const Vec3d& right) noexcept {
        if (!math::IsFinite(link.snapRadius) || link.snapRadius <= 0.0) {
            return;
        }

        for (usize agent = 0; agent < agents_.Size(); ++agent) {
            const float height = agents_[agent].agent.maxStepHeight;
            if (!Supports(link, agent) || height <= 0.0f || HeightDrawnBefore(link, agent)) {
                continue;
            }

            DrawSnapCylinder(left, link.snapRadius, static_cast<double>(height));
            DrawSnapCylinder(right, link.snapRadius, static_cast<double>(height));
        }
    }

    // 앞의 agent가 같은 높이를 이미 그렸는지다.
    bool HeightDrawnBefore(const NavLink& link, usize agent) const noexcept {
        for (usize i = 0; i < agent; ++i) {
            if (Supports(link, i) &&
                agents_[i].agent.maxStepHeight == agents_[agent].agent.maxStepHeight) {
                return true;
            }
        }

        return false;
    }

    // center의 위아래로 halfHeight인 속이 찬 원기둥이다.
    void DrawSnapCylinder(const Vec3d& center, double radius, double halfHeight) noexcept {
        Vec3d vertices[LinkSnapSides * 2];
        int32 indices[(LinkSnapSides * 2 + (LinkSnapSides - 2) * 2) * 3];
        usize used = 0;
        const auto triangle = [&](int a, int b, int c) noexcept {
            indices[used++] = a;
            indices[used++] = b;
            indices[used++] = c;
        };
        for (int i = 0; i < LinkSnapSides; ++i) {
            const double angle = math::TwoPi<double> * i / LinkSnapSides;
            const Vec3d rim =
                center + Vec3d(math::Cos(angle) * radius, math::Sin(angle) * radius, 0.0);
            vertices[i] = rim - Vec3d(0.0, 0.0, halfHeight);
            vertices[i + LinkSnapSides] = rim + Vec3d(0.0, 0.0, halfHeight);
            const int next = (i + 1) % LinkSnapSides;
            triangle(i, next, i + LinkSnapSides);
            triangle(next, next + LinkSnapSides, i + LinkSnapSides);
        }

        for (int i = 1; i < LinkSnapSides - 1; ++i) {
            triangle(0, i + 1, i);
            triangle(LinkSnapSides, LinkSnapSides + i, LinkSnapSides + i + 1);
        }

        out_.DrawMesh(Span<const Vec3d>(vertices), Span<const int32>(indices), LinkSnapColor,
                      DebugDepthGroup::World);
    }

    void Line(const Vec3d& start, const Vec3d& end, Color color) noexcept {
        out_.DrawLine(start, end, color, DebugDepthGroup::World, LinkDefinitionThickness);
    }

    const NavAreaTable& areas_;
    const Span<const NavAgentConfig> agents_;
    const Transform toWorld_;
    LineBatcher& out_;
};

} // namespace

Result<void> DrawSelectedLinkDefinitions(World& world, const NavAreaTable& areas,
                                         Span<const NavAgentConfig> agents,
                                         LineBatcher& out) noexcept {
    const auto* const scene =
        world.Kind() == WorldKind::Editor ? world.GetSubsystem<RenderSceneSubsystem>() : nullptr;
    if (scene == nullptr) {
        return Result<void>::Success();
    }

    Array<NavLink> links(NavigationAllocator());
    ErrorCode error = ErrorCode::None;
    scene->ForEachEditorSelection([&](ObjectHandle component, EditorSelectionMark) noexcept {
        // link를 내지 않는 컴포넌트와 사라진 컴포넌트는 With가 실패한다.
        (void)world.With<NavLinkSourceComponent>(
            component, [&](const NavLinkSourceComponent& source) noexcept {
#if ROCKS_WITH_EDITOR_DATA
                // 고른 채로 숨긴 Actor다(UE IsShown).
                if (world.IsActorTemporarilyHiddenInEditor(source.GetOwner())) {
                    return;
                }

#endif
                links.Clear();
                if (Result<void> listed = source.AppendNavigationLinks(links); !listed) {
                    error = listed.Error();
                    return;
                }

                const Transform toWorld(source.WorldQuaternion(), source.WorldLocation(),
                                        source.WorldScale3D());
                LinkDefinitionPainter painter(areas, agents, toWorld, out);
                for (const NavLink& link : links) {
                    painter.Draw(link);
                }
            });
    });
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks::navigation
