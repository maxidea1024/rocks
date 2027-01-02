// 광선 규칙 시험(Docs/Design/Ignis 6.6·8.1.1·14.10.8·14.10.13절): 후보 거르기 전 조합, 반투명 층의
// 순서·겹침·초과, 표면 평가(뒷면·반사율 상한·법선 맵)를 본다.
#include "BakeBruteForceQuery.h"
#include "BakeTraceTestScene.h"

#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Estimate/BakeRayOffset.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_ray_rule_tests_file {

namespace {

constexpr float Slack = 1.0e-3f;

bool Near(const Vec3& actual, const Vec3& expected) noexcept {
    return (actual - expected).Length() <= Slack;
}

// 원점에서 아래로 쏘는 광선이다.
BakeRay DownRay(float maxDistance) noexcept {
    return BakeRay{
        .origin = Vec3(1.0f, 2.0f, 0.0f), .direction = -Vec3::UnitZ(), .maxDistance = maxDistance};
}

// 높이 z에 앞면이 위(isUp)나 아래인 사각형을 놓는다.
uint32 AddLevel(BakeTraceTestScene& scene, float z, uint32 material, bool isUp = true,
                uint32 flags = BakeTraceTestScene::DefaultFlags) noexcept {
    const Vec3 u = Vec3::UnitX() * 50.0f;
    const Vec3 v = Vec3::UnitY() * 50.0f;
    return scene.AddQuad(Vec3(0.0f, 0.0f, z), isUp ? u : v, isUp ? v : u, material, flags);
}

constexpr BakeBlendMode BlendModes[] = {
    BakeBlendMode::Opaque,       BakeBlendMode::Masked,
    BakeBlendMode::Translucent,  BakeBlendMode::Additive,
    BakeBlendMode::Modulate,     BakeBlendMode::AlphaComposite,
    BakeBlendMode::AlphaHoldout, BakeBlendMode::TranslucentColoredTransmittance};

// 6.6절 테이블을 표면만으로 다시 적은 것이다(인스턴스 플래그와 뒷면은 따로 본다).
BakeRayAction ExpectedAction(const BakeTestMaterial& material, BakeRayKind kind) noexcept {
    const bool isCut = material.opacity < material.opacityClip;
    switch (material.blendMode) {
    case BakeBlendMode::Opaque:
        return BakeRayAction::Block;
    case BakeBlendMode::Masked:
        return isCut ? BakeRayAction::Pass : BakeRayAction::Block;
    default:
        if (kind == BakeRayKind::DirectShadow && material.castShadowAsMasked) {
            return isCut ? BakeRayAction::Pass : BakeRayAction::Block;
        }

        return BakeRayAction::Transmit;
    }
}

} // namespace

TEST(BakeRayRule_ClassifyCoversEveryCombination) {
    SystemAllocator allocator;
    const BakeInstanceFlags flagBits[] = {BakeInstanceFlags::CastShadow,
                                          BakeInstanceFlags::CastShadowAsTwoSided,
                                          BakeInstanceFlags::ShadowIndirectOnly};
    for (const BakeBlendMode blendMode : BlendModes) {
        // bit 0 twoSided, 1 castShadowAsMasked, 2 opacity가 clip보다 작음, 3 뒷면, 4–6 플래그.
        for (uint32 bits = 0; bits < 128; ++bits) {
            BakeTestMaterial material;
            material.blendMode = blendMode;
            material.twoSided = (bits & 1u) != 0;
            material.castShadowAsMasked = (bits & 2u) != 0;
            material.opacity = (bits & 4u) != 0 ? 0.25f : 0.75f;
            const bool isBack = (bits & 8u) != 0;
            uint32 flags = 0;
            for (uint32 index = 0; index < 3; ++index) {
                flags |= (bits & (16u << index)) != 0 ? BakeInstanceFlagBit(flagBits[index]) : 0u;
            }

            BakeTraceTestScene scene(allocator);
            const uint32 quad =
                AddLevel(scene, -10.0f, scene.AddMaterial(material), !isBack, flags);
            REQUIRE(scene.IsReady());
            auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
            REQUIRE(trace);

            const BakeRayCandidate candidate{10.0f, quad, 0, 0.25f, 0.25f};
            const BakeRay ray = DownRay(100.0f);
            const bool castsShadow = (bits & 16u) != 0;
            const bool isShadowTwoSided = material.twoSided || (bits & 32u) != 0;
            const bool isIndirectOnly = (bits & 64u) != 0;
            const BakeRayAction indirect =
                castsShadow ? ExpectedAction(material, BakeRayKind::Indirect) : BakeRayAction::Pass;
            const BakeRayAction direct =
                castsShadow && !isIndirectOnly && (isBack || isShadowTwoSided)
                    ? ExpectedAction(material, BakeRayKind::DirectShadow)
                    : BakeRayAction::Pass;
            CHECK(trace.Value().Classify(ray, candidate, BakeRayKind::Indirect) == indirect);
            CHECK(trace.Value().Classify(ray, candidate, BakeRayKind::DirectShadow) == direct);
        }
    }
}

