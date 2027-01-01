#include "../../RenderBase/Tests/CapturedLogs.h"
#include "CustomPrimitiveDataBench.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Platform/PlatformMath.h>
#include <Shared/GpuSceneLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// custom primitive data의 GPU 배치 시험이다(Docs/Design/Renderer 58.3절, 58.9절 시험 2).
using namespace rocks;

namespace custom_primitive_data_gpu_scene_tests_file {

using render::ElementRange;
using render::GpuSceneExternalEntry;
using render::RenderInstanceAdd;
using render::testing::CapturedLogs;
using renderer_test::CustomDataBench;
using renderer_test::GroupId;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;
using renderer_test::InstanceId;

constexpr Span<const float> None;

// 장치 행이 가리키는 값의 자리다(없으면 길이 0). 셰이더가 푸는 것과 같다.
ElementRange LinkOf(const shader::ShaderFloat4* row) noexcept {
    const uint32 flags = static_cast<uint32>(row[render::GpuSceneCurrentPositionFloat4].w);
    const uint32 elements =
        (flags >> render::GpuSceneInstanceCustomDataShift) & render::GpuSceneInstanceCustomDataMask;
    const uint32 link = static_cast<uint32>(row[render::GpuSceneBoundsPadFloat4].w);
    return link != 0 ? ElementRange{link - 1, elements * 2} : ElementRange{0, elements * 2};
}

// 장치 행이 읽는 값 하나다. previous면 이전 프레임의 값이다.
float ReadValue(const CustomDataBench& bench, const shader::ShaderFloat4* row, uint32 index,
                bool previous = false) noexcept {
    const ElementRange range = LinkOf(row);
    const uint32 half = range.count / 2;
    if (index / 4 >= half) {
        return 0.0f;
    }

    const shader::ShaderFloat4& element =
        bench.custom.Float4s()[range.first + index / 4 + (previous ? half : 0)];
    const float values[] = {element.x, element.y, element.z, element.w};
    return values[index % 4];
}

const shader::ShaderFloat4* InstanceRow(const CustomDataBench& bench, uint32 index) noexcept {
    return bench.Row(bench.gpu.GpuRowOf(index));
}

// 모든 번호가 current와 previous를 주는가다. 목록 뒤의 번호는 0이다.
bool Reads(const CustomDataBench& bench, const shader::ShaderFloat4* row, Span<const float> current,
           Span<const float> previous) noexcept {
    bool same = true;
    for (uint32 index = 0; index < render::RenderMaxCustomPrimitiveData; ++index) {
        same = same &&
               ReadValue(bench, row, index) == (index < current.Size() ? current[index] : 0.0f) &&
               ReadValue(bench, row, index, true) ==
                   (index < previous.Size() ? previous[index] : 0.0f);
    }

    return same;
}

TEST(CustomPrimitiveDataGpu_StoresCurrentAndPreviousValues) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float five[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    const float changed[] = {6.0f, 7.0f, 8.0f, 9.0f, 10.0f};
    const RenderInstanceAdd adds[] = {bench.WithValues(0, five), bench.WithValues(1, None)};
    REQUIRE(bench.AddAll(adds));
    CHECK(Reads(bench, InstanceRow(bench, 0), five, five));
    CHECK(LinkOf(InstanceRow(bench, 0)).count == 4);

    // 값이 없는 행은 두 칸이 모두 0이다.
    const shader::ShaderFloat4* plain = InstanceRow(bench, 1);
    CHECK(plain[render::GpuSceneBoundsPadFloat4].w == 0.0f && LinkOf(plain).count == 0);

    const ElementRange held = LinkOf(InstanceRow(bench, 0));
    REQUIRE(bench.Send(0, changed));
    CHECK(Reads(bench, InstanceRow(bench, 0), changed, five));
    REQUIRE(bench.Idle());
    CHECK(Reads(bench, InstanceRow(bench, 0), changed, changed));
    CHECK(LinkOf(InstanceRow(bench, 0)).first == held.first);
}

// 자리는 모자랄 때만 옮긴다. 줄면 남는 칸이 0이 되고, 값이 없어지면 돌려준다.
TEST(CustomPrimitiveDataGpu_MovesOnlyToGrow) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float one[] = {1.0f};
    float many[render::RenderMaxCustomPrimitiveData];
    for (uint32 index = 0; index < render::RenderMaxCustomPrimitiveData; ++index) {
        many[index] = static_cast<float>(index + 1);
    }

