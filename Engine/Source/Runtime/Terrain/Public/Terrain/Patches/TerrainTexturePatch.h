#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Patches/TerrainPatchAlphaSettings.h>
#include <Terrain/Patches/TerrainPatchBlendMode.h>
#include <Terrain/Patches/TerrainPatchComponent.h>
#include <Terrain/Patches/TerrainPatchDataSet.h>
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
class NativeEditDataReader;
class NativeEditDataWriter;
struct EditChange;

// 사각형 안의 땅에 높이 텍스처와 칠 layer weight 텍스처를 붙이는 패치다(Docs/Design/Terrain 15.5절
// — UE ULandscapeTexturePatch). 산이나 분화구를 찍어 놓거나, 건물 둘레의 바닥을 칠할 때 쓴다.
// 가장자리의 falloff에서 원래 땅으로 돌아간다. 텍스처 에셋이 바뀌면 에디터가 다시 병합한다.
//
// 사용 예(400 cm 높이의 산을 40 m 사각형에 더하기):
//   world.With<TerrainTexturePatch>(patch, [&](TerrainTexturePatch& stamp) noexcept {
//       (void)stamp.SetUnscaledCoverage(Vec2d(4000.0, 4000.0));
//       (void)stamp.SetFalloff(500.0f);
//       (void)stamp.SetHeightTexture(mountain);          // SoftObjectRef<Texture>, 회색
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
    // baseResolutionOffTerrain을 끄면 쓰는 해상도의 기본값이다.
    static constexpr int32 DefaultInitSize = 33;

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

    const SoftObjectRef<Texture>& HeightTexture() const noexcept {
        return heightTexture_;
    }

    // heightSource가 Internal일 때 쓰는 데이터의 id다. 0이면 없다.
    const Guid& HeightData() const noexcept {
        return heightData_;
    }

    // heightEncoding이 NativePackedHeight거나 heightSource가 Internal이면 쓰지 않는다.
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

    // 내부 데이터를 새로 만들 때의 해상도를 지형의 칸 크기에서 정하는지와, 그 배율이다.
    bool BasesResolutionOffTerrain() const noexcept {
        return baseResolutionOffTerrain_;
    }

    float ResolutionMultiplier() const noexcept {
        return resolutionMultiplier_;
    }

    // BasesResolutionOffTerrain이 거짓이면 쓰는 해상도다.
    IntVec2 InitSize() const noexcept {
        return IntVec2(initSizeX_, initSizeY_);
    }

    // 값 바꾸기다. 같은 값이면 아무 일도 하지 않는다. 오류: 유한하지 않은 수, 음수인 크기나
    // falloff, 맞지 않는 참조는 InvalidArgument, 복사하지 못하면 할당 오류, 필드 통지의 오류.
    // 실패하면 그대로다.
    //
    // SetHeightSource는 Internal로 바꾸면 텍스처 에셋의 내용을 내부 데이터로 옮기고(에셋이
    // 없었으면 평평한 데이터를 만든다) 에셋 참조를 비운다. Internal에서 다른 것으로 바꾸면 내부
    // 데이터를 놓는다. 에셋을 읽지 못하면 그 오류다. alpha나 weight 패치가 Internal이면 그 data가
    // FindData로 찾아져야 한다(아니면 InvalidArgument): 먼저 AddData로 넣는다. SetWeightPatches는
    // 같은 자리에서 이미 가리키던 data는 찾아지지 않아도 받는다.
    Result<void> SetUnscaledCoverage(const Vec2d& coverage) noexcept;
    Result<void> SetBlendMode(TerrainPatchBlendMode mode) noexcept;
    Result<void> SetFalloffMode(TerrainPatchFalloffMode mode) noexcept;
    Result<void> SetFalloff(float falloff) noexcept;
    Result<void> SetHeightSource(TerrainPatchSourceKind source) noexcept;
    Result<void> SetHeightTexture(const SoftObjectRef<Texture>& texture) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 높이를 내부 데이터 id로 하고 소스를 Internal로 바꾼다. id는 AddData가 준 높이 데이터여야
    // 한다(아니면 InvalidArgument).
    Result<void> SetHeightData(const Guid& id) noexcept;