// 채널마다 자기 공간에서 읽는다(14.9.11절). 정점 색으로 색조만 바꾸는 잎은 albedo만 정점에 있고,
// 구멍은 재질 공간의 텍스처에 있다.
TEST(BakeRayRule_ChannelsComeFromTheirOwnSpace) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    BakeTestMaterial leaf;
    leaf.blendMode = BakeBlendMode::Masked;
    leaf.twoSided = true;
    const uint32 quad = AddLevel(scene, -10.0f, scene.AddMaterial(leaf));
    REQUIRE(scene.IsReady());

    // U의 왼쪽 절반이 뚫려 있다.
    constexpr uint32 Side = 16;
    BakeScene& data = scene.Scene();
    BakeSurfaceImage& opacity = data.materialSurfaces[0].channels.opacity;
    opacity.size = Side;
    REQUIRE(opacity.values.TryResize(static_cast<usize>(Side) * Side).IsOk());
    for (usize texel = 0; texel < opacity.values.Size(); ++texel) {
        opacity.values[texel] = Float16::FromFloat(texel % Side < Side / 2 ? 0.0f : 1.0f).bits;
    }

    auto added = data.instanceSurfaces.TryEmplaceBack(allocator);
    REQUIRE(added.IsOk());
    BakeInstanceSurface& surface = *added.Value();
    surface.instance = quad;
    surface.sampling = BakeSurfaceSampling::Vertex;
    BakeSurfaceImage& albedo = surface.channels.albedo;
    albedo.size = 4;
    albedo.components = 3;
    REQUIRE(albedo.values.TryResize(12).IsOk());
    data.materialCombos[0].instanceChannels.albedo = true;

    auto trace = BakeTraceScene::TryMake(data, allocator);
    REQUIRE(trace);
    // 삼각형 0의 꼭짓점은 UV (0, 0), (1, 1), (1, 0)이다. U는 두 무게의 합이다.
    const BakeRay ray = DownRay(100.0f);
    const BakeRayCandidate hole{10.0f, quad, 0, 0.1f, 0.1f};
    const BakeRayCandidate solid{10.0f, quad, 0, 0.4f, 0.4f};
    constexpr BakeRayKind Kinds[] = {BakeRayKind::DirectShadow, BakeRayKind::Indirect};
    for (const BakeRayKind kind : Kinds) {
        CHECK(trace.Value().Classify(ray, hole, kind) == BakeRayAction::Pass);
        CHECK(trace.Value().Classify(ray, solid, kind) == BakeRayAction::Block);
    }
}

// 표면을 빌리는 인스턴스는 빌려 준 쪽과 같은 값을 읽는다(14.8.11절).
TEST(BakeRayRule_BorrowedSurfaceReadsTheLender) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    const uint32 material = scene.AddMaterial(BakeTestMaterial{});
    const uint32 lender = AddLevel(scene, -10.0f, material);
    const uint32 borrower = AddLevel(scene, -20.0f, material);
    REQUIRE(scene.IsReady());
    BakeScene& data = scene.Scene();
    data.instances[borrower].mesh = data.instances[lender].mesh;
    data.instances[borrower].surfaceInstance = lender;
    data.materialCombos[0].instanceChannels.albedo = true;
    auto added = data.instanceSurfaces.TryEmplaceBack(allocator);
    REQUIRE(added.IsOk());
    BakeInstanceSurface& surface = *added.Value();
    surface.instance = lender;
    surface.sampling = BakeSurfaceSampling::Vertex;
    BakeSurfaceImage& albedo = surface.channels.albedo;
    albedo.size = 4;
    albedo.components = 3;
    REQUIRE(albedo.values.TryResize(12).IsOk());
    for (uint16& value : albedo.values) {
        value = Float16::FromFloat(0.25f).bits;
    }

    auto trace = BakeTraceScene::TryMake(data, allocator);
    REQUIRE(trace);
    BakeRayHit hit;
    hit.distance = 1.0f;
    hit.triangle = 0;
    hit.weightB = 0.25f;
    hit.weightC = 0.25f;
    for (uint32 instance = 0; instance < 2; ++instance) {
        hit.instance = instance;
        REQUIRE(hit.IsHit());
        CHECK(
            Near(trace.Value().EvaluateHit(hit, -Vec3::UnitZ()).albedo, Vec3(0.25f, 0.25f, 0.25f)));
    }
}

