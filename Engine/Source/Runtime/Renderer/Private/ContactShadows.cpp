#include <Renderer/ContactShadows.h>

#include "ScreenRayNoise.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/MaterialEnums.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/LightGrid.h>
#include <RendererShaders/RendererShaderTypes.h>

// Deferred contact shadow의 CPU 참조다(Docs/Design/Renderer 34.2절 RS10e — 셰이더
// Deferred/ContactShadows.rsh와 같은 식, double).
namespace rocks::render {

namespace {

// 판정 경계 여유다: texel 좌표의 소수가 이 값(픽셀) 안이거나, 맞음 판정 |d + tol| − tol이 tol의
// 이 비율 안이거나, 화면 끝 검사가 이 값(ndc) 안이면 GPU float와 갈릴 수 있다(경계 표지).
constexpr double ContactTexelMargin = 1.0e-3;
constexpr double ContactHitMargin = 1.0e-3;
constexpr double ContactScreenEdgeMargin = 1.0e-5;
// 광원 데이터 칸 번호(LightGrid.h 24.4절 표)와 Subsurface 감쇠 밀도(UE
// SubsurfaceDensityFromOpacity)다.
constexpr uint32 ContactLightPositionRow = 0;
constexpr uint32 ContactLightDirectionRow = 2;

constexpr uint32 ContactLightContactRow = 9;
constexpr double ContactSubsurfaceDensityScale = 0.05;
constexpr double ContactSubsurfaceMaxOpacity = 0.99;

struct ContactVec4 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 0.0;
};

// 행 벡터 p·M이다(셰이더 mul(float4, M)).
ContactVec4 ContactMul(const ContactVec4& v, const Mat4d& m) noexcept {
    const double in[4] = {v.x, v.y, v.z, v.w};
    double out[4] = {};
    for (int32 column = 0; column < 4; ++column) {
        for (int32 row = 0; row < 4; ++row) {
            out[column] += in[row] * m.At(row, column);
        }
    }

    return ContactVec4{out[0], out[1], out[2], out[3]};
}

double ContactFrac(double value) noexcept {
    return value - platform::PlatformMath::Floor(value);
}

// ndc xy가 가리키는 버퍼 texel(셰이더 ContactShadowTexel)과 경계 근처 여부다.
IntVec2 ContactTexel(double ndcX, double ndcY, const ContactShadowReferenceInputs& inputs,
                     bool& nearEdge) noexcept {
    const double x = inputs.viewRectMin.x + (ndcX * 0.5 + 0.5) * inputs.viewRectSize.x;
    const double y = inputs.viewRectMin.y + (0.5 - ndcY * 0.5) * inputs.viewRectSize.y;
    const double fx = ContactFrac(x);
    const double fy = ContactFrac(y);
    nearEdge = nearEdge || fx < ContactTexelMargin || fx > 1.0 - ContactTexelMargin ||
               fy < ContactTexelMargin || fy > 1.0 - ContactTexelMargin;
    return IntVec2(math::Clamp(static_cast<int32>(platform::PlatformMath::Floor(x)), 0,
                               inputs.bufferSize.x - 1),
                   math::Clamp(static_cast<int32>(platform::PlatformMath::Floor(y)), 0,
                               inputs.bufferSize.y - 1));
}

float ContactDepth(const ContactShadowReferenceInputs& inputs, IntVec2 texel) noexcept {
    return inputs.deviceZ[static_cast<usize>(texel.y) * inputs.bufferSize.x + texel.x];
}

// 시작 면의 한 축 기울기(셰이더 ContactShadowStartSlope)다. 두 이웃 가운데 가운데와 가까운 쪽을
// 쓰고, view 사각형 밖의 이웃은 쓰지 않는다. 두 이웃보다 모두 앞에 있으면 0이다.
double ContactStartSlope(const ContactShadowReferenceInputs& inputs, IntVec2 texel, IntVec2 axis,
                         double startDepth) noexcept {
    const IntVec2 before = texel - axis;
    const IntVec2 after = texel + axis;
    const bool hasBefore = before.x >= inputs.viewRectMin.x && before.y >= inputs.viewRectMin.y;
    const bool hasAfter = after.x < inputs.viewRectMin.x + inputs.viewRectSize.x &&
                          after.y < inputs.viewRectMin.y + inputs.viewRectSize.y;
    double beforeDelta =
        hasBefore ? startDepth - static_cast<double>(ContactDepth(inputs, before)) : 0.0;
    double afterDelta =
        hasAfter ? static_cast<double>(ContactDepth(inputs, after)) - startDepth : 0.0;
    if (!hasBefore) {
        beforeDelta = afterDelta;
    }

    if (!hasAfter) {
        afterDelta = beforeDelta;
    }

    if (beforeDelta > 0.0 && afterDelta < 0.0) {
        return 0.0;
    }

    return math::Abs(afterDelta) < math::Abs(beforeDelta) ? afterDelta : beforeDelta;
}

// 빛이 표면을 뚫고 지나는 모델인가(셰이더 ContactShadowTransmits)다.
bool ContactTransmits(uint32 shadingModel) noexcept {
    constexpr uint32 Models =
        SubsurfaceShadowShadingModels | ShadingModelBit(ShadingModel::SubsurfaceProfile);
    return ((Models >> shadingModel) & 1u) != 0;
}

// 화면 ray 하나(셰이더 ContactShadowRayCast)다. 맞은 거리(못 맞으면·화면 밖이면 음수)를 돌려주고
// 맞은 texel을 hit에 쓴다. 끝나기 전 step의 판정이 경계에 걸리면 ambiguous를 세운다.
double ContactRayCast(const ContactShadowReferenceInputs& inputs, const Vec3d& p, const Vec3d& l,
                      double rayLength, double dither, bool hairNoShadowLight, bool transmits,
                      IntVec2& hit, bool& ambiguous) noexcept {
    const ContactVec4 startClip =
        ContactMul(ContactVec4{p.x, p.y, p.z, 1.0}, inputs.translatedWorldToClip);
    const ContactVec4 dirClip =
        ContactMul(ContactVec4{l.x * rayLength, l.y * rayLength, l.z * rayLength, 0.0},
                   inputs.translatedWorldToClip);
    const ContactVec4 endClip{startClip.x + dirClip.x, startClip.y + dirClip.y,
                              startClip.z + dirClip.z, startClip.w + dirClip.w};
    const Vec3d start(startClip.x / startClip.w, startClip.y / startClip.w,
                      startClip.z / startClip.w);
    const Vec3d end(endClip.x / endClip.w, endClip.y / endClip.w, endClip.z / endClip.w);
    const Vec3d step = end - start;
    const ContactVec4 depthOffset =
        ContactMul(ContactVec4{0.0, 0.0, rayLength, 0.0}, inputs.viewToClip);
    const double depthZ = (startClip.z + depthOffset.z) / (startClip.w + depthOffset.w);
    const double stepSize = 1.0 / static_cast<double>(ContactShadowSteps);
    const double tolerance =
        math::Abs(depthZ - start.z) * stepSize * ContactShadowCompareToleranceScale;
    const IntVec2 startTexel = ContactTexel(start.x, start.y, inputs, ambiguous);
    const float startDepth = ContactDepth(inputs, startTexel);
    const double slopeX =
        ContactStartSlope(inputs, startTexel, IntVec2(1, 0), static_cast<double>(startDepth));
    const double slopeY =
        ContactStartSlope(inputs, startTexel, IntVec2(0, 1), static_cast<double>(startDepth));
    // 광선이 시작 면 위로 뜨는 깊이다(ndc y는 위가 +, texel y는 아래가 +). 빛이 뚫고 지나는
    // 모델은 면 뒤로 들어가는 광선에 시작 면을 보지 않는다. 반투명 표면은 깊이 버퍼에 없어 늘 보지
    // 않는다.
    const double rayRise = step.z - step.x * 0.5 * inputs.viewRectSize.x * slopeX +
                           step.y * 0.5 * inputs.viewRectSize.y * slopeY;
    const bool testsStartPlane = !inputs.materialRule && (!transmits || rayRise > 0.0);
    const bool startPlaneUncertain =
        !inputs.materialRule && transmits && math::Abs(rayRise) < ContactHitMargin * tolerance;
    double sampleTime = (dither - 0.5) * stepSize + stepSize;
    for (uint32 index = 0; index < ContactShadowSteps; ++index) {
        const Vec3d sample = start + step * sampleTime;
        bool texelEdge = false;
        const IntVec2 texel = ContactTexel(sample.x, sample.y, inputs, texelEdge);
        ambiguous = ambiguous || texelEdge;
        const float sampleDepth = ContactDepth(inputs, texel);
        if (sampleDepth != startDepth || hairNoShadowLight) {
            const double difference = sample.z - static_cast<double>(sampleDepth);
            const double margin = math::Abs(difference + tolerance) - tolerance;
            const double startPlane = static_cast<double>(startDepth) +
                                      (texel.x - startTexel.x) * slopeX +
                                      (texel.y - startTexel.y) * slopeY;
            const double rise = static_cast<double>(sampleDepth) - startPlane -
                                tolerance * ContactShadowSelfPlaneScale;
            const double edge = ContactHitMargin * tolerance;
            // 두 판정 가운데 하나가 확실히 아니면 다른 하나가 경계에 걸려도 결과가 같다.
            ambiguous = ambiguous ||
                        (math::Abs(margin) < edge && (!testsStartPlane || rise > -edge)) ||
                        (testsStartPlane && math::Abs(rise) < edge && margin < edge) ||
                        (startPlaneUncertain && rise < edge && margin < edge);
            if (margin < 0.0 && (!testsStartPlane || rise > 0.0)) {
                hit = texel;
                const bool onScreen =
                    -1.0 < sample.x && sample.x < 1.0 && -1.0 < sample.y && sample.y < 1.0;
                ambiguous = ambiguous ||
                            math::Abs(math::Abs(sample.x) - 1.0) < ContactScreenEdgeMargin ||
                            math::Abs(math::Abs(sample.y) - 1.0) < ContactScreenEdgeMargin;
                return onScreen ? rayLength * sampleTime : -1.0;
            }
        }

        sampleTime += stepSize;
    }

    return -1.0;
}

} // namespace

