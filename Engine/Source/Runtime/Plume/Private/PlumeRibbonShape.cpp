#include <Plume/PlumeRibbonShape.h>

#include <Core/Math/MathUtility.h>
#include <Plume/PlumeRibbonGeneration.h>
#include <Plume/PlumeRibbonRendererProperties.h>

// Ribbon 단면이다(UE NiagaraRendererRibbons.cpp InitializeShape — Docs/Design/Plume/10-Renderers/
// 10.15-Pu7bRibbonVertexData.ko.md 10.15.3절).
namespace rocks {

namespace {

// UE InitializeShape의 고르기 범위다.
constexpr int32 ShapeMinCustomVertices = 3;
constexpr int32 ShapeMinTubeSubdivisions = 3;
constexpr int32 ShapeMaxTubeSubdivisions = 16;
constexpr int32 ShapeMinMultiPlaneCount = 2;
constexpr int32 ShapeMaxMultiPlaneCount = 16;
// 판 회전은 반 바퀴, 관 회전은 반대 방향 한 바퀴다(도).
constexpr float ShapeMultiPlaneSweepDegrees = 180.0f;
constexpr float ShapeTubeSweepDegrees = -360.0f;
constexpr float ShapeHalfWidth = 0.5f;
// 사각형 하나의 삼각형 수다.
constexpr int32 ShapeTrianglesPerPair = 2;

// UE FVector2f::GetRotated(도).
Vec2 ShapeRotated(const Vec2& value, float degrees) noexcept {
    const float radians = math::DegreesToRadians(degrees);
    const float c = math::Cos(radians);
    const float s = math::Sin(radians);
    return Vec2(c * value.x - s * value.y, s * value.x + c * value.y);
}

// UE FVector2D::GetSafeNormal(SMALL_NUMBER): 길이 제곱이 허용값보다 커야 정규화한다.
Vec2 ShapeSafeNormal(const Vec2& value) noexcept {
    const float squared = value.x * value.x + value.y * value.y;
    if (squared > PlumeRibbonSmallNumber) {
        const float scale = 1.0f / math::Sqrt(squared);
        return Vec2(value.x * scale, value.y * scale);
    }

    return Vec2(0.0f, 0.0f);
}

bool ShapeNearlyZero(const Vec2& value) noexcept {
    // UE FVector2f::IsNearlyZero 기본 허용값(KINDA_SMALL_NUMBER)이다.
    return math::Abs(value.x) <= math::KindaSmallNumber<float> &&
           math::Abs(value.y) <= math::KindaSmallNumber<float>;
}

Result<void> ShapeAddVertex(PlumeRibbonShape& out, const Vec2& position, const Vec2& normal,
                            float textureV) noexcept {
    PlumeRibbonShapeVertex vertex;
    vertex.position = position;
    vertex.normal = normal;
    vertex.textureV = textureV;
    return out.sliceVertices.TryPushBack(vertex);
}

Result<void> ShapeAddPair(PlumeRibbonShape& out, uint32 first, uint32 second) noexcept {
    if (auto pushed = out.slicePairs.TryPushBack(first); !pushed) {
        return pushed;
    }

    return out.slicePairs.TryPushBack(second);
}

// 이어진 정점 v·v + 1 쌍 count개다(Plane·Tube·Custom).
Result<void> ShapeAddStrip(PlumeRibbonShape& out, int32 count) noexcept {
    for (int32 vertex = 0; vertex < count; ++vertex) {
        const uint32 first = static_cast<uint32>(vertex);
        if (auto added = ShapeAddPair(out, first, first + 1); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ShapePlane(PlumeRibbonShape& out, int32 width, bool materialCulling) noexcept {
    out.shape = PlumeRibbonShapeMode::Plane;
    out.disableBackfaceCulling = !materialCulling;
    out.flipNormalToView = false;
    out.trianglesPerSegment = ShapeTrianglesPerPair * width;
    const float normalize = static_cast<float>(width > 0 ? width : 1);
    for (int32 vertex = 0; vertex <= width; ++vertex) {
        const float v = static_cast<float>(vertex) / normalize;
        if (auto added = ShapeAddVertex(out, Vec2(v - ShapeHalfWidth, 0.0f), Vec2(0.0f, 1.0f), v);
            !added) {
            return added;
        }
    }

    return ShapeAddStrip(out, width);
}

Result<void> ShapeMultiPlane(PlumeRibbonShape& out, int32 planes, int32 width, bool accurate,
                             bool materialCulling) noexcept {
    out.shape = PlumeRibbonShapeMode::MultiPlane;
    out.disableBackfaceCulling = !accurate && !materialCulling;
    out.flipNormalToView = !accurate;
    const int32 sides = accurate ? 2 : 1;
    out.trianglesPerSegment = ShapeTrianglesPerPair * planes * width * sides;
    const float normalize = static_cast<float>(width > 0 ? width : 1);
    for (int32 side = 0; side < sides; ++side) {
        const float normalY = side == 0 ? 1.0f : -1.0f;
        for (int32 plane = 0; plane < planes; ++plane) {
            const float degrees = (static_cast<float>(plane) / static_cast<float>(planes)) *
                                  ShapeMultiPlaneSweepDegrees;
            for (int32 vertex = 0; vertex <= width; ++vertex) {
                const float v = static_cast<float>(vertex) / normalize;
                const Vec2 position = ShapeRotated(Vec2(v - ShapeHalfWidth, 0.0f), degrees);
                const Vec2 normal = ShapeRotated(Vec2(0.0f, normalY), degrees);
                if (auto added = ShapeAddVertex(out, position, normal, v); !added) {
                    return added;
                }
            }
        }
    }

    const uint32 front = static_cast<uint32>(planes * (width + 1));
    for (int32 plane = 0; plane < planes; ++plane) {
        const uint32 base = static_cast<uint32>(plane * (width + 1));
        for (int32 vertex = 0; vertex < width; ++vertex) {
            const uint32 index = base + static_cast<uint32>(vertex);
            if (auto added = ShapeAddPair(out, index, index + 1); !added) {
                return added;
            }
        }

        if (accurate) {
            for (int32 vertex = 0; vertex < width; ++vertex) {
                const uint32 index = front + base + static_cast<uint32>(vertex);
                if (auto added = ShapeAddPair(out, index + 1, index); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ShapeTube(PlumeRibbonShape& out, int32 subdivisions, bool materialCulling) noexcept {
    out.shape = PlumeRibbonShapeMode::Tube;
    out.disableBackfaceCulling = !materialCulling;
    out.flipNormalToView = false;
    out.trianglesPerSegment = ShapeTrianglesPerPair * subdivisions;
    const float normalize = static_cast<float>(subdivisions > 0 ? subdivisions : 1);
    for (int32 vertex = 0; vertex <= subdivisions; ++vertex) {
        const float v = static_cast<float>(vertex) / normalize;
        const float degrees = v * ShapeTubeSweepDegrees;
        const Vec2 position = ShapeRotated(Vec2(-ShapeHalfWidth, 0.0f), degrees);
        const Vec2 normal = ShapeRotated(Vec2(-1.0f, 0.0f), degrees);
        if (auto added = ShapeAddVertex(out, position, normal, v); !added) {
            return added;
        }
    }

    return ShapeAddStrip(out, subdivisions);
}

Result<void> ShapeCustom(PlumeRibbonShape& out, const Array<PlumeRibbonShapeCustomVertex>& custom,
                         bool materialCulling) noexcept {
    const int32 count = static_cast<int32>(custom.Size());
    out.shape = PlumeRibbonShapeMode::Custom;
    out.disableBackfaceCulling = !materialCulling;
    out.flipNormalToView = false;
    out.trianglesPerSegment = ShapeTrianglesPerPair * count;
    bool customV = false;
    for (const PlumeRibbonShapeCustomVertex& vertex : custom) {
        // UE FMath::IsNearlyZero(float) 기본 허용값(SMALL_NUMBER).
        if (math::Abs(vertex.textureV) > PlumeRibbonSmallNumber) {
            customV = true;
            break;
        }
    }

    for (int32 vertex = 0; vertex <= count; ++vertex) {
        const PlumeRibbonShapeCustomVertex& source = custom[static_cast<usize>(vertex % count)];
        const Vec2 normal =
            ShapeNearlyZero(source.normal) ? ShapeSafeNormal(source.position) : source.normal;
        const float v =
            customV ? source.textureV : static_cast<float>(vertex) / static_cast<float>(count);
        if (auto added = ShapeAddVertex(out, source.position, normal, v); !added) {
            return added;
        }
    }

    return ShapeAddStrip(out, count);
}

} // namespace

void PlumeRibbonShape::Clear() noexcept {
    shape = PlumeRibbonShapeMode::Plane;
    sliceVertices.Clear();
    slicePairs.Clear();
    trianglesPerSegment = 0;
    disableBackfaceCulling = false;
    flipNormalToView = false;
}

Result<bool> PlumeBuildRibbonShape(const PlumeRibbonRendererProperties& ribbon,
                                   PlumeRibbonShape& out) noexcept {
    out.Clear();
    const bool materialCulling = ribbon.useMaterialBackfaceCulling;
    const int32 customCount = static_cast<int32>(ribbon.customVertices.Size());
    bool tooManyCustom = false;
    Result<void> built = Result<void>::Success();
    if (ribbon.shape == PlumeRibbonShapeMode::Custom && customCount >= ShapeMinCustomVertices &&
        static_cast<uint32>(customCount) <= PlumeRibbonMaxSlicePairs) {
        built = ShapeCustom(out, ribbon.customVertices, materialCulling);
    } else if (ribbon.shape == PlumeRibbonShapeMode::Tube &&
               ribbon.tubeSubdivisions >= ShapeMinTubeSubdivisions &&
               ribbon.tubeSubdivisions <= ShapeMaxTubeSubdivisions) {
        built = ShapeTube(out, ribbon.tubeSubdivisions, materialCulling);
    } else if (ribbon.shape == PlumeRibbonShapeMode::MultiPlane &&
               ribbon.multiPlaneCount >= ShapeMinMultiPlaneCount &&
               ribbon.multiPlaneCount <= ShapeMaxMultiPlaneCount) {
        built = ShapeMultiPlane(out, ribbon.multiPlaneCount, ribbon.WidthSegmentationCountClamped(),
                                ribbon.enableAccurateGeometry, materialCulling);
    } else {
        // Custom 정점이 FU13b 사각형 상한보다 많으면 Plane이다(PUD228 — 부르는 쪽이 경고).
        tooManyCustom = ribbon.shape == PlumeRibbonShapeMode::Custom &&
                        static_cast<uint32>(customCount) > PlumeRibbonMaxSlicePairs;
        built = ShapePlane(out, ribbon.WidthSegmentationCountClamped(), materialCulling);
    }

    if (!built) {
        out.Clear();
        return Result<bool>::Failure(built.Error());
    }

    return Result<bool>::Success(tooManyCustom);
}

} // namespace rocks
