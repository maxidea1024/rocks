#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantPreviewDrawing.h"

#include "PlantValueLayer.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/RenderSimpleElements.h>

namespace rocks::plant {

namespace {

constexpr uint32 SeedColor = render::RenderSimpleColor(120, 220, 90);
constexpr uint32 BranchColor = render::RenderSimpleColor(240, 180, 60);
constexpr uint32 BoneColor = render::RenderSimpleColor(90, 190, 255);
constexpr uint32 MarkColor = render::RenderSimpleColor(255, 235, 40);
constexpr uint32 DirectionColor = render::RenderSimpleColor(235, 90, 235);
constexpr uint32 BoundsColor = render::RenderSimpleColor(230, 230, 230);

// 점과 가지와 본은 줄기 안에 있어 가려지므로 앞에 그린다.
Result<void> AddDot(const Vec3& position, uint32 color, float size,
                    editor::SceneViewElements& out) noexcept {
    return out.AddPoint(render::RenderDepthGroup::Foreground,
                        {.position = Vec3d(position), .color = color, .size = size});
}

// 선과, 선의 끝에 점을 그린다.
Result<void> AddJoint(const PlantPreviewLine& line, uint32 color,
                      editor::SceneViewElements& out) noexcept {
    constexpr float JointSize = 4.0f;
    if (auto added =
            out.AddLine(render::RenderDepthGroup::Foreground,
                        {.start = Vec3d(line.start), .end = Vec3d(line.end), .color = color});
        !added) {
        return added;
    }

    return AddDot(line.end, color, JointSize, out);
}

Result<void> AddFrontLine(const Vec3d& start, const Vec3d& end, uint32 color,
                          editor::SceneViewElements& out) noexcept {
    return out.AddLine(render::RenderDepthGroup::Foreground,
                       {.start = start, .end = end, .color = color});
}

// 축마다 원 하나씩, 세 원으로 구를 그린다.
Result<void> AddSphere(const Vec3d& center, double radius, uint32 color,
                       editor::SceneViewElements& out) noexcept {
    constexpr uint32 Sides = 16;
    const Vec3d axes[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    for (uint32 circle = 0; circle < 3; ++circle) {
        const Vec3d& along = axes[circle];
        const Vec3d& across = axes[(circle + 1) % 3];
        Vec3d from = center + along * radius;
        for (uint32 side = 1; side <= Sides; ++side) {
            const double angle = math::TwoPi<double> * side / Sides;
            const Vec3d to =
                center + along * (radius * math::Cos(angle)) + across * (radius * math::Sin(angle));
            if (auto added = AddFrontLine(from, to, color, out); !added) {
                return added;
            }

            from = to;
        }
    }

    return Result<void>::Success();
}

Result<void> AddEdge(const Vec3d& start, const Vec3d& end,
                     editor::SceneViewElements& out) noexcept {
    return out.AddLine(render::RenderDepthGroup::World,
                       {.start = start, .end = end, .color = BoundsColor});
}

// start에서 along으로 length(cm)까지 긋고 눈금을 across로 낸다. 다섯째 눈금은 길다.
Result<void> AddScale(const Vec3d& start, const Vec3d& along, const Vec3d& across, double length,
                      double step, editor::SceneViewElements& out) noexcept {
    if (auto added = AddEdge(start, start + along * length, out); !added) {
        return added;
    }

    const auto marks = static_cast<uint32>(length / step + 0.5);
    for (uint32 mark = 0; mark <= marks; ++mark) {
        const Vec3d at = start + along * (static_cast<double>(mark) * step);
        const double size = step * (mark % 5 == 0 ? 0.5 : 0.25);
        if (auto added = AddEdge(at, at + across * size, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 눈금으로 나누어떨어지게 올린다.
double RoundedUp(double length, double step) noexcept {
    return math::Max(math::Ceil(length / step), 1.0) * step;
}

} // namespace

Result<void> DrawPlantSeeds(Span<const Vec3> seeds, editor::SceneViewElements& out) noexcept {
    constexpr float SeedSize = 8.0f;
    for (const Vec3& seed : seeds) {
        if (auto added = AddDot(seed, SeedColor, SeedSize, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> DrawPlantBranches(const PlantBranchDrawing& drawing,
                               editor::SceneViewElements& out) noexcept {
    const auto value = static_cast<usize>(drawing.value);
    const bool isColored = drawing.value != PlantPreviewValue::None;
    for (usize index = 0; index < drawing.lines.Size(); ++index) {
        uint32 color = BranchColor;
        if (isColored) {
            color = PlantValueColor(drawing.range.ShareOf(drawing.values[index].amounts[value]));
        }

        if (auto added = AddJoint(drawing.lines[index], color, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> DrawPlantValueSpheres(Span<const PlantPickedPoint> points,
                                   const PlantValueFrame& frame,
                                   editor::SceneViewElements& out) noexcept {
    constexpr float HeightShare = 0.01f;
    const auto value = static_cast<usize>(frame.value);
    for (const PlantPickedPoint& point : points) {
        const float amount = frame.values[point.line].amounts[value];
        const float share = frame.range.ShareOf(amount);
        const float radius =
            frame.value == PlantPreviewValue::Radius ? amount : share * frame.height * HeightShare;
        if (!(radius > 0.0f)) {
            continue;
        }

        if (auto added = AddSphere(Vec3d(frame.lines[point.line].end), static_cast<double>(radius),
                                   PlantValueColor(share), out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> DrawPlantDirections(Span<const PlantPickedPoint> points, const PlantValueFrame& frame,
                                 PlantPreviewDirection direction,
                                 editor::SceneViewElements& out) noexcept {
    constexpr double HeightShare = 0.02;
    constexpr double TipShare = 0.25;
    const double length = static_cast<double>(frame.height) * HeightShare;
    for (const PlantPickedPoint& point : points) {
        // 방향이 없으면 0이다.
        const Vec3d axis = Vec3d(frame.directions[point.line].axes[static_cast<usize>(direction)])
                               .NormalizedOr(Vec3d());
        if (!(length > 0.0) || axis == Vec3d()) {
            continue;
        }

        const Vec3d start(frame.lines[point.line].end);
        const Vec3d tip = start + axis * length;
        // 축과 나란하지 않은 쪽으로 화살촉을 벌린다.
        const Vec3d other = math::Abs(axis.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
        const Vec3d side = Cross(axis, other);
        const Vec3d across = side * (length * TipShare * 0.5 / side.Length());
        const Vec3d back = tip - axis * (length * TipShare);
        for (const Vec3d& end : {start, back + across, back - across}) {
            if (auto added = AddFrontLine(tip, end, DirectionColor, out); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> DrawPlantBones(Span<const PlantPreviewLine> bones,
                            editor::SceneViewElements& out) noexcept {
    for (const PlantPreviewLine& bone : bones) {
        if (auto added = AddJoint(bone, BoneColor, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> DrawPlantMarks(Span<const PlantTableMark> marks,
                            editor::SceneViewElements& out) noexcept {
    constexpr float MarkSize = 9.0f;
    constexpr float MarkThickness = 3.0f;
    for (const PlantTableMark& mark : marks) {
        if (mark.start != mark.end) {
            if (auto added =
                    out.AddLine(render::RenderDepthGroup::Foreground, {.start = Vec3d(mark.start),
                                                                       .end = Vec3d(mark.end),
                                                                       .color = MarkColor,
                                                                       .thickness = MarkThickness});
                !added) {
                return added;
            }

            continue;
        }

        if (auto added = AddDot(mark.end, MarkColor, MarkSize, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> DrawPlantBounds(const Box<double>& plant, editor::SceneViewElements& out) noexcept {
    const auto corner = [&plant](uint32 index) noexcept {
        return Vec3d((index & 1) != 0 ? plant.max.x : plant.min.x,
                     (index & 2) != 0 ? plant.max.y : plant.min.y,
                     (index & 4) != 0 ? plant.max.z : plant.min.z);
    };
    for (uint32 from = 0; from < 8; ++from) {
        for (uint32 axis = 1; axis < 8; axis <<= 1) {
            if ((from & axis) != 0) {
                continue;
            }

            if (auto added = AddEdge(corner(from), corner(from | axis), out); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

double PlantRulerStep(const Box<double>& plant) noexcept {
    constexpr double MaxMarks = 40.0;
    constexpr double Largest = 1000.0;
    const double longest = math::Max(plant.max.z, plant.max.y - plant.min.y);
    double step = 1.0;
    while (step < Largest && longest > step * MaxMarks) {
        step *= 10.0;
    }

    return step;
}

Result<void> DrawPlantRuler(const Box<double>& plant, editor::SceneViewElements& out) noexcept {
    const double step = PlantRulerStep(plant);
    const Vec3d corner((plant.min.x + plant.max.x) * 0.5, plant.max.y + step, 0.0);
    if (auto added = AddScale(corner, Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 1.0, 0.0),
                              RoundedUp(plant.max.z, step), step, out);
        !added) {
        return added;
    }

    // 폭은 앞쪽 바닥에서 잰다.
    const Vec3d front(plant.max.x + step, plant.min.y, 0.0);
    return AddScale(front, Vec3d(0.0, 1.0, 0.0), Vec3d(1.0, 0.0, 0.0),
                    RoundedUp(plant.max.y - plant.min.y, step), step, out);
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