TEST(BakeRayRule_LodFilterSeparatesComponents) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    const uint32 material = scene.AddMaterial(BakeTestMaterial{});
    // 컴포넌트 하나의 LOD 0·1과, 다른 컴포넌트의 LOD 0이다.
    (void)AddLevel(scene, -10.0f, material);
    (void)AddLevel(scene, -20.0f, material);
    (void)AddLevel(scene, -30.0f, material);
    REQUIRE(scene.IsReady());
    scene.Scene().instances[1].key = scene.Scene().instances[0].key;
    scene.Scene().instances[1].lod = 1;
    auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
    REQUIRE(trace);
    CHECK(trace.Value().ComponentOf(0) == trace.Value().ComponentOf(1));
    CHECK(trace.Value().ComponentOf(0) != trace.Value().ComponentOf(2));

    const BakeBruteForceQuery query(trace.Value());
    BakeRay ray = DownRay(100.0f);
    CHECK(query.TraceClosest(ray).instance == 0);
    ray.component = trace.Value().ComponentOf(0);
    CHECK(query.TraceClosest(ray).instance == 0);
    ray.lod = 1;
    CHECK(query.TraceClosest(ray).instance == 1);
    ray.component = trace.Value().ComponentOf(2);
    ray.lod = 0;
    CHECK(query.TraceClosest(ray).instance == 0);
}

TEST(BakeRayRule_LayersApplyFrontToBack) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    BakeTestMaterial red;
    red.blendMode = BakeBlendMode::Translucent;
    red.transmission = Vec3(0.5f, 0.25f, 0.0f);
    red.twoSided = true;
    BakeTestMaterial neon;
    neon.blendMode = BakeBlendMode::Additive;
    neon.emissive = Vec3(4.0f, 8.0f, 2.0f);
    const uint32 redMaterial = scene.AddMaterial(red);
    const uint32 neonMaterial = scene.AddMaterial(neon);
    const uint32 wall = scene.AddMaterial(BakeTestMaterial{});
    // 광선이 닿는 순서: 빨간 유리 → 네온 → 벽 → (벽 뒤의) 빨간 유리.
    (void)AddLevel(scene, -40.0f, redMaterial);
    // 벽은 앞면이 광선이 가는 쪽(빛 쪽)을 본다. 직접 그림자 광선은 그런 한면 표면만 막힌다.
    const uint32 blocker = AddLevel(scene, -30.0f, wall, false);
    (void)AddLevel(scene, -20.0f, neonMaterial);
    (void)AddLevel(scene, -10.0f, redMaterial);
    REQUIRE(scene.IsReady());
    auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
    REQUIRE(trace);

    const bool orders[] = {false, true};
    for (const bool isReversed : orders) {
        const BakeBruteForceQuery query(trace.Value(), isReversed);
        const BakeRayHit hit = query.TraceClosest(DownRay(100.0f));
        CHECK(hit.instance == blocker);
        CHECK(Near(hit.transmittance, red.transmission));
        CHECK(Near(hit.emission, Vec3(2.0f, 2.0f, 0.0f)));
        CHECK(!hit.isOverflow);

        const BakeShadow open = query.TraceShadow(DownRay(25.0f), BakeRayKind::DirectShadow);
        CHECK(Near(open.transmittance, red.transmission));
        const BakeShadow blocked = query.TraceShadow(DownRay(100.0f), BakeRayKind::DirectShadow);
        CHECK(Near(blocked.transmittance, Vec3(0.0f, 0.0f, 0.0f)));
        CHECK(!blocked.isOverflow);
    }
}

