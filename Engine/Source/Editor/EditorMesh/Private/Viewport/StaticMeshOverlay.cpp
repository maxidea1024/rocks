#include "StaticMeshOverlay.h"

#include "../EditorMeshLog.h"
#include "../MeshStagedSettings.h"
#include "StaticMeshViewTexts.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <SkeletonView/ViewportDigits.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace static_mesh_overlay_file {

namespace {

// UE StaticMeshEditorViewportClient.cpp DrawCanvas의 글이다.
constexpr TextLiteral LodText = Loc("StaticMeshEditor.Stats.Lod", "LOD: {Lod}");
constexpr TextLiteral BelowMinimumText =
    Loc("StaticMeshEditor.Stats.BelowMinimum", "Selected LOD is below the minimum of {Lod}");
constexpr TextLiteral ScreenSizeText =
    Loc("StaticMeshEditor.Stats.ScreenSize", "Current Screen Size: {Size}");
constexpr TextLiteral TrianglesText = Loc("StaticMeshEditor.Stats.Triangles", "Triangles: {Count}");
constexpr TextLiteral VerticesText = Loc("StaticMeshEditor.Stats.Vertices", "Vertices: {Count}");
constexpr TextLiteral PolyteEnabledText =
    Loc("StaticMeshEditor.Stats.PolyteEnabled", "Polyte Enabled");
constexpr TextLiteral PositionPrecisionText =
    Loc("StaticMeshEditor.Stats.PositionPrecision", "Position Precision: {Value}");
constexpr TextLiteral NormalPrecisionText =
    Loc("StaticMeshEditor.Stats.NormalPrecision", "Normal Precision: {Count} bits");
constexpr TextLiteral GpuMemoryText =
    Loc("StaticMeshEditor.Stats.GpuMemory",
        "GPU Memory: Always allocated {Root} MB. Streaming {Streaming} MB. Total {Total} MB.");
constexpr TextLiteral PolyteTrianglesText =
    Loc("StaticMeshEditor.Stats.PolyteTriangles", "Polyte Triangles: {Count}");
constexpr TextLiteral PolyteClustersText =
    Loc("StaticMeshEditor.Stats.PolyteClusters", "Polyte Clusters: {Count}");
constexpr TextLiteral PolyteVoxelsText =
    Loc("StaticMeshEditor.Stats.PolyteVoxels",
        "Polyte Voxels: {Voxels} in {Bricks} bricks and {Clusters} clusters");
constexpr TextLiteral FallbackTrianglesText =
    Loc("StaticMeshEditor.Stats.FallbackTriangles", "Fallback Triangles: {Count}");
constexpr TextLiteral FallbackVerticesText =
    Loc("StaticMeshEditor.Stats.FallbackVertices", "Fallback Vertices: {Count}");
constexpr TextLiteral UvChannelsText =
    Loc("StaticMeshEditor.Stats.UvChannels", "UV Channels: {Count}");
constexpr TextLiteral ApproxSizeText =
    Loc("StaticMeshEditor.Stats.ApproxSize", "Approx Size: {X}x{Y}x{Z}");
constexpr TextLiteral PrimitivesText =
    Loc("StaticMeshEditor.Stats.Primitives", "Num Collision Primitives: {Count}");
constexpr TextLiteral SectionsHiddenText =
    Loc("StaticMeshEditor.Stats.SectionsHidden", "Mesh Sections Hidden");
constexpr TextLiteral SkippedText =
    Loc("StaticMeshEditor.Stats.Skipped", "Too many elements to draw: {View}");
constexpr TextLiteral UvTitleText =
    Loc("StaticMeshEditor.Stats.UvTitle", "Showing UV channel {Channel} for LOD {Lod}");
// 라이트맵이 읽는 채널의 잘못된 texel이다(Docs/Design/Ignis 14.19.7절 — UE에는 없다).
constexpr TextLiteral OverlappingTexelsText =
    Loc("StaticMeshEditor.Stats.OverlappingTexels",
        "Overlapping lightmap texels: {Count} of {Size}x{Size}");
constexpr TextLiteral CrowdedTexelsText =
    Loc("StaticMeshEditor.Stats.CrowdedTexels",
        "Lightmap texels without enough padding: {Count} of {Size}x{Size}");

constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor Shadow{0.0f, 0.0f, 0.0f, 1.0f};
constexpr Vec2 ShadowOffset{1.0f, 1.0f};

// 글과 viewport 가장자리 사이, UV 상자 둘레의 틈이다.
constexpr float Margin = 6.0f;
constexpr float LineGap = 2.0f;
constexpr float UvMargin = 5.0f;

constexpr double BytesPerMegabyte = 1024.0 * 1024.0;

ui::AffineTransform2D At(Vec2 place) noexcept {
    return {1, 0, 0, 1, place.x, place.y};
}

} // namespace

} // namespace static_mesh_overlay_file

