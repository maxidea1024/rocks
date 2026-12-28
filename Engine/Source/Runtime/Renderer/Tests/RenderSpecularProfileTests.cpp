#include "RendererTestMaterials.h"

#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderSpecularProfileTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/SpecularProfileAtlas.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// specular profile 표와 atlas CPU 값 시험이다(Docs/Design/LayeredSurface 12.3절): 흰 기본 행, 지운
// 행의 재사용, 머티리얼 행 상수와 override, 렌더러 적용 순서, 흰 slice와 곡선 행의 값, 텍스처 밉.
using namespace rocks;

namespace render_specular_profile_tests_file {

using render::RenderMaterialId;
using render::RenderSpecularProfileId;
using render::RenderSpecularProfileTable;

constexpr render::RenderSceneId Scene{14, 1, 0};
constexpr uint32 FrameSlots = 2;

RenderSpecularProfileId Profile(uint32 index, uint32 generation = 1) noexcept {
    return RenderSpecularProfileId{SlotHandle{index, generation}};
}

RenderMaterialId Material(uint32 index) noexcept {
    return RenderMaterialId{SlotHandle{index, 1}};
}

float RowValue(uint32 row) noexcept {
    return static_cast<float>(row) / material::SpecularProfileRowDivisor;
}

// 표본 번호와 구별 값을 담은 곡선이다.
struct TestProfile {
    explicit TestProfile(float offset) noexcept {
        for (uint32 index = 0; index < render::RenderSpecularProfileSamples; ++index) {
            const float value = static_cast<float>(index) + offset;
            samples[index] = render::RenderSpecularProfileSample{
                {value, value + 1.0f, value + 2.0f}, {value + 3.0f, value + 4.0f, value + 5.0f}};
        }
    }

    render::RenderSpecularProfileDesc Desc(bool halfVector = false) const noexcept {
        render::RenderSpecularProfileDesc desc;
        desc.curves = Span<const render::RenderSpecularProfileSample>(
            samples, render::RenderSpecularProfileSamples);
        desc.halfVector = halfVector;
        return desc;
    }

