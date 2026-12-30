#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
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
// 바닥 깊이와 가림 픽셀(9·10 — 바닥보다 0.2 앞)이다.
constexpr float ContactTestFloorZ = 0.5f;
constexpr float ContactTestOccluderZ = 0.7f;
constexpr int32 ContactTestOccluderFirst = 9;
constexpr int32 ContactTestOccluderLast = 10;

bool Near(double value, double expected, double tolerance = 1e-6) noexcept {
    const double difference = value - expected;
    return (difference < 0.0 ? -difference : difference) <= tolerance;
}

struct ContactTestInputs {
    explicit ContactTestInputs(Allocator& allocator, int32 rowCount = 1) noexcept
        : deviceZ(allocator), surfaces(allocator), occlusion(allocator), ambiguous(allocator),
          rows(rowCount) {
        const int32 count = ContactTestWidth * rows;
        (void)deviceZ.TryResize(count);
        (void)surfaces.TryResize(count);
        (void)occlusion.TryResize(count);
        (void)ambiguous.TryResize(count);
        for (int32 x = 0; x < count; ++x) {
            const int32 column = x % ContactTestWidth;
            const bool occluder =
                column >= ContactTestOccluderFirst && column <= ContactTestOccluderLast;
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
        inputs.bufferSize = IntVec2(ContactTestWidth, rows);
        inputs.deviceZ = deviceZ.View();
        inputs.surfaces = surfaces.View();
        inputs.viewRectMin = IntVec2(0, 0);
        inputs.viewRectSize = IntVec2(ContactTestWidth, rows);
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
    int32 rows = 1;
};

// +x를 향한 그림자 directional(world 길이 0.75 — 픽셀 5에서 가림 픽셀까지 닿고 픽셀 0에서는 못
// 닿는다)이다. 바닥에서 11도 떠서 바닥을 스치는 빛(34.2절 "이어진 면")이 아니다.
render::ContactShadowLight ShadowedLight() noexcept {
    render::ContactShadowLight light;
    light.length = -0.75f;
    light.castingIntensity = 0.8f;
    light.nonCastingIntensity = 0.3f;
    light.eligible = true;
    light.castsShadows = true;
    light.castsDynamicShadows = true;
    light.directional = true;
    light.direction = Vec3d(1.0, 0.0, 0.2).TryNormalize().Value();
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

// 비스듬히 본 평면의 깊이다(픽셀마다 device Z 0.06씩 앞으로 온다).
constexpr float SlantedPlaneSlope = 0.06f;

float SlantedPlaneZ(int32 x) noexcept {
    return 0.02f + SlantedPlaneSlope * static_cast<float>(x);
}

void FillSlantedPlane(ContactTestInputs& data) noexcept {
    for (int32 x = 0; x < ContactTestWidth; ++x) {
        data.deviceZ[x] = SlantedPlaneZ(x);
    }
}

// 픽셀 하나(ndc pixelWidth)를 갈 때 device Z가 rise만큼 앞으로 오는 단위 벡터다.
Vec3d SlantedLight(double rise, double pixelWidth) noexcept {
    return Vec3d(pixelWidth, 0.0, rise).TryNormalize().Value();
}

constexpr double ContactTestPixel = 2.0 / ContactTestWidth;
// 평면 위로 살짝 뜨는 빛과 평면 뒤로 들어가는 빛이다.
constexpr double GrazingRise = 0.065;
constexpr double EnteringRise = 0.03;

// 평면 위로 살짝 뜨는 광선은 늘 면보다 앞이지만, 반 texel 넘게 가면 읽는 깊이는 다음 texel의 것이라
// 광선보다 앞이다. 평면은 어느 프레임의 잡음에서도 자기를 가리지 않고, 그 위로 솟은 두 픽셀은 앞
// 픽셀을 가린다.
TEST(ContactShadows_ReferenceKeepsASlantedPlaneLit) {
    constexpr float RiseZ = 0.1f;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    render::ContactShadowLight light = ShadowedLight();
    light.direction = SlantedLight(GrazingRise, ContactTestPixel);
    bool blocked[ContactTestWidth] = {};
    for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
        FillSlantedPlane(data);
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
    }

    CHECK(blocked[ContactTestOccluderFirst - 1]);
    CHECK(blocked[ContactTestOccluderFirst - 2]);
    // 광선은 최대 5.7픽셀을 가므로 솟은 곳이 그보다 먼 픽셀은 밝다. 솟은 곳을 지난 픽셀도 밝다.
    // 바로 뒤 픽셀(ContactTestOccluderLast + 1)은 이웃한 솟은 곳에서 기울기를 얻어 여전히 자기를
    // 가릴 수 있어 단언하지 않는다(34.2절).
    CHECK(!blocked[0] && !blocked[2]);
    for (int32 x = ContactTestOccluderLast + 2; x < ContactTestWidth; ++x) {
        CHECK(!blocked[x]);
    }
}

// 기울기는 view 사각형 안의 이웃으로만 구한다. 가로와 세로, 앞과 뒤의 네 가장자리에서 옆 view의
// 깊이가 가장자리 픽셀과 같으면(차이 0) 그 이웃을 쓴 구현은 기울기를 0으로 얻어 면을 검게 칠한다.
TEST(ContactShadows_ReferenceIgnoresTheNeighborView) {
    constexpr int32 ViewWidth = ContactTestWidth / 2;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    const Vec3d along = SlantedLight(GrazingRise, 2.0 / ViewWidth);
    for (const bool vertical : {false, true}) {
        for (const bool second : {false, true}) {
            // 광선은 view의 바깥 가장자리에서 안쪽으로 가고, 평면은 그쪽으로 갈수록 앞으로 온다.
            const int32 first = second ? ViewWidth : 0;
            const int32 border = second ? ViewWidth : ViewWidth - 1;
            for (int32 x = 0; x < ContactTestWidth; ++x) {
                const bool inside = x >= first && x < first + ViewWidth;
                const int32 at = inside ? x : border;
                data.deviceZ[x] = SlantedPlaneZ(second ? at - ViewWidth : ViewWidth - 1 - at);
            }

            render::ContactShadowLight light = ShadowedLight();
            // 세로 버퍼의 다음 행은 ndc y가 작은 쪽이다.
            const double forward = second ? along.x : -along.x;
            light.direction =
                vertical ? Vec3d(0.0, -forward, along.z) : Vec3d(forward, 0.0, along.z);
            render::ContactShadowReferenceInputs inputs = data.Inputs();
            if (vertical) {
                inputs.bufferSize = IntVec2(1, ContactTestWidth);
                inputs.viewRectMin = IntVec2(0, first);
                inputs.viewRectSize = IntVec2(1, ViewWidth);
            } else {
                inputs.viewRectMin = IntVec2(first, 0);
                inputs.viewRectSize = IntVec2(ViewWidth, 1);
            }

            for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
                inputs.frameIndexMod8 = frame;
                CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                            data.ambiguous.View()));
                for (int32 x = 0; x < ContactTestWidth; ++x) {
                    CHECK(data.occlusion[x] == 0.0f);
                }
            }
        }
    }
}