    REQUIRE(bench.AddOne(bench.WithValues(0, one)));
    const ElementRange small = LinkOf(InstanceRow(bench, 0));
    REQUIRE(bench.Send(0, many));
    const ElementRange large = LinkOf(InstanceRow(bench, 0));
    CHECK(large.count == 18 && large.first != small.first);
    CHECK(Reads(bench, InstanceRow(bench, 0), many, one));

    REQUIRE(bench.Send(0, one));
    CHECK(Reads(bench, InstanceRow(bench, 0), one, many));
    REQUIRE(bench.Idle());
    CHECK(Reads(bench, InstanceRow(bench, 0), one, one));
    CHECK(LinkOf(InstanceRow(bench, 0)).first == large.first &&
          LinkOf(InstanceRow(bench, 0)).count == large.count);

    // 이전 값이 남은 프레임에는 아직 자리가 있다.
    REQUIRE(bench.Send(0, None));
    CHECK(Reads(bench, InstanceRow(bench, 0), None, one));
    REQUIRE(bench.Idle());
    CHECK(LinkOf(InstanceRow(bench, 0)).count == 0);

    // 돌려준 자리는 격리 뒤에 다시 쓴다. 되풀이해도 테이블이 자라지 않는다.
    for (uint32 round = 0; round < 8; ++round) {
        REQUIRE(bench.Send(0, many));
        REQUIRE(bench.Send(0, None));
        REQUIRE(bench.Idle());
    }

    CHECK(bench.custom.Float4s().Size() <= 18u * 4u + 2u);
}

// 지우고 같은 번호로 다시 넣은 물체는 앞 물체의 값을 읽지 않는다.
TEST(CustomPrimitiveDataGpu_RemovedRowsReturnTheirElements) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float first[] = {1.0f, 2.0f};
    const float second[] = {3.0f};
    REQUIRE(bench.AddOne(bench.WithValues(0, first)));
    const render::RenderInstanceId old = InstanceId(0);
    const RenderInstanceAdd again = bench.WithValues(0, second, 2);
    render::SceneChangeList changes;
    changes.removes = Span<const render::RenderInstanceId>(&old, 1);
    changes.adds = Span<const RenderInstanceAdd>(&again, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(Reads(bench, InstanceRow(bench, 0), second, second));
    REQUIRE(bench.RemoveOne(0, 2));
    const usize used = bench.custom.Float4s().Size();
    for (uint32 generation = 3; generation < 11; ++generation) {
        REQUIRE(bench.AddOne(bench.WithValues(0, first, generation)));
        REQUIRE(bench.RemoveOne(0, generation));
    }

    CHECK(bench.custom.Float4s().Size() <= used + 4);
}

