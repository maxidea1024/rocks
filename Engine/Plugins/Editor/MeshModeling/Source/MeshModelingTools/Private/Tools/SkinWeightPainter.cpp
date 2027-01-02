#include "SkinWeightPainter.h"

#include <Core/Math/MathUtility.h>
#include <MeshOperations/MeshBrushSurface.h>

namespace rocks::editor {

namespace skin_weight_painter_file {

// 이보다 적게 움직이면(두 반지름의 합에 견주어) 쌓지 않는다. 가만히 대고 있어도 번지지 않는다.
constexpr double StampSpacing = 0.05;

// 메시에 넣는 값과 가진 본이 같은가다. 본의 차례는 상관없다.
bool IsSameInMesh(const EditedBoneWeights& left, const EditedBoneWeights& right) noexcept {
    if (left.Items().Size() != right.Items().Size()) {
        return false;
    }

    for (const EditedBoneWeight& item : left.Items()) {
        bool isHeld = false;
        for (const EditedBoneWeight& other : right.Items()) {
            isHeld |= other.bone == item.bone;
        }

        if (!isHeld) {
            return false;
        }
    }

    const MeshBoneWeights first = left.ToMesh();
    const MeshBoneWeights second = right.ToMesh();
    for (const EditedBoneWeight& item : left.Items()) {
        if (first.WeightOf(item.bone) != second.WeightOf(item.bone)) {
            return false;
        }
    }

    return true;
}

} // namespace skin_weight_painter_file

using namespace skin_weight_painter_file;

SkinWeightPainter::SkinWeightPainter(Allocator& allocator) noexcept
    : mesh_(allocator), relaxer_(allocator), weights_(allocator), start_(allocator),
      strongest_(allocator), touched_(allocator), near_(allocator), vertices_(allocator),
      amounts_(allocator), made_(allocator) {
}

Result<void> SkinWeightPainter::Start(const DynamicMesh& original) noexcept {
    original_ = &original;
    changedCount_ = 0;
    touched_.Clear();
    if (auto copied = CopyOriginal(); !copied) {
        return copied;
    }

    const usize limit = mesh_.VertexIdLimit();
    strongest_.Clear();
    auto sized = weights_.TryResize(limit);
    if (sized) {
        sized = start_.TryResize(limit);
    }

    if (sized) {
        sized = strongest_.TryResize(limit);
    }

    if (!sized) {
        return sized;
    }

    for (usize vertex = 0; vertex < limit; ++vertex) {
        weights_[vertex] = EditedBoneWeights::From(mesh_.IsVertex(static_cast<uint32>(vertex))
                                                       ? OriginalOf(static_cast<uint32>(vertex))
                                                       : MeshBoneWeights{});
        start_[vertex] = weights_[vertex];
        strongest_[vertex] = 0.0f;
    }

    return relaxer_.Build(mesh_);
}

Result<void> SkinWeightPainter::RebuildMesh() noexcept {
    if (auto copied = CopyOriginal(); !copied) {
        return copied;
    }

    changedCount_ = 0;
    for (const uint32 vertex : mesh_.Vertices()) {
        Write(vertex, weights_[vertex]);
    }

    return relaxer_.Build(mesh_);
}

Result<void> SkinWeightPainter::CopyOriginal() noexcept {
    if (auto copied = mesh_.CopyFrom(*original_); !copied) {
        return copied;
    }

    auto layer = mesh_.Attributes().AddSkinLayer({});
    if (!layer) {
        return Result<void>::Failure(layer.Error());
    }

    layer_ = layer.Value();
    return Result<void>::Success();
}

void SkinWeightPainter::BeginStroke(const SkinWeightStroke& stroke) noexcept {
    stroke_ = stroke;
}

bool SkinWeightPainter::NeedsStampAt(const Vec3d& position,
                                     const Optional<Vec3d>& last) const noexcept {
    if (!last || stroke_.mode != EditSkinWeightsMode::Relax || !stroke_.accumulates) {
        return true;
    }

    // 두 찍기의 반지름을 더한 것이다. 한 획의 반지름은 바뀌지 않는다.
    const double least = 2.0 * stroke_.radius * StampSpacing;
    return (position - *last).LengthSquared() >= least * least;
}

Result<void> SkinWeightPainter::Stamp(MeshBrushSurface& surface, const MeshBrushHit& hit,
                                      Array<uint32>& changed) noexcept {
    changed.Clear();
    auto done = stroke_.falloffMode == EditSkinWeightsFalloff::Surface
                    ? surface.CollectSurface(hit, stroke_.radius, near_)
                    : surface.CollectBall(hit.position, stroke_.radius, near_);
    if (!done) {
        return done;
    }

    const bool isRelax = stroke_.mode == EditSkinWeightsMode::Relax;
    const bool accumulates = isRelax && stroke_.accumulates;
    vertices_.Clear();
    amounts_.Clear();
    for (const MeshBrushVertex& near : near_) {
        const float amount =
            static_cast<float>(BrushStrengthAt(near.distance, stroke_.radius, stroke_.falloff));
        // 더 센 찍기를 이미 받은 정점은 그대로다. 같은 자리를 문질러도 쌓이지 않는다.
        if (amount <= 0.0f || (!accumulates && amount <= strongest_[near.vertex])) {
            continue;
        }

        done = vertices_.TryPushBack(near.vertex);
        if (done) {
            done = amounts_.TryPushBack(amount);
        }

        if (!done) {
            return done;
        }
    }

    done = touched_.TryReserve(touched_.Size() + vertices_.Size());
    if (done) {
        done = changed.TryReserve(vertices_.Size());
    }

    if (done && isRelax) {
        done = Relax();
    }

    if (!done) {
        return done;
    }

    // 여기부터는 실패하지 않는다.
    for (usize index = 0; index < vertices_.Size(); ++index) {
        const uint32 vertex = vertices_[index];
        if (strongest_[vertex] == 0.0f) {
            (void)touched_.TryPushBack(vertex);
        }

        strongest_[vertex] = math::Max(strongest_[vertex], amounts_[index]);
        EditedBoneWeights next = isRelax ? made_[index] : start_[vertex];
        if (!isRelax) {
            next.SetWeight(stroke_.bone,
                           PaintedValue(start_[vertex].WeightOf(stroke_.bone), amounts_[index]),
                           stroke_.remainder);
        }

        if (!(next == weights_[vertex])) {
            weights_[vertex] = next;
            Write(vertex, next);
            (void)changed.TryPushBack(vertex);
        }
    }

    return Result<void>::Success();
}

Result<void> SkinWeightPainter::Relax() noexcept {
    // strongest_는 세기를 곱하기 전의 것이므로 따로 곱한다.
    Array<float> amounts(amounts_.GetAllocator());
    if (auto sized = amounts.TryResize(amounts_.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < amounts.Size(); ++index) {
        amounts[index] = static_cast<float>(amounts_[index] * stroke_.strength);
    }

    return relaxer_.Relax(vertices_.View(), amounts.View(),
                          stroke_.accumulates ? weights_.View() : start_.View(), made_);
}

Result<void> SkinWeightPainter::Change(Span<const uint32> vertices,
                                       Span<const EditedBoneWeights> weights,
                                       Array<uint32>& changed) noexcept {
    changed.Clear();
    auto done = touched_.TryReserve(touched_.Size() + vertices.Size());
    if (done) {
        done = changed.TryReserve(vertices.Size());
    }

    if (!done) {
        return done;
    }

    for (usize index = 0; index < vertices.Size(); ++index) {
        const uint32 vertex = vertices[index];
        if (weights[index] == weights_[vertex]) {
            continue;
        }

        if (strongest_[vertex] == 0.0f) {
            strongest_[vertex] = 1.0f;
            (void)touched_.TryPushBack(vertex);
        }

        weights_[vertex] = weights[index];
        Write(vertex, weights[index]);
        (void)changed.TryPushBack(vertex);
    }

    return Result<void>::Success();
}

Result<void> SkinWeightPainter::RelaxTogether(Span<const uint32> vertices, float amount,
                                              Array<EditedBoneWeights>& relaxed) noexcept {
    amounts_.Clear();
    if (auto sized = amounts_.TryResize(vertices.Size()); !sized) {
        return sized;
    }

    for (float& each : amounts_) {
        each = amount;
    }

    return relaxer_.Relax(vertices, amounts_.View(), weights_.View(), relaxed);
}

void SkinWeightPainter::DropRounding() noexcept {
    for (const uint32 vertex : touched_) {
        if (!(weights_[vertex] == start_[vertex]) &&
            IsSameInMesh(weights_[vertex], start_[vertex])) {
            weights_[vertex] = start_[vertex];
            Write(vertex, weights_[vertex]);
        }
    }
}

float SkinWeightPainter::PaintedValue(float value, double amount) const noexcept {
    const double before = value;
    const double strength = stroke_.strength;
    double after = before;
    switch (stroke_.mode) {
    case EditSkinWeightsMode::Add:
        after = before + (stroke_.isInverted ? -strength : strength) * amount;
        break;
    case EditSkinWeightsMode::Replace:
        after = before + ((stroke_.isInverted ? 1.0 - strength : strength) - before) * amount;
        break;
    case EditSkinWeightsMode::Multiply:
        after =
            before + (before * (stroke_.isInverted ? 1.0 + strength : strength) - before) * amount;
        break;
    case EditSkinWeightsMode::Relax:
        break;
    }

    return static_cast<float>(math::Clamp(after, 0.0, 1.0));
}

Result<void> SkinWeightPainter::CollectStroke(Array<uint32>& vertices,
                                              Array<EditedBoneWeights>& before,
                                              Array<EditedBoneWeights>& after) const noexcept {
    vertices.Clear();
    before.Clear();
    after.Clear();
    for (const uint32 vertex : touched_) {
        if (start_[vertex] == weights_[vertex]) {
            continue;
        }

        auto added = vertices.TryPushBack(vertex);
        if (added) {
            added = before.TryPushBack(start_[vertex]);
        }

        if (added) {
            added = after.TryPushBack(weights_[vertex]);
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void SkinWeightPainter::KeepStroke() noexcept {
    for (const uint32 vertex : touched_) {
        start_[vertex] = weights_[vertex];
        strongest_[vertex] = 0.0f;
    }

    touched_.Clear();
}

void SkinWeightPainter::RevertStroke() noexcept {
    for (const uint32 vertex : touched_) {
        weights_[vertex] = start_[vertex];
        Write(vertex, weights_[vertex]);
    }
}

void SkinWeightPainter::SetWeights(Span<const uint32> vertices,
                                   Span<const EditedBoneWeights> weights) noexcept {
    for (usize index = 0; index < vertices.Size(); ++index) {
        const uint32 vertex = vertices[index];
        weights_[vertex] = weights[index];
        start_[vertex] = weights[index];
        Write(vertex, weights[index]);
    }
}

MeshBoneWeights SkinWeightPainter::OriginalOf(uint32 vertex) const noexcept {
    const MeshAttributes& attributes = original_->Attributes();
    const MeshSkinLayer* const layer = attributes.SkinLayer(attributes.FindSkinLayer({}));
    return layer != nullptr ? layer->Get(vertex) : MeshBoneWeights{};
}

void SkinWeightPainter::Write(uint32 vertex, const EditedBoneWeights& weights) noexcept {
    MeshSkinLayer& layer = *mesh_.Attributes().SkinLayer(layer_);
    const MeshBoneWeights original = OriginalOf(vertex);
    // 처음 값으로 돌아온 정점은 한 비트도 다르지 않게 한다.
    const MeshBoneWeights next =
        weights == EditedBoneWeights::From(original) ? original : weights.ToMesh();
    const bool wasChanged = !(layer.Get(vertex) == original);
    // 있는 정점이라 실패하지 않는다.
    (void)layer.Set(vertex, next);
    const bool isChanged = !(next == original);
    if (wasChanged != isChanged) {
        changedCount_ = isChanged ? changedCount_ + 1 : changedCount_ - 1;
    }
}

} // namespace rocks::editor