using namespace static_mesh_overlay_file;

StaticMeshOverlay::StaticMeshOverlay(Allocator& allocator,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), lineTexts_(allocator),
      lineLabels_(allocator) {
    SetVisibility(ui::Visibility::HitTestInvisible);
    SetClipToBounds(true);
}

void StaticMeshOverlay::SetStats(const Optional<StaticMeshStats>& stats) noexcept {
    if (stats == stats_) {
        return;
    }

    stats_ = stats;
    lineTexts_.Clear();
    if (stats.HasValue()) {
        if (auto built = BuildLines(stats.Value()); !built) {
            Log::Warning(LogEditorMesh, "The mesh statistics could not be shown ({Error})",
                         ErrorCodeName(built.Error()));
        }
    }

    for (usize index = 0; index < lineLabels_.Size(); ++index) {
        lineLabels_[index]->SetVisibility(index < lineTexts_.Size()
                                              ? ui::Visibility::HitTestInvisible
                                              : ui::Visibility::Collapsed);
    }

    InvalidateLayout();
}

Result<void> StaticMeshOverlay::BuildDetailLines(const StaticMeshStats& stats) noexcept {
    if (!stats.polyte.HasValue()) {
        const bool below = stats.violatedMinimumLod.HasValue();
        Result<void> added = AddLine(LodText.Format({{"Lod", stats.lod}}), below);
        return added && below
                   ? AddLine(BelowMinimumText.Format({{"Lod", stats.violatedMinimumLod.Value()}}),
                             true)
                   : Move(added);
    }

    const MeshDrawPolyte& polyte = stats.polyte.Value();
    const auto megabytes = [this](uint64 bytes) noexcept {
        return ViewportDigits(allocator_, static_cast<double>(bytes) / BytesPerMegabyte);
    };
    Result<void> added = AddLine(Text(PolyteEnabledText), false);
    if (added) {
        added = AddLine(PositionPrecisionText.Format(
                            {{"Value", PolytePositionPrecisionText(polyte.positionPrecision)}}),
                        false);
    }

    if (added) {
        added = AddLine(NormalPrecisionText.Format({{"Count", polyte.normalBits}}), false);
    }

    return added ? AddLine(GpuMemoryText.Format(
                               {{"Root", megabytes(polyte.residentBytes)},
                                {"Streaming", megabytes(polyte.streamedBytes)},
                                {"Total", megabytes(polyte.residentBytes + polyte.streamedBytes)}}),
                           false)
                 : Move(added);
}

Result<void> StaticMeshOverlay::BuildCountLines(const StaticMeshStats& stats) noexcept {
    const bool polyte = stats.polyte.HasValue();
    Result<void> added = Result<void>::Success();
    if (polyte) {
        const MeshDrawPolyte& counts = stats.polyte.Value();
        added = AddLine(PolyteTrianglesText.Format({{"Count", counts.triangleCount}}), false);
        if (added) {
            added = AddLine(PolyteClustersText.Format({{"Count", counts.clusterCount}}), false);
        }

        if (added && counts.voxelClusterCount != 0) {
            added = AddLine(PolyteVoxelsText.Format({{"Voxels", counts.voxelCount},
                                                     {"Bricks", counts.brickCount},
                                                     {"Clusters", counts.voxelClusterCount}}),
                            false);
        }
    }

    if (added) {
        const TextLiteral& triangles = polyte ? FallbackTrianglesText : TrianglesText;
        added = AddLine(triangles.Format({{"Count", stats.triangleCount}}), false);
    }

    const TextLiteral& vertices = polyte ? FallbackVerticesText : VerticesText;
    return added ? AddLine(vertices.Format({{"Count", stats.vertexCount}}), false) : Move(added);
}

