#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/Nodes/Constants/TimeProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/TimeProperties.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.generated.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.h>
#include <TestSupport/NFailAllocator.h>

#include "../Private/Generation/PixelShapeQueries.h"
#include "MaterialGraphFixture.h"

// 화소의 모양이 시간이나 카메라에 따라 달라지는지 찾는 시험이다(Docs/Design/VirtualShadows
// 9.7절): 문맥 값마다의 나눔, 그래프에서 닿는 길(정점 보간, 그림자 스위치, Custom), 블렌드와의
// 관계, 할당 실패를 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_pixel_shape_tests_file {

using namespace material_graph_fixture;

namespace {

// 여러 프레임 동안 그린 것을 그대로 두어도 되는 문맥 값이다. 물체에 딸린 값, 잡음과 화면 위치,
// 그림자를 드리우지 않는 영역(구름, decal)의 값, 입자의 값(입자를 그리는 물체는 늘 다시 그린다),
// pass와 렌더 경로의 조건이다.
constexpr StringView SteadyContextValues[] = {"DecalColor",
                                              "DecalLifetimeOpacity",
                                              "FontSignedDistanceData",
                                              "IsFirstPerson",
                                              "LightmapUvs",
                                              "MeshPaintTextureCoordinateIndex",
                                              "MeshPaintTextureDescriptor",
                                              "ObjectBounds",
                                              "ObjectOrientation",
                                              "ObjectRadius",
                                              "ParticleColor",
                                              "ParticleDirection",
                                              "ParticleMacroUv",
                                              "ParticleMotionBlurFade",
                                              "ParticlePositionAbsolute",
                                              "ParticlePositionTranslated",
                                              "ParticleRadius",
                                              "ParticleRelativeTime",
                                              "ParticleRandom",
                                              "ParticleSpeed",
                                              "ParticleSize",
                                              "ParticleSpriteRotation",
                                              "ParticleSubUvCoords0",
                                              "ParticleSubUvCoords1",
                                              "ParticleSubUvLerp",
                                              "PixelPosition",
                                              "PrecomputedAoMask",
                                              "PreSkinnedPosition",
                                              "PreSkinnedNormal",
                                              "ScalarBlueNoise",
                                              "DecalMipmapLevel",
                                              "TwoSidedSign",
                                              "VertexColor",
                                              "VertexNormal",
                                              "VertexTangent",
                                              "ViewportUv",
                                              "PerInstanceCustomData",
                                              "PerInstanceCustomData3Vector",
                                              "PerInstanceFadeAmount",
                                              "PerInstanceRandom",
                                              "CloudSampleAltitude",
                                              "CloudSampleAltitudeInLayer",
                                              "CloudSampleNormAltitudeInLayer",
                                              "CloudSampleShadowSampleDistance",
                                              "VolumeSampleConservativeDensity",
                                              "CloudEmptySpaceSkippingSphereCenterWorldPosition",
                                              "CloudEmptySpaceSkippingSphereRadius",
                                              "LightBakePass",
                                              "MeshPaintTextureValid",
                                              "VirtualizedGeometryPass",
                                              "ReflectionCapturePass",
                                              "ShadowPass",
                                              "InstanceLocalBoundsHalf",
                                              "InstanceLocalBoundsFull",
                                              "InstanceLocalBoundsMin",
                                              "InstanceLocalBoundsMax",
                                              "ObjectLocalBoundsHalf",
                                              "ObjectLocalBoundsFull",
                                              "ObjectLocalBoundsMin",
                                              "ObjectLocalBoundsMax",
                                              "PreSkinnedLocalBoundsHalf",
                                              "PreSkinnedLocalBoundsFull",
                                              "PreSkinnedLocalBoundsMin",
                                              "PreSkinnedLocalBoundsMax",
                                              "InstanceToWorld",
                                              "InstanceToWorldDouble",
                                              "LocalToWorldDouble",
                                              "GetParticleToWorld",
                                              "WorldToInstance",
                                              "WorldToInstanceDouble",
                                              "WorldToLocal",
                                              "WorldToLocalDouble",
                                              "GetWorldToParticle",
                                              "ParticleToWorld",
                                              "TangentToWorld",
                                              "WorldToParticle",
                                              "ViewSize",
                                              "SceneTexelSize",
                                              "TexCoord",
                                              "WorldPosition",
                                              "WorldPositionNoShaderOffsets",
                                              "LocalPosition",
                                              "PixelNormal",
                                              "ScreenPosition",
                                              "SvPosition",
                                              "StateFrameIndexMod8",
                                              "ObjectPosition",
                                              "ActorPosition",
                                              "LocalPositionNoShaderOffsets",
                                              "PrimitivePosition",
                                              "PrimitivePositionNoShaderOffsets",
                                              "UnMirrored",
                                              "TemporalSampleCount",
                                              "TemporalSampleIndex",
                                              "TemporalSampleOffset",
                                              "RuntimeVirtualTextureOutputLevel",
                                              "RuntimeVirtualTextureOutputDerivative",
                                              "RuntimeVirtualTextureMaxLevel",
                                              "TransformTangentVectorToWorld",
                                              "TransformTangentNormalToWorld",
                                              "TransformWorldVectorToTangent",
                                              "TransformLocalPositionToWorld",
                                              "TransformLocalVectorToWorld",
                                              "TransformTranslatedWorldVectorToLocal",
                                              "TransformTranslatedWorldPositionToParticle",
                                              "TransformTranslatedWorldVectorToParticle",
                                              "TransformTranslatedWorldVectorToInstance",
                                              "TransformWorldPositionToLocal",
                                              "TransformWorldVectorToLocal",
                                              "TransformWorldPositionToParticle",
                                              "TransformWorldVectorToParticle",
                                              "TransformWorldPositionToInstance",
                                              "TransformWorldVectorToInstance",
                                              "TransformParticlePositionToWorld",
                                              "TransformParticleVectorToWorld",
                                              "TransformParticlePositionToTranslatedWorld",
                                              "TransformParticleVectorToTranslatedWorld",
                                              "TransformInstancePositionToWorld",
                                              "TransformInstanceVectorToWorld",
                                              "TransformInstanceVectorToTranslatedWorld",
                                              "RenderPathDeferred",
                                              "RenderPathForwardPlus",
                                              "CapabilityTierSm5",
                                              "CapabilityTierSm6",
                                              "GlobalIlluminationPass",
                                              "RayTracingPass",
                                              "PathTracingPass",
                                              "PathTracingShadowRay",
                                              "PathTracingIndirectDiffuseRay",
                                              "PathTracingIndirectSpecularRay",
                                              "PathTracingIndirectVolumeRay",
                                              "DecalDerivativeX",
                                              "DecalDerivativeY",
                                              "DynamicParameter",
                                              "SpecularProfileReflectance",
                                              "HairUv",
                                              "HairDimensions",
                                              "HairSeed",
                                              "HairTangent",
                                              "HairRootUv",
                                              "HairBaseColor",
                                              "HairRoughness",
                                              "HairDepth",
                                              "HairCoverage",
                                              "HairAuxilaryData",
                                              "HairAtlasUvs",
                                              "HairGroupIndex",
                                              "HairAo",
                                              "HairClumpId",
                                              "RuntimeVirtualTextureCustomData",
                                              "CustomPrimitiveData1",
                                              "CustomPrimitiveData4",
                                              "MaterialTextureMipBias",
                                              "MaterialTextureDerivativeMultiply",
                                              "ScreenAlignedUv",
                                              "ScreenUvFromOffsetFraction",
                                              "BufferUvFromViewportUv",
                                              "SceneTextureDefaultUv",
                                              "SceneTextureUvFromViewportUv",
                                              "SceneTextureClampUv",
                                              "SceneTextureViewSize",
                                              "DBufferUvFromViewportUv",
                                              "PathTracingBufferDefaultUv"};

struct ShapeCase {
    StringView node;
    StringView output;
    bool changes;
};

// 그래프를 번역해 특성을 구한다. 실패하면 changes를 바꾸지 않고 거짓이다.
bool ReadShape(GraphFixture& fixture, BlendMode blend, bool& changes) noexcept {
    const MaterialTraitsDesc desc = Traits(blend);
    MaterialTranslation out(fixture.env.allocator);
    MaterialShaderTraits traits(fixture.env.allocator);
    if (!fixture.ready || !Translate(fixture, desc, out) || !out.succeeded ||
        !MakeMaterialShaderTraits(out, desc, MaterialQualityLevel::None, traits)) {
        return false;
    }

    changes = traits.animatesPixelShape;
    return true;
}

Guid AddTime(GraphFixture& fixture) noexcept {
    return fixture.Add("Material.Time", fixture.env.Save(TimeProperties{}));
}

} // namespace

