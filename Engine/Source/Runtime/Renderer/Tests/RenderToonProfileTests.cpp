#include "RendererTestMaterials.h"

#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/ToonProfileDefaults.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderToonProfileTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/ToonProfileAtlas.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// toon profile 표와 atlas CPU 값 시험이다(Docs/Design/ToonShading 5절): 기본 행, 행 재사용, 변경
// 번호, 머티리얼 행 상수와 override(기본 표지는 행 0 그대로), 렌더러 적용 순서, 앞 다섯 행의
// 자리·단위·범위, 패턴 밉.
using namespace rocks;

namespace render_toon_profile_tests_file {

using render::RenderMaterialId;
using render::RenderToonProfileId;
using render::RenderToonProfileTable;

constexpr render::RenderSceneId Scene{13, 1, 0};
constexpr uint32 FrameSlots = 2;

RenderToonProfileId Profile(uint32 index, uint32 generation = 1) noexcept {
    return RenderToonProfileId{SlotHandle{index, generation}};
}

RenderMaterialId Material(uint32 index) noexcept {
    return RenderMaterialId{SlotHandle{index, 1}};
}

float RowValue(uint32 row) noexcept {
    return static_cast<float>(row) / material::ToonProfileRowDivisor;
}

// 표본 번호를 값에 담은 ramp와 구별 값이다.
struct TestProfile {
    explicit TestProfile(float extinction) noexcept {
        for (uint32 index = 0; index < render::RenderToonRampSamples; ++index) {
            const float value = static_cast<float>(index);
            samples[index] =
                render::RenderToonRampSample{{value, value + 1.0f, value + 2.0f},
                                             value + 3.0f,
                                             {value + 4.0f, value + 5.0f, value + 6.0f},
                                             value + 7.0f};
        }

        settings.shadowExtinction = extinction;
    }

    render::RenderToonProfileDesc Desc() const noexcept {
        render::RenderToonProfileDesc desc;
        desc.ramp =
            Span<const render::RenderToonRampSample>(samples, render::RenderToonRampSamples);
        desc.settings = settings;
        return desc;
    }