Result<void> StaticMeshOverlay::BuildLines(const StaticMeshStats& stats) noexcept {
    Result<void> added = BuildDetailLines(stats);
    if (added) {
        added = AddLine(
            ScreenSizeText.Format({{"Size", ViewportDigits(allocator_, stats.screenSize)}}), false);
    }

    if (added) {
        added = BuildCountLines(stats);
    }

    if (added) {
        added = AddLine(UvChannelsText.Format({{"Count", stats.uvChannels}}), false);
    }

    if (added) {
        added = AddLine(
            ApproxSizeText.Format({{"X", stats.size.x}, {"Y", stats.size.y}, {"Z", stats.size.z}}),
            false);
    }

    if (added) {
        added = AddLine(PrimitivesText.Format({{"Count", stats.collisionPrimitives}}), false);
    }

    if (added && stats.sectionsHidden) {
        added = AddLine(Text(SectionsHiddenText), false);
    }

    for (uint32 layer = 0; layer < StaticMeshLayerCount; ++layer) {
        if (added && (stats.skippedLayers & (1u << layer)) != 0) {
            const Text name = StaticMeshLayerName(static_cast<StaticMeshLayer>(layer));
            added = AddLine(SkippedText.Format({{"View", name}}), true);
        }
    }

    return added && stats.uvChannel.HasValue() ? BuildUvLines(stats) : Move(added);
}

Result<void> StaticMeshOverlay::BuildUvLines(const StaticMeshStats& stats) noexcept {
    Result<void> added = AddLine(
        UvTitleText.Format({{"Channel", stats.uvChannel.Value()}, {"Lod", stats.lod}}), false);
    if (added && stats.overlappingTexels != 0) {
        added = AddLine(OverlappingTexelsText.Format({{"Count", stats.overlappingTexels},
                                                      {"Size", stats.lightmapResolution}}),
                        true);
    }

    return added && stats.crowdedTexels != 0
               ? AddLine(CrowdedTexelsText.Format(
                             {{"Count", stats.crowdedTexels}, {"Size", stats.lightmapResolution}}),
                         true)
               : Move(added);
}

Result<void> StaticMeshOverlay::AddLine(Text&& text, bool warning) noexcept {
    auto label = BindLabel(lineTexts_.Size(), text);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetColor(warning ? ui::ColorRef::FromTheme(ui::ThemeSlot::Warning)
                                    : ui::ColorRef::Specified(White));
    return lineTexts_.TryPushBack(Move(text));
}

Result<ui::TextLabel*> StaticMeshOverlay::BindLabel(usize index, const Text& text) noexcept {
    using LabelResult = Result<ui::TextLabel*>;
    if (index < lineLabels_.Size()) {
        auto bound = ui::BindPlainLabel(*lineLabels_[index], shaper_, text, ui::NormalFontSize);
        return bound ? LabelResult::Success(lineLabels_[index].Get())
                     : LabelResult::Failure(bound.Error());
    }

    auto made = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
    if (!made) {
        return LabelResult::Failure(made.Error());
    }

    SharedPtr<ui::TextLabel> label = Move(made.Value());
    Result<void> ready = label->SetParagraphStyle({}, ShadowOffset, Shadow);
    if (ready) {
        ready = lineLabels_.TryReserve(lineLabels_.Size() + 1);
    }

    if (ready) {
        ready = TryAddChild(label);
    }

    if (ready) {
        ready = lineLabels_.TryPushBack(label);
    }

    return ready ? LabelResult::Success(label.Get()) : LabelResult::Failure(ready.Error());
}

