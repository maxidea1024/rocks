// 텍스처 패치를 지형 정점 공간의 값으로 굳히기(Docs/Design/Terrain 15.5절 — UE
// LandscapeTexturePatch.cpp).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchStateKey.h"
#include "TerrainPatchTextureRead.h"
#include "TerrainPatchVertexRect.h"
#include "TerrainTexturePatchPlacement.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Patch/TerrainPatch.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TerrainTools/Patch/TerrainTexturePatchValue.h>

namespace rocks {

namespace {

// 이보다 작은 텍스처 scale은 이 값으로 본다(UE SMALL_NUMBER).
constexpr double PatchTextureMinScale = 1.0e-8;
// 크기를 모르는 텍스처는 사각형이 가장 넓어지는 해상도로 본다(coverage의 두 배).
constexpr IntVec2 PatchTextureUnknownSize{2, 2};
// 정점과 텍스처 uv가 이만큼보다 작게 다르면 같은 상태다.
constexpr double PatchTextureVertexStep = 1.0e-4;
constexpr double PatchTextureUvStep = 1.0e-6;

uint8 PatchTextureBlendFlags(TerrainPatchBlendMode mode) noexcept {
    switch (mode) {
    case TerrainPatchBlendMode::Additive:
        return TerrainAlphaCodec::FlagAdditive;
    case TerrainPatchBlendMode::Min:
        return TerrainAlphaCodec::FlagMin;
    case TerrainPatchBlendMode::Max:
        return TerrainAlphaCodec::FlagMax;
    case TerrainPatchBlendMode::AlphaBlend:
        break;
    }

    return TerrainAlphaCodec::FlagAlphaBlend;
}

double PatchTextureScale(double scale) noexcept {
    const double smallest = scale < 0.0 ? -PatchTextureMinScale : PatchTextureMinScale;
    return math::Abs(scale) < PatchTextureMinScale ? smallest : scale;
}

bool PatchTextureIsFinite(const TerrainPatchUvMapping& uv) noexcept {
    return uv.origin.IsFinite() && uv.stepX.IsFinite() && uv.stepY.IsFinite();
}

// x축에서 y축 쪽으로 도는 2D 회전이다(UE와 같은 yaw).
class PatchTextureRotation {
public:
    explicit PatchTextureRotation(double degrees) noexcept {
        math::SinCos(math::DegreesToRadians(degrees), sine_, cosine_);
    }

    Vec2d Rotate(const Vec2d& value) const noexcept {
        return Vec2d(value.x * cosine_ - value.y * sine_, value.x * sine_ + value.y * cosine_);
    }

    Vec2d Unrotate(const Vec2d& value) const noexcept {
        return Vec2d(value.x * cosine_ + value.y * sine_, value.y * cosine_ - value.x * sine_);
    }

private:
    double sine_ = 0.0;
    double cosine_ = 1.0;
};

// 정점을 모두 덮는 사각형을 모은다.
class PatchTextureBounds {
public:
    void Add(const TerrainPatchUvMapping& uv) noexcept {
        for (int32 corner = 0; corner < 4; ++corner) {
            const Vec2d vertex = uv.VertexAt(
                Vec2d(static_cast<double>(corner & 1), static_cast<double>(corner >> 1)));
            low_ =
                hasAny_ ? Vec2d(math::Min(low_.x, vertex.x), math::Min(low_.y, vertex.y)) : vertex;
            high_ = hasAny_ ? Vec2d(math::Max(high_.x, vertex.x), math::Max(high_.y, vertex.y))
                            : vertex;
            hasAny_ = true;
        }
    }

