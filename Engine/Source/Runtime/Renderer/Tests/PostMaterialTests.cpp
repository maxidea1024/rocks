#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialPostProcessTraits.h>
#include <Renderer/PostMaterials.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

#include "RendererTestMaterials.h"

// 후처리 머티리얼의 장치 없는 규칙 시험이다(Docs/Design/Renderer 51.9.6절 PP6c — UE
// PostProcessMaterial.cpp).
using namespace rocks;
using material::BlendableLocation;
using material::StencilCompare;

namespace post_material_tests_file {

namespace {

render::PostMaterialItem Item(uint32 id, BlendableLocation location, int32 priority,
                              uint32 order) noexcept {
    render::PostMaterialItem item;
    item.material = render::RenderMaterialId{SlotHandle{id, 1}};
    item.location = location;
    item.priority = priority;
    item.order = order;
    return item;
}

bool Same(const shader::ShaderFloat4& value, float x, float y, float z, float w) noexcept {
    return value.x == x && value.y == y && value.z == z && value.w == w;
}

render::RenderMaterialId Material(uint32 index) noexcept {
    return render::RenderMaterialId{SlotHandle{index, 1}};
}

render::ViewDesc PostView(uint32 index) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{index, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(64, 64);
    desc.bufferSize = desc.renderSize;
    desc.outputSize = desc.renderSize;
    return desc;
}

} // namespace

// 한 자리 안에서는 priority 오름차순이고 같으면 목록 순서다. tone map을 대신하는 것은 하나뿐이다.
TEST(Renderer_PostMaterialOrderAndLocations) {
    render::PostMaterialItem items[] = {
        Item(1, BlendableLocation::SceneColorBeforeBloom, 5, 0),
        Item(2, BlendableLocation::SceneColorAfterTonemapping, 0, 1),
        Item(3, BlendableLocation::SceneColorBeforeBloom, -1, 2),
        Item(4, BlendableLocation::ReplacingTonemapper, 2, 3),
        Item(5, BlendableLocation::SceneColorBeforeBloom, 5, 4),
        Item(6, BlendableLocation::ReplacingTonemapper, 1, 5),
        Item(7, BlendableLocation::SceneColorBeforeBloom, 0, 6),
    };
    render::SortPostMaterials(Span<render::PostMaterialItem>(items));
    const Span<const render::PostMaterialItem> sorted(items);
    const auto bloom = render::PostMaterialsAt(sorted, BlendableLocation::SceneColorBeforeBloom);
    REQUIRE(bloom.Size() == 4);
    CHECK(bloom[0].material.slot.index == 3);
    CHECK(bloom[1].material.slot.index == 7);
    CHECK(bloom[2].material.slot.index == 1);
    CHECK(bloom[3].material.slot.index == 5);
    const auto replacing = render::PostMaterialsAt(sorted, BlendableLocation::ReplacingTonemapper);
    REQUIRE(replacing.Size() == 1);
    CHECK(replacing[0].material.slot.index == 6);
    CHECK(render::PostMaterialsAt(sorted, BlendableLocation::SceneColorAfterTonemapping).Size() ==
          1);
    CHECK(
        render::PostMaterialsAt(sorted, BlendableLocation::SceneColorBeforeDepthOfField).IsEmpty());
    CHECK(render::PostMaterialsAt({}, BlendableLocation::SceneColorBeforeBloom).IsEmpty());
}

// 섞는 조건과 blend mode마다의 상태다.
TEST(Renderer_PostMaterialBlendStates) {
    using graphics::BlendFactor;
    render::ViewPostMaterialSettings settings;
    const BlendMode blending[] = {BlendMode::Translucent, BlendMode::Additive, BlendMode::Modulate,
                                  BlendMode::AlphaComposite, BlendMode::AlphaHoldout};
    for (const BlendMode mode : blending) {
        CHECK(render::PostMaterialBlends(mode, true, settings));
        CHECK(!render::PostMaterialBlends(mode, false, settings));
        render::ViewPostMaterialSettings off = settings;
        off.blendModes = false;
        CHECK(!render::PostMaterialBlends(mode, true, off));
        CHECK(render::PostMaterialBlend(mode).enable);
    }

    CHECK(!render::PostMaterialBlends(BlendMode::Opaque, true, settings));
    CHECK(!render::PostMaterialBlends(BlendMode::Masked, true, settings));
    CHECK(!render::PostMaterialBlend(BlendMode::Opaque).enable);
    const graphics::ColorTargetBlend translucent =
        render::PostMaterialBlend(BlendMode::Translucent);
    CHECK(translucent.sourceColor == BlendFactor::SourceAlpha &&
          translucent.destinationColor == BlendFactor::InverseSourceAlpha);
    CHECK(translucent.sourceAlpha == BlendFactor::Zero &&
          translucent.destinationAlpha == BlendFactor::One);
    CHECK((translucent.writeMask & graphics::ColorWriteMask::Alpha) == graphics::ColorWriteMask{});
    const graphics::ColorTargetBlend modulate = render::PostMaterialBlend(BlendMode::Modulate);
    CHECK(modulate.sourceColor == BlendFactor::DestinationColor &&
          modulate.destinationColor == BlendFactor::Zero);
    const graphics::ColorTargetBlend composite =
        render::PostMaterialBlend(BlendMode::AlphaComposite);
    CHECK(composite.sourceColor == BlendFactor::One && composite.sourceAlpha == BlendFactor::One);
    CHECK(composite.writeMask == graphics::ColorWriteMask::All);
    const graphics::ColorTargetBlend holdout = render::PostMaterialBlend(BlendMode::AlphaHoldout);
    CHECK(holdout.sourceColor == BlendFactor::Zero &&
          holdout.destinationColor == BlendFactor::InverseSourceAlpha);
}

// 스텐실 관계 여덟이 "기준 OP 저장 값"과 같다.
TEST(Renderer_PostMaterialStencilCompare) {
    const uint8 stored[] = {0, 4, 5, 6, 255};
    for (const uint8 value : stored) {
        constexpr uint8 Reference = 5;
        const auto passes = [&](StencilCompare compare) noexcept {
            return render::PostMaterialStencilPasses(compare, Reference, value);
        };
        CHECK(passes(StencilCompare::Less) == (Reference < value));
        CHECK(passes(StencilCompare::LessEqual) == (Reference <= value));
        CHECK(passes(StencilCompare::Greater) == (Reference > value));
        CHECK(passes(StencilCompare::GreaterEqual) == (Reference >= value));
        CHECK(passes(StencilCompare::Equal) == (Reference == value));
        CHECK(passes(StencilCompare::NotEqual) == (Reference != value));
        CHECK(!passes(StencilCompare::Never));
        CHECK(passes(StencilCompare::Always));
    }
}

// 사용자 장면 텍스처: 나눗수, 크기, 이름 바꾸기, 가장 나중에 쓴 것.
TEST(Renderer_PostMaterialUserSceneTextures) {
    CHECK(render::UserSceneTextureDivisor(IntVec2(0, 0), nullptr) == IntVec2(1, 1));
    CHECK(render::UserSceneTextureDivisor(IntVec2(2, -3), nullptr) == IntVec2(2, 1));
    const IntVec2 input(4, 2);
    CHECK(render::UserSceneTextureDivisor(IntVec2(0, 3), &input) == IntVec2(4, 6));
    CHECK(render::UserSceneTextureDivisor(IntVec2(-2, -8), &input) == IntVec2(2, 1));
    const int32 huge = 0x7fffffff;
    CHECK(render::UserSceneTextureSize(
              IntVec2(640, 360), render::UserSceneTextureDivisor(IntVec2(huge, -huge), &input)) ==
          IntVec2(1, 360));
    CHECK(render::UserSceneTextureSize(IntVec2(641, 360), IntVec2(2, 7)) == IntVec2(321, 52));

    SystemAllocator allocator;
    NamePool pool(allocator);
    REQUIRE(pool.Initialize(NamePoolConfig{}));
    auto bloomName = pool.TryIntern("Bloom");
    auto blurName = pool.TryIntern("Blur");
    REQUIRE(bloomName);
    REQUIRE(blurName);
    const Name bloom = bloomName.Value();
    const Name blur = blurName.Value();
    const render::RenderUserSceneTextureOverride overrides[] = {{bloom, blur}};
    const Span<const render::RenderUserSceneTextureOverride> list(overrides);
    CHECK(render::ResolveUserSceneTextureName(bloom, list) == blur);
    CHECK(render::ResolveUserSceneTextureName(blur, list) == blur);
    CHECK(render::ResolveUserSceneTextureName(bloom, {}) == bloom);

    render::UserSceneTextureStore<uint32> store(allocator);
    CHECK(store.Latest(bloom) == nullptr);
    REQUIRE(store.Write(bloom, IntVec2(1, 1), IntVec2(640, 360), 10));
    REQUIRE(store.Write(bloom, IntVec2(2, 2), IntVec2(320, 180), 11));
    REQUIRE(store.Latest(bloom) != nullptr);
    CHECK(store.Latest(bloom)->texture == 11);
    // 다시 쓰면 그것이 가장 나중 것이다.
    REQUIRE(store.Write(bloom, IntVec2(1, 1), IntVec2(640, 360), 12));
    CHECK(store.Latest(bloom)->texture == 12);
    CHECK(store.Latest(bloom)->divisor == IntVec2(1, 1));
    REQUIRE(store.Find(bloom, IntVec2(2, 2)) != nullptr);
    CHECK(store.Find(bloom, IntVec2(2, 2))->texture == 11);
    CHECK(store.Find(blur, IntVec2(1, 1)) == nullptr);
}

// 상수 칸: 사각형과 텍스처 크기 그대로이고, 없는 입력은 1×1이다.
TEST(Renderer_PostMaterialSlotConstants) {
    shader::ShaderFloat4 region{};
    shader::ShaderFloat4 extent{};
    render::PostMaterialSlotConstants(
        render::PostMaterialRect{IntVec2(16, 8), IntVec2(640, 360), IntVec2(1024, 512)}, region,
        extent);
    CHECK(Same(region, 16.0f, 8.0f, 640.0f, 360.0f));
    CHECK(Same(extent, 1024.0f, 512.0f, 1.0f / 1024.0f, 1.0f / 512.0f));
    render::PostMaterialSlotConstants(render::PostMaterialRect{}, region, extent);
    CHECK(Same(region, 0.0f, 0.0f, 1.0f, 1.0f));
    CHECK(Same(extent, 1.0f, 1.0f, 1.0f, 1.0f));
}

// 머티리얼 표는 후처리 속성을 복사하고, 값이 달라졌을 때만 revision을 올린다.
TEST(Renderer_PostMaterialSettingsCopiedAndRevised) {
    SystemAllocator allocator;
    renderer_test::ReadyMaterials ready(allocator);
    REQUIRE(ready.ready);
    renderer_test::TestMaterialOptions options;
    options.domain = MaterialDomain::PostProcess;
    options.blendMode = BlendMode::Modulate;
    renderer_test::TestMaterial material(allocator, options);
    REQUIRE(material.ready);
    render::RenderMaterialDesc desc = material.Desc();
    {
        material::MaterialPostProcessTraits traits;
        traits.location = BlendableLocation::SceneColorBeforeBloom;
        traits.priority = 3;
        desc.postProcess = &traits;
        REQUIRE(ready.table.Add(Material(5), desc));
    }

    const render::RenderMaterial* added = ready.table.Find(Material(5));
    REQUIRE(added != nullptr);
    CHECK(added->verdict == render::RenderMaterialVerdict::Draw);
    CHECK(added->hasPostProcess && added->postProcess.priority == 3);
    CHECK(added->postProcess.location == BlendableLocation::SceneColorBeforeBloom);
    const uint64 revision = added->revision;
    material::MaterialPostProcessTraits traits = added->postProcess;
    render::RenderMaterialUpdate update;
    update.id = Material(5);
    update.parameters = desc.parameters;
    update.textures = desc.textures;
    update.textureExtents = desc.textureExtents;
    update.postProcess = &traits;
    REQUIRE(ready.table.Update(update));
    CHECK(added->revision == revision);
    traits.stencilTest = true;
    REQUIRE(ready.table.Update(update));
    CHECK(added->revision > revision && added->postProcess.stencilTest);
    update.postProcess = nullptr;
    REQUIRE(ready.table.Update(update));
    CHECK(!added->hasPostProcess && !added->postProcess.stencilTest);
}

// view 목록은 정렬해 모으고, 그릴 수 없는 것(표에 없음·다른 영역·속성 없음)은 뺀다. 후처리가 없는
// view와 설정을 끈 view는 비었다.
TEST(Renderer_PostMaterialGather) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, render::RendererDesc{&scheduler, 2});
    // 후처리가 없는 보기 모드(Wireframe)를 장치가 그릴 수 있다고 알린다.
    renderer.SetWireframeFill(true);
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterialOptions post;
    post.domain = MaterialDomain::PostProcess;
    renderer_test::TestMaterial late(allocator, post);
    renderer_test::TestMaterial early(allocator, post);
    renderer_test::TestMaterial bare(allocator, post);
    renderer_test::TestMaterial surface(allocator, {});
    REQUIRE(late.ready && early.ready && bare.ready && surface.ready);
    material::MaterialPostProcessTraits lateTraits;
    lateTraits.priority = 9;
    material::MaterialPostProcessTraits earlyTraits;
    earlyTraits.priority = -9;
    render::RenderMaterialAdd adds[] = {{Material(0), late.Desc()},
                                        {Material(1), early.Desc()},
                                        {Material(2), bare.Desc()},
                                        {Material(3), surface.Desc()}};
    adds[0].desc.postProcess = &lateTraits;
    adds[1].desc.postProcess = &earlyTraits;
    adds[3].desc.postProcess = &earlyTraits;
    const render::ViewPostMaterial list[] = {
        {Material(0), {}}, {Material(3), {}}, {render::RenderMaterialId{}, {}},
        {Material(2), {}}, {Material(9), {}}, {Material(1), {}}};
    render::ViewDesc views[] = {PostView(0), PostView(1), PostView(2)};
    for (render::ViewDesc& view : views) {
        view.postMaterials = list;
    }

    views[1].postMaterialSettings.enabled = false;
    views[2].viewMode = render::RenderViewMode::Wireframe;
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{7, 1, 0};
    packet.views = views;
    packet.changes.materialAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 3);
    const Array<render::PostMaterialItem>& items = renderer.Views()[0].postMaterials;
    REQUIRE(items.Size() == 2);
    CHECK(items[0].material == Material(1) && items[0].priority == -9 && items[0].order == 5);
    CHECK(items[1].material == Material(0) && items[1].priority == 9 && items[1].order == 0);
    CHECK(renderer.Views()[1].postMaterials.IsEmpty());
    CHECK(renderer.Views()[2].postMaterials.IsEmpty());

    // 다음 프레임에 목록이 없으면 남지 않는다.
    render::RendererFramePacket next;
    next.scene = packet.scene;
    render::ViewDesc plain[] = {PostView(0)};
    next.views = plain;
    REQUIRE(renderer.ApplyFrame(next, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(renderer.Views()[0].postMaterials.IsEmpty());
}

// view만의 값은 그 view의 상수만 바꾼다. 길이가 다른 값은 머티리얼 자신의 값으로 그린다(51.9.7절
// PP6d).
TEST(Renderer_PostMaterialParameters) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, render::RendererDesc{&scheduler, 2});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterialOptions options;
    options.domain = MaterialDomain::PostProcess;
    options.usesParameter = true;
    renderer_test::TestMaterial tint(allocator, options);
    REQUIRE(tint.ready);
    material::MaterialPostProcessTraits traits;
    render::RenderMaterialAdd adds[] = {{Material(0), tint.Desc()}};
    adds[0].desc.postProcess = &traits;
    // 맞는 값과, 길이가 다른 값이다.
    const Vec4d values[] = {Vec4d(2.0, 0.0, 0.0, -3.0)};
    const Vec4d longer[] = {Vec4d(), Vec4d()};
    const render::ViewPostMaterial list[] = {
        {Material(0), {}}, {Material(0), values}, {Material(0), longer}};
    render::ViewDesc views[] = {PostView(0)};
    views[0].postMaterials = list;
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{7, 1, 0};
    packet.views = views;
    packet.changes.materialAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 1);
    const render::RenderViewResult& result = renderer.Views()[0];
    REQUIRE(result.postMaterials.Size() == 3);
    CHECK(result.postMaterials[0].constantCount == 0);
    REQUIRE(result.postMaterials[1].constantCount == 4);
    CHECK(result.postMaterials[2].constantCount == 0);
    REQUIRE(result.postMaterialConstants.Size() == 4);
    const float* constants =
        result.postMaterialConstants.Data() + result.postMaterials[1].constantOffset;
    CHECK(constants[0] == 2.0f && constants[1] == 0.0f && constants[2] == 0.0f &&
          constants[3] == -3.0f);
    // 공유하는 머티리얼은 그대로다.
    const render::RenderMaterial* shared = renderer.Materials().Find(Material(0));
    REQUIRE(shared != nullptr && shared->constants.Size() == 4);
    CHECK(shared->constants[0] == 0.25f && shared->constants[3] == 1.0f);
}

} // namespace post_material_tests_file