// 두 면이 오목하게 만나는 골짜기의 깊이다(픽셀마다 crease 앞은 first, 뒤는 second씩 앞으로 온다).
float CreasedPlaneZ(int32 x, double crease, double first, double second) noexcept {
    const double at = static_cast<double>(x) - crease;
    return static_cast<float>(0.2 + (at < 0.0 ? first : second) * at);
}

// 골짜기에서 옆 면은 시작 면보다 앞에 있지만, 두 면보다 가파르게 뜨는 광선은 가려지지 않는다. 꺾인
// 자리가 texel의 어디든, 광선이 버퍼의 어느 쪽으로 가든 같다. 골짜기 위로 솟은 두 픽셀은 여전히 앞
// 픽셀을 가린다.
TEST(ContactShadows_ReferenceKeepsAConcaveCreaseLit) {
    constexpr double FirstSlope = 0.01;
    constexpr double SecondSlope = 0.08;
    constexpr double LightRise = 0.085;
    constexpr float RiseZ = 0.1f;
    constexpr int32 RaisedFirst = 10;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    for (const bool mirrored : {false, true}) {
        const auto at = [&](int32 x) noexcept { return mirrored ? ContactTestWidth - 1 - x : x; };
        render::ContactShadowLight light = ShadowedLight();
        light.direction = SlantedLight(LightRise, ContactTestPixel);
        light.direction.x = mirrored ? -light.direction.x : light.direction.x;
        for (const double crease : {6.1, 6.3, 6.5, 6.8, 7.0, 7.2, 7.4}) {
            bool blocked[ContactTestWidth] = {};
            for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
                for (int32 x = 0; x < ContactTestWidth; ++x) {
                    data.deviceZ[at(x)] = CreasedPlaneZ(x, crease, FirstSlope, SecondSlope);
                }

                render::ContactShadowReferenceInputs inputs = data.Inputs();
                inputs.frameIndexMod8 = frame;
                CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                            data.ambiguous.View()));
                for (int32 x = 0; x < ContactTestWidth; ++x) {
                    CHECK(data.occlusion[x] == 0.0f);
                }

                data.deviceZ[at(RaisedFirst)] += RiseZ;
                data.deviceZ[at(RaisedFirst + 1)] += RiseZ;
                CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                            data.ambiguous.View()));
                for (int32 x = 0; x < ContactTestWidth; ++x) {
                    blocked[x] = blocked[x] || data.occlusion[at(x)] > 0.0f;
                }
            }

            CHECK(blocked[RaisedFirst - 1]);
            CHECK(blocked[RaisedFirst - 2]);
            CHECK(!blocked[0]);
        }
    }
}

