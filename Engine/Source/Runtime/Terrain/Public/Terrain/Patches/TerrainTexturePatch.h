#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Patches/TerrainPatchAlphaSettings.h>
#include <Terrain/Patches/TerrainPatchBlendMode.h>
#include <Terrain/Patches/TerrainPatchComponent.h>
#include <Terrain/Patches/TerrainPatchFalloffMode.h>
#include <Terrain/Patches/TerrainPatchHeightEncoding.h>
#include <Terrain/Patches/TerrainPatchSourceKind.h>
#include <Terrain/Patches/TerrainPatchTextureChannel.h>
#include <Terrain/Patches/TerrainPatchTextureTransform.h>
#include <Terrain/Patches/TerrainPatchZeroHeight.h>
#include <Terrain/Patches/TerrainWeightPatch.h>
#include <Texture/Texture.h>

namespace rocks {

class EditCompanions;
struct EditChange;

// 사각형 안의 땅에 높이 텍스처와 칠 layer weight 텍스처를 붙이는 패치다(Docs/Design/Terrain 15.5절
// — UE ULandscapeTexturePatch). 산이나 분화구를 찍어 놓거나, 건물 둘레의 바닥을 칠할 때 쓴다.
// 가장자리의 falloff에서 원래 땅으로 돌아간다. 텍스처 에셋이 바뀌면 에디터가 다시 병합한다.
//
// 사용 예(400 cm 높이의 산을 40 m 사각형에 더하기):
//   world.With<TerrainTexturePatch>(patch, [&](TerrainTexturePatch& stamp) noexcept {
//       (void)stamp.SetUnscaledCoverage(Vec2d(4000.0, 4000.0));
//       (void)stamp.SetFalloff(500.0f);
//       (void)stamp.SetHeightTexture(mountain);          // SoftObjectRef<Texture2D>, 회색
//       (void)stamp.SetHeightSource(TerrainPatchSourceKind::TextureAsset);
//       (void)stamp.SetHeightEncoding(TerrainPatchHeightEncoding::ZeroToOne);
//       (void)stamp.SetHeightEncodingValues(0.0, 400.0);
//       (void)stamp.SetBlendMode(TerrainPatchBlendMode::Max);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(EditorOnly, DisplayName = "Terrain Texture Patch")
class ROCKS_TERRAIN_API TerrainTexturePatch final : public TerrainPatchComponent {
    ROCKS_GENERATED_BODY()

public:
    // ZeroToOne을 고르면 놓이는 높이 0의 값과 범위(cm)다(UE ResetHeightEncodingMode).
    static constexpr double DefaultZeroToOneZero = 0.5;
    static constexpr double DefaultZeroToOneScale = 400.0;

    explicit TerrainTexturePatch(Allocator& allocator) noexcept;

    // 컴포넌트의 scale을 곱하기 전의 사각형 크기다(cm). 텍스처의 끝 texel 가운데가 변에 놓인다.
    Vec2d UnscaledCoverage() const noexcept {
        return unscaledCoverage_;
    }

    // 높이를 섞는 방식이다.
    TerrainPatchBlendMode BlendMode() const noexcept {
        return blendMode_;
    }

    TerrainPatchFalloffMode FalloffMode() const noexcept {
        return falloffMode_;
    }

    // 가장자리에서 안쪽으로 감쇠하는 거리다(world cm). 짧은 변의 반을 넘으면 가운데의 alpha가
    // 1보다 작다.
    float Falloff() const noexcept {
        return falloff_;
    }

    TerrainPatchSourceKind HeightSource() const noexcept {
        return heightSource_;
    }

    const SoftObjectRef<Texture2D>& HeightTexture() const noexcept {
        return heightTexture_;
    }

    // heightEncoding이 NativePackedHeight면 쓰지 않는다.
    TerrainPatchTextureChannel HeightChannel() const noexcept {
        return heightChannel_;
    }

    const TerrainPatchTextureTransform& HeightTransform() const noexcept {
        return heightTransform_;
    }

    const TerrainPatchAlphaSettings& HeightAlpha() const noexcept {
        return heightAlpha_;
    }

    TerrainPatchHeightEncoding HeightEncoding() const noexcept {
        return heightEncoding_;
    }

    // 높이 0을 뜻하는 저장 값과, 저장 값 1이 뜻하는 높이(cm)다. NativePackedHeight면 쓰지 않는다.
    double ZeroInEncoding() const noexcept {
        return zeroInEncoding_;
    }

    double WorldSpaceScale() const noexcept {
        return worldSpaceScale_;
    }

    TerrainPatchZeroHeight ZeroHeightMeaning() const noexcept {
        return zeroHeightMeaning_;
    }