    TerrainVertexRect Rect() const noexcept {
        return TerrainPatchVertexRect(low_, high_);
    }

private:
    Vec2d low_;
    Vec2d high_;
    bool hasAny_ = false;
};

void PatchTextureAddPoint(TerrainPatchStateKey& key, const Vec2d& point, double step) noexcept {
    key.Add(math::Floor(point.x / step + 0.5));
    key.Add(math::Floor(point.y / step + 0.5));
}

// 텍스처의 자리는 패치가 덮는 정점 vertices의 세 모서리가 읽는 uv다: 거기서 uv가 같으면 읽는 값이
// 모두 같다. 텍스처 하나가 아주 작거나 멀리 놓여도 덮은 자리의 어긋남을 놓치지 않는다.
void PatchTextureAddTexture(TerrainPatchStateKey& key, const TerrainPatchTexture& texture,
                            const TerrainVertexRect& vertices) noexcept {
    key.Add(texture.state);
    key.Add(static_cast<uint8>(texture.channel));
    PatchTextureAddPoint(key, texture.uv.At(vertices.min.x, vertices.min.y), PatchTextureUvStep);
    PatchTextureAddPoint(key, texture.uv.At(vertices.max.x, vertices.min.y), PatchTextureUvStep);
    PatchTextureAddPoint(key, texture.uv.At(vertices.min.x, vertices.max.y), PatchTextureUvStep);
}

void PatchTextureAddLayer(TerrainPatchStateKey& key,
                          const TerrainPatchTextureLayer& layer) noexcept {
    PatchTextureBounds bounds;
    bounds.Add(layer.shape.uv);
    const TerrainVertexRect vertices = bounds.Rect();
    PatchTextureAddTexture(key, layer.value, vertices);
    key.Add(static_cast<uint8>(layer.alpha.HasValue() ? 1 : 0));
    if (layer.alpha) {
        PatchTextureAddTexture(key, *layer.alpha, vertices);
    }

    // 사각형의 세 모서리가 놓인 정점이다. 되돌릴 수 없는 사각형은 읽을 때 거절했다.
    for (const Vec2d& corner : {Vec2d(0.0, 0.0), Vec2d(1.0, 0.0), Vec2d(0.0, 1.0)}) {
        PatchTextureAddPoint(key, layer.shape.uv.VertexAt(corner), PatchTextureVertexStep);
    }

    key.Add(static_cast<float>(layer.shape.size.x));
    key.Add(static_cast<float>(layer.shape.size.y));
    key.Add(static_cast<float>(layer.shape.border.x));
    key.Add(static_cast<float>(layer.shape.border.y));
    key.Add(static_cast<float>(layer.shape.falloff));
    key.Add(static_cast<uint8>(layer.shape.isRectangle ? 1 : 0));
    key.Add(layer.blendFlags);
}

// layer가 읽는 텍스처 가운데 크기와 해시를 모르는 것의 오류다.
ErrorCode PatchTextureUnknown(const TerrainPatchTextureLayer& layer) noexcept {
    if (!layer.value.IsDescribed()) {
        return layer.value.failure;
    }

    return layer.alpha && !layer.alpha->IsDescribed() ? layer.alpha->failure : ErrorCode::None;
}

// 값이나 alpha 하나가 어디서 오는지다.
struct PatchTextureOrigin {
    static PatchTextureOrigin Asset(const AssetId& asset) noexcept {
        return PatchTextureOrigin{asset.value, false};
    }

    static PatchTextureOrigin Internal(const Guid& data) noexcept {
        return PatchTextureOrigin{data, true};
    }

    // 없으면 비었다: 소스가 None이거나 텍스처를 고르지 않았다. Internal은 데이터가 없어도 읽지
    // 못한 텍스처다.
    static Optional<PatchTextureOrigin> Of(TerrainPatchSourceKind source, const AssetId& asset,
                                           const Guid& data) noexcept {
        if (source == TerrainPatchSourceKind::Internal) {
            return Internal(data);
        }

        return source == TerrainPatchSourceKind::TextureAsset && !asset.IsNull()
                   ? Optional<PatchTextureOrigin>(Asset(asset))
                   : Optional<PatchTextureOrigin>();
    }

    Guid id;
    bool isInternal = false;
};

// 패치 하나를 읽는다.
class PatchTextureReader {
public:
    PatchTextureReader(const TerrainPatchTextureContext& context,
                       const TerrainTexturePatch& patch) noexcept
        : context_(context), patch_(patch) {
    }