// 광선이 시작 면 뒤로 들어가면(기하가 빛을 등짐) 34도 꺾인 옆 면은 이어진 면(30도까지)이 아니어도
// 가리지 않고, 45도(이 view에서 픽셀마다 0.125)보다 가파르게 솟은 물체는 가린다.
TEST(ContactShadows_ReferenceEnteringRayIgnoresAGentleCrease) {
    constexpr double FirstSlope = 0.0;
    constexpr double SecondSlope = 0.085;
    constexpr double LightRise = -0.005;
    constexpr int32 Raised = 10;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    render::ContactShadowLight light = ShadowedLight();
    light.direction = SlantedLight(LightRise, ContactTestPixel);
    light.length = -1.2f;
    bool blocked[ContactTestWidth] = {};
    for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            data.deviceZ[x] = CreasedPlaneZ(x, 7.0, FirstSlope, SecondSlope);
        }

        render::ContactShadowReferenceInputs inputs = data.Inputs();
        inputs.frameIndexMod8 = frame;
        CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                    data.ambiguous.View()));
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            CHECK(data.occlusion[x] == 0.0f);
        }

        for (int32 x = Raised; x < ContactTestWidth; ++x) {
            data.deviceZ[x] += 0.4f;
        }

        CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                    data.ambiguous.View()));
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            blocked[x] = blocked[x] || data.occlusion[x] > 0.0f;
        }
    }

    CHECK(blocked[Raised - 1]);
    CHECK(!blocked[0]);
}

// 이어진 면(34.2절): 완만하게(17도) 꺾인 옆 면은 광선이 그 면을 뚫어도 가리지 않고, 23도 꺾인 면은
// 가린다. 빛이 시작 면을 10도보다 낮게 스치면 27도 꺾인 면도 가리지 않고 33도는 가린다. 각도는 원근
// 화면의 기울기가 아니라 view 공간의 각도라 시작 면이 카메라에 어떻게 기울어 있어도 같다.
TEST(ContactShadows_ReferenceJoinedSurfaceStaysLit) {
    constexpr double NearPlane = 10.0;
    constexpr double SurfaceDepth = 100.0;
    constexpr double DegreesToRadians = 3.14159265358979323846 / 180.0;
    constexpr int32 Receiver = 5;
    constexpr double Crease = 7.0;
    // 두 면이 꺾인 각, 빛이 시작 면에서 솟은 각, 가리는지다.
    struct FoldCase {
        double foldDegrees;
        double sunDegrees;
        bool blocked;
    };

    constexpr FoldCase Cases[] = {
        {17.0, 8.5, false}, {17.0, 12.0, false}, {23.0, 11.5, true},
        {27.0, 13.0, true}, {27.0, 8.0, false},  {33.0, 8.0, true},
    };
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    Mat4d projection = Mat4d::Identity();
    projection.At(2, 2) = 0.0;
    projection.At(2, 3) = 1.0;
    projection.At(3, 2) = NearPlane;
    projection.At(3, 3) = 0.0;
    Mat4d inverse = Mat4d::Identity();
    inverse.At(2, 2) = 0.0;
    inverse.At(2, 3) = 1.0 / NearPlane;
    inverse.At(3, 2) = 1.0;
    inverse.At(3, 3) = 0.0;
    const auto screenAt = [](double pixel) noexcept {
        return pixel / ContactTestWidth * 2.0 - 1.0;
    };
    // 꺾인 자리를 지나고 화면에서 angle(라디안)만큼 카메라 쪽으로 기운 면의 깊이다.
    const auto depthAt = [&](double pixel, double angle) noexcept {
        const double slope = math::Tan(angle);
        return SurfaceDepth * (1.0 + screenAt(Crease) * slope) / (1.0 + screenAt(pixel) * slope);
    };
    for (const double startDegrees : {-25.0, 0.0, 25.0}) {
        for (const FoldCase& item : Cases) {
            const double start = startDegrees * DegreesToRadians;
            const double fold = item.foldDegrees * DegreesToRadians;
            for (int32 x = 0; x < ContactTestWidth; ++x) {
                const double pixel = x + 0.5;
                const double depth = depthAt(pixel, pixel < Crease ? start : start + fold);
                data.deviceZ[x] = static_cast<float>(NearPlane / depth);
            }

            render::ContactShadowLight light = ShadowedLight();
            const double sun = start + item.sunDegrees * DegreesToRadians;
            light.direction = Vec3d(math::Cos(sun), 0.0, -math::Sin(sun));
            light.length = -70.0f;
            render::ContactShadowReferenceInputs inputs = data.Inputs();
            inputs.translatedWorldToClip = projection;
            inputs.viewToClip = projection;
            inputs.clipToView = inverse;
            inputs.clipToTranslatedWorld = inverse;
            bool blocked = false;
            for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
                inputs.frameIndexMod8 = frame;
                CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                            data.ambiguous.View()));
                blocked = blocked || data.occlusion[Receiver] > 0.0f;
            }

            CHECK(blocked == item.blocked);
        }
    }
}

