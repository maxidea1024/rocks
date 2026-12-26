#include "../Private/Rendering/TerrainTargetPlan.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Textures/TerrainTargetFormats.h>

// 지형을 render target에 그리는 계획의 시험이다(Docs/Design/Terrain 17.9.6절). 셰이더
// (Utility/TerrainTarget.rsf)가 픽셀을 고르는 식을 여기서 그대로 계산해, 어느 component가 어느
// 자리의 값을 어느 픽셀에 쓰는지 본다.
namespace rocks::test {

namespace terrain_target_plan_tests_file {

using graphics::PixelFormat;

constexpr int32 Quads = 7;
constexpr double Tolerance = 1.0e-3;

Allocator& PlanAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

RenderTargetWriteTarget TargetOf(uint32 width, uint32 height, PixelFormat format,
                                 uint32 slices = 1) noexcept {
    RenderTargetWriteTarget target;
    target.handle = render::RenderHandle{SlotHandle{90, 1}};
    target.dimension = slices == 1 ? graphics::TextureDimension::Texture2D
                                   : graphics::TextureDimension::Texture2DArray;
    target.format = format;
    target.width = width;
    target.height = height;
    target.slices = slices;
    return target;
}

render::RenderHandle TextureOf(usize index) noexcept {
    return render::RenderHandle{SlotHandle{static_cast<uint32>(index) + 1, 1}};
}

// 높이를 읽는 component들과 범위다.
struct PlanCase {
    explicit PlanCase(Span<const IntVec2> bases, int32 numSubsections = 1) noexcept
        : drawing(PlanAllocator()) {
        for (const IntVec2 base : bases) {
            const usize index = components.Size();
            CHECK(components.TryPushBack(SceneTerrainTargetComponent{base, IntVec2(8, 0)}));
            CHECK(sources.TryPushBack(SceneTerrainTargetSource{TextureOf(index).slot, 0}));
            CHECK(textures.TryPushBack(TextureOf(index)));
        }

        wanted.subsectionSizeQuads = Quads;
        wanted.numSubsections = numSubsections;
    }

    // minimum에서 maximum까지다(정점 좌표).
    void SetArea(Vec2d minimum, Vec2d maximum) noexcept {
        wanted.origin = minimum;
        wanted.right = Vec2d(maximum.x - minimum.x, 0.0);
        wanted.down = Vec2d(0.0, maximum.y - minimum.y);
    }

    Result<void> Plan(const RenderTargetWriteTarget& target) noexcept {
        wanted.components = components.View();
        wanted.sources = sources.View();
        return PlanTerrainTarget(wanted, target, textures.View(), drawing);
    }