    // 높이에 컴포넌트의 scale Z를 곱하는지다.
    bool AppliesComponentZScale() const noexcept {
        return applyComponentZScale_;
    }

    Span<const TerrainWeightPatch> WeightPatches() const noexcept {
        return weightPatches_.View();
    }

    // 자기 설정이 없는 weight 패치의 alpha와 섞기 방식이다.
    const TerrainPatchAlphaSettings& WeightAlpha() const noexcept {
        return weightAlpha_;
    }

    TerrainPatchBlendMode WeightBlendMode() const noexcept {
        return weightBlendMode_;
    }

    // 값 바꾸기다. 같은 값이면 아무 일도 하지 않는다. 오류: 유한하지 않은 수, 음수인 크기나
    // falloff, 맞지 않는 참조는 InvalidArgument, 복사하지 못하면 할당 오류, 필드 통지의 오류.
    // 실패하면 그대로다.
    Result<void> SetUnscaledCoverage(const Vec2d& coverage) noexcept;
    Result<void> SetBlendMode(TerrainPatchBlendMode mode) noexcept;
    Result<void> SetFalloffMode(TerrainPatchFalloffMode mode) noexcept;
    Result<void> SetFalloff(float falloff) noexcept;
    Result<void> SetHeightSource(TerrainPatchSourceKind source) noexcept;
    Result<void> SetHeightTexture(const SoftObjectRef<Texture2D>& texture) noexcept;
    Result<void> SetHeightChannel(TerrainPatchTextureChannel channel) noexcept;
    Result<void> SetHeightTransform(const TerrainPatchTextureTransform& transform) noexcept;
    Result<void> SetHeightAlpha(const TerrainPatchAlphaSettings& alpha) noexcept;

    // 부호화를 바꾸고 zeroInEncoding과 worldSpaceScale을 그 기본값으로 되돌린다(ZeroToOne은 0.5와
    // 400, WorldUnits는 0과 1). 다른 값이 필요하면 뒤이어 SetHeightEncodingValues를 부른다.
    Result<void> SetHeightEncoding(TerrainPatchHeightEncoding encoding) noexcept;
    Result<void> SetHeightEncodingValues(double zeroInEncoding, double worldSpaceScale) noexcept;
    Result<void> SetZeroHeightMeaning(TerrainPatchZeroHeight meaning) noexcept;
    Result<void> SetAppliesComponentZScale(bool applies) noexcept;
    Result<void> SetWeightPatches(const Array<TerrainWeightPatch>& patches) noexcept;
    Result<void> SetWeightAlpha(const TerrainPatchAlphaSettings& alpha) noexcept;
    Result<void> SetWeightBlendMode(TerrainPatchBlendMode mode) noexcept;

