#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/SubsurfaceProfileMath.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderSubsurfaceProfileTable.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// RS9b1b1 시험이다(Docs/Design/Renderer 32.6.5절): profile 표(기본 행 0, 빈 행 재사용, 256 상한, id
// 규칙, 바뀐 행), 머티리얼 profile 참조(행/255 상수, override·기본 행, 없는 profile NotFound,
// 사용 중 제거 Busy), 렌더러 적용 순서(같은 packet의 profile 추가 → 머티리얼, 머티리얼 제거 →
// profile 제거)와 실패 규칙.
using namespace rocks;

namespace render_subsurface_profile_tests_file {

using render::RenderMaterialId;
using render::RenderSubsurfaceProfileId;
using render::RenderSubsurfaceProfileTable;

constexpr render::RenderSceneId Scene{12, 1, 0};
constexpr uint32 FrameSlots = 2;

RenderSubsurfaceProfileId Profile(uint32 index, uint32 generation = 1) noexcept {
    return RenderSubsurfaceProfileId{SlotHandle{index, generation}};
}

RenderMaterialId Material(uint32 index, uint32 generation = 1) noexcept {
    return RenderMaterialId{SlotHandle{index, generation}};
}

// meanFreePathDistance로 구별하는 profile 값이다.
material::SubsurfaceProfileSettings Settings(float distance) noexcept {
    material::SubsurfaceProfileSettings settings;
    settings.meanFreePathDistance = distance;
    return settings;
}

float RowValue(uint32 row) noexcept {
    return static_cast<float>(row) / material::SubsurfaceProfileRowDivisor;
}

bool SameRows(Span<const uint32> rows, std::initializer_list<uint32> expected) noexcept {
    if (rows.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const uint32 row : expected) {
        if (rows[index++] != row) {
            return false;
        }
    }

    return true;
}

// 행 0은 기본 사람 피부이고 지울 수 없다(id가 없다). 추가는 빈 행(1부터)을 다시 쓰고, 행은 256에서
// 멈춘다(CapacityExceeded). id 규칙은 머티리얼 표와 같다.
TEST(RenderSubsurfaceProfile_RowsReuseAndLimit) {
    SystemAllocator allocator;
    RenderSubsurfaceProfileTable table(allocator);
    REQUIRE(table.Ready());
    CHECK(table.RowCount() == 1);
    CHECK(table.RowUsed(render::DefaultSubsurfaceProfileRow));
    CHECK(table.RowSettings(0).meanFreePathDistance ==
          material::DefaultSkinSubsurfaceProfile().meanFreePathDistance);
    CHECK(SameRows(table.ChangedRows(), {0}));
    table.ClearChangedRows();

    const material::SubsurfaceProfileSettings a = Settings(1.0f);
    const material::SubsurfaceProfileSettings b = Settings(2.0f);
    const material::SubsurfaceProfileSettings c = Settings(3.0f);
    REQUIRE(table.Add(Profile(0), {&a}));
    REQUIRE(table.Add(Profile(1), {&b}));
    CHECK(table.RowOf(Profile(0)) == 1);
    CHECK(table.RowOf(Profile(1)) == 2);
    CHECK(table.RowSettings(2).meanFreePathDistance == 2.0f);
    CHECK(SameRows(table.ChangedRows(), {1, 2}));
    table.ClearChangedRows();

    // 지운 행은 설정 구조체 기본값(UE Invalidate 뒤 업그레이드한 값 — 기본 사람 피부 행 0이 아니다)
    // 으로 비고, 다음 추가가 그 행을 다시 쓴다(끝에 붙이지 않는다).
    REQUIRE(table.Remove(Profile(0)));
    CHECK(!table.RowUsed(1));
    CHECK(table.RowSettings(1).extinctionScale ==
          material::SubsurfaceProfileSettings{}.extinctionScale);
    CHECK(table.RowSettings(1).extinctionScale !=
          material::DefaultSkinSubsurfaceProfile().extinctionScale);
    REQUIRE(table.Add(Profile(2), {&c}));
    CHECK(table.RowOf(Profile(2)) == 1);
    CHECK(table.RowCount() == 3);
    CHECK(SameRows(table.ChangedRows(), {1}));
    table.ClearChangedRows();

    // 갱신은 그 행만 바뀐 행이다.
    REQUIRE(table.Update(Profile(1), {&c}));
    CHECK(table.RowSettings(2).meanFreePathDistance == 3.0f);
    CHECK(SameRows(table.ChangedRows(), {2}));

    // id 규칙.
    CHECK(table.Add(Profile(1), {&a}).Error() == ErrorCode::AlreadyExists);
    CHECK(table.Add(Profile(0, 1), {&a}).Error() == ErrorCode::StaleHandle);
    CHECK(table.Add(RenderSubsurfaceProfileId{}, {&a}).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Add(Profile(5), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Update(Profile(0), {&a}).Error() == ErrorCode::StaleHandle);
    CHECK(table.Update(Profile(1), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Remove(Profile(0)).Error() == ErrorCode::StaleHandle);
    CHECK(table.LiveCount() == 2);

    // 행 3..253을 채우면 다음 추가는 CapacityExceeded다(254·255는 예약 번호다).
    uint32 index = 10;
    while (table.RowCount() < render::MaxSubsurfaceProfiles ||
           table.LiveCount() + 1 < render::MaxSubsurfaceProfiles) {
        REQUIRE(table.Add(Profile(index++), {&a}));
    }

    CHECK(table.RowCount() == render::MaxSubsurfaceProfiles);
    CHECK(table.Add(Profile(index), {&a}).Error() == ErrorCode::CapacityExceeded);
    CHECK(!table.Contains(Profile(index)));
    // 하나를 지우면 그 행으로 다시 들어간다.
    const uint32 freed = table.RowOf(Profile(10));
    REQUIRE(table.Remove(Profile(10)));
    REQUIRE(table.Add(Profile(index), {&a}));
    CHECK(table.RowOf(Profile(index)) == freed);
}

// 머티리얼 상수는 칸마다 그 profile 행/255이고 기본 표지는 기본 행 0이다. override가 있으면 모든
// 칸과 기본이 override 행이다(UE MaterialInstance.cpp:301–337). 없는 profile·override는 NotFound,
// 수 불일치는 InvalidArgument, 머티리얼이 쓰는 profile 제거는 Busy다.
TEST(RenderSubsurfaceProfile_MaterialRowsAndOverride) {
    SystemAllocator allocator;
    RenderSubsurfaceProfileTable profiles(allocator);
    render::RenderMaterialTable materials(allocator);
    materials.SetSubsurfaceProfiles(&profiles);
    renderer_test::TestMaterialContext context;
    materials.SetContext(&context.context);
    renderer_test::TestMaterialOptions options;
    options.subsurfaceProfiles = 2;
    renderer_test::TestMaterial skin(allocator, options);
    REQUIRE(skin.ready);

    const material::SubsurfaceProfileSettings a = Settings(1.0f);
    const material::SubsurfaceProfileSettings b = Settings(2.0f);
    const material::SubsurfaceProfileSettings c = Settings(3.0f);
    REQUIRE(profiles.Add(Profile(0), {&a}));
    REQUIRE(profiles.Add(Profile(1), {&b}));
    REQUIRE(profiles.Add(Profile(2), {&c}));

    // 없는 profile·수 불일치.
    {
        const RenderSubsurfaceProfileId missing[] = {Profile(0), Profile(7)};
        render::RenderMaterialDesc desc = skin.Desc();
        desc.subsurfaceProfiles = missing;
        CHECK(materials.Add(Material(0), desc).Error() == ErrorCode::NotFound);
        const RenderSubsurfaceProfileId one[] = {Profile(0)};
        desc.subsurfaceProfiles = one;
        CHECK(materials.Add(Material(0), desc).Error() == ErrorCode::InvalidArgument);
        const RenderSubsurfaceProfileId ids[] = {Profile(0), Profile(1)};
        desc.subsurfaceProfiles = ids;
        desc.subsurfaceProfileOverride = Profile(9);
        CHECK(materials.Add(Material(0), desc).Error() == ErrorCode::NotFound);
        CHECK(profiles.UserCount(Profile(0)) == 0);
    }

    const RenderSubsurfaceProfileId ids[] = {Profile(1), Profile(0)};
    render::RenderMaterialDesc desc = skin.Desc();
    desc.subsurfaceProfiles = ids;
    REQUIRE(materials.Add(Material(0), desc));
    const render::RenderMaterial* material = materials.Find(Material(0));
    REQUIRE(material != nullptr && material->verdict == render::RenderMaterialVerdict::Draw);
    REQUIRE(material->constants.Size() == 8);
    CHECK(material->constants[4] == RowValue(2));
    CHECK(material->constants[5] == RowValue(1));
    CHECK(material->constants[6] == RowValue(render::DefaultSubsurfaceProfileRow));
    CHECK(profiles.UserCount(Profile(0)) == 1);
    CHECK(profiles.UserCount(Profile(1)) == 1);
    CHECK(profiles.Remove(Profile(0)).Error() == ErrorCode::Busy);
    CHECK(profiles.Contains(Profile(0)));

    // 같은 profile 집합으로 갱신해도 사용자 수는 그대로다(새 것을 먼저 잡고 옛 것을 놓는다).
    render::RenderMaterialUpdate same;
    same.id = Material(0);
    same.parameters = skin.parameters.View();
    same.textures = skin.textures.View();
    same.textureExtents = skin.textureExtents.View();
    same.subsurfaceProfiles = ids;
    REQUIRE(materials.Update(same));
    CHECK(profiles.UserCount(Profile(0)) == 1);
    CHECK(profiles.UserCount(Profile(1)) == 1);

    // override는 모든 칸과 기본을 덮는다.
    render::RenderMaterialUpdate update;
    update.id = Material(0);
    update.parameters = skin.parameters.View();
    update.textures = skin.textures.View();
    update.textureExtents = skin.textureExtents.View();
    update.subsurfaceProfiles = ids;
    update.subsurfaceProfileOverride = Profile(2);
    REQUIRE(materials.Update(update));
    CHECK(material->constants[4] == RowValue(3));
    CHECK(material->constants[5] == RowValue(3));
    CHECK(material->constants[6] == RowValue(3));
    CHECK(profiles.UserCount(Profile(2)) == 1);
    const RenderSubsurfaceProfileId short_[] = {Profile(1)};
    render::RenderMaterialUpdate wrong = update;
    wrong.subsurfaceProfiles = short_;
    CHECK(materials.Update(wrong).Error() == ErrorCode::InvalidArgument);
    wrong.subsurfaceProfiles = ids;
    wrong.subsurfaceProfileOverride = Profile(8);
    CHECK(materials.Update(wrong).Error() == ErrorCode::NotFound);
    CHECK(material->constants[4] == RowValue(3));
    // 실패한 갱신은 사용자 수를 바꾸지 않는다.
    CHECK(profiles.UserCount(Profile(0)) == 1);
    CHECK(profiles.UserCount(Profile(1)) == 1);
    CHECK(profiles.UserCount(Profile(2)) == 1);

    // profile 0을 놓으면 지울 수 있고, 새 profile이 그 행(1)을 다시 쓴다 — 머티리얼이 새 id로
    // 갱신하면 상수가 그 행이다.
    const RenderSubsurfaceProfileId withoutFirst[] = {Profile(1), Profile(1)};
    update.subsurfaceProfiles = withoutFirst;
    update.subsurfaceProfileOverride = RenderSubsurfaceProfileId{};
    REQUIRE(materials.Update(update));
    CHECK(profiles.UserCount(Profile(0)) == 0);
    CHECK(profiles.UserCount(Profile(1)) == 2);
    CHECK(profiles.UserCount(Profile(2)) == 0);
    REQUIRE(profiles.Remove(Profile(0)));
    const material::SubsurfaceProfileSettings d = Settings(4.0f);
    REQUIRE(profiles.Add(Profile(3), {&d}));
    CHECK(profiles.RowOf(Profile(3)) == 1);
    const RenderSubsurfaceProfileId reused[] = {Profile(3), Profile(1)};
    update.subsurfaceProfiles = reused;
    REQUIRE(materials.Update(update));
    CHECK(material->constants[4] == RowValue(1));
    CHECK(material->constants[5] == RowValue(2));
    CHECK(material->constants[6] == RowValue(render::DefaultSubsurfaceProfileRow));

    // 머티리얼을 지우면 사용자를 놓는다.
    REQUIRE(materials.Remove(Material(0)));
    CHECK(profiles.UserCount(Profile(3)) == 0);
    CHECK(profiles.UserCount(Profile(1)) == 0);
    CHECK(profiles.Remove(Profile(1)));
}

// profile 표가 없는 머티리얼 표(UI 등)는 profile을 가리키는 머티리얼을 NotFound로 거부하고, profile
// 없는 머티리얼은 그대로 받는다.
TEST(RenderSubsurfaceProfile_TableWithoutProfiles) {
    SystemAllocator allocator;
    render::RenderMaterialTable materials(allocator);
    renderer_test::TestMaterialContext context;
    materials.SetContext(&context.context);
    renderer_test::TestMaterialOptions options;
    options.subsurfaceProfiles = 1;
    renderer_test::TestMaterial skin(allocator, options);
    renderer_test::TestMaterial plain(allocator, {});
    REQUIRE(skin.ready && plain.ready);
    const RenderSubsurfaceProfileId ids[] = {Profile(0)};
    render::RenderMaterialDesc desc = skin.Desc();
    desc.subsurfaceProfiles = ids;
    CHECK(materials.Add(Material(0), desc).Error() == ErrorCode::NotFound);
    CHECK(materials.Add(Material(1), plain.Desc()));
}

// 렌더러 적용 순서(32.6.5절): 같은 packet에서 profile 추가 → 그 profile을 쓰는 머티리얼 추가가
// 되고, 머티리얼 제거 → 그 profile 제거도 같은 packet에서 된다. 쓰는 중인 profile 제거·없는 id
// 갱신·같은 id 두 번 추가는 그 change만 무시한다(계약 위반 수).
TEST(RenderSubsurfaceProfile_RendererApplyOrder) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, FrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterialOptions options;
    options.subsurfaceProfiles = 1;
    renderer_test::TestMaterial skin(allocator, options);
    REQUIRE(skin.ready);

    const material::SubsurfaceProfileSettings a = Settings(1.0f);
    const material::SubsurfaceProfileSettings b = Settings(2.0f);
    const render::RenderSubsurfaceProfileAdd profileAdds[] = {{Profile(0), {&a}}};
    const RenderSubsurfaceProfileId ids[] = {Profile(0)};
    render::RenderMaterialDesc desc = skin.Desc();
    desc.subsurfaceProfiles = ids;
    const render::RenderMaterialAdd materialAdds[] = {{Material(0), desc}};
    render::RendererFramePacket first;
    first.scene = Scene;
    first.changes.subsurfaceProfileAdds = profileAdds;
    first.changes.materialAdds = materialAdds;
    REQUIRE(renderer.ApplyFrame(first, 1));
    CHECK(renderer.MaterialContractViolations() == 0);
    const render::RenderMaterial* material = renderer.Materials().Find(Material(0));
    REQUIRE(material != nullptr && material->constants.Size() == 8);
    CHECK(material->constants[4] == RowValue(1));
    CHECK(renderer.SubsurfaceProfiles().UserCount(Profile(0)) == 1);

    // 쓰는 중인 profile 제거(Busy), 없는 id 갱신(StaleHandle), 같은 id 두 번 추가(AlreadyExists)는
    // 각각 무시된다. 같은 packet의 갱신은 적용된다.
    const render::RenderSubsurfaceProfileUpdate updates[] = {{Profile(0), {&b}},
                                                             {Profile(4), {&b}}};
    const RenderSubsurfaceProfileId removes[] = {Profile(0)};
    render::RendererFramePacket second;
    second.scene = Scene;
    second.changes.subsurfaceProfileAdds = profileAdds;
    second.changes.subsurfaceProfileUpdates = updates;
    second.changes.subsurfaceProfileRemoves = removes;
    REQUIRE(renderer.ApplyFrame(second, 2));
    CHECK(renderer.MaterialContractViolations() == 3);
    CHECK(renderer.SubsurfaceProfiles().Contains(Profile(0)));
    CHECK(renderer.SubsurfaceProfiles().RowSettings(1).meanFreePathDistance == 2.0f);

    // 머티리얼 제거와 그 profile 제거는 같은 packet에서 된다(profile 제거가 머티리얼 제거 뒤).
    const RenderMaterialId materialRemoves[] = {Material(0)};
    render::RendererFramePacket third;
    third.scene = Scene;
    third.changes.materialRemoves = materialRemoves;
    third.changes.subsurfaceProfileRemoves = removes;
    REQUIRE(renderer.ApplyFrame(third, 3));
    CHECK(renderer.MaterialContractViolations() == 3);
    CHECK(!renderer.SubsurfaceProfiles().Contains(Profile(0)));
    CHECK(renderer.Materials().Find(Material(0)) == nullptr);

    // 없는 profile을 가리키는 머티리얼 추가는 그 머티리얼만 무시된다.
    render::RendererFramePacket fourth;
    fourth.scene = Scene;
    const render::RenderMaterialAdd orphanAdds[] = {{Material(1), desc}};
    fourth.changes.materialAdds = orphanAdds;
    REQUIRE(renderer.ApplyFrame(fourth, 4));
    CHECK(renderer.MaterialContractViolations() == 4);
    CHECK(renderer.Materials().Find(Material(1)) == nullptr);
}

// profile 칸이 0이고 기본 칸만 있는 머티리얼은 override가 있으면 기본이 override 행, 없으면 행
// 0이다 (UE MaterialInstance.cpp:309–315 — override가 기본 파라미터 값을 채운다).
TEST(RenderSubsurfaceProfile_OverrideOnlyMaterial) {
    SystemAllocator allocator;
    RenderSubsurfaceProfileTable profiles(allocator);
    render::RenderMaterialTable materials(allocator);
    materials.SetSubsurfaceProfiles(&profiles);
    renderer_test::TestMaterialContext context;
    materials.SetContext(&context.context);
    renderer_test::TestMaterialOptions options;
    options.subsurfaceDefaultOnly = true;
    renderer_test::TestMaterial skin(allocator, options);
    REQUIRE(skin.ready);
    const material::SubsurfaceProfileSettings a = Settings(1.0f);
    const material::SubsurfaceProfileSettings b = Settings(2.0f);
    REQUIRE(profiles.Add(Profile(0), {&a}));
    REQUIRE(profiles.Add(Profile(1), {&b}));

    render::RenderMaterialDesc desc = skin.Desc();
    REQUIRE(desc.subsurfaceProfileCount == 0);
    desc.subsurfaceProfileOverride = Profile(1);
    REQUIRE(materials.Add(Material(0), desc));
    const render::RenderMaterial* material = materials.Find(Material(0));
    REQUIRE(material != nullptr && material->verdict == render::RenderMaterialVerdict::Draw);
    REQUIRE(material->constants.Size() == 8);
    CHECK(material->constants[4] == RowValue(2));
    CHECK(profiles.UserCount(Profile(1)) == 1);

    render::RenderMaterialUpdate update;
    update.id = Material(0);
    update.parameters = skin.parameters.View();
    update.textures = skin.textures.View();
    update.textureExtents = skin.textureExtents.View();
    REQUIRE(materials.Update(update));
    CHECK(material->constants[4] == RowValue(render::DefaultSubsurfaceProfileRow));
    CHECK(profiles.UserCount(Profile(1)) == 0);
}

// 할당 실패 원자성(32.6.5절): 표 생성자가 기본 행을 못 만들면 Ready가 거짓이고 다음 Reserve가
// 만든다. 추가(Reserve)가 실패하면 살아 있는 수·행·바뀐 행이 그대로다. 머티리얼 Add·Update가
// 실패하면 profile 사용자 수가 그대로다. 실패 시도 번호를 1부터 올려 성공할 때까지 모든 할당
// 지점을 지난다.
TEST(RenderSubsurfaceProfile_AllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    constexpr uint64 MaxAttempts = 32;

    uint64 constructorFailures = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        allocator.FailOnAttempt(attempt);
        RenderSubsurfaceProfileTable table(allocator);
        if (table.Ready()) {
            allocator.DisableFailure();
            break;
        }

        ++constructorFailures;
        allocator.DisableFailure();
        CHECK(table.RowCount() == 0);
        REQUIRE(table.Reserve({}));
        CHECK(table.Ready());
        CHECK(table.RowCount() == 1);
        CHECK(SameRows(table.ChangedRows(), {0}));
    }

    CHECK(constructorFailures > 0);

    const material::SubsurfaceProfileSettings a = Settings(1.0f);
    const material::SubsurfaceProfileSettings b = Settings(2.0f);
    RenderSubsurfaceProfileTable table(allocator);
    REQUIRE(table.Ready());
    REQUIRE(table.Add(Profile(0), {&a}));
    table.ClearChangedRows();
    uint64 reserveFailures = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        allocator.FailOnAttempt(attempt);
        const auto added = table.Add(Profile(40), {&b});
        allocator.DisableFailure();
        if (added) {
            break;
        }

        ++reserveFailures;
        CHECK(added.Error() == ErrorCode::OutOfMemory);
        CHECK(table.LiveCount() == 1);
        CHECK(table.RowCount() == 2);
        CHECK(table.ChangedRows().IsEmpty());
        CHECK(!table.Contains(Profile(40)));
        CHECK(table.RowOf(Profile(0)) == 1);
    }