    render::RenderToonRampSample samples[render::RenderToonRampSamples];
    render::RenderToonProfileSettings settings;
};

float HalfAt(const Array<uint16>& rows, uint32 resolution, uint32 row, uint32 column,
             uint32 channel) noexcept {
    return Float16{rows[(usize{row} * resolution + column) * 4 + channel]}.ToFloat();
}

// 행 0은 UE 기본 ramp다. 지운 행은 기본 값으로 비고 다음 추가가 다시 쓴다. 변경마다 번호가 오른다.
TEST(RenderToonProfile_RowsAndRevision) {
    SystemAllocator allocator;
    RenderToonProfileTable table(allocator);
    REQUIRE(table.Ready());
    CHECK(table.RowCount() == 1);
    const render::RenderToonProfileRow& standard = table.Row(render::DefaultToonProfileRow);
    REQUIRE(standard.ramp.Size() == render::RenderToonRampSamples);
    constexpr uint32 Middle = (render::RenderToonRampSamples - 1) / 2;
    CHECK(standard.ramp[Middle].diffuse[1] ==
          material::EvaluateToonRampKeys(material::ToonDefaultDiffuseRamp(), 0.5f));
    CHECK(standard.ramp[Middle].specular[1] == 0.0f);
    CHECK(standard.ramp[Middle].hatching == 0.5f);
    CHECK(standard.settings == render::RenderToonProfileSettings{});
    uint64 revision = table.Revision();

    const TestProfile a(1.0f);
    const TestProfile b(2.0f);
    REQUIRE(table.Add(Profile(0), a.Desc()));
    CHECK(table.Revision() > revision);
    REQUIRE(table.Add(Profile(1), b.Desc()));
    CHECK(table.RowOf(Profile(0)) == 1 && table.RowOf(Profile(1)) == 2);
    CHECK(table.Row(1).settings.shadowExtinction == 1.0f);
    CHECK(table.Row(2).ramp[Middle] == b.samples[Middle]);

    revision = table.Revision();
    REQUIRE(table.Update(Profile(0), b.Desc()));
    CHECK(table.Revision() > revision);
    CHECK(table.Row(1).settings.shadowExtinction == 2.0f);

    revision = table.Revision();
    table.AddUser(Profile(0));
    CHECK(table.Remove(Profile(0)).Error() == ErrorCode::Busy);
    CHECK(table.Revision() == revision);
    table.RemoveUser(Profile(0));
    REQUIRE(table.Remove(Profile(0)));
    CHECK(table.Revision() > revision);
    CHECK(table.Row(1).settings == render::RenderToonProfileSettings{});
    CHECK(table.Row(1).ramp[Middle] == table.Row(0).ramp[Middle]);
    REQUIRE(table.Add(Profile(2), a.Desc()));
    CHECK(table.RowOf(Profile(2)) == 1);
    CHECK(table.LiveCount() == 2);

    // 실패는 표와 번호를 바꾸지 않는다.
    revision = table.Revision();
    render::RenderToonProfileDesc shortRamp = a.Desc();
    shortRamp.ramp = Span<const render::RenderToonRampSample>(shortRamp.ramp.Data(),
                                                              render::RenderToonRampSamples - 1);
    CHECK(table.Add(Profile(5), shortRamp).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Update(Profile(2), shortRamp).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Add(Profile(1), a.Desc()).Error() == ErrorCode::AlreadyExists);
    CHECK(table.Add(Profile(0), a.Desc()).Error() == ErrorCode::StaleHandle);
    CHECK(table.Update(Profile(0), a.Desc()).Error() == ErrorCode::StaleHandle);
    CHECK(table.Add(RenderToonProfileId{}, a.Desc()).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Revision() == revision);
}

// 머티리얼 상수는 칸마다 그 profile 행/255다. override는 profile이 있는 칸만 바꾸고, profile이 없는
// 노드의 기본 표지는 행 0 그대로다(subsurface profile과 다르다 — UE는 null profile이 상수 0이다).
TEST(RenderToonProfile_MaterialRowsAndOverride) {
    SystemAllocator allocator;
    RenderToonProfileTable profiles(allocator);
    render::RenderMaterialTable materials(allocator);
    materials.SetToonProfiles(&profiles);
    renderer_test::TestMaterialContext context;
    materials.SetContext(&context.context);
    renderer_test::TestMaterialOptions options;
    options.toonProfiles = 2;
    renderer_test::TestMaterial toon(allocator, options);
    REQUIRE(toon.ready);
    const TestProfile value(1.0f);
    REQUIRE(profiles.Add(Profile(0), value.Desc()));
    REQUIRE(profiles.Add(Profile(1), value.Desc()));
    REQUIRE(profiles.Add(Profile(2), value.Desc()));

    render::RenderMaterialDesc desc = toon.Desc();
    const RenderToonProfileId missing[] = {Profile(0), Profile(7)};
    desc.toonProfiles = missing;
    CHECK(materials.Add(Material(0), desc).Error() == ErrorCode::NotFound);
    const RenderToonProfileId one[] = {Profile(0)};
    desc.toonProfiles = one;
    CHECK(materials.Add(Material(0), desc).Error() == ErrorCode::InvalidArgument);
    CHECK(profiles.UserCount(Profile(0)) == 0);

    const RenderToonProfileId ids[] = {Profile(1), Profile(0)};
    desc.toonProfiles = ids;
    REQUIRE(materials.Add(Material(0), desc));
    const render::RenderMaterial* material = materials.Find(Material(0));
    REQUIRE(material != nullptr && material->constants.Size() == 8);
    CHECK(material->constants[4] == RowValue(2));
    CHECK(material->constants[5] == RowValue(1));
    CHECK(material->constants[6] == RowValue(render::DefaultToonProfileRow));
    CHECK(profiles.UserCount(Profile(0)) == 1 && profiles.UserCount(Profile(1)) == 1);

    // 같은 desc로 만든 갱신은 받아들여지고 profile 사용자 수를 바꾸지 않는다.
    REQUIRE(materials.Update(render::MakeRenderMaterialUpdate(Material(0), desc)));
    CHECK(profiles.UserCount(Profile(0)) == 1 && profiles.UserCount(Profile(1)) == 1);
    desc.toonProfileOverride = Profile(2);
    const render::RenderMaterialUpdate update = render::MakeRenderMaterialUpdate(Material(0), desc);
    REQUIRE(materials.Update(update));
    CHECK(material->constants[4] == RowValue(3));
    CHECK(material->constants[5] == RowValue(3));
    CHECK(material->constants[6] == RowValue(render::DefaultToonProfileRow));
    CHECK(profiles.UserCount(Profile(2)) == 1);
    render::RenderMaterialUpdate wrong = update;
    wrong.toonProfileOverride = Profile(9);
    CHECK(materials.Update(wrong).Error() == ErrorCode::NotFound);
    CHECK(profiles.UserCount(Profile(2)) == 1 && profiles.UserCount(Profile(0)) == 1);

    REQUIRE(materials.Remove(Material(0)));
    CHECK(profiles.UserCount(Profile(0)) == 0 && profiles.UserCount(Profile(2)) == 0);
    CHECK(profiles.Remove(Profile(2)));
}

// 같은 packet에서 profile 추가 → 머티리얼 추가, 머티리얼 제거 → profile 제거가 된다. 쓰는 중인
// 제거와 표본 수가 틀린 갱신은 그 change만 무시한다.
TEST(RenderToonProfile_RendererApplyOrder) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, FrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterialOptions options;
    options.toonProfiles = 1;
    renderer_test::TestMaterial toon(allocator, options);
    REQUIRE(toon.ready);
    const TestProfile a(1.0f);
    const TestProfile b(2.0f);
    const render::RenderToonProfileAdd profileAdds[] = {{Profile(0), a.Desc()}};
    const RenderToonProfileId ids[] = {Profile(0)};
    render::RenderMaterialDesc desc = toon.Desc();
    desc.toonProfiles = ids;
    const render::RenderMaterialAdd materialAdds[] = {{Material(0), desc}};
    render::RendererFramePacket first;
    first.scene = Scene;
    first.changes.toonProfileAdds = profileAdds;
    first.changes.materialAdds = materialAdds;
    REQUIRE(renderer.ApplyFrame(first, 1));
    CHECK(renderer.MaterialContractViolations() == 0);
    const render::RenderMaterial* material = renderer.Materials().Find(Material(0));
    REQUIRE(material != nullptr && material->constants.Size() == 8);
    CHECK(material->constants[4] == RowValue(1));
    CHECK(renderer.ToonProfiles().UserCount(Profile(0)) == 1);

