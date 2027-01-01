#include "../Private/VirtualShadowMaskLights.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderLightTable.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 화면 마스크를 쓰는 광원을 고르는 규칙을 본다(Docs/Design/VirtualShadows 6.1·10.6절).
namespace rocks::render::virtual_shadow_mask_lights_tests {

// 광원의 그림자가 어디서 오는가다.
enum class Shadow : uint8 {
    None,
    Atlas,
    Virtual,
    RayMask,
    VirtualWithRayMask,
    VirtualWithContact
};

void SetShadow(ViewLightGrid& grid, uint32 light, Shadow shadow) noexcept {
    shader::ShaderFloat4* const cells =
        &grid.forwardLightData[usize{light} * ForwardLightFloat4Count];
    const bool isVirtual = shadow == Shadow::Virtual || shadow == Shadow::VirtualWithRayMask ||
                           shadow == Shadow::VirtualWithContact;
    cells[ForwardLightShadowRow].y = isVirtual                 ? ForwardLightVirtualShadowValue(0)
                                     : shadow == Shadow::Atlas ? 4.0f
                                                               : 0.0f;
    // contact shadow의 bit 1과, 광선 추적 층 + 1의 두 배다.
    const bool isTraced = shadow == Shadow::RayMask || shadow == Shadow::VirtualWithRayMask;
    cells[ForwardLightContactRow].w = isTraced                               ? 2.0f
                                      : shadow == Shadow::VirtualWithContact ? 1.0f
                                                                             : 0.0f;
}

// 방향광 여섯과 지역 광원 셋이다. 방향광의 각반지름 배율은 0.5씩 는다.
struct Lights {
    static constexpr uint32 Directional = 6;
    static constexpr uint32 Local = 3;

    explicit Lights(Allocator& allocator) noexcept
        : table(allocator), view(allocator), grid(allocator) {
        RenderLightAdd adds[Directional + Local];
        for (uint32 index = 0; index < Directional + Local; ++index) {
            RenderLightDesc desc;
            desc.kind = index < Directional ? RenderLightKind::Directional : RenderLightKind::Point;
            desc.shadowSourceAngleFactor = 0.5f * static_cast<float>(index + 1);
            adds[index] = {RenderLightId{SlotHandle{index, 1}}, desc};
        }

        SceneChangeList changes;
        changes.lightAdds = adds;
        ready =
            table.Reserve(changes).IsOk() &&
            grid.forwardLightData.TryResize(usize{Directional + Local} * ForwardLightFloat4Count)
                .IsOk();
        if (!ready) {
            return;
        }

        table.Apply(changes);
        // 화면의 차례는 테이블의 차례와 다르다.
        for (uint32 index = 0; index < Directional; ++index) {
            ready = ready && view.directional.TryPushBack(Directional - 1 - index).IsOk();
        }

        for (uint32 index = 0; index < Local; ++index) {
            ready = ready && view.local.TryPushBack(Directional + index).IsOk();
        }

        grid.directionalCount = Directional;
        grid.localCount = Local;
        for (uint32 index = 0; index < Directional + Local; ++index) {
            SetShadow(grid, index, Shadow::None);
        }
    }

    RenderLightTable table;
    ViewLights view;
    ViewLightGrid grid;
    bool ready = false;
};

TEST(VirtualShadowMaskLights_LayersFollowTheLightData) {
    SystemAllocator allocator;
    Lights lights(allocator);
    REQUIRE(lights.ready);
    constexpr Shadow Shadows[Lights::Directional] = {
        Shadow::VirtualWithContact, Shadow::Atlas,   Shadow::Virtual,
        Shadow::VirtualWithRayMask, Shadow::RayMask, Shadow::Virtual};
    for (uint32 index = 0; index < Lights::Directional; ++index) {
        SetShadow(lights.grid, index, Shadows[index]);
    }

    Array<VirtualShadowMaskLight> found(allocator);
    // 지난 화면의 것은 남지 않는다.
    REQUIRE(found.TryPushBack({7, 3.0f}));
    auto hasLocal = SelectVirtualShadowMaskLights(lights.view, lights.table, lights.grid, found);
    REQUIRE(hasLocal);
    CHECK(!hasLocal.Value());
    REQUIRE(found.Size() == 3);
    // 배율은 광원 데이터의 번호가 아니라 그 번호가 가리키는 테이블 행의 것이다.
    CHECK((found[0] == VirtualShadowMaskLight{0, 3.0f}));
    CHECK((found[1] == VirtualShadowMaskLight{2, 2.0f}));
    CHECK((found[2] == VirtualShadowMaskLight{5, 0.5f}));
}

TEST(VirtualShadowMaskLights_FindsLocalLights) {
    SystemAllocator allocator;
    Lights lights(allocator);
    REQUIRE(lights.ready);
    Array<VirtualShadowMaskLight> found(allocator);
    constexpr Shadow Others[] = {Shadow::None, Shadow::Atlas, Shadow::RayMask,
                                 Shadow::VirtualWithRayMask};
    const auto select = [&]() noexcept {
        auto hasLocal =
            SelectVirtualShadowMaskLights(lights.view, lights.table, lights.grid, found);
        CHECK(hasLocal && found.IsEmpty());
        return hasLocal && hasLocal.Value();
    };
    for (const Shadow other : Others) {
        for (uint32 index = 0; index < Lights::Local; ++index) {
            SetShadow(lights.grid, Lights::Directional + index, other);
        }

        CHECK(!select());
        // 하나만 있어도, 어느 자리에 있어도 찾는다.
        for (uint32 index = 0; index < Lights::Local; ++index) {
            SetShadow(lights.grid, Lights::Directional + index, Shadow::Virtual);
            CHECK(select());
            SetShadow(lights.grid, Lights::Directional + index, other);
        }
    }

    lights.grid.directionalCount = 0;
    lights.grid.localCount = 0;
    CHECK(!select());
}

TEST(VirtualShadowMaskLights_ReportsAllocationFailure) {
    SystemAllocator allocator;
    Lights lights(allocator);
    REQUIRE(lights.ready);
    SetShadow(lights.grid, 1, Shadow::Virtual);
    test::NFailAllocator failing(allocator);
    Array<VirtualShadowMaskLight> found(failing);
    failing.FailFromAttempt(1);
    auto failed = SelectVirtualShadowMaskLights(lights.view, lights.table, lights.grid, found);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(SelectVirtualShadowMaskLights(lights.view, lights.table, lights.grid, found));
    CHECK(found.Size() == 1);
}

} // namespace rocks::render::virtual_shadow_mask_lights_tests