    CHECK(reserveFailures > 0);
    REQUIRE(table.Contains(Profile(40)));
    CHECK(table.RowOf(Profile(40)) == 2);

    // 머티리얼 표만 실패시킨다(profile 표는 따로 둔다).
    RenderSubsurfaceProfileTable profiles(system);
    REQUIRE(profiles.Add(Profile(0), {&a}));
    REQUIRE(profiles.Add(Profile(1), {&b}));
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterialOptions options;
    options.subsurfaceProfiles = 2;
    options.usesTexture = true;
    renderer_test::TestMaterial skin(system, options);
    REQUIRE(skin.ready);
    const RenderSubsurfaceProfileId ids[] = {Profile(0), Profile(1)};
    render::RenderMaterialDesc desc = skin.Desc();
    desc.subsurfaceProfiles = ids;
    render::RenderMaterialTable materials(allocator);
    materials.SetSubsurfaceProfiles(&profiles);
    materials.SetContext(&context.context);
    uint64 addFailures = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        allocator.FailOnAttempt(attempt);
        const auto added = materials.Add(Material(0), desc);
        allocator.DisableFailure();
        if (added) {
            break;
        }

        ++addFailures;
        CHECK(added.Error() == ErrorCode::OutOfMemory);
        CHECK(materials.Find(Material(0)) == nullptr);
        CHECK(profiles.UserCount(Profile(0)) == 0);
        CHECK(profiles.UserCount(Profile(1)) == 0);
    }

    CHECK(addFailures > 0);
    REQUIRE(materials.Find(Material(0)) != nullptr);
    CHECK(profiles.UserCount(Profile(0)) == 1);
    CHECK(profiles.UserCount(Profile(1)) == 1);

    const RenderSubsurfaceProfileId twice[] = {Profile(1), Profile(1)};
    render::RenderMaterialUpdate update;
    update.id = Material(0);
    update.parameters = skin.parameters.View();
    update.textures = skin.textures.View();
    update.textureExtents = skin.textureExtents.View();
    update.subsurfaceProfiles = twice;
    for (uint64 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        allocator.FailOnAttempt(attempt);
        const auto updated = materials.Update(update);
        allocator.DisableFailure();
        if (updated) {
            break;
        }

        CHECK(updated.Error() == ErrorCode::OutOfMemory);
        CHECK(profiles.UserCount(Profile(0)) == 1);
        CHECK(profiles.UserCount(Profile(1)) == 1);
    }

    CHECK(profiles.UserCount(Profile(0)) == 0);
    CHECK(profiles.UserCount(Profile(1)) == 2);
}

} // namespace render_subsurface_profile_tests_file
