#include "MaterialSceneProceduralMesh.h"

#include "ProceduralMeshScenePictures.h"
#include "ProceduralMeshSceneWorld.h"
#include "TerrainWorldSceneRenderer.h"

#include <Core/Math/Color.h>

#include <stdio.h>

// 장면 PM(절차 메시 컴포넌트)의 실행과 대조다(Docs/Design/DynamicMesh 4.4절).
namespace sandbox {

using namespace rocks;

namespace {

// 처음 그리는 단계만 두 프레임이다. 뒤 단계의 변화는 한 프레임에 보여야 한다.
constexpr uint32 ProceduralSceneFirstFrames = 2;

constexpr float ProceduralSceneNear = 300.0f;
constexpr float ProceduralSceneBehind = -1000.0f;

constexpr uint32 ProceduralSceneIndices[] = {0, 1, 2, 0, 3, 1};

// 카메라를 보는 사각형이다(앞면 −X). UV 0·1과 정점 색은 네 정점이 같다.
struct ProceduralSceneQuad {
    ProceduralSceneQuad(float x, float left, float right, float bottom, float top,
                        float metallic = 0.0f) noexcept
        : positions{Vec3(x, left, bottom), Vec3(x, right, top), Vec3(x, left, top),
                    Vec3(x, right, bottom)} {
        for (uint32 vertex = 0; vertex < 4; ++vertex) {
            normals[vertex] = Vec3(-1.0f, 0.0f, 0.0f);
            tangents[vertex] = ProceduralMeshTangent(Vec3(0.0f, 1.0f, 0.0f));
            baseColor[vertex] = Vec2(0.8f, 0.6f);
            surface[vertex] = Vec2(0.5f, metallic);
            colors[vertex] = Color(255, 128, 0, 255);
        }
    }

    ProceduralMeshStreams Streams() const noexcept {
        ProceduralMeshStreams streams;
        streams.positions = Span<const Vec3>(positions);
        streams.normals = Span<const Vec3>(normals);
        streams.tangents = Span<const ProceduralMeshTangent>(tangents);
        streams.uvs[0] = Span<const Vec2>(baseColor);
        streams.uvs[1] = Span<const Vec2>(surface);
        streams.colors = Span<const Color>(colors);
        return streams;
    }

    // 위치만이다(UpdateMeshSection은 없는 배열을 그대로 둔다).
    ProceduralMeshStreams Positions() const noexcept {
        ProceduralMeshStreams streams;
        streams.positions = Span<const Vec3>(positions);
        return streams;
    }

    Vec3 positions[4];
    Vec3 normals[4];
    ProceduralMeshTangent tangents[4];
    Vec2 baseColor[4];
    Vec2 surface[4];
    Color colors[4];
};

// 세 단계의 readback이다.
struct ProceduralSceneRun {
    explicit ProceduralSceneRun(Allocator& allocator) noexcept
        : first(allocator), moved(allocator), restored(allocator) {
    }