// 묶음의 모든 자리가 값 하나를 같이 가리킨다. 값만 바뀌면 자리의 행을 다시 올리지 않는다.
TEST(CustomPrimitiveDataGpu_GroupSlotsShareTheValues) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float one[] = {1.0f};
    const float two[] = {2.0f};
    const float five[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(3, 2));
    for (uint32 slot = 0; slot < 3; ++slot) {
        const float custom[] = {static_cast<float>(slot), 50.0f};
        update.Spawn(slot, renderer_test::GroupLocalAt(100.0 * slot, 0.0, 0.0));
        update.Custom(slot, custom);
    }

    RenderInstanceAdd add{GroupId(0), bench.Desc(Mat4d::Identity())};
    add.desc.customPrimitiveData = one;
    render::SceneChangeList adding;
    adding.adds = Span<const RenderInstanceAdd>(&add, 1);
    adding.instanceGroupUpdates = Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
    REQUIRE(bench.Apply(adding));
    const uint32 first = LinkOf(bench.SlotRow(0, 0)).first;
    for (uint32 slot = 0; slot < 3; ++slot) {
        CHECK(Reads(bench, bench.SlotRow(0, slot), one, one));
        CHECK(LinkOf(bench.SlotRow(0, slot)).first == first);
    }

    REQUIRE(bench.Idle());
    uint64 uploaded = bench.uploadedRows;
    REQUIRE(bench.Send(0, two));
    CHECK(bench.uploadedRows == uploaded && Reads(bench, bench.SlotRow(0, 2), two, one));

    // 자리가 커지면 모든 행이 새 자리를 가리킨다.
    REQUIRE(bench.Send(0, five));
    CHECK(bench.uploadedRows > uploaded);
    for (uint32 slot = 0; slot < 3; ++slot) {
        CHECK(Reads(bench, bench.SlotRow(0, slot), five, two));
    }

    // 묶음의 자리마다의 값은 그대로다.
    const render::GpuInstanceGroupRows* rows = bench.gpu.Groups().Find(0);
    REQUIRE(rows != nullptr && rows->elementsPerSlot == 1);
    CHECK(bench.custom.Float4s()[rows->custom.first + 2].x == 2.0f);
}

// 묶음이 너무 커져 그리지 못하면 바뀌지 않은 값의 자리도 놓는다. 그 자리까지 미리 잡으므로 할당이
// 어디에서 실패해도 갱신이 실패로 끝나고, 놓은 자리를 잃지 않는다.
TEST(CustomPrimitiveDataGpu_OversizedGroupsReserveTheirReleases) {
    constexpr uint32 GroupCount = 16;
    constexpr uint32 MaxRows = 1024;
    const float values[] = {1.0f, 2.0f};
    for (uint32 attempt = 1; attempt < 64; ++attempt) {
        CustomDataBench bench;
        REQUIRE(bench.ready);
        test::NFailAllocator failing(bench.allocator);
        render::GpuScene gpu(failing,
                             render::GpuSceneDesc{MaxRows, renderer_test::GroupBenchFrameSlots});
        const auto send = [&](uint32 slots, Span<const RenderInstanceAdd> adds) noexcept {
            render::RenderInstanceGroupUpdate updates[GroupCount];
            for (uint32 index = 0; index < GroupCount; ++index) {
                updates[index] = renderer_test::AllSlots(
                    GroupId(index), GroupValues(slots, 4),
                    renderer_test::MakeLinePayload(bench.allocator, slots, 100.0, 4));
            }

            render::SceneChangeList changes;
            changes.adds = adds;
            changes.instanceGroupUpdates = updates;
            ++bench.frame;
            return bench.scene.ApplyInstanceChanges(changes, bench.meshes, bench.materials,
                                                    bench.frame) &&
                   gpu.Update(bench.scene, bench.meshes, bench.frame);
        };
        RenderInstanceAdd adds[GroupCount];
        for (uint32 index = 0; index < GroupCount; ++index) {
            adds[index] = RenderInstanceAdd{GroupId(index), bench.Desc(Mat4d::Identity())};
            adds[index].desc.customPrimitiveData = values;
        }

        REQUIRE(send(4, adds));
        gpu.MarkUploaded();
        for (uint32 index = 0; index < GroupCount; ++index) {
            REQUIRE(gpu.GroupRowsOf(index).count != 0);
        }

        failing.FailOnAttempt(attempt);
        const bool updated = send(MaxRows + 1, {});
        const bool hasFailed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK(updated != hasFailed);
        if (!hasFailed) {
            // 이 갱신의 할당 수를 넘었다.
            CHECK(attempt > 1 && gpu.GroupRowsOf(0).count == 0);
            return;
        }
    }

    CHECK(false);
}