// 바닥에 놓인 판이 바닥 픽셀(Receiver)을 가리는가다. 판은 slabFirst부터 끝까지 slabZ만큼 솟고, 빛은
// 바닥에서 lightSine(사인)만큼 뜬다. ambiguous에는 한 프레임이라도 경계 표지가 서면 true를 쓴다.
bool SlabBlocks(ContactTestInputs& data, int32 receiver, int32 slabFirst, int32 slabLast,
                double slabZ, double lightSine, bool& ambiguous) noexcept {
    for (int32 x = 0; x < ContactTestWidth; ++x) {
        const bool slab = x >= slabFirst && x <= slabLast;
        data.deviceZ[x] = ContactTestFloorZ + (slab ? static_cast<float>(slabZ) : 0.0f);
    }

    render::ContactShadowLight light = ShadowedLight();
    light.direction = Vec3d(math::Sqrt(1.0 - lightSine * lightSine), 0.0, lightSine);
    render::ContactShadowReferenceInputs inputs = data.Inputs();
    bool blocked = false;
    ambiguous = false;
    for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
        inputs.frameIndexMod8 = frame;
        CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                    data.ambiguous.View()));
        blocked = blocked || data.occlusion[receiver] > 0.0f;
        ambiguous = ambiguous || data.ambiguous[receiver] != 0;
    }

    return blocked;
}

// 바닥에 놓인 낮은 판은 윗면이 바닥과 나란하지만 시작점이 그 윗면보다 아래라 이어진 면이
// 아니다. 판의 그림자가 남고, 광선이 판 위로 넘어가는 먼 곳은 밝다.
TEST(ContactShadows_ReferenceKeepsTheShadowOfALowSlab) {
    constexpr int32 Receiver = 5;
    constexpr double SlabZ = 0.12;
    constexpr double LightSine = 0.2;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    bool ambiguous = false;
    const auto blocks = [&](int32 slabFirst) noexcept {
        return SlabBlocks(data, Receiver, slabFirst, ContactTestWidth, SlabZ, LightSine, ambiguous);
    };
    CHECK(blocks(Receiver + 2));
    CHECK(blocks(Receiver + 4));
    CHECK(!blocks(Receiver + 6));
}

// 빛이 시작 면을 스치면(사인 0.18보다 낮으면) 시작점이 30도까지 내려가 있어도 이어진 면이다. 세
// 픽셀(0.375) 앞의 0.1 솟은 판은 약 15도라 가리지 않고, 0.25 솟은 판은 약 34도라 가린다. 빛이 더
// 높으면 0.1 솟은 판도 가린다. 어느 한도를 쓰는지가 갈리는 빛은 경계로 표시한다.
TEST(ContactShadows_ReferenceGrazingLightJoinsALowStep) {
    constexpr int32 Receiver = 5;
    constexpr int32 SlabFirst = Receiver + 3;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    bool ambiguous = false;
    const auto blocks = [&](double slabZ, double lightSine) noexcept {
        return SlabBlocks(data, Receiver, SlabFirst, SlabFirst, slabZ, lightSine, ambiguous);
    };
    CHECK(!blocks(0.1, 0.05));
    CHECK(!ambiguous);
    CHECK(blocks(0.25, 0.05));
    CHECK(!blocks(0.1, 0.16));
    CHECK(!ambiguous);
    CHECK(blocks(0.1, 0.2));
    CHECK(!ambiguous);
    (void)blocks(0.1, render::ContactShadowGrazingSine);
    CHECK(ambiguous);
}

