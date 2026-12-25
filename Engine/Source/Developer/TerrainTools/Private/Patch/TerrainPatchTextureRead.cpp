// 텍스처 패치를 지형 정점 공간의 값으로 굳히기(Docs/Design/Terrain 15.5절 — UE
// LandscapeTexturePatch.cpp).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchStateKey.h"
#include "TerrainPatchTextureRead.h"
#include "TerrainPatchVertexRect.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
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

// 패치 하나를 읽는다.
class PatchTextureReader {
public:
    PatchTextureReader(const TerrainPatchTextureContext& context,
                       const TerrainTexturePatch& patch) noexcept
        : context_(context), patch_(patch), scale_(patch.WorldScale3D()) {
    }

    Result<bool> Read(TerrainPatch& out) noexcept {
        const Vec2d& coverage = patch_.UnscaledCoverage();
        if (coverage.x <= 0.0 || coverage.y <= 0.0 || scale_.x == 0.0 || scale_.y == 0.0) {
            return Result<bool>::Success(false);
        }

        if (auto placed = ReadPlacement(); !placed || !local_.IsInvertible()) {
            return placed ? Result<bool>::Success(false) : Result<bool>::Failure(placed.Error());
        }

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

    // 정점 → 패치 로컬(cm)과 world를 구한다. 패치는 지형과 같은 기울기로 놓이고 yaw만 자기
    // 것이다(UE GetPatchToWorldTransform). scale Z는 자리에 들지 않으므로 1로 둔다: 0이어도 된다.
    Result<void> ReadPlacement() noexcept {
        auto ground = Rotator<double>::TryFromQuaternion(context_.frame.rotation);
        auto own = Rotator<double>::TryFromQuaternion(patch_.WorldQuaternion());
        if (!ground || !own) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Rotator<double> rotation(ground.Value().pitch, own.Value().yaw, ground.Value().roll);
        const Transform patchToWorld(rotation.ToQuaternion(), patch_.WorldLocation(),
                                     Vec3d(scale_.x, scale_.y, 1.0));
        const Vec3d origin = context_.frame.TransformPoint(Vec3d::Zero());
        const Vec3d stepX = context_.frame.TransformVector(Vec3d(1.0, 0.0, 0.0));
        const Vec3d stepY = context_.frame.TransformVector(Vec3d(0.0, 1.0, 0.0));
        const auto localOrigin = patchToWorld.TryInverseTransformPoint(origin);
        const auto localX = patchToWorld.TryInverseTransformVector(stepX);
        const auto localY = patchToWorld.TryInverseTransformVector(stepY);
        if (!localOrigin || !localX || !localY) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        world_ = TerrainPatchUvMapping{Vec2d(origin.x, origin.y), Vec2d(stepX.x, stepX.y),
                                       Vec2d(stepY.x, stepY.y)};
        local_ = TerrainPatchUvMapping{Vec2d(localOrigin.Value().x, localOrigin.Value().y),
                                       Vec2d(localX.Value().x, localX.Value().y),
                                       Vec2d(localY.Value().x, localY.Value().y)};
        return PatchTextureIsFinite(world_) && PatchTextureIsFinite(local_)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 해상도가 resolution인 텍스처의 사각형이다. 끝 texel의 가운데가 coverage의 변에 놓이도록 반
    // texel씩 넓다(UE GetCoverageWithExtraPixel).
    TerrainTexturePatchShape Shape(IntVec2 resolution) const noexcept {
        const Vec2d texels(static_cast<double>(resolution.x), static_cast<double>(resolution.y));
        const Vec2d spans(math::Max(texels.x - 1.0, 1.0), math::Max(texels.y - 1.0, 1.0));
        TerrainTexturePatchShape shape;
        shape.size = patch_.UnscaledCoverage() / spans * texels;
        shape.uv = TerrainPatchUvMapping{local_.origin / shape.size + Vec2d(0.5, 0.5),
                                         local_.stepX / shape.size, local_.stepY / shape.size};
        shape.border = Vec2d(0.5, 0.5) / texels;
        shape.falloff = static_cast<double>(patch_.Falloff()) /
                        math::Min(math::Abs(scale_.x), math::Abs(scale_.y));
        shape.isRectangle = patch_.FalloffMode() == TerrainPatchFalloffMode::RoundedRectangle;
        return shape;
    }

    // 정점 → 텍스처 uv다(UE FLandscapeTexturePatchTextureTransform::GetTransformAsMatrix).
    TerrainPatchUvMapping TextureUv(const TerrainTexturePatchShape& shape,
                                    const TerrainPatchTextureTransform& transform) const noexcept {
        const Vec2d scale(PatchTextureScale(transform.scale.x),
                          PatchTextureScale(transform.scale.y));
        const Vec2d size = shape.size * Vec2d(scale_.x, scale_.y);
        const PatchTextureRotation rotation(static_cast<double>(transform.rotation));
        if (transform.useWorldPosition) {
            // 텍스처의 가운데가 world 원점에 놓인다.
            Vec2d offset = transform.offset + scale / 2.0;
            Vec2d span = scale;
            if (!transform.useWorldUnitTiling) {
                offset = offset * size;
                span = span * size;
            }

            return TerrainPatchUvMapping{rotation.Unrotate(world_.origin - offset) / span,
                                         rotation.Unrotate(world_.stepX) / span,
                                         rotation.Unrotate(world_.stepY) / span};
        }

        const Vec2d stretch = (transform.useWorldUnitTiling ? size : Vec2d(1.0, 1.0)) / scale;
        return TerrainPatchUvMapping{rotation.Rotate(shape.uv.origin * stretch) + transform.offset,
                                     rotation.Rotate(shape.uv.stepX * stretch),
                                     rotation.Rotate(shape.uv.stepY * stretch)};
    }

    // asset의 크기와 해시를 묻는다. 모르면 texture.failure에 까닭을 두고 PatchTextureUnknownSize다.
    IntVec2 Describe(const AssetId& asset, TerrainPatchTexture& texture) const noexcept {
        texture.asset = asset;
        if (context_.images == nullptr) {
            return PatchTextureUnknownSize;
        }

        const auto described = context_.images->Describe(asset);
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

    Result<void> ReadLayer(const AssetId& asset, TerrainPatchImageChannel channel,
                           const TerrainPatchTextureTransform& transform,
                           const TerrainPatchAlphaSettings& alpha, TerrainPatchBlendMode blendMode,
                           TerrainPatchTextureLayer& out) noexcept {
        out.value.channel = channel;
        out.shape = Shape(Describe(asset, out.value));
        out.value.uv = TextureUv(out.shape, transform);
        out.blendFlags = PatchTextureBlendFlags(blendMode);
        if (alpha.source == TerrainPatchAlphaSourceKind::SourceTextureChannel) {
            TerrainPatchTexture& same = out.alpha.Emplace(out.value);
            same.channel = ToTerrainPatchImageChannel(alpha.channel);
        } else if (alpha.source == TerrainPatchAlphaSourceKind::TextureAsset &&
                   !alpha.texture.asset.IsNull()) {
            TerrainPatchTexture& other = out.alpha.Emplace();
            other.channel = ToTerrainPatchImageChannel(alpha.channel);
            (void)Describe(alpha.texture.asset, other);
            other.uv = TextureUv(out.shape, alpha.transform);
        }

        if (!PatchTextureIsFinite(out.shape.uv) || !PatchTextureIsFinite(out.value.uv) ||
            (out.alpha && !PatchTextureIsFinite(out.alpha->uv)) || !out.shape.size.IsFinite() ||
            !math::IsFinite(out.shape.falloff) || !out.shape.uv.IsInvertible()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        bounds_.Add(out.shape.uv);
        return Result<void>::Success();
    }

    // world의 자리 point가 놓이는 높이다(heightmap 값, 지형의 z 0이 0).
    Result<double> HeightOf(const Vec3d& point) const noexcept {
        const auto local = context_.frame.TryInverseTransformPoint(point);
        return local ? Result<double>::Success(local.Value().z *
                                               TerrainHeightCodec::InverseHeightScale)
                     : Result<double>::Failure(local.Error());
    }

    Result<void> ReadHeight(TerrainTexturePatchValue& value) noexcept {
        const AssetId& asset = patch_.HeightTexture().asset;
        if (patch_.HeightSource() != TerrainPatchSourceKind::TextureAsset || asset.IsNull()) {
            return Result<void>::Success();
        }

        const bool isNative =
            patch_.HeightEncoding() == TerrainPatchHeightEncoding::NativePackedHeight;
        TerrainPatchHeightTexture& height = value.height.Emplace();
        if (auto read = ReadLayer(asset,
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
            height.scale *= scale_.z;
        }

        if (patch_.ZeroHeightMeaning() != TerrainPatchZeroHeight::TerrainZ) {
            const auto offset =
                HeightOf(patch_.ZeroHeightMeaning() == TerrainPatchZeroHeight::PatchZ
                             ? patch_.WorldLocation()
                             : Vec3d::Zero());
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            height.offset = offset.Value();
        }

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

            if (weight.source != TerrainPatchSourceKind::TextureAsset ||
                weight.texture.asset.IsNull()) {
                continue;
            }

            TerrainPatchWeightTexture made;
            made.paintLayer = paintLayer;
            if (auto read = ReadLayer(
                    weight.texture.asset, ToTerrainPatchImageChannel(weight.channel),
                    weight.transform, weight.overrideAlpha ? weight.alpha : patch_.WeightAlpha(),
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
    Vec3d scale_;
    // 정점 (x, y)의 world 자리와 패치 로컬 자리다(cm).
    TerrainPatchUvMapping world_;
    TerrainPatchUvMapping local_;
    PatchTextureBounds bounds_;
};

} // namespace

Result<bool> ReadTerrainTexturePatch(const TerrainPatchTextureContext& context,
                                     const TerrainTexturePatch& patch, TerrainPatch& out) noexcept {
    return PatchTextureReader(context, patch).Read(out);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
