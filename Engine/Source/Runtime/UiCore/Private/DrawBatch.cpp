#include "LineBuilder.h"

#include <UiCore/CacheRoot.h>
#include <UiCore/DrawBatch.h>

namespace rocks::ui {

namespace {

// 사각형 하나는 정점 넷·index 여섯(삼각형 둘)이다.
constexpr usize QuadVertexCount = 4;
constexpr uint32 QuadIndexCount = 6;

// 흐림·유리 명령은 정점 색 칸에 지역 상자(위치·크기)를 싣는다(18.9절·43.5절 2).
bool UsesLocalBox(PaintOperation operation) noexcept {
    return operation == PaintOperation::BlurBackdrop || operation == PaintOperation::BlurToBuffer ||
           operation == PaintOperation::Glass;
}

Result<void> AppendVertices(const PaintBox& box, Array<DrawVertex>& vertices) noexcept {
    const Vec2 size = box.geometry.size;
    if (!size.IsFinite() || size.x < 0 || size.y < 0 || !box.color.IsFinite() ||
        !box.uvStart.IsFinite() || !box.uvEnd.IsFinite() ||
        (box.gradientAxis != GradientAxis::None && !box.endColor.IsFinite())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 모서리 순서(왼쪽 위·오른쪽 위·오른쪽 아래·왼쪽 아래)마다 끝 색인지다(25.2절 그라데이션).
    const bool horizontalEnd[QuadVertexCount] = {false, true, true, false};
    const bool verticalEnd[QuadVertexCount] = {false, false, true, true};

    const Vec2 corners[] = {{0, 0}, {size.x, 0}, {size.x, size.y}, {0, size.y}};
    // 머티리얼 칸이다: brush 전체 안의 로컬 uv와 brush 전체의 픽셀 크기(로컬 크기 x 누적 변환의 두
    // 열 길이 — UE PixelSize).
    const Vec2 whole = box.materialSize == Vec2{} ? size : box.materialSize;
    if (!whole.IsFinite() || whole.x < 0 || whole.y < 0 || !box.materialOrigin.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AffineTransform2D& render = box.geometry.render;
    const Vec2 pixelSize{whole.x * math::Sqrt(render.m00 * render.m00 + render.m10 * render.m10),
                         whole.y * math::Sqrt(render.m01 * render.m01 + render.m11 * render.m11)};
    Vec2 uvs[] = {
        box.uvStart, {box.uvEnd.x, box.uvStart.y}, box.uvEnd, {box.uvStart.x, box.uvEnd.y}};
    // 흐림 세기·커널은 명령 필드다(18.9절 3). 흐림 합성 셰이더는 UV를 읽지 않는다.
    if ((box.operation == PaintOperation::BlurBackdrop ||
         box.operation == PaintOperation::BlurToBuffer) &&
        (!math::IsFinite(box.blurRadius) || box.blurRadius < 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize i = 0; i < QuadVertexCount; ++i) {
        const Vec2 position = box.geometry.render.Apply(corners[i]);
        if (!position.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const bool end = (box.gradientAxis == GradientAxis::Horizontal && horizontalEnd[i]) ||
                         (box.gradientAxis == GradientAxis::Vertical && verticalEnd[i]);
        auto color = UsesLocalBox(box.operation)
                         ? LinearColor{corners[i].x, corners[i].y, size.x, size.y}
                     : end ? box.endColor
                           : box.color;
        if (box.premultiplyVertexColor) {
            color = {color.r * color.a, color.g * color.a, color.b * color.a, color.a};
        }

        const Vec2 local{whole.x > 0 ? (box.materialOrigin.x + corners[i].x) / whole.x : 0.0f,
                         whole.y > 0 ? (box.materialOrigin.y + corners[i].y) / whole.y : 0.0f};
        auto added = vertices.TryPushBack(
            {position, uvs[i], color, Vec4{local.x, local.y, pixelSize.x, pixelSize.y}});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

DrawBatch::DrawBatch(Allocator& allocator) noexcept
    : vertices_(allocator), indices_(allocator), commands_(allocator), scratchVertices_(allocator),
      scratchIndices_(allocator), scratchCommands_(allocator), glass_(allocator),
      scratchGlass_(allocator), scratchOrder_(allocator), firstVertex_(allocator),
      scratchFirstVertex_(allocator), changedVertices_(allocator), scratchRanges_(allocator) {
}

Result<void> DrawBatch::Build(const PaintList& list) noexcept {
    const Span<const PaintBox> boxes = list.Boxes();
    if (boxes.Size() > NumericLimits<uint32>::Max() / QuadIndexCount ||
        boxes.Size() > MaxSize / QuadIndexCount) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    Array<PaintOrder>& order = scratchOrder_;
    Array<DrawVertex>& vertices = scratchVertices_;
    Array<uint32>& indices = scratchIndices_;
    Array<DrawCommand>& commands = scratchCommands_;
    Array<GlassPaint>& glass = scratchGlass_;
    order.Clear();
    glass.Clear();
    vertices.Clear();
    indices.Clear();
    commands.Clear();
    auto mapped = scratchFirstVertex_.TryResize(boxes.Size());
    if (!mapped) {
        return mapped;
    }

    auto orderReserved = order.TryReserve(boxes.Size());
    if (!orderReserved) {
        return orderReserved;
    }

    auto vertexReserved = vertices.TryReserve(boxes.Size() * QuadVertexCount);
    if (!vertexReserved) {
        return vertexReserved;
    }

    auto indexReserved = indices.TryReserve(boxes.Size() * QuadIndexCount);
    if (!indexReserved) {
        return indexReserved;
    }

    auto commandReserved = commands.TryReserve(boxes.Size());
    if (!commandReserved) {
        return commandReserved;
    }

    for (usize i = 0; i < boxes.Size(); ++i) {
        auto added = order.TryPushBack({i, boxes[i].layer});
        if (!added) {
            return added;
        }
    }

    algo::Sort(order.View(), [](const PaintOrder& a, const PaintOrder& b) noexcept {
        return a.layer == b.layer ? a.index < b.index : a.layer < b.layer;
    });

    for (usize i = 0; i < order.Size(); ++i) {
        const PaintBox& box = boxes[order[i].index];
        scratchFirstVertex_[order[i].index] = NumericLimits<uint32>::Max();
        if (box.hasClip && box.emptyClip) {
            continue;
        }

        if (box.hasClip && !box.clip.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (box.hasClip && (box.clip.min.x == box.clip.max.x || box.clip.min.y == box.clip.max.y)) {
            continue;
        }

        const uint32 first = static_cast<uint32>(vertices.Size());
        const uint32 firstIndex = static_cast<uint32>(indices.Size());
        // 선·삼각형 기록은 점 풀에서 정점을 만든다(30.2절). 선 기록이 바뀌면 캐시가 다시 조립해
        // 여기(Build)를 거친다 — 정점만 갱신하지 않는다.
        const bool line = box.kind == PaintBoxKind::Lines && box.lineAntialias;
        float insideFilterU = 0;
        if (box.kind != PaintBoxKind::Box) {
            const Span<const PaintPoint> pool = list.Points();
            if (box.pointOffset > pool.Size() || box.pointCount > pool.Size() - box.pointOffset ||
                !box.color.IsFinite()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const Span<const PaintPoint> points = pool.Slice(box.pointOffset, box.pointCount);
            auto built = box.kind == PaintBoxKind::Lines
                             ? detail::AppendLineGeometry(box, points, vertices, indices)
                             : detail::AppendMeshGeometry(box, points, vertices, indices);
            if (!built) {
                return built;
            }

            insideFilterU =
                line ? detail::LineInsideFilterU(box.lineThickness,
                                                 detail::LineTransformScale(box.geometry.render))
                     : 0.0f;
        } else {
            auto appended = AppendVertices(box, vertices);
            if (!appended) {
                return appended;
            }

            const uint32 quadIndices[] = {first, first + 1, first + 2, first, first + 2, first + 3};
            for (usize index = 0; index < QuadIndexCount; ++index) {
                auto added = indices.TryPushBack(quadIndices[index]);
                if (!added) {
                    return added;
                }
            }
        }

        scratchFirstVertex_[order[i].index] = first;
        const auto indexCount = static_cast<uint32>(indices.Size() - firstIndex);
        if (indexCount == 0) {
            continue;
        }

        const auto sameRoundedBox = [&](const DrawCommand& last) noexcept {
            return last.roundedBox == box.roundedBox &&
                   (!box.roundedBox ||
                    (last.roundedSize == box.roundedSize && last.cornerRadius == box.cornerRadius &&
                     last.outlineWidth == box.outlineWidth &&
                     last.outlineColor == box.outlineColor));
        };
        const auto sameLine = [&](const DrawCommand& last) noexcept {
            return last.line == line && (!line || last.insideFilterU == insideFilterU);
        };
        // 유리 값은 batch 배열로 복사한다(명령당 하나 — 43.5절 2).
        uint32 glassIndex = 0;
        if (box.operation == PaintOperation::Glass) {
            if (box.glassIndex >= list.Glass().Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            glassIndex = static_cast<uint32>(glass.Size());
            auto copied = glass.TryPushBack(list.Glass()[box.glassIndex]);
            if (!copied) {
                return copied;
            }
        }

        if (box.operation == PaintOperation::Draw && !commands.IsEmpty() &&
            commands[commands.Size() - 1].operation == PaintOperation::Draw &&
            commands[commands.Size() - 1].hasClip == box.hasClip &&
            commands[commands.Size() - 1].resource == box.resource &&
            commands[commands.Size() - 1].material == box.material &&
            (!box.hasClip || commands[commands.Size() - 1].clip == box.clip) &&
            sameRoundedBox(commands[commands.Size() - 1]) &&
            sameLine(commands[commands.Size() - 1])) {
            commands[commands.Size() - 1].indexCount += indexCount;
        } else {
            auto added =
                commands.TryPushBack({firstIndex, indexCount, box.hasClip, box.clip, box.resource,
                                      box.material, box.operation, box.cornerRadius, box.roundedBox,
                                      box.roundedSize, box.outlineWidth, box.outlineColor, line,
                                      insideFilterU, box.blurRadius, box.blurKernel, glassIndex});
            if (!added) {
                return added;
            }
        }
    }

    auto previousMap = Move(firstVertex_);
    firstVertex_ = Move(scratchFirstVertex_);
    scratchFirstVertex_ = Move(previousMap);
    cache_ = nullptr;
    Array<DrawVertex> oldVertices = Move(vertices_);
    Array<uint32> oldIndices = Move(indices_);
    Array<DrawCommand> oldCommands = Move(commands_);
    Array<GlassPaint> oldGlass = Move(glass_);
    vertices_ = Move(scratchVertices_);
    indices_ = Move(scratchIndices_);
    commands_ = Move(scratchCommands_);
    glass_ = Move(scratchGlass_);
    scratchVertices_ = Move(oldVertices);
    scratchIndices_ = Move(oldIndices);
    scratchCommands_ = Move(oldCommands);
    scratchGlass_ = Move(oldGlass);
    ++batchRevision_;
    ++topologyRevision_;
    changedVertices_.Clear();
    return Result<void>::Success();
}

Result<void> DrawBatch::Update(const CacheRoot& cache) noexcept {
    if (cache_ == &cache && revision_ == cache.Revision()) {
        return Result<void>::Success();
    }

    if (cache_ != &cache || !cache.CanUpdateVertices(revision_)) {
        auto built = Build(cache.List());
        if (!built) {
            return built;
        }
    } else {
        // 모든 정점을 먼저 검증한다. 실패하면 이전 프레임 배치를 그대로 다시 제출할 수 있다.
        scratchVertices_.Clear();
        scratchRanges_.Clear();
        const auto boxes = cache.List().Boxes();
        for (const auto range : cache.ChangedRanges()) {
            for (usize i = range.first; i < range.first + range.count; ++i) {
                if (firstVertex_[i] == NumericLimits<uint32>::Max()) {
                    continue;
                }

                auto added = AppendVertices(boxes[i], scratchVertices_);
                if (!added) {
                    return added;
                }

                const uint32 first = firstVertex_[i];
                if (!scratchRanges_.IsEmpty()) {
                    auto& previous = scratchRanges_[scratchRanges_.Size() - 1];
                    if (previous.first + previous.count == first) {
                        previous.count += QuadVertexCount;
                        continue;
                    }
                }

                auto rangeAdded = scratchRanges_.TryPushBack({first, QuadVertexCount});
                if (!rangeAdded) {
                    return rangeAdded;
                }
            }
        }

        usize read = 0;
        for (const auto range : scratchRanges_) {
            for (uint32 vertex = 0; vertex < range.count; ++vertex) {
                vertices_[range.first + vertex] = scratchVertices_[read++];
            }
        }

        auto previous = Move(changedVertices_);
        changedVertices_ = Move(scratchRanges_);
        scratchRanges_ = Move(previous);
        ++batchRevision_;
    }

    cache_ = &cache;
    revision_ = cache.Revision();
    return Result<void>::Success();
}

Span<const DrawVertex> DrawBatch::Vertices() const noexcept {
    return vertices_.View();
}

uint64 DrawBatch::Revision() const noexcept {
    return batchRevision_;
}

uint64 DrawBatch::TopologyRevision() const noexcept {
    return topologyRevision_;
}

Span<const DrawVertexRange> DrawBatch::ChangedVertices() const noexcept {
    return changedVertices_.View();
}

Span<const uint32> DrawBatch::Indices() const noexcept {
    return indices_.View();
}

Span<const DrawCommand> DrawBatch::Commands() const noexcept {
    return commands_.View();
}

Span<const GlassPaint> DrawBatch::Glass() const noexcept {
    return glass_.View();
}

} // namespace rocks::ui