// 시작 픽셀 바로 옆의 한 픽셀은 솟아 있어도 가리지 않고, 두 픽셀 떨어지면 가린다. 대각선 이웃도
// 바로 옆이다.
TEST(ContactShadows_ReferenceIgnoresTheNeighborTexel) {
    constexpr int32 Receiver = 5;
    constexpr double SlabZ = 0.2;
    constexpr double LightSine = 0.2;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    bool ambiguous = false;
    CHECK(!SlabBlocks(data, Receiver, Receiver + 1, Receiver + 1, SlabZ, LightSine, ambiguous));
    CHECK(SlabBlocks(data, Receiver, Receiver + 2, Receiver + 2, SlabZ, LightSine, ambiguous));

    ContactTestInputs square(allocator, ContactTestWidth);
    render::ContactShadowLight light = ShadowedLight();
    light.direction = Vec3d(1.0, -1.0, 0.3).TryNormalize().Value();
    const auto blocks = [&](int32 distance) noexcept {
        for (int32 y = 0; y < ContactTestWidth; ++y) {
            for (int32 x = 0; x < ContactTestWidth; ++x) {
                const bool raised = x == Receiver + distance && y == Receiver + distance;
                square.deviceZ[y * ContactTestWidth + x] =
                    ContactTestFloorZ + (raised ? static_cast<float>(SlabZ) : 0.0f);
            }
        }

        render::ContactShadowReferenceInputs inputs = square.Inputs();
        bool blocked = false;
        for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
            inputs.frameIndexMod8 = frame;
            CHECK(render::ComputeContactShadowReference(light, inputs, square.occlusion.View(),
                                                        square.ambiguous.View()));
            blocked = blocked || square.occlusion[Receiver * ContactTestWidth + Receiver] > 0.0f;
        }

        return blocked;
    };
    CHECK(!blocks(1));
    CHECK(blocks(2));
}

// 꺾인 각도가 20도의 바로 위와 아래면 결과가 분명하고, 20도면 GPU와 갈릴 수 있다고 표시한다.
TEST(ContactShadows_ReferenceMarksTheJoinedLimit) {
    constexpr int32 Receiver = 5;
    constexpr double DegreesToRadians = 3.14159265358979323846 / 180.0;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    const auto run = [&](double foldDegrees, double lightShare) noexcept {
        const double slope = math::Tan(foldDegrees * DegreesToRadians) * ContactTestPixel;
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            data.deviceZ[x] = CreasedPlaneZ(x, Receiver + 1.0, 0.0, slope);
        }

        render::ContactShadowLight light = ShadowedLight();
        light.direction = SlantedLight(slope * lightShare, ContactTestPixel);
        CHECK(data.Run(light));
        return data.occlusion[Receiver] > 0.0f;
    };
    // 빛이 시작 면에서 12도쯤 뜨면 한도가 20도이고, 6도쯤 떠서 스치면 30도다.
    constexpr double UsualShare = 0.6;
    constexpr double GrazingShare = 0.2;
    CHECK(!run(19.0, UsualShare));
    CHECK(data.ambiguous[Receiver] == 0);
    (void)run(20.0, UsualShare);
    CHECK(data.ambiguous[Receiver] != 0);
    CHECK(run(21.0, UsualShare));
    CHECK(data.ambiguous[Receiver] == 0);
    CHECK(!run(29.0, GrazingShare));
    CHECK(data.ambiguous[Receiver] == 0);
    (void)run(30.0, GrazingShare);
    CHECK(data.ambiguous[Receiver] != 0);
    CHECK(run(31.0, GrazingShare));
    CHECK(data.ambiguous[Receiver] == 0);
}

// 45도 깊이는 투영에서 구한다. 먼 면이 가까운 원근(near 10, far 100)에서 device Z 0.05인 바닥의
// 45도 깊이는 픽셀마다 약 0.020이라 두 픽셀 앞은 0.040이다. 먼 면을 빼고 구하면 0.012라 0.035 솟은
// 곳도 가림이 된다.
TEST(ContactShadows_ReferenceDiagonalDepthFollowsTheProjection) {
    constexpr double NearPlane = 10.0;
    constexpr double FarPlane = 100.0;
    constexpr float FloorZ = 0.05f;
    constexpr int32 Receiver = 4;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    Mat4d projection = Mat4d::Identity();
    projection.At(2, 2) = -NearPlane / (FarPlane - NearPlane);
    projection.At(2, 3) = 1.0;
    projection.At(3, 2) = NearPlane * FarPlane / (FarPlane - NearPlane);
    projection.At(3, 3) = 0.0;
    Mat4d inverse = Mat4d::Identity();
    inverse.At(2, 2) = 0.0;
    inverse.At(2, 3) = 1.0 / projection.At(3, 2);
    inverse.At(3, 2) = 1.0;
    inverse.At(3, 3) = -projection.At(2, 2) / projection.At(3, 2);
    const auto worldAt = [&](double pixel, double deviceZ) noexcept {
        const double depth = projection.At(3, 2) / (deviceZ - projection.At(2, 2));
        return Vec3d((pixel / ContactTestWidth * 2.0 - 1.0) * depth, 0.0, depth);
    };
    const Vec3d start = worldAt(Receiver + 0.5, FloorZ);
    render::ContactShadowLight light = ShadowedLight();
    // 광선은 화면에서 여덟 픽셀쯤 가고 바닥보다 조금 뒤로 들어간다.
    light.direction = (worldAt(Receiver + 8.5, 0.045) - start).TryNormalize().Value();
    light.length = -140.0f;
    const auto blocks = [&](float rise) noexcept {
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            data.deviceZ[x] = x > Receiver ? FloorZ + rise : FloorZ;
        }

        render::ContactShadowReferenceInputs inputs = data.Inputs();
        inputs.translatedWorldToClip = projection;
        inputs.viewToClip = projection;
        inputs.clipToView = inverse;
        inputs.clipToTranslatedWorld = inverse;
        bool blocked = false;
        for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
            inputs.frameIndexMod8 = frame;
            CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                        data.ambiguous.View()));
            blocked = blocked || data.occlusion[Receiver] > 0.0f;
        }

        return blocked;
    };
    CHECK(!blocks(0.035f));
    CHECK(blocks(0.05f));

    // 바닥과 나란한 광선은 들어가지 않으므로 낮게 솟은 곳에도 가려진다.
    light.direction = Vec3d(1.0, 0.0, 0.0);
    CHECK(blocks(0.035f));
}

