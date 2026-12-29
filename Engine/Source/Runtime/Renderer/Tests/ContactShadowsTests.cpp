#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/MaterialEnums.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/ContactShadows.h>
#include <Renderer/LightGrid.h>
#include <TestSupport/Test.h>

// RS10e2 contact shadow CPU 시험이다(Docs/Design/Renderer 34.2절 — UE CastScreenSpaceShadowRay·
// ApplyContactShadowWithShadowTerms·CastContactShadow): 묶은 광원 데이터 읽기, caster 비트, 참조의
// 입력 거부, 합성 직교 view(16 × 1 — 행렬 항등, ndc x = 픽셀 중심, device Z = 위치 z)에서 가림
// 판정· 길이 규칙(평가 대상·동적 그림자·WS 부호·Eye 묵시 길이)·시전 세기 고르기·Subsurface 감쇠.
using namespace rocks;

namespace contact_shadows_tests_file {

namespace {

constexpr int32 ContactTestWidth = 16;
// 바닥 깊이와 가림 픽셀(9·10 — 바닥보다 0.1 앞)이다.
constexpr float ContactTestFloorZ = 0.5f;
constexpr float ContactTestOccluderZ = 0.6f;
constexpr int32 ContactTestOccluderFirst = 9;
constexpr int32 ContactTestOccluderLast = 10;

bool Near(double value, double expected, double tolerance = 1e-6) noexcept {
    const double difference = value - expected;
    return (difference < 0.0 ? -difference : difference) <= tolerance;
}

struct ContactTestInputs {
    explicit ContactTestInputs(Allocator& allocator) noexcept
        : deviceZ(allocator), surfaces(allocator), occlusion(allocator), ambiguous(allocator) {
        (void)deviceZ.TryResize(ContactTestWidth);
        (void)surfaces.TryResize(ContactTestWidth);
        (void)occlusion.TryResize(ContactTestWidth);
        (void)ambiguous.TryResize(ContactTestWidth);
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            const bool occluder = x >= ContactTestOccluderFirst && x <= ContactTestOccluderLast;
            deviceZ[x] = occluder ? ContactTestOccluderZ : ContactTestFloorZ;
            surfaces[x].shadingModel = static_cast<uint32>(ShadingModel::DefaultLit);
            surfaces[x].casts = true;
            surfaces[x].valid = true;
            occlusion[x] = 7.0f;
            ambiguous[x] = 9;
        }
    }

    render::ContactShadowReferenceInputs Inputs() const noexcept {
        render::ContactShadowReferenceInputs inputs;
        inputs.bufferSize = IntVec2(ContactTestWidth, 1);
        inputs.deviceZ = deviceZ.View();
        inputs.surfaces = surfaces.View();
        inputs.viewRectMin = IntVec2(0, 0);
        inputs.viewRectSize = IntVec2(ContactTestWidth, 1);
        inputs.translatedWorldToClip = Mat4d::Identity();
        inputs.translatedWorldToView = Mat4d::Identity();
        inputs.viewToClip = Mat4d::Identity();
        inputs.clipToView = Mat4d::Identity();
        inputs.clipToTranslatedWorld = Mat4d::Identity();
        return inputs;
    }

    bool Run(const render::ContactShadowLight& light) noexcept {
        return render::ComputeContactShadowReference(light, Inputs(), occlusion.View(),
                                                     ambiguous.View());
    }

    Array<float> deviceZ;
    Array<render::ContactShadowSurface> surfaces;
    Array<float> occlusion;
    Array<uint8> ambiguous;
};

// +x를 향한 그림자 directional(world 길이 0.75 — 픽셀 5에서 가림 픽셀까지 닿고 픽셀 0에서는 못
// 닿는다)이다.
render::ContactShadowLight ShadowedLight() noexcept {
    render::ContactShadowLight light;
    light.length = -0.75f;
    light.castingIntensity = 0.8f;
    light.nonCastingIntensity = 0.3f;
    light.eligible = true;
    light.castsShadows = true;
    light.castsDynamicShadows = true;
    light.directional = true;
    light.direction = Vec3d(1.0, 0.0, 0.0);
    return light;
}

} // namespace

