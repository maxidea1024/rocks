#include <Renderer/ContactShadows.h>

#include "ScreenRayNoise.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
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
// 아주 짧은 광선은 비교 허용의 비율이 GPU float 한 칸보다 작아진다. 깊이에 이 비율을 곱한 값(float
// 약 여덟 칸)을 여유의 하한으로 둔다.
constexpr double ContactDepthFloatError = 1.0e-6;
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

// ndc xy가 가리키는 버퍼 픽셀 좌표(셰이더 ContactShadowPixel)다.
Vec2d ContactPixel(double ndcX, double ndcY, const ContactShadowReferenceInputs& inputs) noexcept {
    return Vec2d(inputs.viewRectMin.x + (ndcX * 0.5 + 0.5) * inputs.viewRectSize.x,
                 inputs.viewRectMin.y + (0.5 - ndcY * 0.5) * inputs.viewRectSize.y);
}

// 픽셀 좌표의 버퍼 texel(셰이더 ContactShadowTexel)과 경계 근처 여부다.
IntVec2 ContactTexel(const Vec2d& pixel, const ContactShadowReferenceInputs& inputs,
                     bool& nearEdge) noexcept {
    const double fx = ContactFrac(pixel.x);
    const double fy = ContactFrac(pixel.y);
    nearEdge = nearEdge || fx < ContactTexelMargin || fx > 1.0 - ContactTexelMargin ||
               fy < ContactTexelMargin || fy > 1.0 - ContactTexelMargin;
    return IntVec2(math::Clamp(static_cast<int32>(platform::PlatformMath::Floor(pixel.x)), 0,
                               inputs.bufferSize.x - 1),
                   math::Clamp(static_cast<int32>(platform::PlatformMath::Floor(pixel.y)), 0,
                               inputs.bufferSize.y - 1));
}

float ContactDepth(const ContactShadowReferenceInputs& inputs, IntVec2 texel) noexcept {
    return inputs.deviceZ[static_cast<usize>(texel.y) * inputs.bufferSize.x + texel.x];
}

// 한 축으로 앞 texel에서 가운데까지, 가운데에서 뒤 texel까지의 깊이 차이다.
struct ContactDepthDeltas {
    double before = 0.0;
    double after = 0.0;

    // 두 이웃보다 모두 앞에 있는가(한 픽셀 폭의 물체일 수 있다)다.
    bool IsPeak() const noexcept {
        return before > 0.0 && after < 0.0;
    }

    double Smaller() const noexcept {
        return math::Abs(after) < math::Abs(before) ? after : before;
    }

    // 면의 기울기(셰이더 ContactShadowSlope)다.
    double Slope() const noexcept {
        return IsPeak() ? 0.0 : Smaller();
    }
};

// 셰이더 DeviceDepthDeltas다. view 사각형 밖의 이웃은 쓰지 않고 반대쪽 차이를 대신 준다.
ContactDepthDeltas ContactDeltas(const ContactShadowReferenceInputs& inputs, IntVec2 texel,
                                 IntVec2 axis, double centerDepth) noexcept {
    const IntVec2 before = texel - axis;
    const IntVec2 after = texel + axis;
    const bool hasBefore = before.x >= inputs.viewRectMin.x && before.y >= inputs.viewRectMin.y;
    const bool hasAfter = after.x < inputs.viewRectMin.x + inputs.viewRectSize.x &&
                          after.y < inputs.viewRectMin.y + inputs.viewRectSize.y;
    double beforeDelta =
        hasBefore ? centerDepth - static_cast<double>(ContactDepth(inputs, before)) : 0.0;
    double afterDelta =
        hasAfter ? static_cast<double>(ContactDepth(inputs, after)) - centerDepth : 0.0;
    if (!hasBefore) {
        beforeDelta = afterDelta;
    }

    if (!hasAfter) {
        afterDelta = beforeDelta;
    }

    return ContactDepthDeltas{beforeDelta, afterDelta};
}

// texel 하나로 세운 면이다: view 공간의 위치와 카메라 쪽 법선, 법선 길이로 나눈 clip 공간의
// 평면(셰이더 ContactShadowViewPosition·ContactShadowClipPlane)이다.
struct ContactFacet {
    Vec3d position;
    Vec3d normal;
    ContactVec4 clipPlane;
};