// 테이블의 모든 문맥 값이 어느 한쪽에 있다. 문맥 값을 더하면 어느 쪽인지 정해야 한다.
TEST(MaterialPixelShape_EveryContextValueIsDecided) {
    usize changing = 0;
    for (const MaterialContextValue& value : MaterialContextValues()) {
        usize steady = 0;
        for (const StringView name : SteadyContextValues) {
            steady += name == value.name ? 1u : 0u;
        }

        const bool changes = material::detail::IsChangingContextValue(value.name);
        changing += changes ? 1u : 0u;
        CHECK(steady == (changes ? 0u : 1u));
    }

    // 테이블에 없는 이름이 남지 않는다.
    CHECK(changing + sizeof(SteadyContextValues) / sizeof(SteadyContextValues[0]) ==
          MaterialContextValues().Size());
    CHECK(!material::detail::IsChangingContextValue("NoSuchValue"));
}

// 노드 하나를 opacity mask에 이은 것이다.
TEST(MaterialPixelShape_NodesInTheMask) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const ShapeCase cases[] = {{"Material.Time", "Result", true},
                               {"Material.PixelDepth", "Result", true},
                               {"Material.CameraVector", "Result", true},
                               {"Material.CameraPosition", "Result", true},
                               {"Material.ScalarBlueNoise", "Result", false},
                               {"Material.PerInstanceRandom", "Result", false},
                               {"Material.WorldPosition", "XYZ", false},
                               {"Material.VertexNormal", "Result", false}};
    for (const ShapeCase& item : cases) {
        GraphFixture fixture(env);
        // 벡터는 길이로 스칼라가 된다.
        const Guid node = fixture.Add(item.node);
        const Guid length = fixture.Add("Material.Length");
        fixture.Connect(node, item.output, length, "Input");
        fixture.Connect(length, "Result", OutputNodeId, "OpacityMask");
        bool changes = !item.changes;
        REQUIRE(ReadShape(fixture, BlendMode::Masked, changes));
        CHECK(changes == item.changes);
        // 불투명은 mask를 읽지 않는다.
        changes = true;
        REQUIRE(ReadShape(fixture, BlendMode::Opaque, changes));
        CHECK(!changes);
    }
}