// 묶은 광원 데이터(PackForwardLightData)의 칸 9·표지·방향·위치를 읽는다: WS 길이는 음수, 그림자
// 광원 표지, directional 방향과 local 위치(카메라 상대).
TEST(ContactShadows_LightFromPackedData) {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.direction = Vec3d(0.0, 0.6, 0.8);
    desc.castShadows = true;
    desc.contactShadowLength = 30.0f;
    desc.contactShadowLengthInWorldSpace = true;
    desc.contactShadowCastingIntensity = 0.7f;
    desc.contactShadowNonCastingIntensity = 0.2f;
    shader::ShaderFloat4 packed[render::ForwardLightFloat4Count];
    render::PackForwardLightData(desc, Vec3d(10.0, 0.0, 0.0), packed);
    render::ContactShadowLight light = render::ContactShadowLightFromPacked(packed);
    CHECK(light.length == -30.0f);
    CHECK(light.castingIntensity == 0.7f);
    CHECK(light.nonCastingIntensity == 0.2f);
    CHECK(light.eligible);
    CHECK(light.castsShadows && light.castsDynamicShadows);
    CHECK(light.directional);
    CHECK(Near(light.direction.y, 0.6) && Near(light.direction.z, 0.8));

    // 구운 mask만 읽는 광원은 그림자는 있고 동적 그림자는 없다.
    packed[5].z += static_cast<float>(render::ForwardLightFlagMaskOnly);
    light = render::ContactShadowLightFromPacked(packed);
    CHECK(light.castsShadows && !light.castsDynamicShadows);

    render::RenderLightDesc point;
    point.kind = render::RenderLightKind::Point;
    point.position = Vec3d(110.0, 20.0, 30.0);
    point.lightingChannels = 1;
    shader::ShaderFloat4 pointPacked[render::ForwardLightFloat4Count];
    render::PackForwardLightData(point, Vec3d(10.0, 0.0, 0.0), pointPacked);
    light = render::ContactShadowLightFromPacked(pointPacked);
    CHECK(!light.eligible);
    CHECK(!light.castsShadows && !light.castsDynamicShadows);
    CHECK(!light.directional);
    CHECK(Near(light.position.x, 100.0) && Near(light.position.y, 20.0) &&
          Near(light.position.z, 30.0));
}

// A.a 2 bit(UE (2 × capsule + cast)/3)의 bit 0이 시전이고 Eye 픽셀은 늘 아니다.
TEST(ContactShadows_CasterBit) {
    const uint32 lit = static_cast<uint32>(ShadingModel::DefaultLit);
    CHECK(!render::ContactShadowCasts(0.0f, lit));
    CHECK(render::ContactShadowCasts(1.0f / 3.0f, lit));
    CHECK(!render::ContactShadowCasts(2.0f / 3.0f, lit));
    CHECK(render::ContactShadowCasts(1.0f, lit));
    CHECK(!render::ContactShadowCasts(1.0f / 3.0f, static_cast<uint32>(ShadingModel::Eye)));
}

TEST(ContactShadows_ReferenceRejectsBadInputs) {
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    const render::ContactShadowLight light = ShadowedLight();
    CHECK(data.Run(light));
    render::ContactShadowReferenceInputs inputs = data.Inputs();
    inputs.deviceZ = Span<const float>(data.deviceZ.Data(), ContactTestWidth - 1);
    CHECK(!render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                 data.ambiguous.View()));
    inputs = data.Inputs();
    inputs.surfaces = Span<const render::ContactShadowSurface>(data.surfaces.Data(), 3);
    CHECK(!render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                 data.ambiguous.View()));
    inputs = data.Inputs();
    inputs.viewRectSize = IntVec2(ContactTestWidth + 1, 1);
    CHECK(!render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                 data.ambiguous.View()));
    CHECK(!render::ComputeContactShadowReference(
        light, data.Inputs(), Span<float>(data.occlusion.Data(), 3), data.ambiguous.View()));
    CHECK(!render::ComputeContactShadowReference(light, data.Inputs(), data.occlusion.View(),
                                                 Span<uint8>(data.ambiguous.Data(), 3)));
}