ContactShadowLight ContactShadowLightFromPacked(const shader::ShaderFloat4* lightData) noexcept {
    ContactShadowLight light;
    const shader::ShaderFloat4& contact = lightData[ContactLightContactRow];
    light.length = contact.x;
    light.castingIntensity = contact.y;
    light.nonCastingIntensity = contact.z;
    // 위쪽 bit는 광선 추적 그림자의 층이다(RayShadowLights.h).
    light.eligible = (static_cast<uint32>(contact.w + 0.5f) & 1u) != 0;
    const uint32 flags = static_cast<uint32>(lightData[ForwardLightFlagsRow].z + 0.5f);
    light.castsShadows = (flags & ForwardLightFlagShadows) != 0;
    light.castsDynamicShadows = light.castsShadows && (flags & ForwardLightFlagMaskOnly) == 0;
    const shader::ShaderFloat4& direction = lightData[ContactLightDirectionRow];
    const uint32 kind = static_cast<uint32>(direction.w + 0.5f) % ForwardLightChannelScale;
    light.directional = kind == static_cast<uint32>(RenderLightKind::Directional);
    light.direction = Vec3d(direction.x, direction.y, direction.z);
    const shader::ShaderFloat4& position = lightData[ContactLightPositionRow];
    light.position = Vec3d(position.x, position.y, position.z);
    return light;
}

