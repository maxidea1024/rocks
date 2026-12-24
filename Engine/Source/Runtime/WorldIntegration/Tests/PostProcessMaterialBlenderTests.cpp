#include "PostProcessMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Rendering/PostProcessMaterialBlender.h>

// 가중 후처리 머티리얼 섞기 시험이다(Docs/Design/Renderer 51.9.7절 PP6d의 표).
using namespace rocks;
using namespace rocks::test::post_process_material_support;
using material::MaterialParameterType;
namespace post_process_material_blender_tests_file {

namespace {

constexpr AssetId Root{Guid{0x5050424c454e4401ull, 1}};
constexpr AssetId OtherRoot{Guid{0x5050424c454e4401ull, 2}};

render::RenderMaterialId Id(uint32 index) noexcept {
    return render::RenderMaterialId{SlotHandle{index, 1}};
}

// 목록 항목의 파라미터 하나가 네 성분 모두 이 값인가다.
bool Is(const render::ViewPostMaterial& entry, usize parameter, double expected) noexcept {
    return parameter < entry.parameterValues.Size() &&
           entry.parameterValues[parameter] == Vec4d::Splat(expected);
}

} // namespace

// 처음 나온 인스턴스: 가중치 1이면 자기 값, 1 미만이면 기반에서 옮긴 값이다. 숫자가 아닌 값은
// 섞지 않는다.
TEST(PostProcessMaterialBlending_FirstInstance) {
    SystemAllocator allocator;
    PostMaterialFixture rain(allocator, Root, true);
    rain.Add(1, MaterialParameterType::Scalar, 0.0, 4.0);
    rain.Add(2, MaterialParameterType::Vector, 2.0, 6.0);
    rain.Add(3, MaterialParameterType::DoubleVector, 1000.0, 2000.0);
    rain.Add(4, MaterialParameterType::DynamicBool, 0.0, 1.0);
    REQUIRE(rain.ready);

    PostProcessMaterialBlender blender(allocator);
    REQUIRE(blender.Add(Id(1), rain.Info(), 1.0f));
    auto full = blender.Finish();
    REQUIRE(full && full.Value().Size() == 1);
    CHECK(full.Value()[0].material == Id(1));
    CHECK(full.Value()[0].parameterValues.IsEmpty());

    blender.Reset();
    REQUIRE(blender.Add(Id(1), rain.Info(), 0.25f));
    auto partial = blender.Finish();
    REQUIRE(partial && partial.Value().Size() == 1);
    REQUIRE(partial.Value()[0].parameterValues.Size() == 4);
    CHECK(Is(partial.Value()[0], 0, 1.0));
    CHECK(Is(partial.Value()[0], 1, 3.0));
    CHECK(Is(partial.Value()[0], 2, 1250.0));
    CHECK(Is(partial.Value()[0], 3, 1.0));

    // 가중치가 없으면 더하지 않는다.
    blender.Reset();
    REQUIRE(blender.Add(Id(1), rain.Info(), 0.0f));
    REQUIRE(blender.Add(Id(1), rain.Info(), -1.0f));
    auto none = blender.Finish();
    CHECK(none && none.Value().IsEmpty());
}

// 기반 머티리얼 자신은 가중치와 상관없이 자기 값이고, 이미 나온 뒤에는 아무것도 하지 않는다.
TEST(PostProcessMaterialBlending_BaseMaterialIsNeutral) {
    SystemAllocator allocator;
    PostMaterialFixture base(allocator, Root, false);
    base.Add(1, MaterialParameterType::Scalar, 2.0, 2.0);
    PostMaterialFixture rain(allocator, Root, true);
    rain.Add(1, MaterialParameterType::Scalar, 2.0, 10.0);
    REQUIRE(base.ready && rain.ready);

    PostProcessMaterialBlender blender(allocator);
    REQUIRE(blender.Add(Id(0), base.Info(), 0.5f));
    auto alone = blender.Finish();
    REQUIRE(alone && alone.Value().Size() == 1);
    CHECK(alone.Value()[0].material == Id(0) && alone.Value()[0].parameterValues.IsEmpty());

    REQUIRE(blender.Add(Id(1), rain.Info(), 0.25f));
    REQUIRE(blender.Add(Id(0), base.Info(), 1.0f));
    auto blended = blender.Finish();
    REQUIRE(blended && blended.Value().Size() == 1);
    CHECK(blended.Value()[0].material == Id(0));
    CHECK(Is(blended.Value()[0], 0, 4.0));
}

// 뒤의 인스턴스는 지금 값에서 자기 값으로 옮긴다. 표에 없는 파라미터는 기반 값으로 옮긴다. 텍스처를
// 주는 머티리얼은 처음 것이다.
TEST(PostProcessMaterialBlending_LaterInstancesLerp) {
    SystemAllocator allocator;
    PostMaterialFixture rain(allocator, Root, true);
    rain.Add(1, MaterialParameterType::Scalar, 0.0, 8.0);
    rain.Add(2, MaterialParameterType::Scalar, 1.0, 5.0);
    rain.Add(4, MaterialParameterType::Scalar, 0.0, 2.0);
    // static 변형이 달라 2번이 없고 3번이 더 있다.
    PostMaterialFixture storm(allocator, Root, true);
    storm.Add(1, MaterialParameterType::Scalar, 0.0, 0.0);
    storm.Add(3, MaterialParameterType::Scalar, 0.0, 9.0);
    storm.Add(4, MaterialParameterType::Scalar, 0.0, 6.0);
    REQUIRE(rain.ready && storm.ready);

    PostProcessMaterialBlender blender(allocator);
    REQUIRE(blender.Add(Id(1), rain.Info(), 1.0f));
    REQUIRE(blender.Add(Id(2), storm.Info(), 0.25f));
    auto list = blender.Finish();
    REQUIRE(list && list.Value().Size() == 1);
    CHECK(list.Value()[0].material == Id(1));
    REQUIRE(list.Value()[0].parameterValues.Size() == 3);
    CHECK(Is(list.Value()[0], 0, 6.0));
    CHECK(Is(list.Value()[0], 1, 4.0));
    CHECK(Is(list.Value()[0], 2, 3.0));

    // 가중치 1이면 뒤 인스턴스의 값이다.
    REQUIRE(blender.Add(Id(2), storm.Info(), 2.0f));
    auto replaced = blender.Finish();
    REQUIRE(replaced && replaced.Value().Size() == 1);
    CHECK(Is(replaced.Value()[0], 0, 0.0));
    CHECK(Is(replaced.Value()[0], 1, 1.0));
    CHECK(Is(replaced.Value()[0], 2, 6.0));
}

// 기반·자리·priority가 다르거나, blendable을 껐거나, 사용자 장면 텍스처에 쓰면 따로 그린다. 먼저 건
// 항목은 앞에 그대로 남는다.
TEST(PostProcessMaterialBlending_SeparateMaterials) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    auto heat = names.TryIntern("Heat");
    REQUIRE(heat);
    PostMaterialFixture rain(allocator, Root, true);
    PostMaterialFixture other(allocator, OtherRoot, true);
    PostMaterialFixture late(allocator, Root, true);
    late.traits.priority = 5;
    PostMaterialFixture early(allocator, Root, true);
    early.traits.location = material::BlendableLocation::SceneColorBeforeBloom;
    PostMaterialFixture writer(allocator, OtherRoot, true);
    writer.traits.userSceneTexture = heat.Value();
    PostMaterialFixture fixed(allocator, Root, true);
    fixed.traits.blendable = false;
    PostMaterialFixture* const all[] = {&rain, &other, &late, &early, &writer, &fixed};
    for (PostMaterialFixture* fixture : all) {
        fixture->Add(1, MaterialParameterType::Scalar, 0.0, 4.0);
        REQUIRE(fixture->ready);
    }

