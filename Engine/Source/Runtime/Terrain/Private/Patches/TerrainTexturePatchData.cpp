// 텍스처 패치의 편집 hook과 내부 데이터(Docs/Design/Terrain 15.9절 — UE LandscapeTexturePatch.cpp
// SetHeightSourceMode, PostEditChangeProperty).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainLog.h"
#include "TerrainPatchDataMaker.h"
#include "TerrainTexturePatchEncoding.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/EditChange.h>
#include <Object/NativeEditData.h>
#include <Terrain/Patches/TerrainPatchAlphaSettings.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/Patches/TerrainWeightPatch.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <World/ComponentValueChecks.h>

namespace rocks {

namespace {

// 칸 수가 정수에 이만큼 가까우면 그 정수로 본다. 칸에 맞춘 크기가 계산 오차로 한 칸 늘지 않는다.
constexpr double PatchResolutionTolerance = 1.0e-4;
// int32로 바꿀 수 있는 가장 큰 해상도다. 부르는 쪽이 TerrainPatchData::MaxSize로 자른다.
constexpr double PatchLargestResolution = 1073741824.0;

struct TexturePatchFieldIds {
    Guid encoding;
    Guid zero;
    Guid scale;
    Guid heightSource;
    Guid heightTexture;
    Guid heightData;
    Guid heightAlpha;
    Guid weightAlpha;
    Guid weightPatches;
    // TerrainWeightPatch와 TerrainPatchAlphaSettings의 것이다.
    Guid weightSource;
    Guid alphaSource;
};

template <class T>
Guid PatchFieldId(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        const Span<const char> own = EffectiveToolName(field);
        if (StringView(own.Data(), own.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

const TexturePatchFieldIds& TexturePatchFields() noexcept {
    static const TexturePatchFieldIds ids = []() noexcept {
        TexturePatchFieldIds found;
        found.encoding = PatchFieldId<TerrainTexturePatch>("heightEncoding");
        found.zero = PatchFieldId<TerrainTexturePatch>("zeroInEncoding");
        found.scale = PatchFieldId<TerrainTexturePatch>("worldSpaceScale");
        found.heightSource = PatchFieldId<TerrainTexturePatch>("heightSource");
        found.heightTexture = PatchFieldId<TerrainTexturePatch>("heightTexture");
        found.heightData = PatchFieldId<TerrainTexturePatch>("heightData");
        found.heightAlpha = PatchFieldId<TerrainTexturePatch>("heightAlpha");
        found.weightAlpha = PatchFieldId<TerrainTexturePatch>("weightAlpha");
        found.weightPatches = PatchFieldId<TerrainTexturePatch>("weightPatches");
        found.weightSource = PatchFieldId<TerrainWeightPatch>("source");
        found.alphaSource = PatchFieldId<TerrainPatchAlphaSettings>("source");
        return found;
    }();
    return ids;
}

SoftObjectRef<Texture2D> NoPatchTexture() noexcept {
    return SoftObjectRef<Texture2D>(TerrainAllocator());
}

// 고른 소스에 텍스처 참조와 데이터를 맞춘다(UE TransitionSourceMode). isChosen은 이 편집이 바로 이
// 소스를 바꾼 것인지다. make(텍스처)는 데이터를 만든다. 실패하면 아무것도 바꾸지 않는다.
template <class Make>
Result<void> MatchPatchSource(bool isInternal, bool isAsset, bool isChosen,
                              SoftObjectRef<Texture2D>& texture, Guid& data,
                              TerrainPatchDataSet& set, Make&& make) noexcept {
    if (!isInternal) {
        data = Guid{};
        if (!isAsset && isChosen) {
            texture = NoPatchTexture();
        }

        return Result<void>::Success();
    }

    // 붙여 넣은 값처럼 여기에 없는 데이터의 id면 그대로 둔다. 병합이 알린다.
    if (data != Guid{}) {
        return Result<void>::Success();
    }

    auto made = make(texture.asset);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    auto id = set.Add(made.Value());
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    data = id.Value();
    texture = NoPatchTexture();
    return Result<void>::Success();
}

void ReportPatchSource(const AssetId& texture, ErrorCode error) noexcept {
    Log::Warning(terrain::LogTerrain,
                 "Terrain texture patch keeps its texture asset {Texture}: the internal data could "
                 "not be made: {Error}",
                 texture, ErrorCodeName(error));
}

void MatchPatchAlpha(const TerrainTexturePatch& patch, bool isChosen,
                     TerrainPatchAlphaSettings& alpha, TerrainPatchDataSet& set) noexcept {
    const auto matched = MatchPatchSource(
        alpha.source == TerrainPatchAlphaSourceKind::Internal,
        alpha.source == TerrainPatchAlphaSourceKind::TextureAsset, isChosen, alpha.texture,
        alpha.data, set, [&](const AssetId& texture) noexcept {
            return TerrainPatchDataMaker(patch).Weights(texture, alpha.channel, NullOpt);
        });
    if (!matched) {
        ReportPatchSource(alpha.texture.asset, matched.Error());
        alpha.source = alpha.texture.asset.IsNull() ? TerrainPatchAlphaSourceKind::None
                                                    : TerrainPatchAlphaSourceKind::TextureAsset;
    }
}

// 값과 같은 텍스처에서 읽는 alpha channel이다. 없으면 비었다.
Optional<TerrainPatchTextureChannel>
PatchOwnAlpha(const TerrainPatchAlphaSettings& alpha) noexcept {
    return alpha.source == TerrainPatchAlphaSourceKind::SourceTextureChannel
               ? Optional<TerrainPatchTextureChannel>(alpha.channel)
               : Optional<TerrainPatchTextureChannel>();
}

int32 PatchResolution(double extent, double texel) noexcept {
    const double quads = math::Ceil(math::Abs(extent / texel) - PatchResolutionTolerance);
    return static_cast<int32>(math::Clamp(quads + 1.0, 1.0, PatchLargestResolution));
}

} // namespace

Result<Guid> TerrainTexturePatch::AddData(const SharedPtr<const TerrainPatchData>& data) noexcept {
    return data_.Add(data);
}

Result<void> TerrainTexturePatch::SetHeightData(const Guid& id) noexcept {
    const auto data = data_.Find(id);
    if (!data || !data->HoldsHeights()) {
        return component_checks::Invalid();
    }

    const Guid oldData = heightData_;
    if (auto assigned = AssignHeightData(id); !assigned) {
        return assigned;
    }

    if (auto assigned = AssignHeightSource(TerrainPatchSourceKind::Internal); !assigned) {
        (void)AssignHeightData(oldData);
        return assigned;
    }

    return AssignHeightTexture(NoPatchTexture());
}

Result<void> TerrainTexturePatch::SetHeightSource(TerrainPatchSourceKind source) noexcept {
    if (heightSource_ == source) {
        return Result<void>::Success();
    }

    if (source == TerrainPatchSourceKind::Internal) {
        auto made =
            TerrainPatchDataMaker(*this).Heights(heightTexture_.asset, PatchOwnAlpha(heightAlpha_));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto id = data_.Add(made.Value());
        return id ? SetHeightData(id.Value()) : Result<void>::Failure(id.Error());
    }

    if (auto assigned = AssignHeightSource(source); !assigned) {
        return assigned;
    }

    if (auto assigned = AssignHeightData(Guid{}); !assigned) {
        return assigned;
    }

    return source == TerrainPatchSourceKind::None ? AssignHeightTexture(NoPatchTexture())
                                                  : Result<void>::Success();
}

IntVec2 TerrainTexturePatch::InitialResolution(const Transform* frame) const noexcept {
    const double quad =
        frame != nullptr ? math::Max(math::Abs(frame->scale.x), math::Abs(frame->scale.y)) : 0.0;
    if (!baseResolutionOffTerrain_ || quad <= 0.0) {
        return IntVec2(math::Max(initSizeX_, 1), math::Max(initSizeY_, 1));
    }

    const double texel =
        quad / (resolutionMultiplier_ > 0.0f ? static_cast<double>(resolutionMultiplier_) : 1.0);
    const Vec3d scale = WorldScale3D();
    return IntVec2(PatchResolution(unscaledCoverage_.x * scale.x, texel),
                   PatchResolution(unscaledCoverage_.y * scale.y, texel));
}

Result<void> TerrainTexturePatch::WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
    Array<uint8> bytes(TerrainAllocator());
    // 지운 컴포넌트를 되살린 뒤에도 앞의 undo가 예전 데이터를 가리킬 수 있다.
    if (out.Purpose() == NativeEditDataPurpose::Undo) {
        if (auto written = data_.WriteAll(bytes); !written) {
            return written;
        }

        return out.Write(bytes.View());
    }

    Array<Guid> used(TerrainAllocator());
    if (auto collected = CollectUsedData(used); !collected) {
        return collected;
    }

    if (auto written = data_.Write(used.View(), bytes); !written) {
        return written;
    }

    return out.Write(bytes.View());
}

Result<void> TerrainTexturePatch::ReadNativeEditData(NativeEditDataReader& in) noexcept {
    auto read = TerrainPatchDataSet::Read(in.Bytes());
    data_ = read ? Move(read.Value()) : TerrainPatchDataSet();
    OnPatchValueAssigned();
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

Result<void> TerrainTexturePatch::CollectUsedData(Array<Guid>& out) const noexcept {
    for (const Guid* id : {&heightData_, &heightAlpha_.data, &weightAlpha_.data}) {
        if (auto added = out.TryPushBack(*id); !added) {
            return added;
        }
    }

    for (const TerrainWeightPatch& weight : weightPatches_) {
        for (const Guid* id : {&weight.data, &weight.alpha.data}) {
            if (auto added = out.TryPushBack(*id); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

bool TerrainTexturePatch::IsUsableData(const TerrainPatchAlphaSettings& alpha) const noexcept {
    if (alpha.source != TerrainPatchAlphaSourceKind::Internal) {
        return true;
    }

    const auto data = data_.Find(alpha.data);
    return data && !data->HoldsHeights();
}

bool TerrainTexturePatch::IsUsableData(const TerrainWeightPatch& patch) const noexcept {
    if (patch.source != TerrainPatchSourceKind::Internal) {
        return true;
    }

    const auto data = data_.Find(patch.data);
    return data && !data->HoldsHeights();
}

Result<void> TerrainTexturePatch::CollectEditCompanions(EditCompanions& out) const noexcept {
    if (auto added = TerrainPatchComponent::CollectEditCompanions(out); !added) {
        return added;
    }

    const EditChange& change = out.Change();
    const TexturePatchFieldIds& ids = TexturePatchFields();
    if (change.origin == EditOrigin::User && change.memberField == ids.encoding) {
        if (auto added = out.Add(ids.zero); !added) {
            return added;
        }

        return out.Add(ids.scale);
    }

    const bool isEdit = change.origin == EditOrigin::User || change.origin == EditOrigin::Tool;
    if (!isEdit || change.memberField != ids.heightSource) {
        return Result<void>::Success();
    }

    if (auto added = out.Add(ids.heightTexture); !added) {
        return added;
    }

    return out.Add(ids.heightData);
}

void TerrainTexturePatch::AfterEdit(const EditChange& change) noexcept {
    TerrainPatchComponent::AfterEdit(change);
    const TexturePatchFieldIds& ids = TexturePatchFields();
    const bool isEdit = change.origin == EditOrigin::User || change.origin == EditOrigin::Tool;
    if (!isEdit || !change.changed || change.cancelled || change.path.steps.IsEmpty()) {
        return;
    }

    const Guid leaf = change.path.steps.Last().fieldId;
    if (change.memberField == ids.encoding) {
        if (change.origin == EditOrigin::User) {
            (void)DefaultPatchEncodingValues(heightEncoding_, zeroInEncoding_, worldSpaceScale_);
        }
    } else if (change.memberField == ids.heightSource) {
        const auto matched = MatchPatchSource(
            heightSource_ == TerrainPatchSourceKind::Internal,
            heightSource_ == TerrainPatchSourceKind::TextureAsset, true, heightTexture_,
            heightData_, data_, [&](const AssetId& texture) noexcept {
                return TerrainPatchDataMaker(*this).Heights(texture, PatchOwnAlpha(heightAlpha_));
            });
        if (!matched) {
            ReportPatchSource(heightTexture_.asset, matched.Error());
            heightSource_ = heightTexture_.asset.IsNull() ? TerrainPatchSourceKind::None
                                                          : TerrainPatchSourceKind::TextureAsset;
        }
    } else if (change.memberField == ids.heightAlpha) {
        MatchPatchAlpha(*this, leaf == ids.alphaSource, heightAlpha_, data_);
    } else if (change.memberField == ids.weightAlpha) {
        MatchPatchAlpha(*this, leaf == ids.alphaSource, weightAlpha_, data_);
    } else if (change.memberField == ids.weightPatches) {
        const PathStep& element = change.path.steps[0];
        for (usize index = 0; index < weightPatches_.Size(); ++index) {
            TerrainWeightPatch& weight = weightPatches_[index];
            const bool isEdited = element.selector == PathSelector::Index && element.index == index;
            const TerrainPatchAlphaSettings& alpha =
                weight.overrideAlpha ? weight.alpha : weightAlpha_;
            const auto matched =
                MatchPatchSource(weight.source == TerrainPatchSourceKind::Internal,
                                 weight.source == TerrainPatchSourceKind::TextureAsset,
                                 isEdited && leaf == ids.weightSource, weight.texture, weight.data,
                                 data_, [&](const AssetId& texture) noexcept {
                                     return TerrainPatchDataMaker(*this).Weights(
                                         texture, weight.channel, PatchOwnAlpha(alpha));
                                 });
            if (!matched) {
                ReportPatchSource(weight.texture.asset, matched.Error());
                weight.source = weight.texture.asset.IsNull()
                                    ? TerrainPatchSourceKind::None
                                    : TerrainPatchSourceKind::TextureAsset;
            }

            MatchPatchAlpha(*this, isEdited && leaf == ids.alphaSource, weight.alpha, data_);
        }
    } else {
        return;
    }

    OnPatchValueAssigned();
}

} // namespace rocks

#else

#include <Core/Error.h>
#include <Terrain/Patches/TerrainTexturePatch.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>

namespace rocks {

// 내부 데이터는 에디터 데이터 빌드에만 있다. 이 형의 객체도 그 밖에서는 만들지 않는다.
bool TerrainTexturePatch::IsUsableData(const TerrainPatchAlphaSettings& alpha) const noexcept {
    return alpha.source != TerrainPatchAlphaSourceKind::Internal;
}

bool TerrainTexturePatch::IsUsableData(const TerrainWeightPatch& patch) const noexcept {
    return patch.source != TerrainPatchSourceKind::Internal;
}

Result<void> TerrainTexturePatch::SetHeightSource(TerrainPatchSourceKind source) noexcept {
    return source != TerrainPatchSourceKind::Internal
               ? AssignHeightSource(source)
               : Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