ContactFacet ContactFacetAt(const ContactShadowReferenceInputs& inputs, IntVec2 texel,
                            double deviceZ, double slopeX, double slopeY) noexcept {
    const double ndcX = (texel.x + 0.5 - inputs.viewRectMin.x) / inputs.viewRectSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - (texel.y + 0.5 - inputs.viewRectMin.y) / inputs.viewRectSize.y * 2.0;
    const ContactVec4 view = ContactMul(ContactVec4{ndcX, ndcY, deviceZ, 1.0}, inputs.clipToView);
    const double changeX = slopeX * 0.5 * inputs.viewRectSize.x;
    const double changeY = slopeY * -0.5 * inputs.viewRectSize.y;
    const double plane[4] = {-changeX, -changeY, 1.0, changeX * ndcX + changeY * ndcY - deviceZ};
    double normal[3] = {};
    for (int32 row = 0; row < 3; ++row) {
        for (int32 column = 0; column < 4; ++column) {
            normal[row] += inputs.viewToClip.At(row, column) * plane[column];
        }
    }

    const Vec3d direction(normal[0], normal[1], normal[2]);
    const double scale = 1.0 / direction.Length();
    return ContactFacet{
        Vec3d(view.x / view.w, view.y / view.w, view.z / view.w), direction * scale,
        ContactVec4{plane[0] * scale, plane[1] * scale, plane[2] * scale, plane[3] * scale}};
}

// 맞은 면이 시작 면과 이어진 한 표면인가(셰이더 ContactShadowJoined)의 여유다: 음수면 이어진
// 면이고, 두 조건 가운데 더 크게 벗어난 값이다. lightRise는 빛이 시작 면에서 솟은 각의 사인이다.
// GPU와 갈릴 수 있는 폭을 error에 쓴다.
double ContactJoinedExcess(const ContactFacet& start, const ContactFacet& hit, double lightRise,
                           double& error) noexcept {
    const Vec3d toHit = hit.position - start.position;
    const double distance = toHit.Length();
    error = ContactHitMargin + ContactDepthFloatError * hit.position.Length() / distance;
    const double facing = Dot(start.normal, hit.normal);
    const double below = Dot(hit.normal, toHit) / distance;
    const double usual =
        math::Max(ContactShadowJoinedCosine - facing, below - ContactShadowJoinedBelowSine);
    const double grazing =
        math::Max(ContactShadowGrazingCosine - facing, below - ContactShadowGrazingBelowSine);
    if (math::Abs(lightRise - ContactShadowGrazingSine) < ContactHitMargin) {
        // 어느 한도를 쓰는지가 갈릴 수 있다.
        error += usual - grazing;
    }

    return lightRise < ContactShadowGrazingSine ? grazing : usual;
}

// 45도 깊이(셰이더 ContactShadowDiagonalDepth)다.
Vec2d ContactDiagonalDepth(const ContactShadowReferenceInputs& inputs, double deviceZ) noexcept {
    const double change =
        math::Abs(inputs.viewToClip.At(2, 2) - deviceZ * inputs.viewToClip.At(2, 3)) * 2.0;
    return Vec2d(change / (math::Abs(inputs.viewToClip.At(0, 0)) * inputs.viewRectSize.x),
                 change / (math::Abs(inputs.viewToClip.At(1, 1)) * inputs.viewRectSize.y));
}