TEST(BakeRayRule_LayerOnTheWallCounts) {
    // 벽과 같은 평면의 유리는 번호와 관계없이 벽 앞에 놓인 것으로 친다.
    SystemAllocator allocator;
    BakeTestMaterial glass;
    glass.blendMode = BakeBlendMode::Translucent;
    glass.transmission = Vec3(0.5f, 0.5f, 0.5f);
    const bool orders[] = {false, true};
    for (const bool isGlassFirst : orders) {
        BakeTraceTestScene scene(allocator);
        const uint32 glassMaterial = scene.AddMaterial(glass);
        const uint32 wall = scene.AddMaterial(BakeTestMaterial{});
        (void)AddLevel(scene, -10.0f, isGlassFirst ? glassMaterial : wall);
        (void)AddLevel(scene, -10.0f, isGlassFirst ? wall : glassMaterial);
        REQUIRE(scene.IsReady());
        auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
        REQUIRE(trace);
        for (const bool isReversed : orders) {
            const BakeBruteForceQuery query(trace.Value(), isReversed);
            const BakeRayHit hit = query.TraceClosest(DownRay(100.0f));
            CHECK(hit.instance == (isGlassFirst ? 1u : 0u));
            CHECK(Near(hit.transmittance, glass.transmission));
        }
    }
}

TEST(BakeRayRule_OverflowOnlyBeforeTheHit) {
    SystemAllocator allocator;
    BakeTestMaterial glass;
    glass.blendMode = BakeBlendMode::Translucent;
    glass.transmission = Vec3(0.5f, 0.5f, 0.5f);
    // 층 수와 벽 뒤의 층 수다. 벽 앞의 층이 여덟을 넘을 때만 초과다.
    struct Case {
        uint32 before;
        uint32 after;
        bool isOverflow;
    };
    const Case cases[] = {{8, 0, false}, {8, 5, false}, {9, 0, true}, {2, 12, false}};
    for (const Case& item : cases) {
        BakeTraceTestScene scene(allocator);
        const uint32 glassMaterial = scene.AddMaterial(glass);
        const uint32 wall = scene.AddMaterial(BakeTestMaterial{});
        for (uint32 layer = 0; layer < item.before; ++layer) {
            (void)AddLevel(scene, -1.0f - static_cast<float>(layer), glassMaterial);
        }

        (void)AddLevel(scene, -50.0f, wall);
        for (uint32 layer = 0; layer < item.after; ++layer) {
            (void)AddLevel(scene, -60.0f - static_cast<float>(layer), glassMaterial);
        }

        REQUIRE(scene.IsReady());
        auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
        REQUIRE(trace);
        float expected = item.isOverflow ? 0.0f : 1.0f;
        for (uint32 layer = 0; layer < item.before; ++layer) {
            expected *= 0.5f;
        }

        const bool orders[] = {false, true};
        for (const bool isReversed : orders) {
            const BakeBruteForceQuery query(trace.Value(), isReversed);
            const BakeRayHit hit = query.TraceClosest(DownRay(100.0f));
            CHECK(hit.instance == item.before);
            CHECK(hit.isOverflow == item.isOverflow);
            CHECK(hit.transmittance.x == expected);
            const BakeShadow shadow = query.TraceShadow(DownRay(40.0f), BakeRayKind::Indirect);
            CHECK(shadow.isOverflow == item.isOverflow);
            CHECK(shadow.transmittance.x == expected);
            CHECK(!query.TraceShadow(DownRay(100.0f), BakeRayKind::Indirect).isOverflow);
        }
    }
}

TEST(BakeRayRule_LayerListIgnoresOrderAndDuplicates) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
    REQUIRE(trace);
    constexpr uint32 Count = 13;
    for (uint32 stride = 1; stride < Count; ++stride) {
        BakeLayerList layers;
        for (uint32 step = 0; step < Count * 2; ++step) {
            BakeRayCandidate candidate;
            candidate.instance = (step * stride) % Count;
            candidate.distance = static_cast<float>(candidate.instance / 2);
            layers.Add(candidate, trace.Value());
        }

        REQUIRE(layers.Count() == BakeMaxLayers);
        for (uint32 index = 0; index < BakeMaxLayers; ++index) {
            CHECK(layers[index].instance == index);
        }

        CHECK(layers.DroppedWithin(4.0f));
        CHECK(!layers.DroppedWithin(3.5f));
    }
}

