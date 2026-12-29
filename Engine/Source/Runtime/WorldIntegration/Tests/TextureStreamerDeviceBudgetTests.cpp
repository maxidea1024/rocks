#include "TextureStreamerTestSupport.h"

#include <Base/InitializerList.h>
#include <RenderData/TextureStreamingSettings.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::texture_streamer_test;
// 풀을 장치 메모리에 맞추는 시험이다(Docs/Design/TextureStreaming 5.10.1절).
namespace texture_streamer_device_budget_tests_file {

namespace {

using graphics::BufferDesc;
using graphics::BufferHandle;

constexpr uint32 AllMips = 11;
constexpr uint32 TailMips = 4;

// 다른 것이 아무것도 쓰지 않으면 available만큼 쓸 수 있는 장치 메모리다(vramReserveMebibytes 0).
constexpr uint64 BudgetFor(uint64 available) noexcept {
    return (available * 10 + 8) / 9;
}

// 모든 mip이 필요한 1024×1024 RGBA8 텍스처(약 5.3 MiB) 셋을 쓰는 장면이다.
struct Scene {
    Scene() noexcept {
        for (uint32 index = 0; index < 3; ++index) {
            textures[index] = rig.Add(AssetOf(index + 1), AllMips, TailMips);
            rig.Use(AssetOf(index + 1), 1.0, 1024.0f);
        }

        settings.framesPerUpdate = 1;
        settings.poolMebibytes = 1000;
        settings.vramPercent = 100;
        settings.vramReserveMebibytes = 0;
        settings.limitToVram = true;
    }

    void Apply() noexcept {
        CHECK(rig.streamer.ApplySettings(settings));
    }

    uint32 WholeTextures() noexcept {
        uint32 count = 0;
        for (const StreamedTextureId texture : textures) {
            count += rig.streamer.ResidentMips(texture) == AllMips ? 1u : 0u;
        }

        return count;
    }

    // 스트리밍 텍스처가 아닌 것이 장치 메모리를 bytes만큼 쓴다.
    BufferHandle Occupy(uint64 bytes) noexcept {
        BufferDesc desc;
        desc.size = bytes;
        desc.usage = graphics::BufferUsage::AccelerationStructure;
        auto created = rig.transfer.device.CreateBuffer(desc, {});
        CHECK(created);
        return created ? created.Value() : BufferHandle{};
    }