    TerrainWorldSceneFrame first;
    TerrainWorldSceneFrame moved;
    TerrainWorldSceneFrame restored;
};

// 구간 셋(왼쪽, 가운데, 오른쪽 두 반쪽)을 만든다. 반쪽 둘은 UV 1만 다르다.
Result<void> CreateProceduralSections(ProceduralMeshSceneWorld& world) noexcept {
    const Span<const uint32> indices(ProceduralSceneIndices);
    const ProceduralSceneQuad left(ProceduralSceneFar, -300.0f, -100.0f, -100.0f, 100.0f);
    const ProceduralSceneQuad middle(ProceduralSceneFar, -80.0f, 80.0f, -100.0f, 100.0f);
    const ProceduralSceneQuad visitor(ProceduralSceneBehind, -50.0f, 50.0f, 200.0f, 300.0f);
    if (auto made = world.Create(world.Main(), 0, left.Streams(), indices); !made) {
        return made;
    }

    if (auto made = world.Create(world.Main(), 1, middle.Streams(), indices); !made) {
        return made;
    }

    // 정점 여덟을 한 구간에 넣는다.
    const ProceduralSceneQuad halves[] = {
        ProceduralSceneQuad(ProceduralSceneFar, 100.0f, 200.0f, -100.0f, 100.0f, 0.0f),
        ProceduralSceneQuad(ProceduralSceneFar, 200.0f, 300.0f, -100.0f, 100.0f, 1.0f)};
    Vec3 positions[8];
    Vec3 normals[8];
    ProceduralMeshTangent tangents[8];
    Vec2 baseColor[8];
    Vec2 surface[8];
    Color colors[8];
    uint32 joined[12];
    for (uint32 vertex = 0; vertex < 8; ++vertex) {
        const ProceduralSceneQuad& half = halves[vertex / 4];
        positions[vertex] = half.positions[vertex % 4];
        normals[vertex] = half.normals[vertex % 4];
        tangents[vertex] = half.tangents[vertex % 4];
        baseColor[vertex] = half.baseColor[vertex % 4];
        surface[vertex] = half.surface[vertex % 4];
        colors[vertex] = half.colors[vertex % 4];
    }

    for (uint32 at = 0; at < 12; ++at) {
        joined[at] = ProceduralSceneIndices[at % 6] + (at / 6) * 4;
    }

    ProceduralMeshStreams streams;
    streams.positions = Span<const Vec3>(positions);
    streams.normals = Span<const Vec3>(normals);
    streams.tangents = Span<const ProceduralMeshTangent>(tangents);
    streams.uvs[0] = Span<const Vec2>(baseColor);
    streams.uvs[1] = Span<const Vec2>(surface);
    streams.colors = Span<const Color>(colors);
    if (auto made = world.Create(world.Main(), 2, streams, Span<const uint32>(joined)); !made) {
        return made;
    }

    return world.Create(world.Visitor(), 0, visitor.Streams(), indices);
}

// 왼쪽 구간의 깊이와 둘째 메시의 깊이를 정하고 가운데 구간을 보이거나 숨긴다.
Result<void> ArrangeProceduralSections(ProceduralMeshSceneWorld& world, float leftX, float visitorX,
                                       bool middleVisible) noexcept {
    const ProceduralSceneQuad left(leftX, -300.0f, -100.0f, -100.0f, 100.0f);
    const ProceduralSceneQuad visitor(visitorX, -50.0f, 50.0f, 200.0f, 300.0f);
    if (auto moved = world.Update(world.Main(), 0, left.Positions()); !moved) {
        return moved;
    }

    if (auto moved = world.Update(world.Visitor(), 0, visitor.Positions()); !moved) {
        return moved;
    }

    return world.Show(world.Main(), 1, middleVisible);
}

bool DrawProceduralScene(const ProceduralMeshSceneInput& input, ProceduralSceneRun& run) noexcept {
    ProceduralMeshSceneWorld world(input);
    TerrainWorldSceneRenderer renderer(input.host);
    auto ready = world.Open();
    if (ready) {
        ready = CreateProceduralSections(world);
    }

    if (!ready) {
        printf("    scene PM could not build its World: %s\n", ErrorCodeName(ready.Error()));
    }

    bool ok = ready.IsOk() && renderer.Open() &&
              DrawSceneFrames(world, renderer, ProceduralSceneFirstFrames, run.first);
    ok = ok &&
         ArrangeProceduralSections(world, ProceduralSceneNear, ProceduralSceneFar, false).IsOk() &&
         DrawSceneFrames(world, renderer, 1, run.moved);
    ok = ok &&
         ArrangeProceduralSections(world, ProceduralSceneFar, ProceduralSceneBehind, true).IsOk() &&
         DrawSceneFrames(world, renderer, 1, run.restored);
    renderer.Close();
    return world.Close().IsOk() && ok;
}

} // namespace

void RunProceduralMeshScene(const ProceduralMeshSceneInput& input,
                            TerrainWorldSceneCheck check) noexcept {
    ProceduralSceneRun run(*input.host.allocator);
    const bool drawn = DrawProceduralScene(input, run);
    check(drawn, "scene PM draws its three steps");
    if (!drawn) {
        return;
    }

    const double distance = static_cast<double>(ProceduralSceneFar);
    const auto left = ProceduralScenePixel::Of(distance, -200.0, 0.0);
    const auto middle = ProceduralScenePixel::Of(distance, 0.0, 0.0);
    const auto plastic = ProceduralScenePixel::Of(distance, 150.0, 0.0);
    const auto metal = ProceduralScenePixel::Of(distance, 250.0, 0.0);
    const auto visitor = ProceduralScenePixel::Of(distance, 0.0, 250.0);
    const uint32 depth = DepthAt(run.first, left);
    check(depth != 0 && DepthAt(run.first, middle) == depth &&
              DepthAt(run.first, plastic) == depth && DepthAt(run.first, metal) == depth,
          "every procedural mesh section is drawn on its plane");
    check(!SameColor(run.first, left, run.first, middle) &&
              !SameColor(run.first, middle, run.first, plastic) &&
              !SameColor(run.first, left, run.first, plastic),
          "procedural mesh sections use their own materials");
    check(!SameColor(run.first, plastic, run.first, metal),
          "a material reads UV 1 of the procedural mesh");
    check(DepthAt(run.first, visitor) == 0, "a procedural mesh behind the camera is not drawn");

    // reversed-Z라 가까울수록 크다.
    check(DepthAt(run.moved, left) > depth, "updated vertices are drawn in the same frame");
    check(DepthAt(run.moved, middle) == 0, "a hidden procedural mesh section is not drawn");
    check(DepthAt(run.moved, plastic) == depth, "the other sections stay in place");
    check(DepthAt(run.moved, visitor) == depth,
          "a procedural mesh that moved into the view is not culled");

    usize different = 0;
    for (usize pixel = 0; pixel < run.first.depth.Size(); ++pixel) {
        const ProceduralScenePixel at{pixel};
        different += run.first.depth[pixel] != run.restored.depth[pixel] ||
                             !SameColor(run.first, at, run.restored, at)
                         ? 1
                         : 0;
    }

    printf("    scene PM: %llu pixels differ after the changes are undone\n",
           static_cast<unsigned long long>(different));
    check(different == 0, "undoing the changes draws the first picture again");
    const TerrainWorldSceneFrame* const pictures[] = {&run.first};
    check(WriteScenePicture(input.host, "ProceduralMesh",
                            Span<const TerrainWorldSceneFrame* const>(pictures)),
          "the procedural mesh picture is written");
}

} // namespace sandbox
