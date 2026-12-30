#pragma once

#include "IgnisSkyCloudFixture.h"

// sky 재질 시험이 쓰는 재질과 돔이다(Docs/Design/Ignis 14.14.9절 — 시험 지원, 공개 헤더가 아니다).
namespace rocks::ignis_extract_test {

inline constexpr AssetId DomeId = TestMaterialId(400);
// 원점에서 돔(상자) 면까지의 절반 크기 두 배다(cm).
inline constexpr double DomeSize = 4000.0;

// Unlit 재질의 그래프다. Emit이 발광을 잇는다.
struct DomeGraph : CloudGraph {
    void Emit(Guid from, StringView pin = "Result") noexcept {
        Link(from, pin, Surface, "EmissiveColor");
    }

    // sky light에서 점으로 가는 방향 d를 d × 0.5 + 0.5로 바꾼 색이다.
    Guid DirectionColor() noexcept {
        return Bias(Node("Material.CameraVector"), "Result", -0.5f);
    }

    // from × scale + 0.5다.
    Guid Bias(Guid from, StringView pin, float scale) noexcept {
        const Guid scaled = Binary("Material.Multiply", from, pin, Scalar(scale), "Result");
        return Binary("Material.Add", scaled, "Result", Scalar(0.5f), "Result");
    }
};

// build(DomeGraph&, Material&)가 채운 Unlit 재질이다. 처음 값은 isSky가 켜진 단면 Opaque다.
template <typename Build>
bool MakeDomeMaterial(Fixture& fixture, AssetId id, StringView path, Build&& build) noexcept {
    return MakeTestMaterial(
               fixture.set, id, path,
               [&](TestMaterialGraph& graph, Material& material) noexcept -> Result<void> {
                   material.traits.isSky = true;
                   // 기본 표면 노드와 출력을 잇는 선이다.
                   graph.document.graphs[0].edges.Clear();
                   if (auto added = graph.Add(CloudGraph::Surface, "Material.SurfaceUnlit");
                       !added) {
                       return added;
                   }

                   if (auto linked = graph.Connect(CloudGraph::Surface, "Result",
                                                   TestMaterialOutputNode, "Surface");
                       !linked) {
                       return linked;
                   }

                   DomeGraph dome{{graph}};
                   build(dome, material);
                   return Move(dome.status);
               })
        .IsOk();
}

// 상수로 빛나는 sky 재질이다.
inline bool MakeConstantDome(Fixture& fixture, AssetId id, StringView path,
                             const LinearColor& emissive) noexcept {
    return MakeDomeMaterial(fixture, id, path, [&](DomeGraph& dome, Material&) noexcept {
        dome.Emit(dome.Color(emissive));
    });
}

struct DomeFixture : CloudFixture {
    explicit DomeFixture(ComponentMobility mobility = ComponentMobility::Static) noexcept
        : CloudFixture(mobility) {
        constexpr uint64 InnerBoxVariant = 1;
        BakeTestMeshSpec spec;
        spec.path = "/Game/Ignis/InnerBox";
        spec.variant = InnerBoxVariant;
        spec.inward = true;
        auto made = MakeBakeTestMesh(set, Seed, spec);
        ready = ready && made;
        if (made) {
            innerBox = made.Value();
        }
    }

    // center를 둘러싼 상자다. 단면 재질의 앞면이 안쪽이다.
    ObjectHandle AddDome(AssetId material = DomeId, const Vec3d& center = Vec3d(),
                         double size = DomeSize,
                         ComponentMobility mobility = ComponentMobility::Static) noexcept {
        return AddMesh(innerBox, center, Vec3d(size, size, size), material, mobility);
    }

    // 면이 안쪽을 보는 상자 메시다.
    AssetId innerBox;
};

// 추출한 하늘이다. 하늘을 찍지 못했으면 비었다.
inline Optional<BakeSky> DomeSky(SkyFixture& fixture) noexcept {
    BakeExtractResult result;
    if (!fixture.Extract(result) || CapturedSky(result) == nullptr) {
        return {};
    }

    return Optional<BakeSky>(Move(result.scene.sky.Value()));
}

inline bool NearAbsolute(const Vec3d& value, const Vec3d& expected, double tolerance) noexcept {
    const bool isNear = math::Abs(value.x - expected.x) <= tolerance &&
                        math::Abs(value.y - expected.y) <= tolerance &&
                        math::Abs(value.z - expected.z) <= tolerance;
    if (!isNear) {
        printf("  value (%g, %g, %g), expected (%g, %g, %g)\n", value.x, value.y, value.z,
               expected.x, expected.y, expected.z);
    }

    return isNear;
}

// 모든 texel이 expected(texel 방향)와 tolerance 안에서 같다.
template <typename Expected>
bool SkyNear(const Optional<BakeSky>& sky, double tolerance, Expected&& expected) noexcept {
    if (!sky.HasValue()) {
        return false;
    }

    const BakeSky& value = sky.Value();
    bool isNear = true;
    ForEachSkyTexel(value.resolution, [&](const SkyTexel& texel) noexcept {
        isNear = isNear && NearAbsolute(SkyValue(value, texel),
                                        expected(texel.Direction(value.resolution)), tolerance);
    });
    return isNear;
}

} // namespace rocks::ignis_extract_test