// 모양이 아닌 결과에 이은 시간은 세지 않는다. pixel depth offset은 블렌드와 상관없이 센다.
TEST(MaterialPixelShape_OnlyTheShapeCounts) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    bool changes = true;
    GraphFixture glow(env);
    glow.Connect(AddTime(glow), "Result", OutputNodeId, "AmbientOcclusion");
    glow.Connect(AddVarying(glow, 0.5f), "Result", OutputNodeId, "OpacityMask");
    REQUIRE(ReadShape(glow, BlendMode::Masked, changes));
    CHECK(!changes);

    GraphFixture depth(env);
    depth.Connect(AddTime(depth), "Result", OutputNodeId, "PixelDepthOffset");
    REQUIRE(ReadShape(depth, BlendMode::Opaque, changes));
    CHECK(changes);
    changes = false;
    REQUIRE(ReadShape(depth, BlendMode::Masked, changes));
    CHECK(changes);

    // 아무것도 잇지 않은 Masked다.
    GraphFixture plain(env);
    REQUIRE(ReadShape(plain, BlendMode::Masked, changes));
    CHECK(!changes);
}

// 정점에서 구해 보간한 값도 따라간다.
TEST(MaterialPixelShape_FollowsInterpolatedValues) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (uint32 pass = 0; pass < 2; ++pass) {
        const bool timed = pass == 0;
        GraphFixture fixture(env);
        const Guid source = timed ? AddTime(fixture) : AddVarying(fixture, 0.5f);
        const Guid interpolator = fixture.Add("Material.VertexInterpolator");
        fixture.Connect(source, "Result", interpolator, "Input");
        fixture.Connect(interpolator, "PS", OutputNodeId, "OpacityMask");
        bool changes = !timed;
        REQUIRE(ReadShape(fixture, BlendMode::Masked, changes));
        CHECK(changes == timed);
    }
}