    StreamerRig rig;
    StreamedTextureId textures[3];
    render::TextureStreamingSettings settings;
};

} // namespace

// 장치에 남은 메모리가 풀보다 작으면 그만큼만 올린다. 자리가 돌아오면 마저 올린다.
TEST(TextureStreamer_PoolShrinksToTheDevice) {
    Scene scene;
    // 여유분 5 MiB를 빼면 11 MiB다. 모두 한 mip씩 깎은 뒤(약 4 MiB) 하나만 도로 올릴 수 있다.
    scene.rig.transfer.device.SetMemoryBudget(BudgetFor(16 * Mebibyte) + 16);
    scene.Apply();
    scene.rig.Settle();
    CHECK(scene.WholeTextures() == 1);
    CHECK(scene.rig.transfer.device.ValidationErrorCount() == 0);

    scene.rig.transfer.device.SetMemoryBudget(BudgetFor(96 * Mebibyte) + 16);
    // 장치에 다시 묻는 것은 60 Tick에 한 번이다.
    scene.rig.Tick(60);
    scene.rig.Settle();
    CHECK(scene.WholeTextures() == 3);

    // 다른 것이 자리를 차지하면 물어볼 때를 기다리지 않고 바로 줄인다.
    const uint64 queries = scene.rig.transfer.device.BudgetQueries();
    const BufferHandle other = scene.Occupy(80 * Mebibyte);
    scene.rig.Tick(4);
    CHECK(scene.WholeTextures() == 1);
    CHECK(scene.rig.transfer.device.BudgetQueries() <= queries + 1);
    scene.rig.transfer.device.Retire(other);
    // 첫 Tick 끝에 장치가 버퍼를 정말로 해제하고, 다음 Tick이 그것을 본다.
    scene.rig.Tick(2);
    scene.rig.Settle();
    CHECK(scene.WholeTextures() == 3);
}

// limitToVram이 꺼져 있거나 장치를 보지 않으면 줄이지 않는다.
TEST(TextureStreamer_SmallDeviceDoesNotShrinkThePoolByDefault) {
    struct Case {
        bool limits;
        uint32 percent;
        uint32 pool;
    };
    const Case cases[] = {{false, 100, 1000}, {true, 0, 1000}, {true, 100, 0}};
    for (const Case& each : cases) {
        Scene scene;
        scene.rig.transfer.device.SetMemoryBudget(BudgetFor(16 * Mebibyte) + 16);
        scene.settings.limitToVram = each.limits;
        scene.settings.vramPercent = each.percent;
        scene.settings.poolMebibytes = each.pool;
        scene.Apply();
        scene.rig.Settle();
        CHECK(scene.WholeTextures() == 3);
        // 보지 않는 장치에는 묻지도 않는다.
        const bool looks = each.percent != 0 && each.pool != 0;
        CHECK((scene.rig.transfer.device.BudgetQueries() != 0) == looks);
    }
}

// 장치에 자리가 넉넉하면 비스트리밍 텍스처의 몫을 풀에서 빼지 않는다.
TEST(TextureStreamer_LargeDeviceKeepsThePoolForStreaming) {
    for (const bool known : {false, true}) {
        Scene scene;
        scene.settings.limitToVram = false;
        scene.settings.poolMebibytes = 20;
        scene.rig.transfer.device.SetMemoryBudget(known ? BudgetFor(4096 * Mebibyte) : 0);
        scene.rig.input.nonStreamingBytes = 20 * Mebibyte;
        scene.Apply();
        scene.rig.Settle();
        CHECK(scene.WholeTextures() == (known ? 3u : 0u));
    }
}

// 장치 메모리가 조금씩 바뀌는 동안에는 계획이 쉰다.
TEST(TextureStreamer_SmallDeviceChangesDoNotWakeThePlan) {
    Scene scene;
    scene.rig.transfer.device.SetMemoryBudget(BudgetFor(504 * Mebibyte));
    scene.Apply();
    scene.rig.Settle();
    const uint64 cycles = scene.rig.streamer.Stats().cyclesStarted;
    const BufferHandle first = scene.Occupy(1 * Mebibyte);
    scene.rig.Tick();
    scene.rig.transfer.device.Retire(first);
    const BufferHandle second = scene.Occupy(2 * Mebibyte);
    scene.rig.Tick(130);
    CHECK(scene.rig.streamer.IsSettled());
    CHECK(scene.rig.streamer.Stats().cyclesStarted == cycles);
    scene.rig.transfer.device.Retire(second);
}

// 비율이 틀리면 아무것도 바꾸지 않는다.
TEST(TextureStreamer_RejectsAWrongDevicePercentage) {
    Scene scene;
    scene.Apply();
    render::TextureStreamingSettings wrong = scene.settings;
    wrong.vramPercent = 101;
    wrong.poolMebibytes = 7;
    CHECK(scene.rig.streamer.ApplySettings(wrong).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.rig.streamer.Settings().poolBytes == 1000 * Mebibyte);
}

// 전송이 만든 텍스처는 스트리밍 텍스처로 센다. 바꾼 옛 텍스처는 GPU가 다 쓸 때까지 남는다.
TEST(TextureStreamer_TransfersCountAsStreamedMemory) {
    StreamerRig rig;
    const StreamedTextureDesc desc = rig.Describe(AssetOf(1), AllMips, TailMips);
    const StreamedTextureId texture = rig.Add(desc);
    rig.Use(AssetOf(1), 1.0, 1024.0f);
    rig.Settle();
    REQUIRE(rig.streamer.ResidentMips(texture) == AllMips);
    CHECK(rig.transfer.device.QueryMemoryUsage().streamedTextureBytes ==
          graphics::TextureDataBytes(desc.fullDesc));
    CHECK(rig.transfer.device.QueryMemoryUsage().retiringStreamedBytes == 0);

    // 필요한 mip이 줄어 다시 만들지만 GPU는 아직 앞의 것을 쓴다.
    rig.transfer.device.HoldCompletions(true);
    rig.streamer.SetMipBias(3);
    for (uint32 tick = 0; tick < 8; ++tick) {
        rig.streamer.Tick(rig.input);
        rig.transfer.Drain();
    }

    const graphics::DeviceMemoryUsage held = rig.transfer.device.QueryMemoryUsage();
    CHECK(rig.streamer.ResidentMips(texture) == AllMips - 3);
    CHECK(held.retiringStreamedBytes == graphics::TextureDataBytes(desc.fullDesc));
    CHECK(held.streamedTextureBytes > held.retiringStreamedBytes);
    rig.transfer.device.HoldCompletions(false);
    rig.transfer.device.CompleteAll();
    rig.Settle();
    const graphics::DeviceMemoryUsage after = rig.transfer.device.QueryMemoryUsage();
    CHECK(after.retiringStreamedBytes == 0);
    CHECK(after.streamedTextureBytes == held.streamedTextureBytes - held.retiringStreamedBytes);
}

} // namespace texture_streamer_device_budget_tests_file