TEST(BakeRayRule_SharedEdgeIsOneLayer) {
    // 판의 대각선(두 삼각형이 함께 쓰는 변)과 꼭짓점을 정확히 지나도 유리 한 장이다. 겹친 두 판은
    // 두 장이다.
    SystemAllocator allocator;
    BakeTestMaterial glass;
    glass.blendMode = BakeBlendMode::Translucent;
    glass.transmission = Vec3(0.5f, 0.5f, 0.5f);
    glass.emissive = Vec3(1.0f, 1.0f, 1.0f);
    const uint32 plateCounts[] = {1, 2};
    const Vec3 origins[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(20.0f, 20.0f, 0.0f),
                            Vec3(50.0f, 50.0f, 0.0f), Vec3(-50.0f, 50.0f, 0.0f),
                            Vec3(20.0f, 10.0f, 0.0f)};
    for (const uint32 plateCount : plateCounts) {
        BakeTraceTestScene scene(allocator);
        const uint32 material = scene.AddMaterial(glass);
        for (uint32 plate = 0; plate < plateCount; ++plate) {
            (void)AddLevel(scene, -10.0f, material);
        }

        auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
        REQUIRE(trace);
        const float expected = plateCount == 1 ? 0.5f : 0.25f;
        const bool orders[] = {false, true};
        for (const bool isReversed : orders) {
            const BakeBruteForceQuery query(trace.Value(), isReversed);
            for (const Vec3& origin : origins) {
                BakeRay ray = DownRay(100.0f);
                ray.origin = origin;
                CHECK(query.TraceShadow(ray, BakeRayKind::Indirect).transmittance.x == expected);
                const BakeRayHit hit = query.TraceClosest(ray);
                CHECK(hit.transmittance.x == expected);
                CHECK(hit.emission.x == (plateCount == 1 ? 1.0f : 1.5f));
            }
        }
    }
}

TEST(BakeRayRule_SurfaceKeepsEnergyAndFacing) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    BakeTestMaterial bright;
    bright.twoSided = true;
    bright.albedo = Vec3(0.75f, 0.5f, 0.25f);
    bright.emissive = Vec3(1.0f, 2.0f, 3.0f);
    bright.normal = Vec3(0.6f, 0.0f, 0.8f);
    BakeTestMaterial oneSided = bright;
    oneSided.twoSided = false;
    const uint32 brightMaterial = scene.AddMaterial(bright);
    const uint32 oneSidedMaterial = scene.AddMaterial(oneSided);
    const uint32 quad = AddLevel(scene, -10.0f, brightMaterial);
    const uint32 dark = AddLevel(scene, -20.0f, oneSidedMaterial, true,
                                 BakeInstanceFlagBit(BakeInstanceFlags::CastShadow));
    REQUIRE(scene.IsReady());
    scene.Scene().instances[quad].diffuseBoost = 4.0f;
    scene.Scene().instances[quad].emissiveBoost = 2.0f;
    auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
    REQUIRE(trace);

    BakeRayHit hit;
    hit.instance = quad;
    hit.weightB = 0.25f;
    hit.weightC = 0.25f;
    const BakeSurfacePoint front = trace.Value().EvaluateHit(hit, -Vec3::UnitZ());
    CHECK(!front.isInvalidBackface);
    CHECK(Near(front.geometricNormal, Vec3::UnitZ()));
    CHECK(Near(front.shadingNormal, Vec3(0.6f, 0.0f, 0.8f)));
    CHECK(Near(front.emissive, Vec3(2.0f, 4.0f, 6.0f)));
    const LinearColor albedo(front.albedo.x, front.albedo.y, front.albedo.z);
    CHECK(math::Abs(albedo.Luminance() - 1.0f) <= Slack);
    CHECK(math::Abs(front.albedo.x / front.albedo.z - 3.0f) <= 0.01f);

    const BakeSurfacePoint back = trace.Value().EvaluateHit(hit, Vec3::UnitZ());
    CHECK(!back.isInvalidBackface);
    CHECK(Near(back.geometricNormal, -Vec3::UnitZ()));
    CHECK(Near(back.shadingNormal, Vec3(-0.6f, 0.0f, -0.8f)));

    hit.instance = dark;
    CHECK(trace.Value().EvaluateHit(hit, Vec3::UnitZ()).isInvalidBackface);
    CHECK(Near(trace.Value().EvaluateHit(hit, -Vec3::UnitZ()).emissive, Vec3(0.0f, 0.0f, 0.0f)));
}

TEST(BakeRayRule_OffsetGrowsWithDistanceFromOrigin) {
    const Vec3 up = Vec3::UnitZ();
    CHECK(OffsetBakeRayOrigin(Vec3(1.0f, 2.0f, 3.0f), 0.0f, up).z == 3.00390625f);
    // 65536의 ulp는 2^-7이다.
    CHECK(OffsetBakeRayOrigin(Vec3(65536.0f, 0.0f, 0.0f), 0.0f, up).z == 0.125f);
    CHECK(OffsetBakeRayOrigin(Vec3(0.0f, 0.0f, 0.0f), 65536.0f, up).z == 0.125f);
}

} // namespace rocks::ignis::test::bake_ray_rule_tests_file