// 그림자 스위치의 그림자 쪽만 본다. 화면에서만 움직이는 mask는 그림자를 다시 그리지 않는다.
TEST(MaterialPixelShape_ShadowSwitchChoosesTheSide) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const StringView timedPins[] = {"Default", "Shadow"};
    const StringView stillPins[] = {"Shadow", "Default"};
    for (uint32 pass = 0; pass < 2; ++pass) {
        GraphFixture fixture(env);
        const Guid choice = fixture.Add("Material.ShadowPassSwitch");
        fixture.Connect(AddTime(fixture), "Result", choice, timedPins[pass]);
        fixture.Connect(AddVarying(fixture, 0.5f), "Result", choice, stillPins[pass]);
        fixture.Connect(choice, "Result", OutputNodeId, "OpacityMask");
        bool changes = pass == 0;
        REQUIRE(ReadShape(fixture, BlendMode::Masked, changes));
        CHECK(changes == (pass == 1));
    }

    // 다른 스위치는 어느 쪽이 쓰이는지 모르므로 둘 다 본다.
    const StringView replacements[] = {"Default", "DynamicIndirect"};
    for (const StringView pin : replacements) {
        GraphFixture fixture(env);
        const Guid choice = fixture.Add("Material.GlobalIlluminationPassSwitch");
        const StringView other = pin == replacements[0] ? replacements[1] : replacements[0];
        fixture.Connect(AddTime(fixture), "Result", choice, pin);
        fixture.Connect(AddVarying(fixture, 0.5f), "Result", choice, other);
        fixture.Connect(choice, "Result", OutputNodeId, "OpacityMask");
        bool changes = false;
        REQUIRE(ReadShape(fixture, BlendMode::Masked, changes));
        CHECK(changes);
    }
}

// Custom HLSL은 무엇을 읽는지 모르므로 달라지는 것으로 본다. 그림자 스위치로 빼낼 수 있다.
TEST(MaterialPixelShape_CustomCodeIsUnknown) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    CustomHlslProperties properties(env.allocator);
    REQUIRE(properties.description.TryAssign("Custom"));
    REQUIRE(properties.code.TryAssign("return 0.5;"));
    properties.outputType = CustomOutputType::Float1;
    for (uint32 pass = 0; pass < 2; ++pass) {
        const bool switched = pass == 1;
        GraphFixture fixture(env);
        const Guid custom = fixture.Add("Material.CustomHlsl", env.Save(properties));
        if (switched) {
            const Guid choice = fixture.Add("Material.ShadowPassSwitch");
            fixture.Connect(custom, "Result", choice, "Default");
            fixture.Connect(AddVarying(fixture, 0.5f), "Result", choice, "Shadow");
            fixture.Connect(choice, "Result", OutputNodeId, "OpacityMask");
        } else {
            fixture.Connect(custom, "Result", OutputNodeId, "OpacityMask");
        }

        bool changes = switched;
        REQUIRE(ReadShape(fixture, BlendMode::Masked, changes));
        CHECK(changes != switched);
    }
}

// 할당하지 못하면 답 대신 실패한다. 이어서 블렌드를 바꿔 넘긴 특성을 본다.
TEST(MaterialPixelShape_FailedAllocation) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    fixture.Connect(AddTime(fixture), "Result", OutputNodeId, "OpacityMask");
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(BlendMode::Masked), out));
    REQUIRE(out.succeeded);
    test::NFailAllocator failing(env.allocator);
    failing.FailOnAttempt(1);
    CHECK(!material::detail::PixelShapeChanges(out.module, true, failing));
    failing.DisableFailure();
    auto changes = material::detail::PixelShapeChanges(out.module, true, failing);
    REQUIRE(changes);
    CHECK(changes.Value());

    // 특성은 번역이 아니라 넘긴 블렌드를 따른다. 불투명이면 번역에 mask가 남아 있어도 보지 않는다.
    MaterialShaderTraits traits(env.allocator);
    REQUIRE(MakeMaterialShaderTraits(out, Traits(BlendMode::Masked), MaterialQualityLevel::None,
                                     traits));
    CHECK(traits.animatesPixelShape);
    REQUIRE(MakeMaterialShaderTraits(out, Traits(BlendMode::Opaque), MaterialQualityLevel::None,
                                     traits));
    CHECK(!traits.animatesPixelShape);
}

} // namespace material_pixel_shape_tests_file