// 가림 픽셀 앞(픽셀 5)은 ray가 가림 픽셀 깊이 뒤를 지나 맞고(허용 2 step 안) 시전 세기, 가림 픽셀
// 자신은 시작 깊이와 같은 이웃을 건너뛰고 그 뒤 바닥은 앞이라 못 맞는다, 길이 밖(픽셀 0)은 0이다.
// 가림 픽셀이 시전하지 않으면 비시전 세기다.
TEST(ContactShadows_ReferenceOccludesBeforeTheOccluder) {
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    const render::ContactShadowLight light = ShadowedLight();
    CHECK(data.Run(light));
    CHECK(Near(data.occlusion[5], 0.8));
    CHECK(data.occlusion[0] == 0.0f);
    CHECK(data.occlusion[ContactTestOccluderFirst] == 0.0f);
    CHECK(data.occlusion[ContactTestOccluderLast] == 0.0f);
    CHECK(data.occlusion[ContactTestWidth - 1] == 0.0f);

    for (int32 x = ContactTestOccluderFirst; x <= ContactTestOccluderLast; ++x) {
        data.surfaces[x].casts = false;
    }

    CHECK(data.Run(light));
    CHECK(Near(data.occlusion[5], 0.3));
}

// 비스듬히 본 평면(픽셀마다 device Z 0.06씩 앞으로 온다)을 낮은 빛이 스친다. 광선은 픽셀마다
// 0.065씩 떠올라 늘 면보다 앞이지만, 반 texel 넘게 가면 읽는 깊이는 다음 texel의 것이라 광선보다
// 앞이다. 평면은 자기를 가리지 않고, 그 위로 솟은 두 픽셀은 앞 픽셀을 가린다. 어느 프레임의
// 잡음에서도 같다.
TEST(ContactShadows_ReferenceKeepsASlantedPlaneLit) {
    constexpr float FirstZ = 0.02f;
    constexpr float SlopeZ = 0.06f;
    constexpr float RiseZ = 0.1f;
    // ndc 한 픽셀(0.125)에 0.065를 오르는 단위 벡터다.
    constexpr double LightX = 0.88723;
    constexpr double LightZ = 0.46136;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    render::ContactShadowLight light = ShadowedLight();
    light.direction = Vec3d(LightX, 0.0, LightZ);
    bool blocked[ContactTestWidth] = {};
    for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            data.deviceZ[x] = FirstZ + SlopeZ * static_cast<float>(x);
        }

        render::ContactShadowReferenceInputs inputs = data.Inputs();
        inputs.frameIndexMod8 = frame;
        CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                    data.ambiguous.View()));
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            CHECK(data.occlusion[x] == 0.0f);
        }

        for (int32 x = ContactTestOccluderFirst; x <= ContactTestOccluderLast; ++x) {
            data.deviceZ[x] += RiseZ;
        }

        CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                    data.ambiguous.View()));
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            blocked[x] = blocked[x] || data.occlusion[x] > 0.0f;
        }

        // 광선은 잡음에 따라 최대 5.7픽셀을 간다. 솟은 곳이 그보다 먼 픽셀은 밝다.
        CHECK(data.occlusion[0] == 0.0f && data.occlusion[2] == 0.0f);
    }

    CHECK(blocked[ContactTestOccluderFirst - 1]);
    CHECK(blocked[ContactTestOccluderFirst - 2]);
}

// 기울기는 view 사각형 안의 이웃으로만 구한다. 옆 view의 깊이가 어떤 값이어도 가장자리 픽셀의
// 결과가 같다.
TEST(ContactShadows_ReferenceIgnoresTheNeighborView) {
    constexpr int32 ViewWidth = 8;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    render::ContactShadowLight light = ShadowedLight();
    light.direction = Vec3d(0.88723, 0.0, 0.46136);
    const float neighbors[] = {0.0f, 0.5f, 1.0f};
    for (const float neighbor : neighbors) {
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            data.deviceZ[x] = x < ViewWidth ? neighbor : 0.02f + 0.06f * static_cast<float>(x);
        }

        render::ContactShadowReferenceInputs inputs = data.Inputs();
        inputs.viewRectMin = IntVec2(ViewWidth, 0);
        inputs.viewRectSize = IntVec2(ViewWidth, 1);
        CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                    data.ambiguous.View()));
        for (int32 x = ViewWidth; x < ContactTestWidth; ++x) {
            CHECK(data.occlusion[x] == 0.0f);
        }
    }
}