    render::RenderToonProfileDesc shortRamp = b.Desc();
    shortRamp.ramp = Span<const render::RenderToonRampSample>(shortRamp.ramp.Data(),
                                                              render::RenderToonRampSamples - 1);
    const render::RenderToonProfileUpdate updates[] = {{Profile(0), b.Desc()},
                                                       {Profile(0), shortRamp}};
    render::RendererFramePacket second;
    second.scene = Scene;
    second.changes.toonProfileUpdates = updates;
    second.changes.toonProfileRemoves = ids;
    REQUIRE(renderer.ApplyFrame(second, 2));
    CHECK(renderer.MaterialContractViolations() == 2);
    REQUIRE(renderer.ToonProfiles().Contains(Profile(0)));
    CHECK(renderer.ToonProfiles().Row(1).settings.shadowExtinction == 2.0f);

    const RenderMaterialId materialRemoves[] = {Material(0)};
    render::RendererFramePacket third;
    third.scene = Scene;
    third.changes.materialRemoves = materialRemoves;
    third.changes.toonProfileRemoves = ids;
    REQUIRE(renderer.ApplyFrame(third, 3));
    CHECK(renderer.MaterialContractViolations() == 2);
    CHECK(!renderer.ToonProfiles().Contains(Profile(0)));
}