    render::RenderSpecularProfileSample samples[render::RenderSpecularProfileSamples];
};

TEST(RenderSpecularProfile_RowsAndRevision) {
    SystemAllocator allocator;
    RenderSpecularProfileTable table(allocator);
    REQUIRE(table.Ready());
    REQUIRE(table.RowCount() == 1);
    const render::RenderSpecularProfileRow& standard = table.Row(render::DefaultSpecularProfileRow);
    REQUIRE(standard.curves.Size() == render::RenderSpecularProfileSamples);
    const render::RenderSpecularProfileSample white;
    CHECK(standard.curves[0] == white && standard.curves[512] == white);
    CHECK(white.view[0] == 1.0f && white.light[2] == 1.0f);
    CHECK(!standard.halfVector && standard.texture.texture.IsNull());

    const TestProfile a(0.0f);
    render::RenderSpecularProfileDesc desc = a.Desc(true);
    desc.texture.texture = render::RenderTextureRef{SlotHandle{3, 1}};
    const uint64 revision = table.Revision();
    REQUIRE(table.Add(Profile(0), desc));
    CHECK(table.Revision() > revision);
    CHECK(table.RowOf(Profile(0)) == 1);
    CHECK(table.Row(1).halfVector && !table.Row(1).texture.texture.IsNull());
    CHECK(table.Row(1).curves[7] == a.samples[7]);
    REQUIRE(table.Update(Profile(0), a.Desc()));
    CHECK(!table.Row(1).halfVector && table.Row(1).texture.texture.IsNull());

    // 지운 행은 흰색이고 다음 추가가 다시 쓴다.
    REQUIRE(table.Update(Profile(0), desc));
    REQUIRE(table.Remove(Profile(0)));
    CHECK(table.LiveCount() == 0);
    CHECK(!table.Row(1).halfVector && table.Row(1).texture.texture.IsNull());
    CHECK(table.Row(1).curves[7] == white);
    REQUIRE(table.Add(Profile(4), a.Desc()));
    CHECK(table.RowOf(Profile(4)) == 1);

    render::RenderSpecularProfileDesc shortCurves = a.Desc();
    shortCurves.curves = Span<const render::RenderSpecularProfileSample>(
        a.samples, render::RenderSpecularProfileSamples - 1);
    CHECK(table.Add(Profile(5), shortCurves).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Update(Profile(4), shortCurves).Error() == ErrorCode::InvalidArgument);
}

// 머티리얼 상수는 칸마다 그 profile 행/255다. override는 profile이 있는 칸만 바꾼다.
TEST(RenderSpecularProfile_MaterialRowsAndOverride) {
    SystemAllocator allocator;
    RenderSpecularProfileTable profiles(allocator);
    render::RenderMaterialTable materials(allocator);
    materials.SetSpecularProfiles(&profiles);
    renderer_test::TestMaterialContext context;
    materials.SetContext(&context.context);
    renderer_test::TestMaterialOptions options;
    options.specularProfiles = 2;
    renderer_test::TestMaterial source(allocator, options);
    REQUIRE(source.ready);
    const TestProfile value(0.0f);
    REQUIRE(profiles.Add(Profile(0), value.Desc()));
    REQUIRE(profiles.Add(Profile(1), value.Desc()));
    REQUIRE(profiles.Add(Profile(2), value.Desc()));

    render::RenderMaterialDesc desc = source.Desc();
    const RenderSpecularProfileId missing[] = {Profile(0), Profile(7)};
    desc.specularProfiles = missing;
    CHECK(materials.Add(Material(0), desc).Error() == ErrorCode::NotFound);
    const RenderSpecularProfileId one[] = {Profile(0)};
    desc.specularProfiles = one;
    CHECK(materials.Add(Material(0), desc).Error() == ErrorCode::InvalidArgument);
    CHECK(profiles.UserCount(Profile(0)) == 0);

    const RenderSpecularProfileId ids[] = {Profile(1), Profile(0)};
    desc.specularProfiles = ids;
    REQUIRE(materials.Add(Material(0), desc));
    const render::RenderMaterial* material = materials.Find(Material(0));
    REQUIRE(material != nullptr && material->constants.Size() == 8);
    CHECK(material->constants[4] == RowValue(2));
    CHECK(material->constants[5] == RowValue(1));
    CHECK(material->constants[6] == RowValue(render::DefaultSpecularProfileRow));
    CHECK(profiles.UserCount(Profile(0)) == 1 && profiles.UserCount(Profile(1)) == 1);

    render::RenderMaterialUpdate update;
    update.id = Material(0);
    update.parameters = source.parameters.View();
    update.textures = source.textures.View();
    update.textureExtents = source.textureExtents.View();
    update.specularProfiles = ids;
    update.specularProfileOverride = Profile(2);
    REQUIRE(materials.Update(update));
    CHECK(material->constants[4] == RowValue(3) && material->constants[5] == RowValue(3));
    CHECK(material->constants[6] == RowValue(render::DefaultSpecularProfileRow));
    CHECK(profiles.UserCount(Profile(2)) == 1);
    REQUIRE(materials.Remove(Material(0)));
    CHECK(profiles.UserCount(Profile(0)) == 0 && profiles.UserCount(Profile(2)) == 0);
}

// 같은 packet에서 profile 추가 → 머티리얼 추가, 머티리얼 제거 → profile 제거가 된다.
TEST(RenderSpecularProfile_RendererApplyOrder) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, FrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterialOptions options;
    options.specularProfiles = 1;
    renderer_test::TestMaterial source(allocator, options);
    REQUIRE(source.ready);
    const TestProfile a(0.0f);
    const render::RenderSpecularProfileAdd profileAdds[] = {{Profile(0), a.Desc()}};
    const RenderSpecularProfileId ids[] = {Profile(0)};
    render::RenderMaterialDesc desc = source.Desc();
    desc.specularProfiles = ids;
    const render::RenderMaterialAdd materialAdds[] = {{Material(0), desc}};
    render::RendererFramePacket first;
    first.scene = Scene;
    first.changes.specularProfileAdds = profileAdds;
    first.changes.materialAdds = materialAdds;
    CHECK(render::HasSceneChanges(first.changes));
    REQUIRE(renderer.ApplyFrame(first, 1));
    CHECK(renderer.MaterialContractViolations() == 0);
    const render::RenderMaterial* material = renderer.Materials().Find(Material(0));
    REQUIRE(material != nullptr && material->constants.Size() == 8);
    CHECK(material->constants[4] == RowValue(1));