// 길이 규칙: 평가 대상이 아니면 0, 동적 그림자가 없으면 원본 길이를 버린다(DefaultLit 0), 그래도
// Eye 픽셀은 0.5 world 길이로 추적한다. 화면 길이(양수)는 직교 배율 1이다. 하늘·Unlit은 0이다.
TEST(ContactShadows_ReferenceLengthRules) {
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    render::ContactShadowLight light = ShadowedLight();
    light.eligible = false;
    CHECK(data.Run(light));
    CHECK(data.occlusion[5] == 0.0f);

    light = ShadowedLight();
    light.castsShadows = false;
    light.castsDynamicShadows = false;
    CHECK(data.Run(light));
    CHECK(data.occlusion[5] == 0.0f);
    data.surfaces[6].shadingModel = static_cast<uint32>(ShadingModel::Eye);
    CHECK(data.Run(light));
    CHECK(data.occlusion[5] == 0.0f);
    CHECK(Near(data.occlusion[6], 0.8));

    data.surfaces[6].shadingModel = static_cast<uint32>(ShadingModel::DefaultLit);
    // 구운 mask만 읽는 광원도 자기 길이를 버린다.
    light = ShadowedLight();
    light.castsDynamicShadows = false;
    CHECK(data.Run(light));
    CHECK(data.occlusion[5] == 0.0f);

    light = ShadowedLight();
    light.length = 0.75f;
    CHECK(data.Run(light));
    CHECK(Near(data.occlusion[5], 0.8));

    data.deviceZ[5] = 0.0f;
    data.surfaces[4].valid = false;
    CHECK(data.Run(light));
    CHECK(data.occlusion[5] == 0.0f);
    CHECK(data.occlusion[4] == 0.0f);
}

// 반투명 머티리얼 규칙(34.2절 RS10f): 평가 대상·동적 그림자·광원 길이와 무관하게 0.2 × 화면
// 배율(직교 1)로 추적하고, 위치는 호출자가 준 표면이다(가림 픽셀 앞 0.58 — 바닥 깊이 0.5와 달라
// 시작 깊이 표본은 바닥, 위치가 깊이 0인 픽셀 위에 있어도 평가한다). 규칙이 없으면 그림자 없는
// 광원은 0이다.
TEST(ContactShadows_ReferenceMaterialRule) {
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    Array<Vec3d> positions(allocator);
    REQUIRE(positions.TryResize(ContactTestWidth));
    for (int32 x = 0; x < ContactTestWidth; ++x) {
        positions[x] = Vec3d((x + 0.5) / ContactTestWidth * 2.0 - 1.0, 0.0, 0.58);
    }

    data.deviceZ[7] = 0.0f;
    render::ContactShadowLight light = ShadowedLight();
    light.eligible = false;
    light.castsShadows = false;
    light.castsDynamicShadows = false;
    light.length = 0.0f;
    render::ContactShadowReferenceInputs inputs = data.Inputs();
    inputs.positions = positions.View();
    CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                data.ambiguous.View()));
    CHECK(data.occlusion[8] == 0.0f);

    inputs.materialRule = true;
    CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                data.ambiguous.View()));
    CHECK(Near(data.occlusion[8], 0.8));
    CHECK(Near(data.occlusion[7], 0.8));
    CHECK(data.occlusion[0] == 0.0f);

    inputs.positions = Span<const Vec3d>(positions.Data(), 3);
    CHECK(!render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                 data.ambiguous.View()));
}

// Subsurface·TwoSidedFoliage 수신자는 맞은 거리로 감쇠한다(1 − exp(−density × 거리) — density는
// opacity에서), SubsurfaceProfile은 감쇠하지 않는다.
TEST(ContactShadows_ReferenceSubsurfaceAttenuation) {
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    const render::ContactShadowLight light = ShadowedLight();
    data.surfaces[5].shadingModel = static_cast<uint32>(ShadingModel::Subsurface);
    data.surfaces[5].opacity = 0.5;
    data.surfaces[6].shadingModel = static_cast<uint32>(ShadingModel::TwoSidedFoliage);
    data.surfaces[6].opacity = 0.99;
    data.surfaces[7].shadingModel = static_cast<uint32>(ShadingModel::SubsurfaceProfile);
    data.surfaces[7].opacity = 0.5;
    CHECK(data.Run(light));
    CHECK(data.occlusion[5] > 0.0f && data.occlusion[5] < 0.1f);
    CHECK(data.occlusion[6] > data.occlusion[5] && data.occlusion[6] < 0.8f);
    CHECK(Near(data.occlusion[7], 0.8));
}

} // namespace contact_shadows_tests_file