// 직전 업로드를 잃은 뒤의 갱신은 값과 가리키는 자리를 모두 다시 올린다.
TEST(CustomPrimitiveDataGpu_SurvivesResync) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float first[] = {1.0f, 2.0f};
    const float second[] = {3.0f, 4.0f, 5.0f, 6.0f, 7.0f};
    const RenderInstanceAdd adds[] = {bench.WithValues(0, first), bench.WithValues(1, None),
                                      bench.WithValues(2, second)};
    REQUIRE(bench.AddAll(adds));
    bench.gpu.RequestResync();
    REQUIRE(bench.Send(1, second));
    CHECK(Reads(bench, InstanceRow(bench, 0), first, first));
    CHECK(Reads(bench, InstanceRow(bench, 1), second, None));
    CHECK(Reads(bench, InstanceRow(bench, 2), second, second));
}

// 버퍼가 늘 때 옮겨 온 행도 값을 읽는다. 값은 그 두 프레임에 바뀌어도 된다(55.4절 "용량").
TEST(CustomPrimitiveDataGpu_SurvivesBufferGrowth) {
    constexpr uint32 Added = 1000;
    CustomDataBench bench(100000, 64);
    REQUIRE(bench.ready);
    const float first[] = {1.0f, 2.0f};
    const float larger[] = {3.0f, 4.0f, 5.0f, 6.0f, 7.0f};
    const RenderInstanceAdd adds[] = {bench.WithValues(0, first), bench.WithValues(1, None),
                                      bench.WithValues(2, larger)};
    REQUIRE(bench.AddAll(adds));
    REQUIRE(bench.Idle());
    REQUIRE(bench.Idle());
    const uint32 before = bench.bufferRows;

    // 용량을 넘기는 프레임에 물체 0의 값이 더 긴 자리로 옮긴다.
    Array<RenderInstanceAdd> many(bench.allocator);
    for (uint32 index = 0; index < Added; ++index) {
        REQUIRE(many.TryPushBack(bench.WithValues(3 + index, first)));
    }

    const render::RenderCustomPrimitiveDataUpdate update{InstanceId(0), larger};
    render::SceneChangeList growing;
    growing.adds = many.View();
    growing.customPrimitiveDataUpdates =
        Span<const render::RenderCustomPrimitiveDataUpdate>(&update, 1);
    REQUIRE(bench.Apply(growing));
    CHECK(bench.bufferRows == before && bench.nextRows > before);
    CHECK(Reads(bench, InstanceRow(bench, 0), larger, first));

    // 새 버퍼로 바꾸는 프레임에 물체 1이 값을 처음 얻는다. 그대로인 물체 2의 행은 다시 올리지
    // 않는다.
    REQUIRE(bench.Send(1, first));
    REQUIRE(bench.bufferRows > before && bench.gpu.WaitingRows().IsEmpty());
    const uint32 still = bench.gpu.GpuRowOf(2);
    for (const render::GpuSceneUploadRange& range : bench.gpu.UploadRanges()) {
        CHECK(range.firstRow > still || range.firstRow + range.rowCount <= still);
    }

    CHECK(Reads(bench, InstanceRow(bench, 0), larger, larger));
    CHECK(Reads(bench, InstanceRow(bench, 1), first, None));
    CHECK(Reads(bench, InstanceRow(bench, 2), larger, larger));
    CHECK(Reads(bench, InstanceRow(bench, 2 + Added), first, first));
}

GpuSceneExternalEntry EntryWith(Span<const float> values) noexcept {
    GpuSceneExternalEntry entry;
    entry.localBounds.extent = Vec3d(1.0, 1.0, 1.0);
    entry.localBounds.sphereRadius = 2.0;
    entry.customPrimitiveData = values;
    return entry;
}