    const render::RenderSpecularProfileUpdate updates[] = {{Profile(0), a.Desc(true)}};
    render::RendererFramePacket second;
    second.scene = Scene;
    second.changes.specularProfileUpdates = updates;
    second.changes.specularProfileRemoves = ids;
    CHECK(render::HasSharedContentChanges(second.changes));
    REQUIRE(renderer.ApplyFrame(second, 2));
    CHECK(renderer.MaterialContractViolations() == 1);
    REQUIRE(renderer.SpecularProfiles().Contains(Profile(0)));
    CHECK(renderer.SpecularProfiles().Row(1).halfVector);

    const RenderMaterialId materialRemoves[] = {Material(0)};
    render::RendererFramePacket third;
    third.scene = Scene;
    third.changes.materialRemoves = materialRemoves;
    third.changes.specularProfileRemoves = ids;
    REQUIRE(renderer.ApplyFrame(third, 3));
    CHECK(renderer.MaterialContractViolations() == 1);
    CHECK(!renderer.SpecularProfiles().Contains(Profile(0)));
}

// 흰 slice는 표 둘이 1이고 찾는 방식 행이 0이다. 곡선 행은 표본 그대로이고 음수·NaN은 0, 큰 값은
// half 최댓값이다.
TEST(RenderSpecularProfile_AtlasValues) {
    constexpr uint32 Resolution = 64;
    CHECK(render::SpecularProfileAtlasHeight(Resolution) == 129);
    SystemAllocator allocator;
    Array<uint16> slice(allocator);
    REQUIRE(slice.TryResize(render::SpecularProfileSliceValues(Resolution)));
    const Span<uint16> all(slice.Data(), slice.Size());
    REQUIRE(render::BuildWhiteSpecularProfile(Resolution, all));
    const usize formatRow = usize{Resolution} * 2 * Resolution * 4;
    CHECK(Float16{slice[0]}.ToFloat() == 1.0f);
    CHECK(Float16{slice[formatRow - 2]}.ToFloat() == 1.0f);
    CHECK(Float16{slice[formatRow]}.ToFloat() == 0.0f);
    CHECK(render::BuildWhiteSpecularProfile(Resolution + 1, all).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(render::BuildWhiteSpecularProfile(Resolution * 2, all).Error() ==
          ErrorCode::InvalidArgument);

    RenderSpecularProfileTable table(allocator);
    TestProfile profile(0.0f);
    profile.samples[1].view[0] = -1.0f;
    profile.samples[1].view[1] = platform::PlatformMath::QuietNaN<float>();
    profile.samples[1].light[2] = 1.0e9f;
    REQUIRE(table.Add(Profile(0), profile.Desc()));
    Array<uint16> curves(allocator);
    REQUIRE(curves.TryResize(render::SpecularProfileCurveValues));
    const Span<uint16> rows(curves.Data(), curves.Size());
    REQUIRE(render::BuildSpecularProfileCurves(table.Row(1), rows));
    constexpr usize LightRow = usize{render::RenderSpecularProfileSamples} * 4;
    CHECK(Float16{curves[4 * 100]}.ToFloat() == 100.0f);
    CHECK(Float16{curves[4 * 100 + 2]}.ToFloat() == 102.0f);
    CHECK(Float16{curves[LightRow + 4 * 100 + 1]}.ToFloat() == 104.0f);
    CHECK(curves[4] == 0 && curves[5] == 0);
    CHECK(Float16{curves[LightRow + 4 + 2]}.ToFloat() == 65504.0f);
    CHECK(
        render::BuildSpecularProfileCurves(table.Row(1), Span<uint16>(curves.Data(), 4)).Error() ==
        ErrorCode::InvalidArgument);
}

TEST(RenderSpecularProfile_TextureMip) {
    render::RenderProfileTexture texture;
    texture.width = 64;
    texture.height = 32;
    texture.mips = 7;
    CHECK(render::SpecularProfileMip(texture, 64) == 0.0f);
    texture.width = 256;
    CHECK(render::SpecularProfileMip(texture, 64) == 2.0f);
    texture.mips = 2;
    CHECK(render::SpecularProfileMip(texture, 64) == 1.0f);
}

} // namespace render_specular_profile_tests_file
