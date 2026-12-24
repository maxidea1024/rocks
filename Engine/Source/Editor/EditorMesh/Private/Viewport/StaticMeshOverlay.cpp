#include "StaticMeshOverlay.h"

#include "../EditorMeshLog.h"
#include "StaticMeshViewTexts.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CultureRules.h>
#include <Localization/Loc.h>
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

constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor Shadow{0.0f, 0.0f, 0.0f, 1.0f};
constexpr Vec2 ShadowOffset{1.0f, 1.0f};

// 글과 viewport 가장자리 사이, UV 상자 둘레의 틈이다.
constexpr float Margin = 6.0f;
constexpr float LineGap = 2.0f;
constexpr float UvMargin = 5.0f;

ui::AffineTransform2D At(Vec2 place) noexcept {
    return {1, 0, 0, 1, place.x, place.y};
}

} // namespace

} // namespace static_mesh_overlay_file

using namespace static_mesh_overlay_file;

StaticMeshOverlay::StaticMeshOverlay(Allocator& allocator,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), lineTexts_(allocator),
      lineLabels_(allocator), sockets_(allocator), socketLabels_(allocator),
      socketNames_(allocator) {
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

Result<void> StaticMeshOverlay::BuildLines(const StaticMeshStats& stats) noexcept {
    const bool below = stats.violatedMinimumLod.HasValue();
    Result<void> added = AddLine(LodText.Format({{"Lod", stats.lod}}), below);
    if (added && below) {
        added = AddLine(BelowMinimumText.Format({{"Lod", stats.violatedMinimumLod.Value()}}), true);
    }

    if (added) {
        // 자릿수가 바뀌면 카메라가 움직일 때 글의 폭이 흔들린다. 서식 인자로는 자릿수를 정할 수
        // 없어 수를 먼저 글로 만든다.
        TextNumber size = TextNumber::Real(stats.screenSize);
        size.minFractionDigits = size.maxFractionDigits;
        String digits(allocator_);
        CultureRules::Root().FormatNumber(size, true, digits);
        added = AddLine(ScreenSizeText.Format({{"Size", Text::FromValue(digits.View())}}), false);
    }

    if (added) {
        added = AddLine(TrianglesText.Format({{"Count", stats.triangleCount}}), false);
    }

    if (added) {
        added = AddLine(VerticesText.Format({{"Count", stats.vertexCount}}), false);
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

    if (added && stats.uvChannel.HasValue()) {
        added = AddLine(
            UvTitleText.Format({{"Channel", stats.uvChannel.Value()}, {"Lod", stats.lod}}), false);
    }

    return added;
}

Result<void> StaticMeshOverlay::AddLine(Text&& text, bool warning) noexcept {
    auto label = BindLabel(lineLabels_, lineTexts_.Size(), text);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetColor(warning ? ui::ColorRef::FromTheme(ui::ThemeSlot::Warning)
                                    : ui::ColorRef::Specified(White));
    return lineTexts_.TryPushBack(Move(text));
}

Result<ui::TextLabel*> StaticMeshOverlay::BindLabel(Array<SharedPtr<ui::TextLabel>>& labels,
                                                    usize index, const Text& text) noexcept {
    using LabelResult = Result<ui::TextLabel*>;
    if (index < labels.Size()) {
        auto bound = ui::BindPlainLabel(*labels[index], shaper_, text, ui::NormalFontSize);
        return bound ? LabelResult::Success(labels[index].Get())
                     : LabelResult::Failure(bound.Error());
    }

    auto made = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
    if (!made) {
        return LabelResult::Failure(made.Error());
    }

    SharedPtr<ui::TextLabel> label = Move(made.Value());
    Result<void> ready = label->SetParagraphStyle({}, ShadowOffset, Shadow);
    if (ready) {
        ready = labels.TryReserve(labels.Size() + 1);
    }

    if (ready) {
        ready = TryAddChild(label);
    }

    if (ready) {
        ready = labels.TryPushBack(label);
    }

    return ready ? LabelResult::Success(label.Get()) : LabelResult::Failure(ready.Error());
}

void StaticMeshOverlay::SetSockets(Span<const StaticMeshSocketLabel> sockets, NamePool& names,
                                   float dpiScale) noexcept {
    bool same = sockets.Size() == sockets_.Size() && dpiScale == dpiScale_;
    for (usize index = 0; same && index < sockets.Size(); ++index) {
        same = sockets[index] == sockets_[index];
    }

    if (same) {
        return;
    }

    dpiScale_ = dpiScale;
    sockets_.Clear();
    Result<void> bound = sockets_.TryAppend(sockets);
    if (bound) {
        bound = BindSockets(names);
    }

    if (!bound) {
        Log::Warning(LogEditorMesh, "The socket names could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
        sockets_.Clear();
    }

    for (usize index = 0; index < socketLabels_.Size(); ++index) {
        socketLabels_[index]->SetVisibility(
            index < sockets_.Size() ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    }

    InvalidateArrangement();
}

Result<void> StaticMeshOverlay::BindSockets(NamePool& names) noexcept {
    if (auto reserved = socketNames_.TryReserve(sockets_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < sockets_.Size(); ++index) {
        const Name name = sockets_[index].name;
        if (index < socketNames_.Size() && socketNames_[index] == name) {
            continue;
        }

        Text shown;
        if (name.IsNone()) {
            shown = Text::FromValue("None");
        } else {
            auto lease = names.Acquire(name);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            shown = Text::FromValue(lease.Value().View());
        }

        auto label = BindLabel(socketLabels_, index, shown);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetColor(ui::ColorRef::Specified(StaticMeshSocketNameColor));
        if (index < socketNames_.Size()) {
            socketNames_[index] = name;
        } else if (auto added = socketNames_.TryPushBack(name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void StaticMeshOverlay::SetUvEdges(Array<StaticMeshUvEdge>&& edges,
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
}

void StaticMeshOverlay::SetSelectedUvEdges(Array<StaticMeshUvEdge>&& selected) noexcept {
    if (uvBox_) {
        uvBox_->SetSelected(Move(selected));
    }
}

void StaticMeshOverlay::ClearAll() noexcept {
    SetStats({});
    if (!sockets_.IsEmpty()) {
        sockets_.Clear();
        for (const SharedPtr<ui::TextLabel>& label : socketLabels_) {
            label->SetVisibility(ui::Visibility::Collapsed);
        }

        InvalidateArrangement();
    }

    if (uvShown_) {
        SetUvEdges(Array<StaticMeshUvEdge>(allocator_), Array<StaticMeshUvEdge>(allocator_), false);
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

    for (usize index = 0; index < sockets_.Size(); ++index) {
        ui::TextLabel& label = *socketLabels_[index];
        const Vec2d pixel = sockets_[index].pixel;
        const auto dpi = static_cast<double>(dpiScale_);
        const Vec2 place{static_cast<float>(math::Floor(pixel.x) / dpi),
                         static_cast<float>(math::Floor(pixel.y) / dpi)};
        if (auto placed = label.ArrangeIfNeeded(
                geometry.MakeChild(label.GetDesiredSize(), At(place), {}, {}));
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
