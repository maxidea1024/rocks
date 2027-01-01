#include "HlodResetFields.h"

namespace rocks::hlod_build {

namespace {

constexpr StringView CommonFields[] = {
    // Component의 동작이다. 대신은 틱도 복제도 하지 않는다.
    "tickSettings", "enabled", "replicated", "componentTags", "replicateTransform",
    "shouldUpdatePhysicsVolume",
    // 대신은 늘 Static이고 충돌과 navigation이 없다.
    "mobility", "generateOverlapEvents", "multiBodyOverlap", "alwaysCreatePhysicsState",
    "canCharacterStepUpOn", "canEverAffectNavigation", "fillCollisionUnderneathForNavigation",
    "navigationGeometryExport", "collisionProfileName", "bodySettings", "ignoreRadialImpulse",
    "ignoreRadialForce", "returnMaterialOnMove", "traceComplexOnMove", "useDefaultCollision",
    // 편집기에서만 쓴다.
    "selectable", "wireframeColorOverride", "overrideWireframeColor",
    // 라이트맵의 종류와 크기는 대신이 새로 정한다.
    "lightmapType", "lightBakeSettings", "overrideLightMapRes", "overriddenLightMapRes",
    "useSubDivisions", "subDivisionStepSize",
    // 그림자 캐시는 대신의 기본 동작을 따른다.
    "shadowCacheBehavior",
    // LOD는 인스턴스 빌더가 강제한다.
    "forcedLodModel", "minLod", "overrideMinLod",
    // 숨긴 대신은 장면에 아무것도 남기지 않아야 한다.
    "castHiddenShadow", "affectIndirectLightingWhileHidden",
    // 가상 텍스처에만 그리던 것은 메시로 그려야 멀리서 보인다.
    "virtualTextures", "virtualTextureLodBias", "virtualTextureCullMips",
    "virtualTextureMinCoverage", "virtualTextureMainPass"};

constexpr StringView InstanceFields[] = {"disableCollision"};
constexpr StringView SplineFields[] = {"virtualTextureMainPassMaxDrawDistance",
                                       "neverNeedsCookedCollisionData"};

} // namespace

Span<const StringView> HlodResetFields() noexcept {
    return Span<const StringView>(CommonFields);
}

Span<const StringView> HlodInstanceResetFields() noexcept {
    return Span<const StringView>(InstanceFields);
}

Span<const StringView> HlodSplineResetFields() noexcept {
    return Span<const StringView>(SplineFields);
}

} // namespace rocks::hlod_build