bool ContactShadowCasts(float perObjectData, uint32 shadingModel) noexcept {
    const uint32 packed = static_cast<uint32>(perObjectData * ContactShadowPerObjectScale);
    return (packed & 1u) != 0 && shadingModel != static_cast<uint32>(ShadingModel::Eye);
}

bool ComputeContactShadowReference(const ContactShadowLight& light,
                                   const ContactShadowReferenceInputs& inputs,
                                   Span<float> occlusion, Span<uint8> ambiguous) noexcept {
    const usize count = static_cast<usize>(inputs.bufferSize.x) * inputs.bufferSize.y;
    if (count == 0 || occlusion.Size() != count || ambiguous.Size() != count ||
        inputs.deviceZ.Size() != count || inputs.surfaces.Size() != count ||
        (!inputs.positions.IsEmpty() && inputs.positions.Size() != count) ||
        inputs.viewRectSize.x <= 0 || inputs.viewRectSize.y <= 0 ||
        inputs.viewRectMin.x + inputs.viewRectSize.x > inputs.bufferSize.x ||
        inputs.viewRectMin.y + inputs.viewRectSize.y > inputs.bufferSize.y) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        occlusion[index] = 0.0f;
        ambiguous[index] = 0;
    }

    if (!light.eligible && !inputs.materialRule) {
        return true;
    }

    const uint32 hair = static_cast<uint32>(ShadingModel::Hair);
    const uint32 eye = static_cast<uint32>(ShadingModel::Eye);
    const bool orthographic = inputs.viewToClip.At(3, 3) >= 1.0;
    for (int32 y = inputs.viewRectMin.y; y < inputs.viewRectMin.y + inputs.viewRectSize.y; ++y) {
        for (int32 x = inputs.viewRectMin.x; x < inputs.viewRectMin.x + inputs.viewRectSize.x;
             ++x) {
            const usize index = static_cast<usize>(y) * inputs.bufferSize.x + x;
            const double deviceZ = inputs.deviceZ[index];
            const ContactShadowSurface& surface = inputs.surfaces[index];
            const bool givenPosition = !inputs.positions.IsEmpty();
            if ((!givenPosition && !(deviceZ > 0.0)) || !surface.valid) {
                continue;
            }

            // 위치는 조명 pass와 같이 픽셀 중심·view 사각형·깊이에서 되돌린다(반투명 표면은
            // 호출자가 준다).
            const double svX = x + 0.5;
            const double svY = y + 0.5;
            Vec3d p;
            if (givenPosition) {
                p = inputs.positions[index];
            } else {
                const double viewU = (svX - inputs.viewRectMin.x) / inputs.viewRectSize.x;
                const double viewV = (svY - inputs.viewRectMin.y) / inputs.viewRectSize.y;
                const ContactVec4 homogeneous =
                    ContactMul(ContactVec4{viewU * 2.0 - 1.0, 1.0 - viewV * 2.0, deviceZ, 1.0},
                               inputs.clipToTranslatedWorld);
                p = Vec3d(homogeneous.x / homogeneous.w, homogeneous.y / homogeneous.w,
                          homogeneous.z / homogeneous.w);
            }

            const double viewDepth =
                ContactMul(ContactVec4{p.x, p.y, p.z, 1.0}, inputs.translatedWorldToView).z;
            const double screenScale = orthographic ? 1.0 : inputs.clipToView.At(1, 1) * viewDepth;
            double rayLength = 0.0;
            if (light.castsDynamicShadows && light.length != 0.0f) {
                rayLength = light.length < 0.0f ? -light.length : light.length * screenScale;
            }

            if (!light.castsDynamicShadows && surface.shadingModel == hair) {
                rayLength = ContactShadowHairScreenLength * screenScale;
            }

            if (surface.shadingModel == eye) {
                rayLength = ContactShadowEyeWorldLength;
            }

            if (inputs.materialRule) {
                rayLength = ContactShadowMaterialScreenLength * screenScale;
            }

            if (!(rayLength > 0.0)) {
                continue;
            }

            Vec3d l = light.direction;
            if (!light.directional) {
                auto toLight = (light.position - p).TryNormalize();
                if (!toLight) {
                    continue;
                }

                l = toLight.Value();
            }

            const double dither = static_cast<double>(detail::ScreenRayInterleavedGradientNoise(
                static_cast<float>(svX), static_cast<float>(svY), inputs.frameIndexMod8));
            const bool hairNoShadowLight = surface.shadingModel == hair && !light.castsShadows;
            IntVec2 hit;
            bool edge = false;
            const double hitDistance =
                ContactRayCast(inputs, p, l, rayLength, dither, hairNoShadowLight,
                               ContactTransmits(surface.shadingModel), hit, edge);
            ambiguous[index] = edge ? 1u : 0u;
            if (!(hitDistance > 0.0)) {
                continue;
            }

            const ContactShadowSurface& hitSurface =
                inputs.surfaces[static_cast<usize>(hit.y) * inputs.bufferSize.x + hit.x];
            double value = hitSurface.casts ? light.castingIntensity : light.nonCastingIntensity;
            if (value > 0.0 &&
                (surface.shadingModel == static_cast<uint32>(ShadingModel::Subsurface) ||
                 surface.shadingModel == static_cast<uint32>(ShadingModel::TwoSidedFoliage))) {
                const double density =
                    -ContactSubsurfaceDensityScale *
                    platform::PlatformMath::Log(
                        1.0 - math::Min(surface.opacity, ContactSubsurfaceMaxOpacity));
                value *= 1.0 -
                         math::Clamp(platform::PlatformMath::Exp(-density * hitDistance), 0.0, 1.0);
            }

            occlusion[index] = static_cast<float>(value);
        }
    }

    return true;
}

} // namespace rocks::render