// 맞은 texel의 중심에서 offset 떨어진 자리까지 한 축의 깊이 변화(셰이더
// ContactShadowSurfaceDelta)다. GPU의 texel 좌표와 float 오차로 달라질 수 있는 폭을 error에 더한다.
double ContactSurfaceDelta(const ContactDepthDeltas& deltas, double offset, double limit,
                           double& error) noexcept {
    if (deltas.IsPeak()) {
        return 0.0;
    }

    const double bent = math::Min(offset * deltas.before, offset * deltas.after);
    const double nearest = offset * deltas.Smaller();
    const double difference = math::Abs(deltas.after - deltas.before);
    error += ContactTexelMargin * math::Max(math::Abs(deltas.before), math::Abs(deltas.after));
    if (math::Abs(difference - limit) < ContactHitMargin * limit) {
        error += math::Abs(nearest - bent);
    }

    return difference <= limit ? bent : nearest;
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
    const IntVec2 startTexel =
        ContactTexel(ContactPixel(start.x, start.y, inputs), inputs, ambiguous);
    const float startDepth = ContactDepth(inputs, startTexel);
    const double slopeX =
        ContactDeltas(inputs, startTexel, IntVec2(1, 0), static_cast<double>(startDepth)).Slope();
    const double slopeY =
        ContactDeltas(inputs, startTexel, IntVec2(0, 1), static_cast<double>(startDepth)).Slope();
    const ContactFacet startFacet =
        ContactFacetAt(inputs, startTexel, static_cast<double>(startDepth), slopeX, slopeY);
    // 빛이 시작 면에서 솟은 각의 사인이다.
    const double lightRise =
        (startFacet.clipPlane.x * dirClip.x + startFacet.clipPlane.y * dirClip.y +
         startFacet.clipPlane.z * dirClip.z + startFacet.clipPlane.w * dirClip.w) /
        rayLength;
    // 광선이 시작 면 위로 뜨는 깊이다(ndc y는 위가 +, texel y는 아래가 +). 빛이 뚫고 지나는
    // 모델은 면 뒤로 들어가는 광선에 시작 면을 보지 않는다. 반투명 표면은 깊이 버퍼에 없어 늘 보지
    // 않는다.
    const double rayRise = step.z - step.x * 0.5 * inputs.viewRectSize.x * slopeX +
                           step.y * 0.5 * inputs.viewRectSize.y * slopeY;
    const bool entersStartPlane = rayRise < 0.0;
    const bool testsSurfaces = !inputs.materialRule && (!transmits || !entersStartPlane);
    const double edge =
        math::Max(ContactHitMargin * tolerance,
                  ContactDepthFloatError * math::Max(math::Abs(start.z), math::Abs(end.z)));
    const bool entersUncertain = !inputs.materialRule && math::Abs(rayRise) < edge;
    // 시작 면 뒤로 들어가는 광선이 texel 하나마다 요구하는 높이다(34.2절 "맞은 면").
    const Vec2d enteringRise = ContactDiagonalDepth(inputs, static_cast<double>(startDepth));
    double sampleTime = (dither - 0.5) * stepSize + stepSize;
    for (uint32 index = 0; index < ContactShadowSteps; ++index) {
        const Vec3d sample = start + step * sampleTime;
        const Vec2d pixel = ContactPixel(sample.x, sample.y, inputs);
        bool texelEdge = false;
        const IntVec2 texel = ContactTexel(pixel, inputs, texelEdge);
        ambiguous = ambiguous || texelEdge;
        const float texelDepth = ContactDepth(inputs, texel);
        if (texelDepth != startDepth || hairNoShadowLight) {
            const double sampleDepth = static_cast<double>(texelDepth);
            // 바로 옆 texel이 아니고 네 판정이 모두 양수면 통과다: 비교 허용 안, 시작 면보다 앞,
            // 맞은 면보다 뒤, 이어진 면이 아님.
            const double window = tolerance - math::Abs(sample.z - sampleDepth + tolerance);
            const double offsetX = texel.x - startTexel.x;
            const double offsetY = texel.y - startTexel.y;
            const bool nearStart =
                math::Max(math::Abs(texel.x - startTexel.x), math::Abs(texel.y - startTexel.y)) <=
                ContactShadowNearTexels;
            const double aboveStart =
                sampleDepth - static_cast<double>(startDepth) - offsetX * slopeX - offsetY * slopeY;
            const double selfRise = tolerance * ContactShadowSelfPlaneScale;
            const double steepRise = math::Max(
                selfRise, Vec2d(offsetX * enteringRise.x, offsetY * enteringRise.y).Length());
            const double rise = aboveStart - (entersStartPlane ? steepRise : selfRise);
            const Vec2d diagonal = ContactDiagonalDepth(inputs, sampleDepth);
            const ContactDepthDeltas deltasX =
                ContactDeltas(inputs, texel, IntVec2(1, 0), sampleDepth);
            const ContactDepthDeltas deltasY =
                ContactDeltas(inputs, texel, IntVec2(0, 1), sampleDepth);
            double behindEdge = edge;
            const double surfaceDepth =
                sampleDepth +
                ContactSurfaceDelta(deltasX, math::Clamp(pixel.x - texel.x - 0.5, -0.5, 0.5),
                                    math::Max(tolerance, diagonal.x), behindEdge) +
                ContactSurfaceDelta(deltasY, math::Clamp(pixel.y - texel.y - 0.5, -0.5, 0.5),
                                    math::Max(tolerance, diagonal.y), behindEdge);
            const double behind = surfaceDepth - sample.z;
            // 시작 texel에 다시 맞으면(그림자 없는 광원의 Hair) 면이 하나라 이어진 면이다.
            double apartEdge = 0.0;
            const double apart =
                texel == startTexel
                    ? -1.0
                    : ContactJoinedExcess(startFacet,
                                          ContactFacetAt(inputs, texel, sampleDepth,
                                                         deltasX.Slope(), deltasY.Slope()),
                                          lightRise, apartEdge);
            // 하나가 확실히 아니면 다른 것이 경계에 걸려도 결과가 같다.
            const bool surfacesPass = !nearStart && rise > 0.0 && behind > 0.0 && apart > 0.0;
            const bool surfacesMiss =
                nearStart || rise <= -edge || behind <= -behindEdge || apart <= -apartEdge;
            const bool surfacesClear = rise >= edge && behind >= behindEdge && apart >= apartEdge;
            bool uncertain = testsSurfaces && !surfacesMiss && !surfacesClear;
            if (entersUncertain) {
                // 광선이 시작 면과 나란하면 어느 쪽 규칙을 쓰는지가 갈린다.
                const bool eitherPass = transmits || (!nearStart && aboveStart > selfRise - edge &&
                                                      behind > -behindEdge && apart > -apartEdge);
                const bool bothPass = !nearStart &&
                                      aboveStart >= (transmits ? selfRise : steepRise) + edge &&
                                      behind >= behindEdge && apart >= apartEdge;
                uncertain = eitherPass && !bothPass;
            }

            const bool passes = !testsSurfaces || surfacesPass;
            ambiguous = ambiguous || (window > -edge && uncertain) ||
                        (math::Abs(window) < edge && (passes || uncertain));
            if (window > 0.0 && passes) {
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