// 맞은 면의 깊이는 두 축의 변화를 함께 더한다. 가로로 기울고 세로로 골짜기가 있는 면은 대각선으로
// 가는 광선을 가리지 않고, 그 위로 솟은 네 픽셀은 앞 픽셀을 가린다. 광선이 버퍼의 어느 쪽으로 가든
// 같다.
TEST(ContactShadows_ReferenceMovesTheHitDepthAlongBothAxes) {
    constexpr double AcrossSlope = 0.02;
    constexpr double FirstSlope = 0.01;
    constexpr double SecondSlope = 0.08;
    constexpr double LightRise = 0.105;
    constexpr float RiseZ = 0.1f;
    constexpr int32 RaisedFirst = 10;
    SystemAllocator allocator;
    ContactTestInputs data(allocator, ContactTestWidth);
    for (const bool mirrorX : {false, true}) {
        for (const bool mirrorY : {false, true}) {
            const auto at = [&](int32 x, int32 y) noexcept {
                return (mirrorY ? ContactTestWidth - 1 - y : y) * ContactTestWidth +
                       (mirrorX ? ContactTestWidth - 1 - x : x);
            };
            render::ContactShadowLight light = ShadowedLight();
            // 버퍼의 다음 행은 ndc y가 작은 쪽이다.
            light.direction = Vec3d(mirrorX ? -ContactTestPixel : ContactTestPixel,
                                    mirrorY ? ContactTestPixel : -ContactTestPixel, LightRise)
                                  .TryNormalize()
                                  .Value();
            render::ContactShadowReferenceInputs inputs = data.Inputs();
            bool blocked[ContactTestWidth] = {};
            for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
                inputs.frameIndexMod8 = frame;
                for (int32 y = 0; y < ContactTestWidth; ++y) {
                    for (int32 x = 0; x < ContactTestWidth; ++x) {
                        data.deviceZ[at(x, y)] =
                            CreasedPlaneZ(y, 7.3, FirstSlope, SecondSlope) +
                            static_cast<float>(AcrossSlope * static_cast<double>(x));
                    }
                }

                CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                            data.ambiguous.View()));
                for (const float value : data.occlusion) {
                    CHECK(value == 0.0f);
                }

                for (int32 y = RaisedFirst; y < RaisedFirst + 2; ++y) {
                    for (int32 x = RaisedFirst; x < RaisedFirst + 2; ++x) {
                        data.deviceZ[at(x, y)] += RiseZ;
                    }
                }

                CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                            data.ambiguous.View()));
                for (int32 x = 0; x < ContactTestWidth; ++x) {
                    blocked[x] = blocked[x] || data.occlusion[at(x, x)] > 0.0f;
                }
            }

            CHECK(blocked[RaisedFirst - 1]);
            CHECK(blocked[RaisedFirst - 2]);
            CHECK(!blocked[0]);
        }
    }
}

// 시작 면 뒤로 들어가는 광선이 대각선으로 가면 필요한 높이는 두 축의 길이로 커진다. 45도가 픽셀마다
// 0.125이므로 대각선 두 픽셀은 약 0.354다. 0.3 솟은 곳은 가리지 않고 0.4 솟은 곳은 가린다.
TEST(ContactShadows_ReferenceEnteringRiseUsesTheDiagonalDistance) {
    constexpr int32 Receiver = 5;
    SystemAllocator allocator;
    ContactTestInputs data(allocator, ContactTestWidth);
    render::ContactShadowLight light = ShadowedLight();
    light.direction = Vec3d(ContactTestPixel, -ContactTestPixel, -0.01).TryNormalize().Value();
    light.length = -0.9f;
    const auto blocks = [&](float rise) noexcept {
        for (int32 y = 0; y < ContactTestWidth; ++y) {
            for (int32 x = 0; x < ContactTestWidth; ++x) {
                const bool raised = x > Receiver + 1 && y > Receiver + 1;
                data.deviceZ[y * ContactTestWidth + x] =
                    raised ? ContactTestFloorZ + rise : ContactTestFloorZ;
            }
        }

        render::ContactShadowReferenceInputs inputs = data.Inputs();
        bool blocked = false;
        for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
            inputs.frameIndexMod8 = frame;
            CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                        data.ambiguous.View()));
            blocked = blocked || data.occlusion[Receiver * ContactTestWidth + Receiver] > 0.0f;
        }

        return blocked;
    };
    CHECK(!blocks(0.3f));
    CHECK(blocks(0.4f));
}