    const Vec4d hostValues[] = {Vec4d::Splat(7.0)};
    PostProcessMaterialBlender blender(allocator);
    REQUIRE(blender.AddFixed({Id(9), hostValues}));
    for (uint32 round = 0; round < 2; ++round) {
        for (uint32 index = 0; index < 6; ++index) {
            REQUIRE(blender.Add(Id(index), all[index]->Info(), 0.5f));
        }
    }

    auto list = blender.Finish();
    // 먼저 건 것 하나, 섞는 넷, 섞지 않는 둘이 두 번씩이다.
    REQUIRE(list && list.Value().Size() == 9);
    CHECK(list.Value()[0].material == Id(9) && Is(list.Value()[0], 0, 7.0));
    for (uint32 index = 0; index < 4; ++index) {
        CHECK(list.Value()[1 + index].material == Id(index));
        CHECK(Is(list.Value()[1 + index], 0, 3.0));
    }

    for (usize index = 5; index < 9; ++index) {
        CHECK(list.Value()[index].material == Id(index % 2 == 1 ? 4u : 5u));
        CHECK(Is(list.Value()[index], 0, 2.0));
    }

    // 후처리 머티리얼이 아니면 받지 않는다.
    MaterialRenderInfo surface = rain.Info();
    render::RenderMaterialDesc plain = *surface.desc;
    plain.postProcess = nullptr;
    surface.desc = &plain;
    CHECK(blender.Add(Id(0), surface, 1.0f).Error() == ErrorCode::InvalidArgument);
}

} // namespace post_process_material_blender_tests_file