    Result<bool> Read(TerrainPatch& out) noexcept {
        const Vec2d& coverage = patch_.UnscaledCoverage();
        const Vec3d scale = patch_.WorldScale3D();
        if (coverage.x <= 0.0 || coverage.y <= 0.0 || scale.x == 0.0 || scale.y == 0.0) {
            return Result<bool>::Success(false);
        }

        const auto placed = TerrainTexturePatchPlacement::Of(patch_, context_.frame);
        if (!placed || !placed.Value().IsUsable()) {
            return placed ? Result<bool>::Success(false) : Result<bool>::Failure(placed.Error());
        }

        placement_ = placed.Value();

        auto made = UniquePtr<TerrainTexturePatchValue>::TryMake(TerrainAllocator());
        if (!made) {
            return Result<bool>::Failure(made.Error());
        }

        TerrainTexturePatchValue& value = *made.Value();
        if (auto read = ReadHeight(value); !read) {
            return Result<bool>::Failure(read.Error());
        }

        if (auto read = ReadWeights(value); !read) {
            return Result<bool>::Failure(read.Error());
        }

        if (!value.height && value.weights.IsEmpty()) {
            return Result<bool>::Success(false);
        }

        if (value.height) {
            out.heightFailure = PatchTextureUnknown(value.height->layer);
            out.heightState = out.heightFailure == ErrorCode::None ? HeightState(out, *value.height)
                                                                   : ContentHash{};
        }

        if (!value.weights.IsEmpty()) {
            for (const TerrainPatchWeightTexture& weight : value.weights) {
                out.weightFailure = out.weightFailure == ErrorCode::None
                                        ? PatchTextureUnknown(weight.layer)
                                        : out.weightFailure;
            }

            out.weightState =
                out.weightFailure == ErrorCode::None ? WeightState(out, value) : ContentHash{};
        }

        out.vertices = bounds_.Rect();
        out.texture = Move(made.Value());
        return Result<bool>::Success(true);
    }

private:
    static ContentHash HeightState(const TerrainPatch& patch,
                                   const TerrainPatchHeightTexture& height) noexcept {
        TerrainPatchStateKey key(TerrainPatchSet::Version, TerrainMergeKind::Heightmap);
        key.Add(patch.layer);
        key.Add(patch.priority);
        PatchTextureAddLayer(key, height.layer);
        key.Add(static_cast<float>(height.scale));
        key.Add(height.zero);
        key.Add(static_cast<float>(height.offset));
        return key.Finish();
    }

    static ContentHash WeightState(const TerrainPatch& patch,
                                   const TerrainTexturePatchValue& value) noexcept {
        TerrainPatchStateKey key(TerrainPatchSet::Version, TerrainMergeKind::Weightmap);
        key.Add(patch.layer);
        key.Add(patch.priority);
        for (const TerrainPatchWeightTexture& weight : value.weights) {
            key.Add(weight.paintLayer.value);
            PatchTextureAddLayer(key, weight.layer);
        }

        return key.Finish();
    }

    // 정점 → 텍스처 uv다(UE FLandscapeTexturePatchTextureTransform::GetTransformAsMatrix).
    TerrainPatchUvMapping TextureUv(const TerrainTexturePatchShape& shape,
                                    const TerrainPatchTextureTransform& transform) const noexcept {
        const Vec2d scale(PatchTextureScale(transform.scale.x),
                          PatchTextureScale(transform.scale.y));
        const Vec2d size = shape.size * Vec2d(placement_.Scale().x, placement_.Scale().y);
        const PatchTextureRotation rotation(static_cast<double>(transform.rotation));
        if (transform.useWorldPosition) {
            const TerrainPatchUvMapping& world = placement_.World();
            // 텍스처의 가운데가 world 원점에 놓인다.
            Vec2d offset = transform.offset + scale / 2.0;
            Vec2d span = scale;
            if (!transform.useWorldUnitTiling) {
                offset = offset * size;
                span = span * size;
            }

            return TerrainPatchUvMapping{rotation.Unrotate(world.origin - offset) / span,
                                         rotation.Unrotate(world.stepX) / span,
                                         rotation.Unrotate(world.stepY) / span};
        }

        const Vec2d stretch = (transform.useWorldUnitTiling ? size : Vec2d(1.0, 1.0)) / scale;
        return TerrainPatchUvMapping{rotation.Rotate(shape.uv.origin * stretch) + transform.offset,
                                     rotation.Rotate(shape.uv.stepX * stretch),
                                     rotation.Rotate(shape.uv.stepY * stretch)};
    }

