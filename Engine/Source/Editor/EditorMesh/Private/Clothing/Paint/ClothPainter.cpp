#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothPainter.h"

#include "../ClothingState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorMesh/ClothPaintSettings.h>

namespace rocks::editor {

namespace {

constexpr LogCategory LogClothPainter{"EditorMesh.ClothPaint"};
constexpr StringView ClothStrokeTitle = "Painting Cloth Property Values";
constexpr StringView ClothGradientTitle = "Apply gradient";

} // namespace

ClothPainter::ClothPainter(Allocator& allocator) noexcept
    : mesh_(allocator), working_(allocator), found_(allocator), points_(allocator) {
}

void ClothPainter::Start(ClothingState& state) noexcept {
    Stop();
    state_ = &state;
}

void ClothPainter::Stop() noexcept {
    CancelStroke();
    ClearGradient();
    mesh_.Clear();
    source_.Reset();
    ready_ = false;
    state_ = nullptr;
}

void ClothPainter::Sync(ClothPaintTool tool) noexcept {
    if (state_ == nullptr) {
        return;
    }

    if (tool_ != tool) {
        CancelStroke();
        ClearGradient();
        tool_ = tool;
    }

    const Source next{.generation = state_->Generation(),
                      .cloth = state_->ClothIndex(),
                      .lod = state_->LodIndex(),
                      .mask = state_->MaskIndex()};
    if (source_.HasValue() && source_.Value() == next) {
        return;
    }

    if (painting_) {
        Log::Info(LogClothPainter,
                  "The paint stroke was dropped because the mesh or the selected mask changed");
        CancelStroke();
        dropped_ = true;
    }

    ReadMesh(next);
}

void ClothPainter::ReadMesh(const Source& next) noexcept {
    const bool sameMask = source_.HasValue() && source_.Value().cloth == next.cloth &&
                          source_.Value().lod == next.lod && source_.Value().mask == next.mask;
    const uint32 vertices = mesh_.VertexCount();
    source_ = next;
    ready_ = false;
    if (state_->SelectedMask() != nullptr) {
        if (auto read = state_->Editing().ReadPaintMesh(next.cloth, next.lod, next.mask, mesh_);
            read) {
            ready_ = true;
        } else {
            Log::Warning(LogClothPainter,
                         "The selected mask could not be read for painting ({Error})",
                         ErrorCodeName(read.Error()));
        }
    }

    if (!ready_) {
        mesh_.Clear();
    }

    if (!sameMask || mesh_.VertexCount() != vertices) {
        ClearGradient();
    }
}

Optional<ClothPaintHit> ClothPainter::Trace(const ClothPaintPointer& pointer) const noexcept {
    return ready_ ? TraceClothPaint(mesh_.Surface(), pointer.origin, pointer.direction)
                  : Optional<ClothPaintHit>{};
}

ClothPaintBrush ClothPainter::BrushAt(const ClothPaintSettings& settings, const ClothPaintHit& hit,
                                      const ClothPaintPointer& pointer,
                                      float radius) const noexcept {
    return {.position = hit.position,
            .normal = hit.normal,
            .viewPosition = Vec3(pointer.viewPosition),
            .radius = radius,
            .strength = settings.strength,
            .falloff = settings.falloff,
            .frontFacingOnly = settings.ignoreBackFacing};
}

Optional<float> ClothPainter::ValueAt(const ClothPaintSettings& settings,
                                      const ClothPaintPointer& pointer) const noexcept {
    const Optional<ClothPaintHit> hit = Trace(pointer);
    if (!hit.HasValue()) {
        return {};
    }

    const Optional<uint32> vertex = NearestClothPaintVertex(
        mesh_.Surface(), BrushAt(settings, hit.Value(), pointer, ValueQueryRadius));
    return vertex.HasValue() ? Optional<float>(Values()[vertex.Value()]) : Optional<float>{};
}

bool ClothPainter::BeginStroke(const ClothPaintSettings& settings,
                               const ClothPaintPointer& pointer) noexcept {
    if (painting_) {
        return false;
    }

    // 앞 획이 문서를 바꿨으면 그 값에서 시작한다(그리기 전에 다시 누를 수 있다).
    Sync(tool_);
    if (!ready_ || !state_->CanEdit()) {
        return false;
    }

    const Optional<ClothPaintHit> hit = Trace(pointer);
    if (!hit.HasValue()) {
        return false;
    }

    working_.Clear();
    painting_ = true;
    dropped_ = false;
    auto prepared = working_.TryAppend(mesh_.Values());
    if (prepared) {
        prepared = Apply(settings, hit.Value(), pointer);
    }

    if (!prepared) {
        DropStroke(prepared.Error());
    }

    return true;
}

void ClothPainter::ContinueStroke(const ClothPaintSettings& settings,
                                  const ClothPaintPointer& pointer) noexcept {
    // Fill은 누를 때 한 번만 채운다(14.8절 4).
    if (!painting_ || tool_ == ClothPaintTool::Fill) {
        return;
    }

    const Optional<ClothPaintHit> hit = Trace(pointer);
    if (!hit.HasValue()) {
        return;
    }

    if (auto applied = Apply(settings, hit.Value(), pointer); !applied) {
        DropStroke(applied.Error());
    }
}

Result<void> ClothPainter::Apply(const ClothPaintSettings& settings, const ClothPaintHit& hit,
                                 const ClothPaintPointer& pointer) noexcept {
    const Span<float> values(working_.Data(), working_.Size());
    if (tool_ == ClothPaintTool::Fill) {
        const Optional<uint32> start = NearestClothPaintVertex(
            mesh_.Surface(), BrushAt(settings, hit, pointer, FillQueryRadius));
        return start.HasValue()
                   ? FillClothVertices(mesh_.Topology(), start.Value(), settings.fillThreshold,
                                       settings.fillValue, values)
                   : Result<void>::Success();
    }

    const bool onePoint = tool_ == ClothPaintTool::Gradient && !settings.gradientUsesBrush;
    const ClothPaintBrush brush =
        BrushAt(settings, hit, pointer, onePoint ? PointQueryRadius : settings.radius);
    if (tool_ == ClothPaintTool::Gradient) {
        return PickGradient(settings, brush, pointer);
    }

    if (auto collected = CollectClothPaintVertices(mesh_.Surface(), brush, found_); !collected) {
        return collected;
    }

    if (tool_ == ClothPaintTool::Smooth) {
        return SmoothClothVertices(mesh_.Topology(), found_.View(), settings.smoothStrength,
                                   values);
    }

    PaintClothVertices(mesh_.Surface(), brush, found_.View(), settings.paintValue, values);
    return Result<void>::Success();
}

Result<void> ClothPainter::PickGradient(const ClothPaintSettings& settings,
                                        const ClothPaintBrush& brush,
                                        const ClothPaintPointer& pointer) noexcept {
    if (settings.gradientUsesBrush) {
        if (auto collected = CollectClothPaintVertices(mesh_.Surface(), brush, found_);
            !collected) {
            return collected;
        }
    } else {
        found_.Clear();
        const Optional<uint32> nearest = NearestClothPaintVertex(mesh_.Surface(), brush);
        if (nearest.HasValue()) {
            if (auto added = found_.TryPushBack(nearest.Value()); !added) {
                return added;
            }
        }
    }

    if (points_.IsEmpty()) {
        if (auto made = points_.TryResize(mesh_.VertexCount()); !made) {
            return made;
        }
    }

    // 고른 정점은 다른 쪽에서 빠진다. 지우기는 지금 쪽의 점만 뺀다.
    const ClothGradientPoint side =
        pointer.endPoints ? ClothGradientPoint::End : ClothGradientPoint::Start;
    for (const uint32 vertex : found_) {
        if (!pointer.erase) {
            points_[vertex] = side;
        } else if (points_[vertex] == side) {
            points_[vertex] = ClothGradientPoint::None;
        }
    }

    return Result<void>::Success();
}

bool ClothPainter::EndStroke() noexcept {
    if (!painting_) {
        const bool dropped = dropped_;
        dropped_ = false;
        return !dropped;
    }

    // 마지막 Sync 뒤에 문서가 바뀌었으면 그 변경을 옛 값으로 덮지 않고 획을 버린다.
    Sync(tool_);
    if (!painting_) {
        dropped_ = false;
        return false;
    }

    // 쓰면 문서가 바뀌어 Sync가 다시 불릴 수 있으므로 획을 먼저 끝낸다.
    painting_ = false;
    if (tool_ == ClothPaintTool::Gradient) {
        return true;
    }

    const Source source = source_.Value();
    return state_->Editing().SetMaskValues(source.cloth, source.lod, source.mask, ClothStrokeTitle,
                                           working_.View());
}

void ClothPainter::CancelStroke() noexcept {
    painting_ = false;
    dropped_ = false;
    working_.Clear();
}

void ClothPainter::DropStroke(ErrorCode error) noexcept {
    Log::Warning(LogClothPainter, "The paint stroke failed and was dropped ({Error})",
                 ErrorCodeName(error));
    CancelStroke();
    dropped_ = true;
    state_->Editing().NotifyFailed();
}

void ClothPainter::ClearGradient() noexcept {
    points_.Clear();
}

uint32 ClothPainter::CountGradient(ClothGradientPoint side) const noexcept {
    uint32 count = 0;
    for (const ClothGradientPoint point : points_) {
        count += point == side ? 1u : 0u;
    }

    return count;
}

bool ClothPainter::CanApplyGradient() const noexcept {
    return ready_ && !painting_ && tool_ == ClothPaintTool::Gradient && state_->CanEdit() &&
           CountGradient(ClothGradientPoint::Start) != 0 &&
           CountGradient(ClothGradientPoint::End) != 0;
}

bool ClothPainter::ApplyGradient(const ClothPaintSettings& settings) noexcept {
    Sync(tool_);
    if (!CanApplyGradient()) {
        return false;
    }

    Array<uint32> ends(working_.GetAllocator());
    found_.Clear();
    working_.Clear();
    auto prepared = working_.TryResize(mesh_.VertexCount());
    for (uint32 vertex = 0; prepared && vertex < mesh_.VertexCount(); ++vertex) {
        if (points_[vertex] != ClothGradientPoint::None) {
            Array<uint32>& side = points_[vertex] == ClothGradientPoint::Start ? found_ : ends;
            prepared = side.TryPushBack(vertex);
        }
    }

    if (prepared) {
        prepared = ApplyClothGradient(mesh_.Surface().positions, found_.View(), ends.View(),
                                      settings.gradientStartValue, settings.gradientEndValue,
                                      Span<float>(working_.Data(), working_.Size()));
    }

    if (!prepared) {
        Log::Warning(LogClothPainter, "The gradient could not be applied ({Error})",
                     ErrorCodeName(prepared.Error()));
        state_->Editing().NotifyFailed();
        return false;
    }

    const Source source = source_.Value();
    if (!state_->Editing().SetMaskValues(source.cloth, source.lod, source.mask, ClothGradientTitle,
                                         working_.View())) {
        return false;
    }

    ClearGradient();
    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
