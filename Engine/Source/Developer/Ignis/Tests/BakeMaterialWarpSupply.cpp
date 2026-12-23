#include "BakeMaterialWarpSupply.h"
#include "BakeMaterialTestInputs.h"

#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::bake_material_warp {

namespace warp_supply_file {

// 꼭짓점이 없는(픽셀 단계) 호출의 꼭짓점 번호다.
constexpr uint32 PixelCorner = bake_material::BakeMaterialCorners;
// 문맥 값마다의 칸 word 수다(Float2, Float4, Double3 = 성분마다 tile·offset, Float3x3, Float4x4).
constexpr uint32 TexCoordWords = 2;
constexpr uint32 VertexColorWords = 4;
constexpr uint32 WorldPositionWords = WarpWorldComponents * 2;
constexpr uint32 TangentWords = WarpTangentSide * WarpTangentSide;
constexpr uint32 CameraWords = WarpCameraSide * WarpCameraSide;

// 컬렉션 값의 자리 폭이다(asset마다 벡터 여덟, 벡터마다 성분 넷)와 소수부다.
constexpr uint32 CollectionVectorStep = 4;
constexpr uint64 CollectionAssetStep = 32;
constexpr uint64 CollectionAssets = 8;
constexpr float CollectionFraction = 0.25f;

} // namespace warp_supply_file

float WarpCollectionValue(Guid asset, uint32 vector, uint32 component) noexcept {
    using namespace warp_supply_file;
    const uint64 place = (asset.low % CollectionAssets) * CollectionAssetStep +
                         vector * CollectionVectorStep + component;
    return static_cast<float>(place) + CollectionFraction;
}

BakeMaterialWarpSupply::BakeMaterialWarpSupply(const WarpInputs& inputs,
                                               Span<const float> constants) noexcept
    : inputs_(inputs), constants_(constants),
      texCoord_(bake_material_test::ContextIndex("TexCoord")),
      vertexColor_(bake_material_test::ContextIndex("VertexColor")),
      worldPosition_(bake_material_test::ContextIndex("WorldPosition")),
      tangentToWorld_(bake_material_test::ContextIndex("TangentToWorld")),
      cameraView_(bake_material_test::ContextIndex("CameraViewToTranslatedWorld")) {
}

Result<void> BakeMaterialWarpSupply::Fill(uint32 context, uint32 channel, uint32 corner,
                                          uint32 lane, uint32* words, uint32 width) const noexcept {
    using namespace warp_supply_file;
    const bool vertex = corner < PixelCorner;
    const float* uv = vertex ? WarpCornerUvs[triangle_][corner] : nullptr;
    const float* pixel = vertex ? nullptr : inputs_.pixels[lane];
    if (context == texCoord_) {
        if (width != TexCoordWords || channel >= WarpTexCoords) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const float offset = static_cast<float>(channel);
        words[0] = bake_material_test::Bits(vertex ? uv[0] + offset : pixel[channel * 2]);
        words[1] = bake_material_test::Bits(vertex ? uv[1] + offset : pixel[channel * 2 + 1]);
        return Result<void>::Success();
    }

    if (context == vertexColor_) {
        if (width != VertexColorWords) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        const float corners[VertexColorWords] = {uv != nullptr ? uv[0] : 0.0f,
                                                 uv != nullptr ? uv[1] : 0.0f,
                                                 uv != nullptr ? 1.0f - uv[0] : 0.0f, 1.0f};
        for (uint32 component = 0; component < VertexColorWords; ++component) {
            words[component] = bake_material_test::Bits(
                vertex ? corners[component] : pixel[WarpVertexColorFloat + component]);
        }

        return Result<void>::Success();
    }

    if (context == worldPosition_) {
        if (width != WorldPositionWords) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        for (uint32 component = 0; component < WarpWorldComponents; ++component) {
            words[component * 2] =
                bake_material_test::Bits(vertex ? 0.0f : pixel[WarpWorldTileFloat + component]);
            words[component * 2 + 1] =
                bake_material_test::Bits(vertex ? 0.0f : pixel[WarpWorldOffsetFloat + component]);
        }

        return Result<void>::Success();
    }

    if (context == tangentToWorld_) {
        if (width != TangentWords) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        for (uint32 row = 0; row < WarpTangentSide; ++row) {
            for (uint32 column = 0; column < WarpTangentSide; ++column) {
                words[row * WarpTangentSide + column] =
                    bake_material_test::Bits(inputs_.tangentToWorld[row][column]);
            }
        }

        return Result<void>::Success();
    }

    if (context == cameraView_) {
        if (width != CameraWords) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        for (uint32 row = 0; row < WarpCameraSide; ++row) {
            for (uint32 column = 0; column < WarpCameraSide; ++column) {
                words[row * WarpCameraSide + column] =
                    bake_material_test::Bits(inputs_.cameraViewToTranslatedWorld[row][column]);
            }
        }

        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> BakeMaterialWarpSupply::Extern(const material::IrValue& value,
                                            Span<const bake_material::BakeMaterialSlot> arguments,
                                            const bake_material::BakeMaterialBatch& batch,
                                            bake_material::BakeMaterialSlot out) noexcept {
    using namespace warp_supply_file;
    const uint32 context = static_cast<uint32>(value.immediate[0]);
    const bool texCoord = context == texCoord_;
    if (texCoord && arguments.Size() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 corner =
        batch.corner < bake_material::BakeMaterialCorners ? batch.corner : PixelCorner;
    const uint32 lanes = out.wide ? batch.laneCount : 1;
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32 channel = texCoord ? arguments[0].Lane(lane)[0] : 0;
        if (auto filled = Fill(context, channel, corner, lane, out.Lane(lane), out.width);
            !filled) {
            return filled;
        }
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialWarpSupply::Collection(const material::IrValue& value,
                                                bake_material::BakeMaterialSlot out) noexcept {
    const Guid asset{value.immediate[0], value.immediate[1]};
    const uint32 vector = static_cast<uint32>(value.immediate[2]);
    for (uint32 component = 0; component < out.width; ++component) {
        out.Lane(0)[component] =
            bake_material_test::Bits(WarpCollectionValue(asset, vector, component));
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material_warp