// 지형의 행도 값을 가진다. 이전 값은 지금 값이다.
TEST(CustomPrimitiveDataGpu_ExternalRowsHoldValues) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    uint32 row = 0;
    {
        // 값은 복사한다.
        float values[] = {1.0f, 2.0f};
        auto acquired = bench.gpu.AcquireExternalRow(EntryWith(values));
        REQUIRE(acquired);
        row = acquired.Value();
        values[0] = 9.0f;
    }

    const float first[] = {1.0f, 2.0f};
    const float larger[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    REQUIRE(bench.Idle());
    CHECK(Reads(bench, bench.Row(row), first, first));
    REQUIRE(bench.gpu.UpdateExternalRow(row, EntryWith(larger)));
    REQUIRE(bench.Idle());
    CHECK(Reads(bench, bench.Row(row), larger, larger));
    bench.gpu.RequestResync();
    REQUIRE(bench.Idle());
    CHECK(Reads(bench, bench.Row(row), larger, larger));
    REQUIRE(bench.gpu.UpdateExternalRow(row, EntryWith(None)));
    REQUIRE(bench.Idle());
    CHECK(LinkOf(bench.Row(row)).count == 0);

    // 놓은 번호를 바로 받은 새 행은 자기 값만 읽는다.
    REQUIRE(bench.gpu.UpdateExternalRow(row, EntryWith(larger)));
    REQUIRE(bench.Idle());
    bench.gpu.ReleaseExternalRow(row);
    auto replaced = bench.gpu.AcquireExternalRow(EntryWith(first));
    REQUIRE(replaced);
    REQUIRE(bench.Idle());
    CHECK(Reads(bench, bench.Row(replaced.Value()), first, first) && bench.IsFree(row));
    bench.gpu.ReleaseExternalRow(replaced.Value());
    REQUIRE(bench.Idle());
    CHECK(bench.IsFree(replaced.Value()));
}

// 테이블이 가득 차면 행은 그리되 모자란 값은 0이고, 자리가 나면 값을 얻는다.
TEST(CustomPrimitiveDataGpu_WaitsForAFullTable) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    CustomDataBench tables;
    REQUIRE(tables.ready);
    // 원소 130개면 GPU Scene 행은 아홉이고 값은 130개까지다.
    SystemAllocator allocator;
    render::RenderScene scene(allocator, render::RenderSceneId{9, 5, 0});
    render::GpuScene gpu(allocator, render::GpuSceneDesc{4096, 2, 130, 4096});
    float many[render::RenderMaxCustomPrimitiveData];
    for (float& value : many) {
        value = 1.0f;
    }

    uint64 frame = 0;
    const auto apply = [&](const render::SceneChangeList& changes) noexcept {
        ++frame;
        const bool applied =
            scene.ApplyInstanceChanges(changes, tables.meshes, tables.materials, frame) &&
            gpu.Update(scene, tables.meshes, frame);
        gpu.MarkUploaded();
        return applied;
    };
    // 물체 일곱이 원소 126개를 쓴다. 여덟째는 자리가 없다.
    RenderInstanceAdd adds[8];
    for (uint32 index = 0; index < 8; ++index) {
        adds[index] = tables.WithValues(index, many);
    }

    render::SceneChangeList adding;
    adding.adds = adds;
    REQUIRE(apply(adding));
    const auto hasValues = [&](uint32 row) noexcept { return gpu.HasAllRows(scene, row); };
    CHECK(hasValues(6) && !hasValues(7));
    CHECK(gpu.GpuRowOf(7) != render::NoGpuSceneRow && gpu.WaitingRows().Size() == 1);
    REQUIRE(apply(render::SceneChangeList{}));
    CHECK(!hasValues(7) && logs.CountAll(LogLevel::Error) == 1);

    const render::RenderInstanceId removed = InstanceId(0);
    render::SceneChangeList removing;
    removing.removes = Span<const render::RenderInstanceId>(&removed, 1);
    REQUIRE(apply(removing));
    for (uint32 wait = 0; wait < 4; ++wait) {
        REQUIRE(apply(render::SceneChangeList{}));
    }

    CHECK(hasValues(7) && gpu.WaitingRows().IsEmpty());
    scene.Clear(tables.meshes, tables.materials);
}

} // namespace custom_primitive_data_gpu_scene_tests_file
