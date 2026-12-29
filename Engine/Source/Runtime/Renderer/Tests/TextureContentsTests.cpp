#include "../../RenderGraph/Tests/GraphTestSupport.h"
#include "../Private/TextureContents.h"

#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/TextureDimension.h>
#include <TestSupport/Test.h>

// 경로 추적의 누적이 텍스처가 바뀐 것을 아는 지문의 시험이다(Docs/Design/RayScene 10.7절).
using namespace rocks;
namespace texture_contents_tests_file {

namespace {

using render::testing::GraphBench;

graphics::TextureHandle Created(GraphBench& bench, uint32 mips) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2D;
    desc.width = 8;
    desc.height = 8;
    desc.mipLevels = mips;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    auto created = bench.device.CreateTexture(desc, {});
    CHECK(created);
    return created ? created.Value() : graphics::TextureHandle{};
}

} // namespace

// 스트리밍이 handle의 장치 텍스처를 바꿔도 handle은 그대로다. 지문은 mip 수를 따른다.
TEST(TextureContents_FollowsTheResidentMips) {
    GraphBench bench;
    auto reserved = bench.handles.Reserve(render::RenderResourceKind::Texture);
    REQUIRE(reserved);
    const render::RenderHandle handle = reserved.Value();
    const auto contents = [&bench](render::RenderHandle texture) noexcept {
        return render::TextureContents(bench.device, bench.handles,
                                       Span<const render::RenderHandle>(&texture, 1));
    };
    const uint64 missing = contents(render::RenderHandle{});
    const uint64 pending = contents(handle);
    REQUIRE(bench.handles.BindTexture(handle, Created(bench, 2)));
    const uint64 blurry = contents(handle);
    CHECK(contents(handle) == blurry);
    REQUIRE(bench.handles.ExchangeTexture(handle, Created(bench, 4)));
    const uint64 sharp = contents(handle);
    CHECK(missing != pending && pending != blurry && missing != blurry);
    CHECK(sharp != blurry && sharp != pending && sharp != missing);

    // 같은 mip 수로 돌아오면 같은 값이다. 어느 자리의 텍스처가 바뀌었는지도 구별한다.
    REQUIRE(bench.handles.ExchangeTexture(handle, Created(bench, 2)));
    CHECK(contents(handle) == blurry);
    const render::RenderHandle first[] = {handle, {}};
    const render::RenderHandle second[] = {{}, handle};
    CHECK(render::TextureContents(bench.device, bench.handles, first) !=
          render::TextureContents(bench.device, bench.handles, second));

    // mip 수가 같은 다른 텍스처도 구별한다.
    auto other = bench.handles.Reserve(render::RenderResourceKind::Texture);
    REQUIRE(other);
    REQUIRE(bench.handles.BindTexture(other.Value(), Created(bench, 2)));
    const uint64 replaced = contents(other.Value());
    CHECK(replaced != blurry);

    // 놓은 자리에 들어온 새 텍스처도 구별한다. 번호는 같고 세대만 다르다.
    REQUIRE(bench.handles.BeginRetire(other.Value()));
    REQUIRE(bench.handles.Remove(other.Value()));
    auto reused = bench.handles.Reserve(render::RenderResourceKind::Texture);
    REQUIRE(reused);
    REQUIRE(reused.Value().slot.index == other.Value().slot.index);
    REQUIRE(bench.handles.BindTexture(reused.Value(), Created(bench, 2)));
    CHECK(contents(reused.Value()) != replaced);

    // 장치가 mip 수를 알려 주지 않아도 들어온 것은 안다.
    auto unknown = bench.handles.Reserve(render::RenderResourceKind::Texture);
    REQUIRE(unknown);
    const uint64 waiting = contents(unknown.Value());
    REQUIRE(
        bench.handles.BindTexture(unknown.Value(), graphics::TextureHandle{SlotHandle{12345, 1}}));
    CHECK(contents(unknown.Value()) != waiting);
}

} // namespace texture_contents_tests_file