    const TerrainTexturePatch* AsTexture() const noexcept override {
        return this;
    }

private:
#if ROCKS_WITH_EDITOR_DATA
    // heightEncoding을 사람이 바꾸면 함께 바뀌는 두 값을 알리고(undo가 같이 되돌린다)
    // 기본값으로 쓴다.
    Result<void> CollectEditCompanions(EditCompanions& out) const noexcept;
    void AfterEdit(const EditChange& change) noexcept;
#endif

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "unscaledCoverage",
                   Edit, Category = "Settings", DisplayName = "Unscaled Patch Coverage",
                   Units = "Centimeters",
                   Help = "Size of the patch before the scale of the component. The centers of "
                          "the outermost texels lie on its edges.")
    Vec2d unscaledCoverage_ = Vec2d(2000.0, 2000.0);
    ROCKS_SETTER(AssignUnscaledCoverage, unscaledCoverage_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "blendMode", Edit,
                   Category = "Settings", DisplayName = "Blend Mode",
                   Help = "How the heights are combined with the terrain below the patch.")
    TerrainPatchBlendMode blendMode_ = TerrainPatchBlendMode::AlphaBlend;
    ROCKS_SETTER(AssignBlendMode, blendMode_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "falloffMode", Edit,
                   Category = "Settings", DisplayName = "Falloff Mode",
                   Help = "Shape of the edge of the patch.")
    TerrainPatchFalloffMode falloffMode_ = TerrainPatchFalloffMode::RoundedRectangle;
    ROCKS_SETTER(AssignFalloffMode, falloffMode_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "falloff", Edit,
                   Category = "Settings", Min = 0, Units = "Centimeters",
                   Help = "Distance inwards from the edge across which the patch fades out.")
    float falloff_ = 0.0f;
    ROCKS_SETTER(AssignFalloff, falloff_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "heightSource", Edit,
                   Category = "Height Patch", DisplayName = "Source Mode",
                   Help = "Where the heights come from.")
    TerrainPatchSourceKind heightSource_ = TerrainPatchSourceKind::None;
    ROCKS_SETTER(AssignHeightSource, heightSource_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "heightTexture", Edit,
                   Category = "Height Patch", DisplayName = "Texture Asset",
                   ShowIf = "heightSource == TerrainPatchSourceKind::TextureAsset",
                   Help = "Texture to use when the source mode is Texture Asset.")
    SoftObjectRef<Texture2D> heightTexture_;
    ROCKS_SETTER(AssignHeightTexture, heightTexture_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "heightChannel", Edit,
                   Category = "Height Patch", DisplayName = "Texture Channel",
                   ShowIf = "heightSource != TerrainPatchSourceKind::None",
                   EnableIf = "heightEncoding != TerrainPatchHeightEncoding::NativePackedHeight",
                   Help = "Channel of the texture used as height.")
    TerrainPatchTextureChannel heightChannel_ = TerrainPatchTextureChannel::Red;
    ROCKS_SETTER(AssignHeightChannel, heightChannel_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "heightTransform", Edit,
                   Category = "Height Patch", DisplayName = "Texture Transform",
                   ShowIf = "heightSource != TerrainPatchSourceKind::None",
                   Help = "How the texture is placed on the patch.")
    TerrainPatchTextureTransform heightTransform_;
    ROCKS_SETTER(AssignHeightTransform, heightTransform_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "heightAlpha", Edit,
                   Category = "Height Patch", DisplayName = "Height Alpha Settings",
                   ShowIf = "heightSource != TerrainPatchSourceKind::None",
                   Help = "Alpha of the heights. It is multiplied with the falloff.")
    TerrainPatchAlphaSettings heightAlpha_;
    ROCKS_SETTER(AssignHeightAlpha, heightAlpha_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "heightEncoding", Edit,
                   Category = "Height Patch", DisplayName = "Height Encoding",
                   Help = "How the values of the texture represent the height.")
    TerrainPatchHeightEncoding heightEncoding_ = TerrainPatchHeightEncoding::WorldUnits;
    ROCKS_SETTER(AssignHeightEncoding, heightEncoding_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "zeroInEncoding", Edit,
                   Category = "Height Patch", DisplayName = "Zero in Encoding",
                   EnableIf = "heightEncoding != TerrainPatchHeightEncoding::NativePackedHeight",
                   Help = "Value of the texture that means height zero.")
    double zeroInEncoding_ = 0.0;
    ROCKS_SETTER(AssignZeroInEncoding, zeroInEncoding_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "worldSpaceScale", Edit,
                   Category = "Height Patch", DisplayName = "World Space Encoding Scale",
                   EnableIf = "heightEncoding != TerrainPatchHeightEncoding::NativePackedHeight",
                   Help = "Height in world units of a texture value of one.")
    double worldSpaceScale_ = 1.0;
    ROCKS_SETTER(AssignWorldSpaceScale, worldSpaceScale_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "zeroHeightMeaning",
                   Edit, Category = "Height Patch", DisplayName = "Zero Height Meaning",
                   Help = "Where height zero lies: at the patch, at the terrain or at the world "
                          "origin.")
    TerrainPatchZeroHeight zeroHeightMeaning_ = TerrainPatchZeroHeight::PatchZ;
    ROCKS_SETTER(AssignZeroHeightMeaning, zeroHeightMeaning_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "applyComponentZScale",
                   Edit, Advanced, Category = "Height Patch",
                   DisplayName = "Apply Component Z Scale",
                   Help = "If true, the Z scale of the component scales the heights.")
    bool applyComponentZScale_ = true;
    ROCKS_SETTER(AssignAppliesComponentZScale, applyComponentZScale_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "weightPatches", Edit,
                   Category = "Weight Patches", DisplayName = "Weight Patches",
                   Help = "Target layers the patch paints.")
    Array<TerrainWeightPatch> weightPatches_;
    ROCKS_SETTER(AssignWeightPatches, weightPatches_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "weightAlpha", Edit,
                   Category = "Weight Patches", DisplayName = "Weight Patches Alpha Settings",
                   Help = "Alpha of the weight patches that do not have their own.")
    TerrainPatchAlphaSettings weightAlpha_;
    ROCKS_SETTER(AssignWeightAlpha, weightAlpha_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "weightBlendMode", Edit,
                   Category = "Weight Patches", DisplayName = "Weight Patches Blend Mode",
                   Help = "How the weights are combined with the terrain below the patch.")
    TerrainPatchBlendMode weightBlendMode_ = TerrainPatchBlendMode::AlphaBlend;
    ROCKS_SETTER(AssignWeightBlendMode, weightBlendMode_)
};

} // namespace rocks