    // origin의 크기와 해시를 묻는다. 모르면 texture.failure에 까닭을 두고
    // PatchTextureUnknownSize다. 내부 데이터는 높이인지가 holdsHeights와 같아야 한다.
    IntVec2 Describe(const PatchTextureOrigin& origin, bool holdsHeights,
                     TerrainPatchTexture& texture) const noexcept {
        texture.id = origin.id;
        texture.isInternal = origin.isInternal;
        if (origin.isInternal) {
            texture.data = patch_.FindData(origin.id);
            if (!texture.data || texture.data->HoldsHeights() != holdsHeights) {
                texture.failure = texture.data ? ErrorCode::InvalidArgument : ErrorCode::NotFound;
                return PatchTextureUnknownSize;
            }

            texture.state = texture.data->State();
            texture.size = texture.data->Size();
            return texture.size;
        }

        if (context_.images == nullptr) {
            return PatchTextureUnknownSize;
        }

        const auto described = context_.images->Describe(AssetId{origin.id});
        if (!described) {
            texture.failure = described.Error();
            return PatchTextureUnknownSize;
        }

        if (described.Value().size.x <= 0 || described.Value().size.y <= 0) {
            texture.failure = ErrorCode::InvalidArgument;
            return PatchTextureUnknownSize;
        }

        texture.state = described.Value().state;
        texture.size = described.Value().size;
        return texture.size;
    }

