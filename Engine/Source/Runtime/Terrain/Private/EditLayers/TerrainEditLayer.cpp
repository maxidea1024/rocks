// edit layer 기반 클래스의 질의와 값 검사(Docs/Design/Terrain 5.2절 TN2a 세부).
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>

namespace rocks {

namespace {

// UE GetAlphaRangeForTargetType(LandscapeEditLayer.cpp:87–104)의 범위다.
constexpr float TerrainHeightAlphaMinimum = -1.0f;
constexpr float TerrainAlphaMinimum = 0.0f;
constexpr float TerrainAlphaMaximum = 1.0f;

#if ROCKS_WITH_EDITOR_DATA
// 잠금 hook이 따로 보는 필드 id다(처음 부를 때 생성 스키마에서 한 번 만든다).
struct TerrainEditLayerLockFields {
    Guid locked{};
    Guid heightAlpha{};
    Guid weightAlpha{};
};

TerrainEditLayerLockFields TerrainEditLayerMakeLockFields() noexcept {
    TerrainEditLayerLockFields fields;
    for (const FieldSchema& schema : GeneratedType<TerrainEditLayer>::Schema().fields) {
        const StringView name(schema.name.Data(), schema.name.Size());
        if (name == StringView("locked")) {
            fields.locked = schema.id;
        } else if (name == StringView("heightAlpha")) {
            fields.heightAlpha = schema.id;
        } else if (name == StringView("weightAlpha")) {
            fields.weightAlpha = schema.id;
        }
    }

    return fields;
}

// UE GetAlphaForTargetTypeRef의 기본값(LandscapeEditLayer.cpp:48–66)과 spline 재정의 값이다.
constexpr float TerrainUnsupportedAlpha = 1.0f;

bool TerrainAlphaInRange(float value, TerrainToolTargetType type) noexcept {
    const Interval<float> range = TerrainEditLayer::AlphaRange(type);
    return math::IsFinite(value) && value >= range.min && value <= range.max;
}
#endif

} // namespace

bool TerrainEditLayer::SupportsAlphaForTargetType(TerrainToolTargetType type) const noexcept {
    return type == TerrainToolTargetType::Heightmap || type == TerrainToolTargetType::Weightmap;
}

TerrainHeightBlendMode TerrainEditLayer::HeightBlendMode() const noexcept {
    return TerrainHeightBlendMode::Additive;
}

Interval<float> TerrainEditLayer::AlphaRange(TerrainToolTargetType type) noexcept {
    if (type == TerrainToolTargetType::Heightmap) {
        return Interval<float>(TerrainHeightAlphaMinimum, TerrainAlphaMaximum);
    }

    return Interval<float>(TerrainAlphaMinimum, TerrainAlphaMaximum);
}

#if ROCKS_WITH_EDITOR_DATA
float TerrainEditLayer::AlphaForTargetType(TerrainToolTargetType type) const noexcept {
    if (!SupportsAlphaForTargetType(type)) {
        return TerrainUnsupportedAlpha;
    }

    switch (type) {
    case TerrainToolTargetType::Heightmap:
        return heightAlpha;
    case TerrainToolTargetType::Weightmap:
        return weightAlpha;
    case TerrainToolTargetType::Visibility:
        break;
    }

    return TerrainUnsupportedAlpha;
}

bool TerrainEditLayer::CanEdit(const EditQuery& query) const noexcept {
    // UE CanEditChange는 속성 편집기만 부른다(조작 API·스크립트 쓰기는 잠금을 보지 않는다).
    if (query.origin != EditOrigin::User) {
        return true;
    }

    static const TerrainEditLayerLockFields fields = TerrainEditLayerMakeLockFields();
    // 잠금 표지는 늘 바꿀 수 있다(UE bLocked).
    if (query.memberField == fields.locked) {
        return true;
    }

    if (locked) {
        return false;
    }

    if (query.memberField == fields.heightAlpha) {
        return SupportsAlphaForTargetType(TerrainToolTargetType::Heightmap);
    }

    if (query.memberField == fields.weightAlpha) {
        return SupportsAlphaForTargetType(TerrainToolTargetType::Weightmap);
    }

    return true;
}

Result<void> TerrainEditLayer::Validate() const noexcept {
    if (!TerrainAlphaInRange(heightAlpha, TerrainToolTargetType::Heightmap) ||
        !TerrainAlphaInRange(weightAlpha, TerrainToolTargetType::Weightmap)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < subtractiveLayers.Size(); ++index) {
        const SoftObjectRef<TerrainLayerInfo>& entry = subtractiveLayers[index];
        // 대표 에셋 참조만 받는다(경로가 있으면 하위 객체를 가리킨다).
        if (entry.asset.IsNull() || entry.objectPath.ByteCount() != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (index > 0 && !GuidLess(subtractiveLayers[index - 1].asset.value, entry.asset.value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}
#endif

} // namespace rocks
