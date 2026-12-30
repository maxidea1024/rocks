#include <Renderer/SimpleElementVertices.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <RenderData/EditorPicking.h>
#include <Renderer/RenderView.h>
#include <Shared/EditorPickLayout.h>

// 단순 요소 → view별 clip 정점이다(Docs/Design/Renderer 39.5a절 RS13a).
namespace rocks::render {

namespace {

// 정점 수(1픽셀 선 둘, 사각형 여섯 — 삼각형 둘, 삼각형 셋)다.
constexpr uint32 SimpleLineVertices = 2;
constexpr uint32 SimpleQuadVertices = 6;
constexpr uint32 SimpleTriangleVertices = 3;
// 근평면으로 자른 삼각형의 꼭짓점 상한(삼각형 꼭짓점 셋 + 잘린 변 하나가 더하는 하나)이다.
constexpr uint32 SimpleClippedPolygonMax = 4;
// 화면 길이가 이보다 짧은 두꺼운 선은 가로 방향으로 펼친다(방향이 없다).
constexpr double SimpleElementMinScreenLength = 1.0e-9;

// sRGB RGBA8 색의 채널 수와 채널 bit 수다.
constexpr uint32 SimpleColorChannels = 4;
constexpr uint32 SimpleColorChannelBits = 8;
constexpr uint32 SimpleColorChannelMask = 0xFFu;

struct ClipPoint {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 0.0;
};

// 색을 가진 삼각형 꼭짓점이다(39.5f절).
struct ColoredPoint {
    ClipPoint point;
    uint32 color = 0;
};

// 정점을 만드는 view 행렬(Jittered·NoJitter 중 하나)과 카메라 위치다.
struct SimpleClipProjector {
    const Mat4d& translatedWorldToClip;
    const Mat4d& clipToTranslatedWorld;
    Vec3d cameraLocation;
};

SimpleClipProjector ProjectorOf(const RenderView& view,
                                SimpleElementProjection projection) noexcept {
    return projection == SimpleElementProjection::NoJitter
               ? SimpleClipProjector{view.translatedWorldToClipNoJitter,
                                     view.clipToTranslatedWorldNoJitter, view.cameraLocation}
               : SimpleClipProjector{view.translatedWorldToClip, view.clipToTranslatedWorld,
                                     view.cameraLocation};
}

ClipPoint Project(const SimpleClipProjector& projector, const Vec3d& world) noexcept {
    const Vec3d relative = world - projector.cameraLocation;
    const Vec4d clip = projector.translatedWorldToClip.TransformVector4(
        Vec4d(relative.x, relative.y, relative.z, 1.0));
    return ClipPoint{clip.x, clip.y, clip.z, clip.w};
}

// point의 장치 깊이(z / w)에 bias를 더한 clip 좌표다. w를 곱해 두면 선을 따라가는 보간에서도 같은
// 값이 더해진다.
ClipPoint Biased(const ClipPoint& point, float bias) noexcept {
    return ClipPoint{point.x, point.y, point.z + bias * point.w, point.w};
}

ClipPoint Lerp(const ClipPoint& a, const ClipPoint& b, double t) noexcept {
    return ClipPoint{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
                     a.w + (b.w - a.w) * t};
}

// 두 색을 채널마다 섞는다(셰이더가 정점 색을 보간하는 공간과 같은 sRGB 값 — 가까운 정수).
uint32 LerpColor(uint32 a, uint32 b, double t) noexcept {
    uint32 result = 0;
    for (uint32 channel = 0; channel < SimpleColorChannels; ++channel) {
        const uint32 shift = channel * SimpleColorChannelBits;
        const double from = (a >> shift) & SimpleColorChannelMask;
        const double to = (b >> shift) & SimpleColorChannelMask;
        result |= static_cast<uint32>(from + (to - from) * t + 0.5) << shift;
    }

    return result;
}

SimpleElementVertex VertexOf(const ClipPoint& point, uint32 color) noexcept {
    SimpleElementVertex vertex;
    vertex.clip[0] = static_cast<float>(point.x);
    vertex.clip[1] = static_cast<float>(point.y);
    vertex.clip[2] = static_cast<float>(point.z);
    vertex.clip[3] = static_cast<float>(point.w);
    vertex.color = color;
    return vertex;
}

// point를 화면에서 (dx, dy) 픽셀 옮긴 clip 좌표다(깊이 z·w는 그대로 — UE와 같다).
ClipPoint Offset(const ClipPoint& point, double dx, double dy, double halfWidth,
                 double halfHeight) noexcept {
    return ClipPoint{point.x + dx / halfWidth * point.w, point.y + dy / halfHeight * point.w,
                     point.z, point.w};
}

// 사각형(꼭짓점 넷 — 둘레 순)을 삼각형 둘로 붙인다. 할당 실패면 false다.
bool PushQuad(Array<SimpleElementVertex>& out, const ClipPoint (&corners)[4],
              uint32 color) noexcept {
    const uint32 order[SimpleQuadVertices] = {0, 1, 2, 0, 2, 3};
    if (!out.TryEnsureCapacity(out.Size() + SimpleQuadVertices)) {
        return false;
    }

    for (const uint32 corner : order) {
        (void)out.TryPushBack(VertexOf(corners[corner], color));
    }

    return true;
}

bool IsFiniteVector(const Vec3d& value) noexcept {
    return value.IsFinite();
}

// 요소의 정점 색이다(49.8절 SP-RN2c). 화면 그림은 그 색이고, hit proxy 그림은 id |
// EditorPickElementMarker다 — id 0은 그리지 않고, 범위 밖은 outOfRange로 세어 뺀다. 그리면 참이다.
bool SimpleElementColor(bool hitProxy, uint32 color, uint32 id, SimpleElementHitProxyBuild& stats,
                        uint32& out) noexcept {
    if (!hitProxy) {
        out = color;
        return true;
    }

    if (id == 0) {
        return false;
    }

    if (id > EditorPickMaxElementProxies) {
        ++stats.outOfRange;
        return false;
    }

    stats.maxElementId = math::Max(stats.maxElementId, id);
    out = id | EditorPickElementMarker;
    return true;
}

// 삼각형(clip 좌표)을 w ≥ SimpleElementMinClipW 쪽으로 자른다(Sutherland–Hodgman — 평면 하나).
// 새 꼭짓점의 색은 두 끝 색을 같은 비율로 섞는다. 결과 꼭짓점 수(0, 3, 4)다.
uint32 ClipTriangleToNear(const ColoredPoint (&input)[SimpleTriangleVertices],
                          ColoredPoint (&output)[SimpleClippedPolygonMax]) noexcept {
    uint32 count = 0;
    for (uint32 index = 0; index < SimpleTriangleVertices; ++index) {
        const ColoredPoint& current = input[index];
        const ColoredPoint& next = input[(index + 1) % SimpleTriangleVertices];
        const bool currentInside = current.point.w >= SimpleElementMinClipW;
        const bool nextInside = next.point.w >= SimpleElementMinClipW;
        if (currentInside) {
            output[count++] = current;
        }

        if (currentInside != nextInside) {
            const double t =
                (SimpleElementMinClipW - current.point.w) / (next.point.w - current.point.w);
            output[count++] = ColoredPoint{Lerp(current.point, next.point, t),
                                           LerpColor(current.color, next.color, t)};
        }
    }

    return count;
}

// sprite 사각형(꼭짓점 넷 — 둘레 순, UV 넷)을 삼각형 둘로 붙인다. 할당 실패면 false다.
bool PushSpriteQuad(Array<SimpleElementVertex>& out, const ClipPoint (&corners)[4],
                    const float (&uvs)[4][2], float maskReference, float colorScale,
                    uint32 color) noexcept {
    const uint32 order[SimpleQuadVertices] = {0, 1, 2, 0, 2, 3};
    if (!out.TryEnsureCapacity(out.Size() + SimpleQuadVertices)) {
        return false;
    }

    for (const uint32 corner : order) {
        SimpleElementVertex vertex = VertexOf(corners[corner], color);
        vertex.texcoord[0] = uvs[corner][0];
        vertex.texcoord[1] = uvs[corner][1];
        vertex.texcoord[2] = maskReference;
        vertex.texcoord[3] = colorScale;
        (void)out.TryPushBack(vertex);
    }

    return true;
}

} // namespace

void SimpleElementViewVertices::Clear() noexcept {
    for (auto& collection : batches) {
        for (SimpleElementBatch& batch : collection) {
            batch.lines.Clear();
            batch.triangles.Clear();
            batch.occluders.Clear();
            batch.sprites.Clear();
            batch.spriteRuns.Clear();
        }
    }
}

bool SimpleElementViewVertices::IsEmpty() const noexcept {
    return VertexCount() == 0;
}

bool SimpleElementViewVertices::HasVertices(
    RenderSimpleElementCollection collection) const noexcept {
    for (const SimpleElementBatch& batch : batches[static_cast<uint32>(collection)]) {
        if (!batch.lines.IsEmpty() || !batch.triangles.IsEmpty() || !batch.sprites.IsEmpty()) {
            return true;
        }
    }

    return false;
}

uint32 SimpleElementViewVertices::VertexCount() const noexcept {
    usize count = 0;
    for (const auto& collection : batches) {
        for (const SimpleElementBatch& batch : collection) {
            count += batch.lines.Size() + batch.triangles.Size() + batch.sprites.Size();
        }
    }

    return static_cast<uint32>(count);
}

bool IsValidSimpleElementSet(const RenderSimpleElementSet& set) noexcept {
    // 그룹 가림은 합성 Foreground에만 있다(39.5f절 — 일반 경로와 World는 깊이 시험이 한다).
    if (set.occludesGroup && (set.group != RenderDepthGroup::Foreground ||
                              set.collection == RenderSimpleElementCollection::Normal)) {
        return false;
    }

    if (set.hitProxyOnTop && set.group != RenderDepthGroup::Foreground) {
        return false;
    }

    for (const RenderSimpleLine& line : set.lines) {
        if (!IsFiniteVector(line.start) || !IsFiniteVector(line.end) ||
            !math::IsFinite(line.thickness) || line.thickness < 0.0f ||
            !math::IsFinite(line.depthBias)) {
            return false;
        }
    }

    for (const RenderSimplePoint& point : set.points) {
        if (!IsFiniteVector(point.position) || !math::IsFinite(point.size) || point.size < 1.0f) {
            return false;
        }
    }

    for (const RenderSimpleTriangle& triangle : set.triangles) {
        if (!IsFiniteVector(triangle.a) || !IsFiniteVector(triangle.b) ||
            !IsFiniteVector(triangle.c)) {
            return false;
        }
    }

    for (const RenderSimpleSprite& sprite : set.sprites) {
        const bool finite = math::IsFinite(sprite.u0) && math::IsFinite(sprite.v0) &&
                            math::IsFinite(sprite.u1) && math::IsFinite(sprite.v1) &&
                            math::IsFinite(sprite.sizeX) && math::IsFinite(sprite.sizeY) &&
                            math::IsFinite(sprite.maskReference) &&
                            math::IsFinite(sprite.colorScale);
        if (sprite.texture.IsNull() || !IsFiniteVector(sprite.position) || !finite ||
            !(sprite.sizeX > 0.0f) || !(sprite.sizeY > 0.0f) || sprite.maskReference < 0.0f ||
            sprite.maskReference > 1.0f || sprite.colorScale < 0.0f) {
            return false;
        }
    }

    return true;
}

namespace {

// 화면 정점과 hit proxy 정점(hitProxy — 49.8절 SP-RN2c)을 같은 규칙으로 만든다.
void BuildVertices(const RenderView& view, Span<const RenderSimpleElementSet> sets,
                   IntVec2 pixelSize, uint32 collectionMask, SimpleElementProjection projection,
                   uint32 maxVertices, bool hitProxy, SimpleElementViewVertices& out,
                   SimpleElementHitProxyBuild& stats) noexcept {
    const double halfWidth = pixelSize.x * 0.5;
    const double halfHeight = pixelSize.y * 0.5;
    const SimpleClipProjector projector = ProjectorOf(view, projection);
    // 카메라 축(UE ClipToWorld.TransformVector((1, 0, 0)·(0, 1, 0)).GetSafeNormal())이다.
    const Vec3d cameraRight =
        projector.clipToTranslatedWorld.TransformVector(Vec3d(1.0, 0.0, 0.0)).NormalizedOr(Vec3d());
    const Vec3d cameraUp =
        projector.clipToTranslatedWorld.TransformVector(Vec3d(0.0, 1.0, 0.0)).NormalizedOr(Vec3d());
    uint32 total = out.VertexCount();
    uint32& dropped = stats.dropped;
    for (const RenderSimpleElementSet& set : sets) {
        const bool forView =
            set.view.IsNull() || (set.view.slot.index == view.id.slot.index &&
                                  set.view.slot.generation == view.id.slot.generation);
        if (!forView || (collectionMask & SimpleElementCollectionBit(set.collection)) == 0 ||
            !IsValidSimpleElementSet(set) || halfWidth <= 0.0 || halfHeight <= 0.0) {
            continue;
        }

        SimpleElementBatch& batch = hitProxy && set.hitProxyOnTop
                                        ? out.HitProxyTop(set.collection)
                                        : out.At(set.collection, set.group);
        for (const RenderSimpleLine& line : set.lines) {
            uint32 color = 0;
            if (!SimpleElementColor(hitProxy, line.color, line.hitProxy, stats, color)) {
                continue;
            }

            ClipPoint a = Biased(Project(projector, line.start), line.depthBias);
            ClipPoint b = Biased(Project(projector, line.end), line.depthBias);
            if (line.thickness <= 0.0f) {
                if (total + SimpleLineVertices > maxVertices ||
                    !batch.lines.TryEnsureCapacity(batch.lines.Size() + SimpleLineVertices)) {
                    ++dropped;
                    continue;
                }

                (void)batch.lines.TryPushBack(VertexOf(a, color));
                (void)batch.lines.TryPushBack(VertexOf(b, color));
                total += SimpleLineVertices;
                continue;
            }

            // 근평면으로 자른 뒤 화면 수직 방향으로 반 두께씩 펼친다.
            if (a.w < SimpleElementMinClipW && b.w < SimpleElementMinClipW) {
                continue;
            }

            if (a.w < SimpleElementMinClipW) {
                a = Lerp(a, b, (SimpleElementMinClipW - a.w) / (b.w - a.w));
            } else if (b.w < SimpleElementMinClipW) {
                b = Lerp(b, a, (SimpleElementMinClipW - b.w) / (a.w - b.w));
            }

            const double ax = a.x / a.w * halfWidth;
            const double ay = a.y / a.w * halfHeight;
            const double bx = b.x / b.w * halfWidth;
            const double by = b.y / b.w * halfHeight;
            const double length = math::Sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
            const double dirX = length < SimpleElementMinScreenLength ? 1.0 : (bx - ax) / length;
            const double dirY = length < SimpleElementMinScreenLength ? 0.0 : (by - ay) / length;
            const double half = line.thickness * 0.5;
            const double px = -dirY * half;
            const double py = dirX * half;
            const ClipPoint corners[4] = {Offset(a, px, py, halfWidth, halfHeight),
                                          Offset(b, px, py, halfWidth, halfHeight),
                                          Offset(b, -px, -py, halfWidth, halfHeight),
                                          Offset(a, -px, -py, halfWidth, halfHeight)};
            if (total + SimpleQuadVertices > maxVertices ||
                !PushQuad(batch.triangles, corners, color)) {
                ++dropped;
                continue;
            }

            total += SimpleQuadVertices;
        }

        for (const RenderSimplePoint& point : set.points) {
            uint32 color = 0;
            if (!SimpleElementColor(hitProxy, point.color, point.hitProxy, stats, color)) {
                continue;
            }

            const ClipPoint center = Project(projector, point.position);
            if (center.w < SimpleElementMinClipW) {
                continue;
            }

            const double half = point.size * 0.5;
            const ClipPoint corners[4] = {Offset(center, -half, -half, halfWidth, halfHeight),
                                          Offset(center, half, -half, halfWidth, halfHeight),
                                          Offset(center, half, half, halfWidth, halfHeight),
                                          Offset(center, -half, half, halfWidth, halfHeight)};
            if (total + SimpleQuadVertices > maxVertices ||
                !PushQuad(batch.triangles, corners, color)) {
                ++dropped;
                continue;
            }

            total += SimpleQuadVertices;
        }

        // 삼각형(39.5d절 RS13d1): 근평면으로 자른 다각형을 부채꼴 삼각형으로 붙인다(전부 뒤면
        // 없음). 그룹을 가리는 집합은 그 정점 구간을 남긴다(39.5f절 — hit proxy 그림은 자기 깊이를
        // 쓴다). 구간을 적을 자리가 없으면 삼각형도 그리지 않는다(가림 없이 그리면 틀린 그림이다).
        const bool occludes = set.occludesGroup && !hitProxy && !set.triangles.IsEmpty();
        const bool trianglesDrawable =
            !occludes || batch.occluders.TryEnsureCapacity(batch.occluders.Size() + 1);
        const uint32 firstTriangleVertex = static_cast<uint32>(batch.triangles.Size());
        if (!trianglesDrawable) {
            dropped += static_cast<uint32>(set.triangles.Size());
        }

        for (const RenderSimpleTriangle& triangle : set.triangles) {
            if (!trianglesDrawable) {
                break;
            }

            uint32 colors[SimpleTriangleVertices] = {};
            bool drawn = true;
            for (uint32 corner = 0; corner < SimpleTriangleVertices; ++corner) {
                // hit proxy id는 요소마다 하나라 한 번만 판정한다(범위 밖을 세 번 세지 않게).
                if (hitProxy && corner > 0) {
                    colors[corner] = colors[0];
                    continue;
                }

                drawn = drawn && SimpleElementColor(hitProxy, triangle.colors[corner],
                                                    triangle.hitProxy, stats, colors[corner]);
            }

            if (!drawn) {
                continue;
            }

            const ColoredPoint corners[SimpleTriangleVertices] = {
                {Project(projector, triangle.a), colors[0]},
                {Project(projector, triangle.b), colors[1]},
                {Project(projector, triangle.c), colors[2]}};
            ColoredPoint polygon[SimpleClippedPolygonMax];
            const uint32 count = ClipTriangleToNear(corners, polygon);
            if (count < SimpleTriangleVertices) {
                continue;
            }

            const uint32 vertices = (count - 2) * SimpleTriangleVertices;
            if (total + vertices > maxVertices ||
                !batch.triangles.TryEnsureCapacity(batch.triangles.Size() + vertices)) {
                ++dropped;
                continue;
            }

            for (uint32 fan = 1; fan + 1 < count; ++fan) {
                const uint32 order[SimpleTriangleVertices] = {0, fan, fan + 1};
                for (const uint32 corner : order) {
                    (void)batch.triangles.TryPushBack(
                        VertexOf(polygon[corner].point, polygon[corner].color));
                }
            }

            total += vertices;
        }

        const uint32 occluderVertices =
            static_cast<uint32>(batch.triangles.Size()) - firstTriangleVertex;
        if (occludes && occluderVertices != 0) {
            (void)batch.occluders.TryPushBack(
                SimpleElementRange{firstTriangleVertex, occluderVertices});
        }

        // sprite(39.5c2절 RS13c2 — UE BatchedElements): 카메라를 보는 world 사각형(위치 ± 카메라
        // 오른쪽 × sizeX ± 카메라 위 × sizeY), UV는 위가 v0다. 꼭짓점이 실제 3D 점이라 근평면은
        // 장치 clip이다. 같은 텍스처가 이어지면 run을 늘린다.
        for (const RenderSimpleSprite& sprite : set.sprites) {
            uint32 color = 0;
            if (!SimpleElementColor(hitProxy, sprite.color, sprite.hitProxy, stats, color)) {
                continue;
            }

            const Vec3d right = cameraRight * static_cast<double>(sprite.sizeX);
            const Vec3d up = cameraUp * static_cast<double>(sprite.sizeY);
            const ClipPoint corners[4] = {Project(projector, sprite.position - right - up),
                                          Project(projector, sprite.position + right - up),
                                          Project(projector, sprite.position + right + up),
                                          Project(projector, sprite.position - right + up)};
            const float uvs[4][2] = {{sprite.u0, sprite.v1},
                                     {sprite.u1, sprite.v1},
                                     {sprite.u1, sprite.v0},
                                     {sprite.u0, sprite.v0}};
            const uint32 first = static_cast<uint32>(batch.sprites.Size());
            if (total + SimpleQuadVertices > maxVertices ||
                !batch.spriteRuns.TryEnsureCapacity(batch.spriteRuns.Size() + 1) ||
                !PushSpriteQuad(batch.sprites, corners, uvs, sprite.maskReference,
                                sprite.colorScale, color)) {
                ++dropped;
                continue;
            }

            SimpleSpriteRun* last = batch.spriteRuns.IsEmpty()
                                        ? nullptr
                                        : &batch.spriteRuns[batch.spriteRuns.Size() - 1];
            if (last != nullptr && last->texture == sprite.texture &&
                last->firstVertex + last->vertexCount == first) {
                last->vertexCount += SimpleQuadVertices;
            } else {
                (void)batch.spriteRuns.TryPushBack(
                    SimpleSpriteRun{sprite.texture, first, SimpleQuadVertices});
            }

            total += SimpleQuadVertices;
        }
    }
}

} // namespace

uint32 BuildSimpleElementVertices(const RenderView& view, Span<const RenderSimpleElementSet> sets,
                                  IntVec2 pixelSize, uint32 collectionMask,
                                  SimpleElementProjection projection, uint32 maxVertices,
                                  SimpleElementViewVertices& out) noexcept {
    SimpleElementHitProxyBuild stats;
    BuildVertices(view, sets, pixelSize, collectionMask, projection, maxVertices, false, out,
                  stats);
    return stats.dropped;
}

SimpleElementHitProxyBuild
BuildSimpleElementHitProxyVertices(const RenderView& view, Span<const RenderSimpleElementSet> sets,
                                   IntVec2 pixelSize, uint32 collectionMask, uint32 maxVertices,
                                   SimpleElementViewVertices& out) noexcept {
    SimpleElementHitProxyBuild stats;
    BuildVertices(view, sets, pixelSize, collectionMask, SimpleElementProjection::NoJitter,
                  maxVertices, true, out, stats);
    return stats;
}

} // namespace rocks::render