// 양옆보다 모두 앞에 있는 한 픽셀 폭의 물체는 광선이 픽셀의 어디를 지나든 중심의 깊이로 가린다.
// step 하나가 한 픽셀이라 모든 프레임에서 물체를 한 번 지난다.
TEST(ContactShadows_ReferenceKeepsTheDepthOfAOnePixelOccluder) {
    constexpr int32 Receiver = 5;
    constexpr double LightRise = 0.03;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    for (int32 x = 0; x < ContactTestWidth; ++x) {
        data.deviceZ[x] = ContactTestFloorZ;
    }

    data.deviceZ[Receiver + 3] = ContactTestFloorZ + 0.12f;
    render::ContactShadowLight light = ShadowedLight();
    light.direction = SlantedLight(LightRise, ContactTestPixel);
    light.length = static_cast<float>(-static_cast<double>(render::ContactShadowSteps) *
                                      Vec3d(ContactTestPixel, 0.0, LightRise).Length());
    render::ContactShadowReferenceInputs inputs = data.Inputs();
    for (uint32 frame = 0; frame < render::ContactShadowSteps; ++frame) {
        inputs.frameIndexMod8 = frame;
        CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                    data.ambiguous.View()));
        CHECK(Near(data.occlusion[Receiver], 0.8));
    }
}

// GPU의 float와 갈릴 수 있는 판정만 표시한다: 광선이 시작 면과 나란해 규칙이 갈리는 곳, 광선이 맞은
// 면 위를 그대로 지나는 곳, 비교 허용이 float 한 칸에 가까운 짧은 광선이다.
TEST(ContactShadows_ReferenceMarksAmbiguousDecisions) {
    constexpr int32 Receiver = 5;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    render::ContactShadowLight light = ShadowedLight();
    const auto expect = [&](const render::ContactShadowReferenceInputs& inputs, double rise,
                            bool blocked, bool ambiguous) noexcept {
        light.direction = SlantedLight(rise, ContactTestPixel);
        CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                    data.ambiguous.View()));
        CHECK((data.occlusion[Receiver] > 0.0f) == blocked);
        CHECK((data.ambiguous[Receiver] != 0) == ambiguous);
    };
    // 바닥에서 0.32(시작점에서 약 33도) 솟은 픽셀: 뜨는 광선은 가리고 들어가는 광선은 45도 규칙으로
    // 가리지 않는다.
    for (int32 x = ContactTestOccluderFirst; x <= ContactTestOccluderLast; ++x) {
        data.deviceZ[x] = ContactTestFloorZ + 0.32f;
    }

    render::ContactShadowReferenceInputs inputs = data.Inputs();
    expect(inputs, 0.0, true, true);
    expect(inputs, 0.002, true, false);
    expect(inputs, -0.002, false, false);

    const auto fillRamp = [&](double slope) noexcept {
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            const double along = x > Receiver ? static_cast<double>(x - Receiver) : 0.0;
            data.deviceZ[x] = static_cast<float>(0.5 + slope * along);
        }
    };
    fillRamp(0.06);
    light.direction = SlantedLight(0.06, ContactTestPixel);
    CHECK(data.Run(light));
    CHECK(data.ambiguous[Receiver] != 0);
    expect(inputs, 0.061, false, false);
    expect(inputs, 0.058, true, false);

    // device Z가 world 깊이의 1/10000인 직교 view다. 광선은 면보다 float 몇 칸만 뒤에 있다.
    constexpr double DepthScale = 1.0e-4;
    inputs.translatedWorldToClip.At(2, 2) = DepthScale;
    inputs.viewToClip.At(2, 2) = DepthScale;
    inputs.clipToView.At(2, 2) = 1.0 / DepthScale;
    inputs.clipToTranslatedWorld.At(2, 2) = 1.0 / DepthScale;
    fillRamp(6.0e-6);
    expect(inputs, 5.8e-6 / DepthScale, true, true);
}