    SceneTerrainTarget wanted;
    Array<SceneTerrainTargetComponent> components{PlanAllocator()};
    Array<SceneTerrainTargetSource> sources{PlanAllocator()};
    Array<render::RenderHandle> textures{PlanAllocator()};
    render::TerrainTargetDrawing drawing;
};

// 픽셀 하나를 쓴 그리기와 그 자리다(정점 좌표).
struct Written {
    usize draw = 0;
    Vec2d vertex;
};

double Snap(double coordinate) noexcept {
    const double vertex = math::Floor(coordinate + 0.5);
    return math::Abs(coordinate - vertex) <= 1.0 / 1024.0 ? vertex : coordinate;
}

// FindTerrainTargetCoordinate와 같다.
bool Covers(const render::TerrainTargetDraw& draw, uint32 x, uint32 y, Vec2d& out) noexcept {
    const graphics::ScissorRect& scissor = draw.scissor;
    if (x < scissor.x || y < scissor.y || x >= scissor.x + scissor.width ||
        y >= scissor.y + scissor.height) {
        return false;
    }

    const render::TerrainTargetConstants& constants = draw.constants;
    const float pixelX = static_cast<float>(x) + 0.5f - constants.origin.z;
    const float pixelY = static_cast<float>(y) + 0.5f - constants.origin.w;
    const double localX =
        Snap(constants.origin.x + constants.axes.x * pixelX + constants.axes.y * pixelY);
    const double localY =
        Snap(constants.origin.y + constants.axes.z * pixelX + constants.axes.w * pixelY);
    if (localX < constants.limits.x || localY < constants.limits.y || localX > constants.limits.z ||
        localY > constants.limits.w) {
        return false;
    }

    const double size = constants.sections.x * constants.sections.y;
    const bool isOutside = localX < 0.0 || localY < 0.0 || localX > size || localY > size;
    uint32 corner = 0;
    if (localY <= 0.0) {
        corner = localX <= 0.0 ? 1u : (localX >= size ? 2u : 0u);
    } else if (localY >= size) {
        corner = localX <= 0.0 ? 4u : (localX >= size ? 8u : 0u);
    }

    out = Vec2d(localX, localY);
    return !(isOutside && (constants.options.x & corner) != 0);
}

// 픽셀에 쓰는 그리기를 모두 센다.
uint32 CountWriters(const PlanCase& plan, uint32 x, uint32 y, Written& last) noexcept {
    uint32 count = 0;
    for (usize index = 0; index < plan.drawing.draws.Size(); ++index) {
        Vec2d local;
        if (Covers(plan.drawing.draws[index], x, y, local)) {
            // 텍스처 번호가 component의 번호다.
            const usize component = plan.drawing.draws[index].sources[0].slot.index - usize{1};
            const IntVec2 base = plan.components[component].sectionBase;
            last.draw = index;
            last.vertex = Vec2d(base.x + local.x, base.y + local.y);
            ++count;
        }
    }

    return count;
}

} // namespace terrain_target_plan_tests_file

using namespace terrain_target_plan_tests_file;

// 정점 하나가 texel 하나면 픽셀마다 제 정점이다. 두 component가 나누는 정점은 어느 쪽이 써도 같다.
TEST(WorldIntegration_TerrainTargetPlanVertexPerTexel) {
    const IntVec2 bases[] = {{0, 0}, {Quads, 0}, {0, Quads}, {Quads, Quads}};
    PlanCase plan(bases);
    plan.SetArea(Vec2d(-0.5, -0.5), Vec2d(14.5, 14.5));
    REQUIRE(plan.Plan(TargetOf(15, 15, PixelFormat::RGBA8Unorm)));
    REQUIRE(plan.drawing.draws.Size() == 4 && plan.drawing.slices.Size() == 1);
    const render::RenderHandle target{SlotHandle{90, 1}};
    CHECK(!plan.drawing.isWeight && plan.drawing.target == target);
    CHECK(plan.drawing.slices[0].r == 0.0f && plan.drawing.slices[0].a == 1.0f);
    for (uint32 y = 0; y < 15; ++y) {
        for (uint32 x = 0; x < 15; ++x) {
            Written written;
            CHECK(CountWriters(plan, x, y, written) >= 1);
            CHECK(written.vertex.x == x && written.vertex.y == y);
        }
    }

    const render::TerrainTargetDraw& first = plan.drawing.draws[0];
    CHECK(first.scissor.x == 0 && first.scissor.width >= 8 && first.scissor.width <= 9);
    CHECK(first.constants.sections.x == 7 && first.constants.sections.y == 1 &&
          first.constants.sections.z == 8 && first.constants.sections.w == 0);
    CHECK(first.constants.channels.x ==
          static_cast<uint32>(render::TerrainTargetHeightEncoding::RedGreen));
    // 이웃이 없는 쪽만 반 칸 넓다. 오른쪽 아래에는 대각선 이웃이 있다.
    CHECK(first.constants.limits.x == -0.5f && first.constants.limits.y == -0.5f &&
          first.constants.limits.z == 7.0f && first.constants.limits.w == 7.0f);
    CHECK(first.constants.options.x == 8);
    CHECK(plan.drawing.draws[3].constants.options.x == 1);
}

// 지형의 일부, 뒤집은 범위와 돌린 범위다. 픽셀의 자리는 범위에서 바로 구한 것과 같다.
TEST(WorldIntegration_TerrainTargetPlanMapsAnyArea) {
    const IntVec2 bases[] = {{0, 0}, {14, 0}};
    struct Case {
        Vec2d origin;
        Vec2d right;
        Vec2d down;
    };
    const Case cases[] = {{Vec2d(3.0, 2.0), Vec2d(18.0, 0.0), Vec2d(0.0, 9.0)},
                          // 왼쪽과 오른쪽이 바뀐다.
                          {Vec2d(28.5, 0.0), Vec2d(-29.0, 0.0), Vec2d(0.0, 14.0)},
                          // 45도 돌고 지형 밖까지 나간다.
                          {Vec2d(14.0, -10.0), Vec2d(17.0, 17.0), Vec2d(-17.0, 17.0)},
                          // 기울었다.
                          {Vec2d(1.0, 1.0), Vec2d(20.0, 3.0), Vec2d(4.0, 11.0)}};
    constexpr uint32 Width = 37;
    constexpr uint32 Height = 23;
    for (const Case& value : cases) {
        PlanCase plan(bases, 2);
        plan.wanted.origin = value.origin;
        plan.wanted.right = value.right;
        plan.wanted.down = value.down;
        REQUIRE(plan.Plan(TargetOf(Width, Height, PixelFormat::RGBA32Float)));
        for (uint32 y = 0; y < Height; ++y) {
            for (uint32 x = 0; x < Width; ++x) {
                const double u = (x + 0.5) / Width;
                const double v = (y + 0.5) / Height;
                const double vertexX = value.origin.x + value.right.x * u + value.down.x * v;
                const double vertexY = value.origin.y + value.right.y * u + value.down.y * v;
                Written written;
                const uint32 writers = CountWriters(plan, x, y, written);
                const bool isInside = vertexX > -0.5 + Tolerance && vertexX < 28.5 - Tolerance &&
                                      vertexY > -0.5 + Tolerance && vertexY < 14.5 - Tolerance;
                const bool isOutside = vertexX < -0.5 - Tolerance || vertexX > 28.5 + Tolerance ||
                                       vertexY < -0.5 - Tolerance || vertexY > 14.5 + Tolerance;
                CHECK(!isInside || writers >= 1);
                CHECK(!isOutside || writers == 0);
                if (writers > 0) {
                    CHECK(math::Abs(written.vertex.x - vertexX) < Tolerance * 2.0);
                    CHECK(math::Abs(written.vertex.y - vertexY) < Tolerance * 2.0);
                }
            }
        }
    }
}

// 원점에서 먼 지형도 정점의 값이 그대로다. 가까운 지형과 셰이더의 값이 같다.
TEST(WorldIntegration_TerrainTargetPlanKeepsFarTerrainExact) {
    constexpr int32 Far = 7 * 100'000'000;
    const IntVec2 bases[] = {{Far, -Far}};
    PlanCase plan(bases);
    plan.SetArea(Vec2d(Far - 0.5, -Far - 0.5), Vec2d(Far + 7.5, -Far + 7.5));
    REQUIRE(plan.Plan(TargetOf(8, 8, PixelFormat::R32Float)));
    REQUIRE(plan.drawing.draws.Size() == 1);
    const render::TerrainTargetConstants& constants = plan.drawing.draws[0].constants;
    CHECK(constants.origin.x == 0.0f && constants.origin.y == 0.0f);
    CHECK(constants.axes.x == 1.0f && constants.axes.w == 1.0f && constants.axes.y == 0.0f);
    // R32Float은 부른 쪽이 RedGreen을 줘도 R 하나다.
    CHECK(constants.channels.x == static_cast<uint32>(render::TerrainTargetHeightEncoding::Red));
}

// 대각선에만 이웃이 있으면 나누는 정점 둘레의 픽셀을 한 쪽만 쓴다. 값도 그 자리의 것이다.
TEST(WorldIntegration_TerrainTargetPlanGivesCornersToTheirOwner) {
    const IntVec2 bases[] = {{0, 0}, {Quads, Quads}};
    PlanCase plan(bases);
    // 정점 (7, 7) 둘레 두 칸을 잘게 본다.
    plan.SetArea(Vec2d(6.0, 6.0), Vec2d(8.0, 8.0));
    REQUIRE(plan.Plan(TargetOf(40, 40, PixelFormat::RGBA8Unorm)));
    REQUIRE(plan.drawing.draws.Size() == 2);
    for (uint32 y = 0; y < 40; ++y) {
        for (uint32 x = 0; x < 40; ++x) {
            const double vertexX = 6.0 + (x + 0.5) / 20.0;
            const double vertexY = 6.0 + (y + 0.5) / 20.0;
            Written written;
            const uint32 writers = CountWriters(plan, x, y, written);
            const bool isFirst = vertexX < 7.0 && vertexY < 7.0;
            const bool isSecond = vertexX > 7.0 && vertexY > 7.0;
            if (isFirst || isSecond) {
                CHECK(writers == 1 && written.draw == (isSecond ? 1u : 0u));
            }
        }
    }

    // 정점 자리의 픽셀이 이웃의 변에 있어도 이웃의 값이다: 범위를 반 픽셀 옮긴다.
    plan.SetArea(Vec2d(6.0 - 0.05, 6.0 - 0.05), Vec2d(8.0 - 0.05, 8.0 - 0.05));
    REQUIRE(plan.Plan(TargetOf(20, 20, PixelFormat::RGBA8Unorm)));
    for (uint32 step = 0; step < 10; ++step) {
        Written written;
        // y가 7인 줄이다. x가 7보다 작으면 첫째, 크면 둘째의 변이다.
        CHECK(CountWriters(plan, step, 10, written) == 1 && written.draw == 0);
        CHECK(CountWriters(plan, step + 11 > 19 ? 19 : step + 11, 10, written) == 1 &&
              written.draw == 1);
    }

    Written shared;
    CHECK(CountWriters(plan, 10, 10, shared) == 2 && shared.vertex == Vec2d(7.0, 7.0));
}

// 범위와 겹치지 않는 component는 그리지 않고, 겹치는 것이 없어도 대상은 지운다.
TEST(WorldIntegration_TerrainTargetPlanSkipsWhatIsOutside) {
    const IntVec2 bases[] = {{-70, 0}, {0, 0}, {70, 0}};
    PlanCase plan(bases);
    plan.SetArea(Vec2d(1.0, 1.0), Vec2d(5.0, 5.0));
    REQUIRE(plan.Plan(TargetOf(16, 16, PixelFormat::RGBA8Unorm)));
    REQUIRE(plan.drawing.draws.Size() == 1);
    CHECK(plan.drawing.draws[0].sources[0] == TextureOf(1));
    CHECK(plan.drawing.draws[0].scissor.width == 16 && plan.drawing.draws[0].scissor.height == 16);
    plan.SetArea(Vec2d(1000.0, 1.0), Vec2d(1005.0, 5.0));
    REQUIRE(plan.Plan(TargetOf(16, 16, PixelFormat::RGBA8Unorm)));
    CHECK(plan.drawing.draws.IsEmpty() && plan.drawing.slices.Size() == 1);

    // 그리지 않는 component는 텍스처가 없어도 되고, 이웃으로는 있다.
    const IntVec2 pair[] = {{0, 0}, {Quads, 0}};
    PlanCase partial(pair);
    partial.components[1].isDrawn = false;
    partial.textures[1] = {};
    partial.SetArea(Vec2d(1.0, 1.0), Vec2d(7.0, 5.0));
    REQUIRE(partial.Plan(TargetOf(16, 16, PixelFormat::RGBA8Unorm)));
    REQUIRE(partial.drawing.draws.Size() == 1);
    CHECK(partial.drawing.draws[0].sources[0] == TextureOf(0));
    CHECK(partial.drawing.draws[0].constants.limits.z == 7.0f);
    partial.components[1].isDrawn = true;
    CHECK(partial.Plan(TargetOf(16, 16, PixelFormat::RGBA8Unorm)).Error() ==
          ErrorCode::InvalidArgument);

    PlanCase empty(Span<const IntVec2>{});
    empty.SetArea(Vec2d(0.0, 0.0), Vec2d(1.0, 1.0));
    REQUIRE(empty.Plan(TargetOf(4, 4, PixelFormat::RGBA8Unorm)));
    CHECK(empty.drawing.draws.IsEmpty() && empty.drawing.slices.Size() == 1);
}

// layer는 채널 순서로 놓이고 층을 넘어간다. 없는 layer는 0, 쓰지 않는 채널은 B까지 0, 알파는 1이다.
TEST(WorldIntegration_TerrainTargetPlanPlacesLayers) {
    const IntVec2 bases[] = {{0, 0}, {Quads, 0}};
    PlanCase plan(bases);
    plan.SetArea(Vec2d(-0.5, -0.5), Vec2d(14.5, 7.5));
    plan.wanted.layerCount = 5;
    plan.sources.Clear();
    plan.textures.Clear();
    // 첫 component에는 layer 0, 3, 4가 있고 둘째에는 layer 1만 있다.
    const uint32 channels[2][5] = {{2, 9, 9, 1, 3}, {9, 0, 9, 9, 9}};
    for (uint32 component = 0; component < 2; ++component) {
        for (uint32 layer = 0; layer < 5; ++layer) {
            const uint32 channel = channels[component][layer];
            const render::RenderHandle texture =
                channel == 9 ? render::RenderHandle{} : TextureOf(component * 5 + layer);
            CHECK(plan.sources.TryPushBack(
                SceneTerrainTargetSource{texture.slot, channel == 9 ? 0u : channel}));
            CHECK(plan.textures.TryPushBack(texture));
        }
    }

    REQUIRE(plan.Plan(TargetOf(15, 8, PixelFormat::RGBA8Unorm, 3)));
    CHECK(plan.drawing.isWeight);
    // 넷을 담는 층은 알파도 0으로 지운다. 하나를 담는 층과 남는 층의 알파는 1이다.
    REQUIRE(plan.drawing.slices.Size() == 3);
    CHECK(plan.drawing.slices[0].a == 0.0f && plan.drawing.slices[1].a == 1.0f &&
          plan.drawing.slices[2].a == 1.0f);
    // 둘째 component는 둘째 층에 그릴 것이 없다.
    REQUIRE(plan.drawing.draws.Size() == 3);
    constexpr uint32 First = render::TerrainTargetChannelFirst;
    const render::TerrainTargetDraw& left = plan.drawing.draws[0];
    CHECK(left.slice == 0 && left.constants.channels.x == First + 2 &&
          left.constants.channels.y == render::TerrainTargetChannelZero &&
          left.constants.channels.z == render::TerrainTargetChannelZero &&
          left.constants.channels.w == First + 1);
    CHECK(left.sources[0] == TextureOf(0) && left.sources[1].IsNull() &&
          left.sources[3] == TextureOf(3));
    const render::TerrainTargetDraw& right = plan.drawing.draws[1];
    CHECK(right.slice == 0 && right.constants.channels.x == render::TerrainTargetChannelZero &&
          right.constants.channels.y == First && right.sources[1] == TextureOf(6));
    const render::TerrainTargetDraw& second = plan.drawing.draws[2];
    CHECK(second.slice == 1 && second.constants.channels.x == First + 3 &&
          second.constants.channels.y == render::TerrainTargetChannelZero &&
          second.constants.channels.z == render::TerrainTargetChannelZero &&
          second.constants.channels.w == render::TerrainTargetChannelOne);
    CHECK(second.sources[0] == TextureOf(4));

    // 채널이 둘인 형식은 층이 셋 있어야 한다.
    CHECK(plan.Plan(TargetOf(15, 8, PixelFormat::RG8Unorm, 2)).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(plan.Plan(TargetOf(15, 8, PixelFormat::RG8Unorm, 3)));
    CHECK(plan.Plan(TargetOf(15, 8, PixelFormat::RGBA8Unorm)).Error() ==
          ErrorCode::InvalidArgument);
}

// 받을 수 없는 값은 앞의 목록을 그대로 둔다.
TEST(WorldIntegration_TerrainTargetPlanRejectsBadValues) {
    const IntVec2 bases[] = {{0, 0}, {Quads, 0}};
    PlanCase plan(bases);
    const Vec2d low(-0.5, -0.5);
    const Vec2d high(14.5, 7.5);
    const RenderTargetWriteTarget target = TargetOf(15, 8, PixelFormat::RGBA8Unorm);
    plan.SetArea(low, high);
    REQUIRE(plan.Plan(target));
    const auto fails = [&plan](const RenderTargetWriteTarget& wanted) noexcept {
        return plan.Plan(wanted).Error() == ErrorCode::InvalidArgument &&
               plan.drawing.draws.Size() == 2;
    };

    // 한 변이 0이거나, 두 변이 나란하거나, 유한하지 않다.
    plan.SetArea(low, Vec2d(high.x, low.y));
    CHECK(fails(target));
    plan.wanted.right = Vec2d(10.0, 10.0);
    plan.wanted.down = Vec2d(-5.0, -5.0);
    CHECK(fails(target));
    plan.SetArea(low, Vec2d(platform::PlatformMath::QuietNaN<double>(), 1.0));
    CHECK(fails(target));
    plan.SetArea(low, Vec2d(platform::PlatformMath::Infinity<double>(), 1.0));
    CHECK(fails(target));
    plan.SetArea(low, Vec2d(1.0e300, 1.0e300));
    CHECK(fails(target));

    // 높이의 형식과 차원이다.
    plan.SetArea(low, high);
    CHECK(fails(TargetOf(15, 8, PixelFormat::R8Unorm)));
    CHECK(fails(TargetOf(15, 8, PixelFormat::RGBA8Unorm, 2)));
    RenderTargetWriteTarget cube = TargetOf(8, 8, PixelFormat::RGBA8Unorm);
    cube.dimension = graphics::TextureDimension::TextureCube;
    cube.slices = 6;
    CHECK(fails(cube));
    plan.wanted.channels = TerrainHeightChannels::Red;
    CHECK(fails(target));
    REQUIRE(plan.Plan(TargetOf(15, 8, PixelFormat::RGBA16Float)));
    // 16 bit float만 65504에서 자른다.
    CHECK(plan.drawing.draws[0].constants.channels.x ==
          static_cast<uint32>(render::TerrainTargetHeightEncoding::RedHalf));
    REQUIRE(plan.Plan(TargetOf(15, 8, PixelFormat::RGBA32Float)));
    CHECK(plan.drawing.draws[0].constants.channels.x ==
          static_cast<uint32>(render::TerrainTargetHeightEncoding::Red));
    plan.wanted.channels = TerrainHeightChannels::RedGreen;

    // 텍스처가 없는 높이, 수와 순서가 맞지 않는 목록이다.
    plan.textures[1] = {};
    CHECK(fails(target));
    plan.textures[1] = TextureOf(1);
    plan.components[1].sectionBase = plan.components[0].sectionBase;
    CHECK(fails(target));
    plan.components[1].sectionBase = IntVec2(Quads, 0);
    CHECK(plan.sources.TryPushBack(SceneTerrainTargetSource{}));
    CHECK(fails(target));
}

TEST(WorldIntegration_TerrainTargetPlanAllocationFailure) {
    const IntVec2 bases[] = {{0, 0}, {Quads, 0}};
    PlanCase plan(bases);
    plan.SetArea(Vec2d(-0.5, -0.5), Vec2d(14.5, 7.5));
    plan.wanted.components = plan.components.View();
    plan.wanted.sources = plan.sources.View();
    bool succeeded = false;
    for (uint32 failAt = 0; !succeeded && failAt < 16; ++failAt) {
        NFailAllocator failing(PlanAllocator());
        failing.FailOnAttempt(failAt + 1);
        render::TerrainTargetDrawing drawing(failing);
        auto planned = PlanTerrainTarget(plan.wanted, TargetOf(15, 8, PixelFormat::RGBA8Unorm),
                                         plan.textures.View(), drawing);
        succeeded = planned.IsOk();
        CHECK(succeeded || (planned.Error() == ErrorCode::OutOfMemory && drawing.draws.IsEmpty() &&
                            drawing.slices.IsEmpty()));
        CHECK(!succeeded || failAt > 0);
    }

    CHECK(succeeded);
}

TEST(WorldIntegration_TerrainTargetFormats) {
    CHECK(TerrainWeightChannels(PixelFormat::R8Unorm) == 1 &&
          TerrainWeightChannels(PixelFormat::R16Float) == 1 &&
          TerrainWeightChannels(PixelFormat::R32Float) == 1);
    CHECK(TerrainWeightChannels(PixelFormat::RG8Unorm) == 2 &&
          TerrainWeightChannels(PixelFormat::RG16Float) == 2 &&
          TerrainWeightChannels(PixelFormat::RG32Float) == 2);
    CHECK(TerrainWeightChannels(PixelFormat::RGBA8Unorm) == 4 &&
          TerrainWeightChannels(PixelFormat::RGBA16Float) == 4 &&
          TerrainWeightChannels(PixelFormat::RGBA32Float) == 4);
    // 감마로 바꾸는 형식은 weight가 달라진다.
    CHECK(TerrainWeightChannels(PixelFormat::RGBA8UnormSrgb) == 0 &&
          TerrainWeightChannels(PixelFormat::R8Uint) == 0 &&
          TerrainWeightChannels(PixelFormat::Unknown) == 0);
    CHECK(StoresTerrainHeightInRed(PixelFormat::R32Float, TerrainHeightChannels::RedGreen));
    CHECK(!StoresTerrainHeightInRed(PixelFormat::RGBA8Unorm, TerrainHeightChannels::RedGreen));
    CHECK(CanHoldTerrainHeights(PixelFormat::RGBA8Unorm, TerrainHeightChannels::RedGreen) &&
          !CanHoldTerrainHeights(PixelFormat::RGBA8Unorm, TerrainHeightChannels::Red) &&
          !CanHoldTerrainHeights(PixelFormat::RG8Unorm, TerrainHeightChannels::RedGreen));
}

} // namespace rocks::test