#endif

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

    Result<void> SetBasesResolutionOffTerrain(bool bases) noexcept;
    Result<void> SetResolutionMultiplier(float multiplier) noexcept;
    // 두 값 모두 1 이상이어야 한다.
    Result<void> SetInitSize(IntVec2 size) noexcept;

    const TerrainTexturePatch* AsTexture() const noexcept override {
        return this;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 이 패치가 쥔 내부 데이터다(15.9절). 없으면 null이다.
    SharedPtr<const TerrainPatchData> FindData(const Guid& id) const noexcept {
        return data_.Find(id);
    }

    // 내부 데이터를 더하고 그 id를 준다. 필드가 id를 가리키지 않으면 레벨에 저장되지 않는다.
    // 오류: null이면 InvalidArgument, 할당 실패.
    //
    // 사용 예:
    //   auto id = patch.AddData(data);
    //   if (id) { (void)patch.SetHeightData(id.Value()); }
    Result<Guid> AddData(const SharedPtr<const TerrainPatchData>& data) noexcept;

    // 내부 데이터를 새로 만들 때의 해상도다(UE GetInitResolutionFromLandscape). frame은 지형 정점
    // 공간 → world이고 null이면 붙은 지형이 없는 것이다. TerrainPatchData::MaxSize보다 클 수
    // 있다(부르는 쪽이 자르고 알린다).
    IntVec2 InitialResolution(const Transform* frame) const noexcept;

    // 내부 데이터를 레벨 저장, 복제, 삭제 undo에 싣는 hook 짝이다(<Object/NativeEditData.h>). 직접
    // 부르지 않는다. 읽기 오류(데이터가 없는 상태가 된다)는 TerrainPatchDataSet::Read와 같다.
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept;
    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept;

    // 고르면 덮는 사각형을 빨간 선으로 보인다(15.11절). 꺼진 패치는 보이지 않는다.
    bool HasEditorSelectionLines() const noexcept override {
        return true;
    }

    void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override;
#endif

private:
#if ROCKS_WITH_EDITOR_DATA
    // heightEncoding을 사람이 바꾸면 함께 바뀌는 두 값을 알리고(undo가 같이 되돌린다)
    // 기본값으로 쓴다. 소스를 바꾸면 내부 데이터와 에셋 참조를 그 소스에 맞춘다(15.9절).
    Result<void> CollectEditCompanions(EditCompanions& out) const noexcept;
    void AfterEdit(const EditChange& change) noexcept;

    // 필드가 가리키는 내부 데이터의 id다(겹칠 수 있다).
    Result<void> CollectUsedData(Array<Guid>& out) const noexcept;
#endif

    // 쥔 내부 데이터다. 쓰지 않게 된 것도 undo를 위해 남긴다.
    ROCKS_NATIVE() TerrainPatchDataSet data_;

    // Internal인 소스의 데이터가 여기에 있고 종류가 맞는지다. Internal이 아니면 참이다.
    // weight 패치의 alpha는 보지 않는다.
    bool IsUsableData(const TerrainPatchAlphaSettings& alpha) const noexcept;
    bool IsUsableData(const TerrainWeightPatch& patch) const noexcept;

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
                   AllowedTypes = "rocks::Texture2D,rocks::RenderTargetTexture2D",
                   Help = "Texture or render target to use when the source mode is Texture Asset. "
                          "A render target is read again whenever something draws to it.")
    SoftObjectRef<Texture> heightTexture_;
    ROCKS_SETTER(AssignHeightTexture, heightTexture_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "heightData")
    Guid heightData_;
    ROCKS_SETTER(AssignHeightData, heightData_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "heightChannel", Edit,
                   Category = "Height Patch", DisplayName = "Texture Channel",
                   ShowIf = "heightSource == TerrainPatchSourceKind::TextureAsset && "
                            "heightEncoding != TerrainPatchHeightEncoding::NativePackedHeight",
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
                   EnableIf = "heightSource != TerrainPatchSourceKind::Internal",
                   Help = "How the values of the texture represent the height.")
    TerrainPatchHeightEncoding heightEncoding_ = TerrainPatchHeightEncoding::WorldUnits;
    ROCKS_SETTER(AssignHeightEncoding, heightEncoding_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "zeroInEncoding", Edit,
                   Category = "Height Patch", DisplayName = "Zero in Encoding",
                   EnableIf = "heightSource != TerrainPatchSourceKind::Internal && "
                              "heightEncoding != TerrainPatchHeightEncoding::NativePackedHeight",
                   Help = "Value of the texture that means height zero.")
    double zeroInEncoding_ = 0.0;
    ROCKS_SETTER(AssignZeroInEncoding, zeroInEncoding_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "worldSpaceScale", Edit,
                   Category = "Height Patch", DisplayName = "World Space Encoding Scale",
                   EnableIf = "heightSource != TerrainPatchSourceKind::Internal && "
                              "heightEncoding != TerrainPatchHeightEncoding::NativePackedHeight",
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

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "baseResolutionOffTerrain", Edit,
                   Category = "Initialization", DisplayName = "Base Resolution off Terrain",
                   Help = "If true, the resolution of reinitialized data follows the quad size of "
                          "the terrain.")
    bool baseResolutionOffTerrain_ = true;
    ROCKS_SETTER(AssignBasesResolutionOffTerrain, baseResolutionOffTerrain_)

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "resolutionMultiplier", Edit,
                   Category = "Initialization", EnableIf = "baseResolutionOffTerrain",
                   Help = "Number of texels per terrain quad when the resolution is based off the "
                          "terrain.")
    float resolutionMultiplier_ = 1.0f;
    ROCKS_SETTER(AssignResolutionMultiplier, resolutionMultiplier_)

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "initSizeX", Edit, Category = "Initialization", Min = 1,
                   EnableIf = "!baseResolutionOffTerrain",
                   Help = "Width of reinitialized data when the resolution is not based off the "
                          "terrain.")
    int32 initSizeX_ = DefaultInitSize;
    ROCKS_SETTER(AssignInitSizeX, initSizeX_)

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "initSizeY", Edit, Category = "Initialization", Min = 1,
                   EnableIf = "!baseResolutionOffTerrain",
                   Help = "Height of reinitialized data when the resolution is not based off the "
                          "terrain.")
    int32 initSizeY_ = DefaultInitSize;
    ROCKS_SETTER(AssignInitSizeY, initSizeY_)
};

} // namespace rocks