// 한 픽셀 폭인 물체(양옆이 모두 먼 배경)도 옆의 가림을 받는다. 배경의 깊이가 왼쪽과 오른쪽 가운데
// 어느 쪽이 가까워도 같다.
TEST(ContactShadows_ReferenceShadowsAOnePixelReceiver) {
    constexpr int32 Receiver = 5;
    constexpr int32 Occluder = 8;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    const render::ContactShadowLight light = ShadowedLight();
    for (const float left : {0.11f, 0.1f, 0.09f}) {
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            data.deviceZ[x] = x < Receiver ? left : 0.1f;
        }

        data.deviceZ[Receiver] = 0.5f;
        data.deviceZ[Occluder] = 0.7f;
        CHECK(data.Run(light));
        CHECK(Near(data.occlusion[Receiver], 0.8));
    }
}

// 빛이 뚫고 지나는 모델은 광선이 면 뒤로 들어갈 때 자기 몸에 맞는다(투과가 줄어든다). 구운 그림자만
// 있는 광원의 Hair 묵시 추적도 같다. 뚫지 않는 모델은 자기를 가리지 않고, 뚫는 모델도 광선이 면
// 위로 뜨면 밝다.
TEST(ContactShadows_ReferenceTransmissionHitsItsOwnBody) {
    constexpr int32 Middle = 8;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    FillSlantedPlane(data);
    const auto occlusionOf = [&](ShadingModel model, double rise, bool dynamicShadows) noexcept {
        for (int32 x = 0; x < ContactTestWidth; ++x) {
            data.surfaces[x].shadingModel = static_cast<uint32>(model);
            data.surfaces[x].opacity = 0.5;
        }

        render::ContactShadowLight light = ShadowedLight();
        light.direction = SlantedLight(rise, ContactTestPixel);
        light.castsDynamicShadows = dynamicShadows;
        CHECK(data.Run(light));
        return data.occlusion[Middle];
    };
    const ShadingModel models[] = {ShadingModel::Hair, ShadingModel::Subsurface,
                                   ShadingModel::SubsurfaceProfile, ShadingModel::TwoSidedFoliage,
                                   ShadingModel::Eye};
    for (const ShadingModel model : models) {
        CHECK(occlusionOf(model, EnteringRise, true) > 0.0f);
        CHECK(occlusionOf(model, GrazingRise, true) == 0.0f);
    }

    CHECK(occlusionOf(ShadingModel::Hair, EnteringRise, false) > 0.0f);
    CHECK(occlusionOf(ShadingModel::DefaultLit, EnteringRise, true) == 0.0f);
}

// 반투명 표면은 깊이 버퍼에 없으므로 바로 뒤의 불투명 면에도 가려진다. 불투명 면의 평면으로 거르면
// 가림이 사라진다.
TEST(ContactShadows_ReferenceMaterialRuleHitsTheSurfaceBehind) {
    constexpr int32 Middle = 8;
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    FillSlantedPlane(data);
    Array<Vec3d> positions(allocator);
    REQUIRE(positions.TryResize(ContactTestWidth));
    for (int32 x = 0; x < ContactTestWidth; ++x) {
        positions[x] = Vec3d((x + 0.5) / ContactTestWidth * 2.0 - 1.0, 0.0,
                             static_cast<double>(SlantedPlaneZ(x)) + 0.01);
    }

    render::ContactShadowLight light = ShadowedLight();
    light.direction = SlantedLight(EnteringRise, ContactTestPixel);
    render::ContactShadowReferenceInputs inputs = data.Inputs();
    inputs.positions = positions.View();
    inputs.materialRule = true;
    CHECK(render::ComputeContactShadowReference(light, inputs, data.occlusion.View(),
                                                data.ambiguous.View()));
    CHECK(Near(data.occlusion[Middle], 0.8));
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
// 배율(직교 1)로 추적하고, 위치는 호출자가 준 표면이다(가림 픽셀 앞 0.68 — 바닥 깊이 0.5와 달라
// 시작 깊이 표본은 바닥, 위치가 깊이 0인 픽셀 위에 있어도 평가한다). 규칙이 없으면 그림자 없는
// 광원은 0이다.
TEST(ContactShadows_ReferenceMaterialRule) {
    SystemAllocator allocator;
    ContactTestInputs data(allocator);
    Array<Vec3d> positions(allocator);
    REQUIRE(positions.TryResize(ContactTestWidth));
    for (int32 x = 0; x < ContactTestWidth; ++x) {
        positions[x] = Vec3d((x + 0.5) / ContactTestWidth * 2.0 - 1.0, 0.0, 0.68);
    }

    data.deviceZ[7] = 0.0f;
    render::ContactShadowLight light = ShadowedLight();
    light.eligible = false;
    light.castsShadows = false;
    light.castsDynamicShadows = false;
    light.length = 0.0f;
    light.direction = Vec3d(1.0, 0.0, 0.0);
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