// 폭은 64·128·256으로 올린다. ramp texel은 texel 가운데의 표본과 정확히 같고, 소멸 계수는 1/cm로
// 바뀌며, 읽을 수 없는 패턴의 세기는 0이다. 음수·NaN은 0, 큰 값은 half 최댓값이다.
TEST(RenderToonProfile_AtlasRows) {
    CHECK(render::ResolveToonProfileResolution(0) == 64);
    CHECK(render::ResolveToonProfileResolution(65) == 128);
    CHECK(render::ResolveToonProfileResolution(1000) == 256);
    CHECK(render::ToonProfileAtlasHeight(64) == 133);

    SystemAllocator allocator;
    RenderToonProfileTable table(allocator);
    TestProfile profile(50.0f);
    render::RenderToonProfileSettings& settings = profile.settings;
    settings.diffuseOffsetStrength = 0.25f;
    settings.diffuseOffsetSize = 2.0f;
    settings.specularOffsetStrength = 0.5f;
    settings.specularOffsetSize = 3.0f;
    settings.hatchingSize = 4.0f;
    settings.hatchingStrength = 0.75f;
    settings.diffuseIndirectScale = -1.0f;
    settings.specularIndirectScale = 1.0e9f;
    settings.specularIndirectRepetition = platform::PlatformMath::QuietNaN<float>();
    settings.diffuseRampIncludesShadow = true;
    REQUIRE(table.Add(Profile(0), profile.Desc()));

    const uint32 resolutions[] = {64, 128, 256};
    for (const uint32 resolution : resolutions) {
        Array<uint16> rows(allocator);
        REQUIRE(rows.TryResize(render::ToonProfileRowValues(resolution)));
        const Span<uint16> out(rows.Data(), rows.Size());
        REQUIRE(render::BuildToonProfileRows(table.Row(1), {true, false, true}, resolution, out));
        const uint32 columns[] = {0, resolution / 2, resolution - 1};
        for (const uint32 column : columns) {
            const float sample = (static_cast<float>(column) + 0.5f) /
                                 static_cast<float>(resolution) *
                                 static_cast<float>(render::RenderToonRampSamples - 1);
            CHECK(HalfAt(rows, resolution, 0, column, 0) == sample);
            CHECK(HalfAt(rows, resolution, 0, column, 2) == sample + 2.0f);
            CHECK(HalfAt(rows, resolution, 1, column, 0) == sample + 4.0f);
            CHECK(HalfAt(rows, resolution, 2, column, 0) == sample + 3.0f);
            CHECK(HalfAt(rows, resolution, 3, column, 0) == sample + 7.0f);
        }

        CHECK(HalfAt(rows, resolution, 4, 0, 0) == 0.25f && HalfAt(rows, resolution, 4, 0, 1) == 2);
        CHECK(HalfAt(rows, resolution, 4, 0, 2) == 0.0f && HalfAt(rows, resolution, 4, 0, 3) == 3);
        CHECK(HalfAt(rows, resolution, 4, 1, 0) == 1.0f);
        CHECK(HalfAt(rows, resolution, 4, 2, 0) == 0.5f);
        CHECK(HalfAt(rows, resolution, 4, 2, 1) == 4.0f);
        CHECK(HalfAt(rows, resolution, 4, 2, 2) == 0.75f);
        CHECK(HalfAt(rows, resolution, 4, 3, 0) == 0.0f);
        CHECK(HalfAt(rows, resolution, 4, 3, 1) == 65504.0f);
        CHECK(HalfAt(rows, resolution, 4, 3, 2) == 0.0f);
        CHECK(render::BuildToonProfileRows(table.Row(1), {}, resolution + 1, out).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(render::BuildToonProfileRows(table.Row(1), {}, resolution,
                                           Span<uint16>(rows.Data(), rows.Size() - 1))
                  .Error() == ErrorCode::InvalidArgument);
    }
}

// 패턴 밉은 타일 폭(테두리 뺀 62)에 맞는 밉이다. 작은 texture와 밉이 하나인 texture는 0이고 마지막
// 밉을 넘지 않는다.
TEST(RenderToonProfile_PatternMip) {
    render::RenderToonProfileTexture pattern;
    pattern.width = 64;
    pattern.height = 32;
    pattern.mips = 7;
    CHECK(render::ToonPatternMip(pattern, 64) == 0.0f);
    pattern.width = 62 * 4;
    CHECK(render::ToonPatternMip(pattern, 64) == 2.0f);
    pattern.mips = 2;
    CHECK(render::ToonPatternMip(pattern, 64) == 1.0f);
    pattern.mips = 1;
    CHECK(render::ToonPatternMip(pattern, 64) == 0.0f);
}

} // namespace render_toon_profile_tests_file