    // holdsHeights는 높이를 읽는지다. 내부 데이터에서는 channel을 쓰지 않는다.
    Result<void> ReadLayer(const PatchTextureOrigin& origin, bool holdsHeights,
                           TerrainPatchImageChannel channel,
                           const TerrainPatchTextureTransform& transform,
                           const TerrainPatchAlphaSettings& alpha, TerrainPatchBlendMode blendMode,
                           TerrainPatchTextureLayer& out) noexcept {
        out.value.channel = origin.isInternal ? TerrainPatchImageChannel::Red : channel;
        out.shape = placement_.Shape(Describe(origin, holdsHeights, out.value));
        out.value.uv = TextureUv(out.shape, transform);
        out.blendFlags = PatchTextureBlendFlags(blendMode);
        ReadAlpha(alpha, out);

        if (!PatchTextureIsFinite(out.shape.uv) || !PatchTextureIsFinite(out.value.uv) ||
            (out.alpha && !PatchTextureIsFinite(out.alpha->uv)) || !out.shape.size.IsFinite() ||
            !math::IsFinite(out.shape.falloff) || !out.shape.uv.IsInvertible()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        bounds_.Add(out.shape.uv);
        return Result<void>::Success();
    }

    // out.value와 out.shape를 정한 뒤에 alpha 텍스처를 더한다.
    void ReadAlpha(const TerrainPatchAlphaSettings& alpha,
                   TerrainPatchTextureLayer& out) const noexcept {
        const bool isInternal = alpha.source == TerrainPatchAlphaSourceKind::Internal;
        if (alpha.source == TerrainPatchAlphaSourceKind::SourceTextureChannel) {
            // alpha 없이 담은 내부 데이터의 alpha는 1이다.
            if (out.value.isInternal && !(out.value.data && out.value.data->HoldsAlpha())) {
                return;
            }

            TerrainPatchTexture& same = out.alpha.Emplace(out.value);
            same.channel = out.value.isInternal ? TerrainPatchImageChannel::Alpha
                                                : ToTerrainPatchImageChannel(alpha.channel);
        } else if (isInternal || (alpha.source == TerrainPatchAlphaSourceKind::TextureAsset &&
                                  !alpha.texture.asset.IsNull())) {
            TerrainPatchTexture& other = out.alpha.Emplace();
            other.channel = isInternal ? TerrainPatchImageChannel::Red
                                       : ToTerrainPatchImageChannel(alpha.channel);
            (void)Describe(isInternal ? PatchTextureOrigin::Internal(alpha.data)
                                      : PatchTextureOrigin::Asset(alpha.texture.asset),
                           false, other);
            other.uv = TextureUv(out.shape, alpha.transform);
        }
    }

    Result<void> ReadHeight(TerrainTexturePatchValue& value) noexcept {
        const auto origin = PatchTextureOrigin::Of(
            patch_.HeightSource(), patch_.HeightTexture().asset, patch_.HeightData());
        if (!origin) {
            return Result<void>::Success();
        }

        // 내부 데이터는 heightmap 값이라 부호화 필드를 쓰지 않는다.
        const bool isNative =
            origin->isInternal ||
            patch_.HeightEncoding() == TerrainPatchHeightEncoding::NativePackedHeight;
        TerrainPatchHeightTexture& height = value.height.Emplace();
        if (auto read = ReadLayer(*origin, true,
                                  isNative ? TerrainPatchImageChannel::PackedHeight
                                           : ToTerrainPatchImageChannel(patch_.HeightChannel()),
                                  patch_.HeightTransform(), patch_.HeightAlpha(),
                                  patch_.BlendMode(), height.layer);
            !read) {
            return read;
        }

        height.scale = isNative ? 1.0
                                : TerrainHeightCodec::InverseHeightScale *
                                      patch_.WorldSpaceScale() / context_.frame.scale.z;
        height.zero = isNative ? TerrainHeightCodec::MidValue : patch_.ZeroInEncoding();
        if (patch_.AppliesComponentZScale()) {
            height.scale *= placement_.Scale().z;
        }

        const auto offset = TerrainTexturePatchPlacement::ZeroHeight(patch_, context_.frame);
        if (!offset) {
            return Result<void>::Failure(offset.Error());
        }

        height.offset = offset.Value();
        return math::IsFinite(height.scale) && math::IsFinite(height.zero) &&
                       math::IsFinite(height.offset)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 칠 layer의 정의 에셋이다. 지형에 없는 이름이거나 정의가 없으면 null이다.
    AssetId PaintLayer(const TerrainWeightPatch& weight) const noexcept {
        if (weight.editVisibility) {
            return EngineTerrainHoleLayerId;
        }

        const TerrainInfoLayer* const found =
            weight.layerName.IsNone() ? nullptr : context_.info.FindLayer(weight.layerName);
        return found != nullptr ? found->layerInfo : AssetId{};
    }

    Result<void> ReadWeights(TerrainTexturePatchValue& value) noexcept {
        // 같은 칠 layer의 뒤엣것은 앞의 것이 아무것도 칠하지 않아도 쓰지 않는다.
        Array<AssetId> seen(TerrainAllocator());
        for (const TerrainWeightPatch& weight : patch_.WeightPatches()) {
            const AssetId paintLayer = PaintLayer(weight);
            if (paintLayer.IsNull() || seen.Contains(paintLayer)) {
                continue;
            }

            if (auto added = seen.TryPushBack(paintLayer); !added) {
                return added;
            }

            const auto origin =
                PatchTextureOrigin::Of(weight.source, weight.texture.asset, weight.data);
            if (!origin) {
                continue;
            }

            TerrainPatchWeightTexture made;
            made.paintLayer = paintLayer;
            if (auto read = ReadLayer(
                    *origin, false, ToTerrainPatchImageChannel(weight.channel), weight.transform,
                    weight.overrideAlpha ? weight.alpha : patch_.WeightAlpha(),
                    weight.overrideBlendMode ? weight.blendMode : patch_.WeightBlendMode(),
                    made.layer);
                !read) {
                return read;
            }

            if (auto added = value.paintLayers.TryPushBack(paintLayer); !added) {
                return added;
            }

            if (auto added = value.weights.TryPushBack(Move(made)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    const TerrainPatchTextureContext& context_;
    const TerrainTexturePatch& patch_;
    TerrainTexturePatchPlacement placement_;
    PatchTextureBounds bounds_;
};

} // namespace

Result<bool> ReadTerrainTexturePatch(const TerrainPatchTextureContext& context,
                                     const TerrainTexturePatch& patch, TerrainPatch& out) noexcept {
    return PatchTextureReader(context, patch).Read(out);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
