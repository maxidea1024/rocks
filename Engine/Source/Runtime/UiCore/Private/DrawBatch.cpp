#include "LineBuilder.h"

#include <UiCore/CacheRoot.h>
#include <UiCore/DrawBatch.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

namespace {

// 거리장 명령을 이어 묶어도 되는지다. 셰이더가 쓰는 값만 본다(UE ElementBatcher 3504행 —
// EmSpread·PixelSpread·Bias). emSize는 기록 쪽 외곽선 계산용이라 묶인 명령은 첫 상자 값을 든다.
bool SameDistanceFieldBatch(const PaintDistanceField& last,
                            const PaintDistanceField& next) noexcept {
    return last.mode == next.mode && last.multichannel == next.multichannel &&
           last.pixelSpread == next.pixelSpread && last.emSpread == next.emSpread &&
           last.bias == next.bias;
}

// 사각형 하나는 정점 넷·index 여섯(삼각형 둘)이다.
constexpr usize QuadVertexCount = 4;
constexpr uint32 QuadIndexCount = 6;
// 유리 기록이 아직 명령에 속하지 않았다는 표지다.
constexpr uint32 NoGlassChunk = NumericLimits<uint32>::Max();
// smooth min 한 번 접기가 합집합 밖으로 부푸는 최대 거리 / k다(43.7절 1 — 모양 n개면 n - 1번).
constexpr float GlassMergeBulge = 0.25f;
// 유리·흐림 합성 정점 사각형을 넓히는 지역 단위 하한이자 화면 1픽셀이다(43.10절 4 — 경계가 픽셀
// 사이에 오면 바깥쪽 덮음이 잘리지 않게). 열 길이가 MinAaMarginScale보다 짧으면(보이지 않는
// 변환) 하한만 쓴다.
constexpr float GlassAaMarginLocal = 1.0f;
constexpr float MinAaMarginScale = 1.0e-4f;

// 변환 render에서 화면 1픽셀을 덮는 지역 여유다: max(GlassAaMarginLocal, 1 / 짧은 열 길이).
float AaMarginLocal(const AffineTransform2D& render) noexcept {
    const float scaleX = math::Sqrt(render.m00 * render.m00 + render.m10 * render.m10);
    const float scaleY = math::Sqrt(render.m01 * render.m01 + render.m11 * render.m11);
    const float shorter = math::Min(scaleX, scaleY);
    if (!math::IsFinite(shorter) || shorter < MinAaMarginScale) {
        return GlassAaMarginLocal;
    }

    return math::Max(GlassAaMarginLocal, 1.0f / shorter);
}

constexpr LogCategory LogUiDrawBatch{"UiCore.DrawBatch"};

// clip이 비어 그리지 않는 기록이다(clip이 유효하지 않은 기록은 Build가 오류로 돌려준다).
bool IsClippedAway(const PaintBox& box) noexcept {
    return box.hasClip &&
           (box.emptyClip || (box.clip.IsValid() && (box.clip.min.x == box.clip.max.x ||
                                                     box.clip.min.y == box.clip.max.y)));
}

// 기록이 쓰는 zone 수다(clip이 없으면 zone도 없다).
uint32 ZoneCountOf(const PaintBox& box) noexcept {
    return box.hasClip ? box.clipZoneCount : 0;
}

// 기록이 쓰는 zone 범위의 시작이다(zone이 없으면 0).
uint32 ZoneFirstOf(const PaintBox& box) noexcept {
    return ZoneCountOf(box) != 0 ? box.clipZoneFirst : 0;
}

// zone 범위가 풀 안인지다.
bool IsZoneRange(Span<const ClipZone> pool, uint32 first, uint32 count) noexcept {
    return first <= pool.Size() && count <= pool.Size() - first;
}

// 두 zone 목록의 내용이 같은지다.
bool SameZones(Span<const ClipZone> left, Span<const ClipZone> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// 유리 명령 정점이다(43.7절 3): 명령 공간 사각형 bounds를 AA 여유만큼 넓혀(43.10절 4) 공간 변환으로
// 옮기고, 색 칸에 명령 공간 위치와 bounds 크기를 싣는다(혼자인 유리는 bounds가 (0, 0, 크기)라 LQ1
// 지역 상자와 같다).
Result<void> AppendGlassVertices(const AffineTransform2D& space, const Box2<float>& bounds,
                                 Array<DrawVertex>& vertices) noexcept {
    const Vec2 size = bounds.Size();
    const float margin = AaMarginLocal(space);
    const Box2<float> drawn = bounds.ExpandedBy({margin, margin});
    const Vec2 corners[] = {
        drawn.min, {drawn.max.x, drawn.min.y}, drawn.max, {drawn.min.x, drawn.max.y}};
    for (const Vec2 corner : corners) {
        const Vec2 position = space.Apply(corner);
        if (!position.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto added = vertices.TryPushBack(
            {position, {}, LinearColor{corner.x, corner.y, size.x, size.y}, Vec4{}});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 흐림·유리 명령은 정점 색 칸에 지역 상자(위치·크기)를 싣는다(18.9절·43.5절 2).
bool UsesLocalBox(PaintOperation operation) noexcept {
    return operation == PaintOperation::BlurBackdrop || operation == PaintOperation::BlurToBuffer ||
           operation == PaintOperation::Glass;
}

// 가장 가까운 정수다(.5는 올림 — UE FMath::RoundToFloat).
float SnapCoordinate(float value) noexcept {
    return math::Floor(value + 0.5f);
}

// [first, 끝) 정점을 맞춘다(52.2절 2·4). 벡터 래스터 상자(snapSize)가 회전·기울기 없는 변환이면
// 왼쪽 위만 맞추고 크기를 래스터 화소 크기로 둬 텍셀 1:1로 놓는다(반전 변환도 같은 사각형이다).
// 아니면 꼭짓점마다 x·y를 맞춘다. 위치만 바꾸고 uv·색·머티리얼 칸은 그대로다. 맞추지 않는
// 요소(거리장 글리프·삼각형·흐림·유리·AA·대시 선 — 52.2절 3)는 기록 때 pixelSnap이 거짓이다.
void SnapVertices(const PaintBox& box, Array<DrawVertex>& vertices, usize first) noexcept {
    if (!box.pixelSnap || first >= vertices.Size()) {
        return;
    }

    const AffineTransform2D& render = box.geometry.render;
    // 상자 기록은 늘 꼭짓점 넷이다(AppendVertices).
    const bool raster = box.kind == PaintBoxKind::Box && box.snapSize.x > 0 && box.snapSize.y > 0 &&
                        render.m01 == 0 && render.m10 == 0;
    if (raster) {
        Vec2 low = vertices[first].position;
        Vec2 high = low;
        for (usize i = first + 1; i < vertices.Size(); ++i) {
            const Vec2 position = vertices[i].position;
            low = {math::Min(low.x, position.x), math::Min(low.y, position.y)};
            high = {math::Max(high.x, position.x), math::Max(high.y, position.y)};
        }

        const Vec2 origin{SnapCoordinate(low.x), SnapCoordinate(low.y)};
        const Vec2 middle{(low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f};
        for (usize i = first; i < vertices.Size(); ++i) {
            Vec2& position = vertices[i].position;
            position = {position.x < middle.x ? origin.x : origin.x + box.snapSize.x,
                        position.y < middle.y ? origin.y : origin.y + box.snapSize.y};
        }

        return;
    }

    for (usize i = first; i < vertices.Size(); ++i) {
        Vec2& position = vertices[i].position;
        position = {SnapCoordinate(position.x), SnapCoordinate(position.y)};
    }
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

    // 흐림 합성은 덮음이 사각형 밖 1 지역 단위까지라 정점 사각형을 AA 여유만큼 넓힌다(43.10절 4).
    // 지역 상자 칸의 위치는 넓힌 모서리 값이고 크기는 넓히기 전 값이다. BlurToBuffer는 합성하지
    // 않아 넓히지 않는다.
    const float margin =
        box.operation == PaintOperation::BlurBackdrop ? AaMarginLocal(box.geometry.render) : 0.0f;
    const Vec2 corners[] = {{-margin, -margin},
                            {size.x + margin, -margin},
                            {size.x + margin, size.y + margin},
                            {-margin, size.y + margin}};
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
        (!math::IsFinite(box.blurStrength) || box.blurStrength < 0)) {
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

    SnapVertices(box, vertices, vertices.Size() - QuadVertexCount);
    return Result<void>::Success();
}

} // namespace

DrawBatch::DrawBatch(Allocator& allocator) noexcept
    : vertices_(allocator), indices_(allocator), commands_(allocator), scratchVertices_(allocator),
      scratchIndices_(allocator), scratchCommands_(allocator), glass_(allocator),
      scratchGlass_(allocator), clipZones_(allocator), scratchClipZones_(allocator),
      scratchGlassChunks_(allocator), scratchGlassChunkOf_(allocator), scratchOrder_(allocator),
      firstVertex_(allocator), scratchFirstVertex_(allocator), changedVertices_(allocator),
      scratchRanges_(allocator) {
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
    Array<GlassDraw>& glass = scratchGlass_;
    order.Clear();
    glass.Clear();
    scratchClipZones_.Clear();
    lastZoneFirst_ = 0;
    lastZoneCount_ = 0;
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

    auto grouped = GroupGlass(list);
    if (!grouped) {
        return grouped;
    }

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
        // 유리는 첫 멤버 자리에서 명령 하나를 그리고 뒤 멤버는 건너뛴다(43.7절 3). 정점만 갱신하는
        // 길(Update)은 유리를 거치지 않아(CacheRoot가 다시 조립) 정점 자리를 기록하지 않는다.
        if (box.operation == PaintOperation::Glass) {
            const uint32 chunkIndex = scratchGlassChunkOf_[i];
            if (chunkIndex == NoGlassChunk || scratchGlassChunks_[chunkIndex].leader != i) {
                continue;
            }

            const GlassChunk& chunk = scratchGlassChunks_[chunkIndex];
            auto appended = AppendGlassVertices(chunk.first->space.render, chunk.bounds, vertices);
            if (!appended) {
                return appended;
            }

            const uint32 quadIndices[] = {first, first + 1, first + 2, first, first + 2, first + 3};
            for (const uint32 index : quadIndices) {
                auto added = indices.TryPushBack(index);
                if (!added) {
                    return added;
                }
            }

            DrawCommand command;
            command.firstIndex = firstIndex;
            command.indexCount = QuadIndexCount;
            command.hasClip = chunk.hasClip;
            command.clip = chunk.clip;
            if (chunk.clipZoneCount != 0) {
                auto placed = PlaceClipZones(list, chunk.clipZoneFirst, chunk.clipZoneCount,
                                             command.clipZoneFirst);
                if (!placed) {
                    return placed;
                }

                command.clipZoneCount = chunk.clipZoneCount;
            }

            command.operation = PaintOperation::Glass;
            command.cornerRadius = chunk.draw.shapes[0].cornerRadius;
            // 거리장 페이지는 텍스처 명령과 같은 길로 장치 텍스처를 푼다(43.8절 5).
            command.resource = chunk.draw.fieldResource;
            command.glassIndex = static_cast<uint32>(glass.Size());
            auto copied = glass.TryPushBack(chunk.draw);
            if (!copied) {
                return copied;
            }

            auto added = commands.TryPushBack(command);
            if (!added) {
                return added;
            }

            continue;
        }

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

            // 비AA 실선의 맞춤은 LineBuilder가 중심선 점에서 한다(UE LineList — 사각형 꼭짓점을
            // 다시 맞추지 않는다). AA·대시 선과 삼각형은 맞추지 않는다.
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
                     last.outlineColor == box.outlineColor && last.shadowSigma == box.shadowSigma &&
                     last.shadowOffset == box.shadowOffset &&
                     last.shadowSpread == box.shadowSpread &&
                     last.shadowSourceRadius == box.shadowSourceRadius));
        };
        const auto sameLine = [&](const DrawCommand& last) noexcept {
            return last.line == line && (!line || last.insideFilterU == insideFilterU);
        };
        // zone 목록을 명령 풀로 옮긴다. 직전과 내용이 같으면 같은 범위라 범위 비교가 내용
        // 비교다(45.7절 SH-F4 2항 — 같은 zone 목록끼리만 묶는다).
        const uint32 zoneCount = ZoneCountOf(box);
        uint32 zoneFirst = 0;
        if (zoneCount != 0) {
            auto placed = PlaceClipZones(list, box.clipZoneFirst, zoneCount, zoneFirst);
            if (!placed) {
                return placed;
            }
        }

        if (box.operation == PaintOperation::Draw && !commands.IsEmpty() &&
            commands[commands.Size() - 1].operation == PaintOperation::Draw &&
            commands[commands.Size() - 1].hasClip == box.hasClip &&
            commands[commands.Size() - 1].resource == box.resource &&
            commands[commands.Size() - 1].material == box.material &&
            commands[commands.Size() - 1].noEncode == box.noEncode &&
            commands[commands.Size() - 1].blend == box.blend &&
            (!box.hasClip || commands[commands.Size() - 1].clip == box.clip) &&
            commands[commands.Size() - 1].clipZoneCount == zoneCount &&
            (zoneCount == 0 || commands[commands.Size() - 1].clipZoneFirst == zoneFirst) &&
            sameRoundedBox(commands[commands.Size() - 1]) &&
            sameLine(commands[commands.Size() - 1]) &&
            SameDistanceFieldBatch(commands[commands.Size() - 1].distanceField,
                                   box.distanceField)) {
            commands[commands.Size() - 1].indexCount += indexCount;
        } else {
            DrawCommand command;
            command.firstIndex = firstIndex;
            command.indexCount = indexCount;
            command.hasClip = box.hasClip;
            command.clip = box.clip;
            command.clipZoneFirst = zoneFirst;
            command.clipZoneCount = zoneCount;
            command.resource = box.resource;
            command.material = box.material;
            command.noEncode = box.noEncode;
            command.blend = box.blend;
            command.operation = box.operation;
            command.cornerRadius = box.cornerRadius;
            command.roundedBox = box.roundedBox;
            command.roundedSize = box.roundedSize;
            command.outlineWidth = box.outlineWidth;
            command.outlineColor = box.outlineColor;
            command.shadowSigma = box.shadowSigma;
            command.shadowOffset = box.shadowOffset;
            command.shadowSpread = box.shadowSpread;
            command.shadowSourceRadius = box.shadowSourceRadius;
            command.line = line;
            command.insideFilterU = insideFilterU;
            command.blurStrength = box.blurStrength;
            command.blurKernel = box.blurKernel;
            command.distanceField = box.distanceField;
            auto added = commands.TryPushBack(command);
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
    Array<GlassDraw> oldGlass = Move(glass_);
    Array<ClipZone> oldZones = Move(clipZones_);
    vertices_ = Move(scratchVertices_);
    indices_ = Move(scratchIndices_);
    commands_ = Move(scratchCommands_);
    glass_ = Move(scratchGlass_);
    clipZones_ = Move(scratchClipZones_);
    scratchVertices_ = Move(oldVertices);
    scratchIndices_ = Move(oldIndices);
    scratchCommands_ = Move(oldCommands);
    scratchGlass_ = Move(oldGlass);
    scratchClipZones_ = Move(oldZones);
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

Span<const GlassDraw> DrawBatch::Glass() const noexcept {
    return glass_.View();
}

Span<const ClipZone> DrawBatch::ClipZones() const noexcept {
    return clipZones_.View();
}

Result<void> DrawBatch::PlaceClipZones(const PaintList& list, uint32 sourceFirst, uint32 count,
                                       uint32& first) noexcept {
    const Span<const ClipZone> pool = list.ClipZones();
    if (!IsZoneRange(pool, sourceFirst, count)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const ClipZone> source = pool.Slice(sourceFirst, count);
    for (const ClipZone& zone : source) {
        if (!zone.topLeft.IsFinite() || !zone.topRight.IsFinite() || !zone.bottomLeft.IsFinite() ||
            !zone.bottomRight.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (lastZoneCount_ == count &&
        SameZones(scratchClipZones_.View().Slice(lastZoneFirst_, lastZoneCount_), source)) {
        first = lastZoneFirst_;
        return Result<void>::Success();
    }

    if (scratchClipZones_.Size() > NumericLimits<uint32>::Max() - count) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    const usize start = scratchClipZones_.Size();
    auto appended = scratchClipZones_.TryAppend(source);
    if (!appended) {
        return appended;
    }

    first = static_cast<uint32>(start);
    lastZoneFirst_ = first;
    lastZoneCount_ = count;
    return Result<void>::Success();
}

uint64 DrawBatch::GlassGroupOverflows() const noexcept {
    return glassGroupOverflows_;
}

uint64 DrawBatch::GlassFieldPageSplits() const noexcept {
    return glassFieldPageSplits_;
}

Result<void> DrawBatch::GroupGlass(const PaintList& list) noexcept {
    const Span<const PaintBox> boxes = list.Boxes();
    const Span<const GlassPaint> pool = list.Glass();
    scratchGlassChunks_.Clear();
    auto sized = scratchGlassChunkOf_.TryResize(scratchOrder_.Size());
    if (!sized) {
        return sized;
    }

    const Span<const ClipZone> zones = list.ClipZones();
    // 같은 그룹이어도 zone 목록 내용이 다르면 다른 명령이다(45.7절 SH-F4 2항).
    const auto sameCommand = [zones](const GlassChunk& chunk, const PaintBox& box,
                                     const GlassPaint& paint) noexcept {
        return chunk.first->group == paint.group && chunk.hasClip == box.hasClip &&
               (!box.hasClip || chunk.clip == box.clip) && chunk.first->style == paint.style &&
               chunk.first->space == paint.space &&
               SameZones(zones.Slice(chunk.clipZoneFirst, chunk.clipZoneCount),
                         zones.Slice(ZoneFirstOf(box), ZoneCountOf(box)));
    };
    for (usize i = 0; i < scratchOrder_.Size(); ++i) {
        scratchGlassChunkOf_[i] = NoGlassChunk;
        const PaintBox& box = boxes[scratchOrder_[i].index];
        if (box.operation != PaintOperation::Glass || IsClippedAway(box)) {
            continue;
        }

        if (box.glassIndex >= pool.Size() ||
            !IsZoneRange(zones, ZoneFirstOf(box), ZoneCountOf(box))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const GlassPaint& paint = pool[box.glassIndex];
        // 같은 그룹의 가장 최근 명령에 더한다. 차 있으면 새 명령을 이 멤버 자리에 시작한다.
        usize chunk = scratchGlassChunks_.Size();
        if (paint.group != NoGlassGroup) {
            for (usize c = scratchGlassChunks_.Size(); c-- > 0;) {
                if (sameCommand(scratchGlassChunks_[c], box, paint)) {
                    chunk = c;
                    break;
                }
            }
        }

        // 한 명령은 거리장 페이지 하나만 묶는다(43.8절 5). 다른 페이지의 멤버는 새 명령을 시작한다.
        const SlotHandle fieldPage = paint.shape.field.resource;
        if (chunk < scratchGlassChunks_.Size() && !fieldPage.IsNull() &&
            !scratchGlassChunks_[chunk].draw.fieldResource.IsNull() &&
            scratchGlassChunks_[chunk].draw.fieldResource != fieldPage) {
            chunk = scratchGlassChunks_.Size();
            ++glassFieldPageSplits_;
            if (!glassFieldPageWarned_) {
                glassFieldPageWarned_ = true;
                Log::Warning(LogUiDrawBatch,
                             "A glass group has shapes on different distance field pages in one "
                             "clip; the shapes on another page are drawn as a separate glass "
                             "command and do not merge with the first");
            }
        } else if (chunk < scratchGlassChunks_.Size() &&
                   scratchGlassChunks_[chunk].draw.shapeCount == MaxGlassGroupShapes) {
            chunk = scratchGlassChunks_.Size();
            ++glassGroupOverflows_;
            if (!glassOverflowWarned_) {
                glassOverflowWarned_ = true;
                Log::Warning(LogUiDrawBatch,
                             "A glass group has more than {Max} shapes in one clip; the rest are "
                             "drawn as a separate glass command and do not merge with the first",
                             MaxGlassGroupShapes);
            }
        }

        if (chunk == scratchGlassChunks_.Size()) {
            GlassChunk made;
            made.leader = i;
            made.first = &paint;
            made.hasClip = box.hasClip;
            made.clip = box.clip;
            made.clipZoneFirst = ZoneFirstOf(box);
            made.clipZoneCount = ZoneCountOf(box);
            made.draw.style = paint.style;
            made.bounds = paint.shape.rect;
            auto added = scratchGlassChunks_.TryPushBack(made);
            if (!added) {
                return added;
            }
        }

        GlassChunk& target = scratchGlassChunks_[chunk];
        if (!fieldPage.IsNull()) {
            target.draw.fieldResource = fieldPage;
        }

        GlassShape shape = paint.shape;
        shape.opacity *= paint.opacity;
        target.draw.shapes[target.draw.shapeCount++] = shape;
        target.bounds = target.bounds.Union(shape.rect);
        scratchGlassChunkOf_[i] = static_cast<uint32>(chunk);
    }

    // 둘 이상 합친 명령은 smooth min이 부푸는 만큼(접기마다 k/4 — 43.10절 3) 영역을 넓힌다.
    for (usize c = 0; c < scratchGlassChunks_.Size(); ++c) {
        GlassChunk& chunk = scratchGlassChunks_[c];
        if (chunk.draw.shapeCount > 1) {
            const float folds = static_cast<float>(chunk.draw.shapeCount - 1);
            const float grow = chunk.draw.style.mergeDistance * GlassMergeBulge * folds;
            chunk.bounds = chunk.bounds.ExpandedBy({grow, grow});
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
