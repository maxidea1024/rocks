// grass 종류 에셋의 값 검사와 상태 해시(Docs/Design/Terrain 6.8.1절).
#include <ContentHashing/ContentHasher.h>
#include <Core/Math/MathUtility.h>
#include <Object/AssetId.h>
#include <Platform/Memory.h>
#include <Terrain/Grass/TerrainGrassType.h>

namespace rocks {

namespace {

// UE 생성자의 값이다(LandscapeGrass.cpp:1480).
constexpr float DefaultGrassDensity = 400.0f;
constexpr float DefaultGrassCullDistance = 10000.0f;

bool GrassUnitRange(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f && value <= 1.0f;
}

// 기본값과 품질 수준의 값이 모두 [0, maximum]인지다.
bool GrassQualityRange(const TerrainPerQualityFloat& values, float maximum) noexcept {
    const auto inside = [maximum](float value) noexcept {
        return math::IsFinite(value) && value >= 0.0f && value <= maximum;
    };
    if (!inside(values.defaultValue)) {
        return false;
    }

    for (const TerrainQualityValue& level : values.levels) {
        if (!inside(level.value)) {
            return false;
        }
    }

    return true;
}

bool GrassFiniteRange(const Interval<float>& range) noexcept {
    return math::IsFinite(range.min) && math::IsFinite(range.max) && range.IsValid();
}

// 값을 정해진 너비의 little-endian byte로 해시에 넣는다.
class GrassStateWriter {
public:
    void Add(uint32 value) noexcept {
        const uint8 bytes[] = {static_cast<uint8>(value), static_cast<uint8>(value >> 8),
                               static_cast<uint8>(value >> 16), static_cast<uint8>(value >> 24)};
        hasher_.Update(Span<const uint8>(bytes, sizeof(bytes)));
    }

    void Add(int32 value) noexcept {
        Add(static_cast<uint32>(value));
    }

    void Add(bool value) noexcept {
        Add(value ? 1u : 0u);
    }

    void Add(float value) noexcept {
        // -0과 0은 같은 결과를 만든다.
        Add(value == 0.0f ? 0u : platform::BitCast<uint32>(value));
    }

    void Add(const Interval<float>& range) noexcept {
        Add(range.min);
        Add(range.max);
    }

    void Add(const Guid& id) noexcept {
        Add(static_cast<uint32>(id.high));
        Add(static_cast<uint32>(id.high >> 32));
        Add(static_cast<uint32>(id.low));
        Add(static_cast<uint32>(id.low >> 32));
    }

    template <class T>
    void Add(const SoftObjectRef<T>& reference) noexcept {
        Add(reference.asset.value);
        const StringView path = reference.objectPath.View();
        Add(static_cast<uint32>(path.ByteCount()));
        hasher_.Update(
            Span<const uint8>(reinterpret_cast<const uint8*>(path.Data()), path.ByteCount()));
    }

    void Add(const TerrainPerQualityFloat& values) noexcept {
        Add(values.defaultValue);
        Add(static_cast<uint32>(values.levels.Size()));
        for (const TerrainQualityValue& level : values.levels) {
            Add(level.quality);
            Add(level.value);
        }
    }

    void Add(const LightingChannels& channels) noexcept {
        Add(channels.channel0);
        Add(channels.channel1);
        Add(channels.channel2);
    }

    ContentHash Finish() noexcept {
        return hasher_.Finish();
    }

private:
    ContentHasher hasher_;
};

} // namespace

TerrainGrassVariety::TerrainGrassVariety(Allocator& allocator) noexcept
    : grassMesh(allocator), overrideMaterials(allocator),
      grassDensity(allocator, DefaultGrassDensity),
      startCullDistance(allocator, DefaultGrassCullDistance),
      endCullDistance(allocator, DefaultGrassCullDistance) {
}

Result<void> TerrainGrassVariety::ValidateValues() const noexcept {
    const bool knownScaling =
        static_cast<uint8>(scaling) <= static_cast<uint8>(TerrainGrassScaling::LockXY);
    const bool usesY = scaling == TerrainGrassScaling::Free;
    const bool usesZ = scaling != TerrainGrassScaling::Uniform;
    const bool scales = knownScaling && GrassFiniteRange(scaleX) &&
                        (!usesY || GrassFiniteRange(scaleY)) &&
                        (!usesZ || GrassFiniteRange(scaleZ));
    const bool distances = GrassQualityRange(startCullDistance, MaxGrassCullDistance) &&
                           GrassQualityRange(endCullDistance, MaxGrassCullDistance);
    const bool valid =
        scales && distances && GrassQualityRange(grassDensity, MaxGrassDensity) &&
        GrassUnitRange(placementJitter) && GrassUnitRange(maxScaleWeightAttenuation) &&
        GrassUnitRange(allowedDensityRange.min) && GrassUnitRange(allowedDensityRange.max) &&
        allowedDensityRange.IsValid() && minLod >= -1 && minLod <= LastMinLod &&
        worldPositionOffsetDisableDistance >= 0;
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> TerrainGrassType::Validate() const noexcept {
    for (const TerrainGrassVariety& variety : varieties) {
        if (auto valid = variety.ValidateValues(); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

ContentHash TerrainGrassType::StateHash() const noexcept {
    GrassStateWriter state;
    state.Add(enableDensityScaling);
    state.Add(static_cast<uint32>(varieties.Size()));
    for (const TerrainGrassVariety& variety : varieties) {
        state.Add(variety.grassMesh);
        state.Add(static_cast<uint32>(variety.overrideMaterials.Size()));
        for (const SoftObjectRef<MaterialBase>& material : variety.overrideMaterials) {
            state.Add(material);
        }

        state.Add(variety.grassDensity);
        state.Add(variety.useGrid);
        state.Add(variety.placementJitter);
        state.Add(variety.startCullDistance);
        state.Add(variety.endCullDistance);
        state.Add(variety.minLod);
        state.Add(variety.worldPositionOffsetDisableDistance);
        state.Add(variety.allowedDensityRange);
        state.Add(static_cast<uint32>(variety.scaling));
        state.Add(variety.scaleX);
        state.Add(variety.scaleY);
        state.Add(variety.scaleZ);
        state.Add(variety.weightAttenuatesMaxScale);
        state.Add(variety.maxScaleWeightAttenuation);
        state.Add(variety.randomRotation);
        state.Add(variety.alignToSurface);
        state.Add(variety.alignToTriangleNormals);
        state.Add(variety.lightingChannels);
        state.Add(variety.receivesDecals);
        state.Add(variety.affectDistanceFieldLighting);
        state.Add(variety.castDynamicShadow);
        state.Add(variety.castContactShadow);
    }

    return state.Finish();
}

} // namespace rocks
