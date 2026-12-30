#include "DrawReport.h"

#include <Core/Math/VectorUtility.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/LineBatcher.h>

// 보고서를 디버그 글자와 선의 목록으로 옮긴다(Docs/Design/GameplayDebugger 3.1절).
namespace rocks::detail {

namespace {

constexpr int32 RoundSides = 16;
constexpr int32 CircleSides = 32;
// 약 15도다(라디안).
constexpr float ConeAngle = 0.25f;
constexpr float Thickness = 1.0f;
constexpr float OneFrame = 0.0f;
constexpr DebugDepthGroup Depth = DebugDepthGroup::World;

void DrawCircle(const GameplayDebuggerShape& shape, LineBatcher& out) noexcept {
    Vec3d x;
    Vec3d y;
    math::FindBestAxisVectors(shape.extent.NormalizedOr(Vec3d(0.0, 0.0, 1.0)), x, y);
    out.DrawCircle(shape.location, x, y, shape.color, shape.radius, CircleSides, Depth);
}

void DrawPolygon(Span<const Vec3d> vertices, Color color, LineBatcher& out) noexcept {
    for (usize index = 2; index < vertices.Size(); ++index) {
        out.DrawTriangle(vertices[0], vertices[index - 1], vertices[index], color, Depth, OneFrame,
                         LineBatcherNoBatchId);
    }
}

void DrawShape(const GameplayDebuggerReport& report, const GameplayDebuggerShape& shape,
               LineBatcher& out) noexcept {
    const Vec3d& location = shape.location;
    switch (shape.kind) {
    case GameplayDebuggerShapeKind::Point:
        // UE는 선 512개의 구다. 점은 한꺼번에 수천 개도 나오므로 삼각형 20개로 채운다.
        out.DrawSolidSphere(location, shape.radius, shape.color, Depth, OneFrame);
        break;

    case GameplayDebuggerShapeKind::Segment:
        out.DrawLine(location, shape.extent, shape.color, Depth, Thickness, OneFrame);
        break;

    case GameplayDebuggerShapeKind::Arrow:
        out.DrawDirectionalArrow(location, shape.extent, shape.radius, shape.color, OneFrame, Depth,
                                 Thickness);
        break;

    case GameplayDebuggerShapeKind::Box:
        out.DrawBox(location, shape.extent, shape.rotation, shape.color, OneFrame, Depth,
                    Thickness);
        break;

    case GameplayDebuggerShapeKind::Cylinder:
        out.DrawCylinder(location - shape.extent, location + shape.extent, shape.radius, RoundSides,
                         shape.color, OneFrame, Depth, Thickness);
        break;

    case GameplayDebuggerShapeKind::Capsule:
        out.DrawCapsule(location, static_cast<float>(shape.extent.z), shape.radius, shape.rotation,
                        shape.color, OneFrame, Depth, Thickness);
        break;

    case GameplayDebuggerShapeKind::Cone:
        out.DrawCone(location, shape.extent, shape.radius, ConeAngle, ConeAngle, RoundSides,
                     shape.color, OneFrame, Depth, Thickness);
        break;

    case GameplayDebuggerShapeKind::Circle:
        DrawCircle(shape, out);
        break;

    case GameplayDebuggerShapeKind::Polygon:
        DrawPolygon(report.VerticesOf(shape), shape.color, out);
        break;
    }
}

void AppendLine(const DebugTextBatch& texts, const DebugTextLine& line,
                DebugTextBatch& out) noexcept {
    out.BeginLine();
    if (line.background.a != 0) {
        out.SetLineBackground(line.background);
    }

    for (const DebugTextRun& run : texts.RunsOf(line)) {
        if (run.x < 0.0f) {
            out.AddRun(texts.TextOf(run), run.color);
        } else {
            out.AddRunAt(run.x, texts.TextOf(run), run.color);
        }
    }

    for (const DebugTextBar& bar : texts.BarsOf(line)) {
        out.AddLineBar(bar.x, bar.width, bar.fraction, bar.color);
    }
}

} // namespace

void DrawShapes(const GameplayDebuggerReport& report, LineBatcher& out) noexcept {
    for (const GameplayDebuggerShape& shape : report.Shapes()) {
        DrawShape(report, shape, out);
    }
}

void AppendTexts(const DebugTextBatch& texts, DebugTextBatch& out) noexcept {
    for (const DebugTextLabel& label : texts.Labels()) {
        out.AddLabel(label.location, texts.TextOf(label), label.color, label.anchor);
    }

    const Span<const DebugTextColumn> columns = texts.Columns();
    out.BeginColumns(0.0f);
    bool inColumn = false;
    usize next = 0;
    const auto continuesGroup = [&]() noexcept {
        return inColumn && next > 0 && next < columns.Size() &&
               columns[next].group == columns[next - 1].group;
    };
    // 줄이 없는 단도 옮긴다. 옆 단의 폭이 달라지기 때문이다.
    const auto finishGroup = [&]() noexcept {
        for (; continuesGroup(); ++next) {
            out.BeginColumn(columns[next].x);
        }
    };
    for (const DebugTextLine& line : texts.Lines()) {
        if (line.column == DebugTextNoColumn) {
            if (inColumn) {
                finishGroup();
                out.BeginColumns(0.0f);
                inColumn = false;
            }
        } else {
            for (; next <= line.column; ++next) {
                if (continuesGroup()) {
                    out.BeginColumn(columns[next].x);
                } else {
                    out.BeginColumns(columns[next].x);
                }

                inColumn = true;
            }
        }

        AppendLine(texts, line, out);
    }

    finishGroup();
    out.EndColumns();
}

} // namespace rocks::detail