void StaticMeshOverlay::SetSockets(Span<const ViewportNameLabel> sockets, NamePool& names,
                                   float dpiScale) noexcept {
    if (!sockets_ && !sockets.IsEmpty()) {
        auto made = SharedPtr<ViewportNameLabels>::TryMake(allocator_, allocator_, shaper_,
                                                           StaticMeshSocketNameColor);
        const Result<void> added =
            made ? TryAddChild(made.Value()) : Result<void>::Failure(made.Error());
        if (!added) {
            // 그릴 때마다 다시 해 보므로 처음만 알린다.
            if (!socketsFailed_) {
                Log::Warning(LogEditorMesh, "The socket names could not be shown ({Error})",
                             ErrorCodeName(added.Error()));
            }

            socketsFailed_ = true;
            return;
        }

        sockets_ = Move(made.Value());
        InvalidateArrangement();
    }

    if (sockets_) {
        sockets_->SetLabels(sockets, names, dpiScale);
    }
}

bool StaticMeshOverlay::SetUvEdges(Array<StaticMeshUvEdge>&& edges,
                                   Array<StaticMeshUvEdge>&& selected, bool shown) noexcept {
    if (shown && !uvBox_) {
        auto made = SharedPtr<StaticMeshUvBox>::TryMake(allocator_, allocator_);
        const Result<void> added =
            made ? TryAddChild(made.Value()) : Result<void>::Failure(made.Error());
        if (!added) {
            Log::Warning(LogEditorMesh, "The UV channel could not be shown ({Error})",
                         ErrorCodeName(added.Error()));
            shown = false;
        } else {
            uvBox_ = Move(made.Value());
        }
    }

    uvShown_ = shown;
    if (uvBox_) {
        uvBox_->SetEdges(Move(edges), Move(selected));
        uvBox_->SetVisibility(shown ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    }

    InvalidateArrangement();
    return shown;
}

void StaticMeshOverlay::SetSelectedUvEdges(Array<StaticMeshUvEdge>&& selected) noexcept {
    if (uvBox_) {
        uvBox_->SetSelected(Move(selected));
    }
}

bool StaticMeshOverlay::SetUvMarks(Array<LightmapUvMark>&& marks) noexcept {
    if (uvBox_) {
        uvBox_->SetMarks(Move(marks));
    }

    return static_cast<bool>(uvBox_);
}

void StaticMeshOverlay::ShowUvMarks(bool shown) noexcept {
    if (uvBox_) {
        uvBox_->ShowMarks(shown);
    }
}

void StaticMeshOverlay::ClearAll() noexcept {
    SetStats({});
    if (sockets_) {
        sockets_->ClearLabels();
    }

    if (uvShown_) {
        (void)SetUvEdges(Array<StaticMeshUvEdge>(allocator_), Array<StaticMeshUvEdge>(allocator_),
                         false);
    }
}

Vec2 StaticMeshOverlay::ComputeDesiredSize(float) const noexcept {
    // 부모가 viewport와 같은 크기로 놓는다.
    return {};
}

Result<void> StaticMeshOverlay::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    float top = Margin;
    for (usize index = 0; index < lineTexts_.Size(); ++index) {
        ui::TextLabel& label = *lineLabels_[index];
        const Vec2 size = label.GetDesiredSize();
        if (auto placed =
                label.ArrangeIfNeeded(geometry.MakeChild(size, At({Margin, top}), {}, {}));
            !placed) {
            return placed;
        }

        top += size.y + LineGap;
    }

    if (sockets_) {
        if (auto placed =
                sockets_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, At({}), {}, {}));
            !placed) {
            return placed;
        }
    }

    uvOrigin_ = {Margin, top + UvMargin};
    const float wide = geometry.size.x - uvOrigin_.x;
    const float high = geometry.size.y - uvOrigin_.y;
    const float size = (wide < high ? wide : high) - UvMargin;
    uvSize_ = uvShown_ && size > 0.0f ? size : 0.0f;
    if (!uvShown_) {
        return Result<void>::Success();
    }

    const Vec2 border{StaticMeshUvBox::Border, StaticMeshUvBox::Border};
    return uvBox_->ArrangeIfNeeded(
        geometry.MakeChild(Vec2(uvSize_, uvSize_) + border * 2.0f, At(uvOrigin_ - border), {}, {}));
}

} // namespace rocks::editor
