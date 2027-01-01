#include "../Private/RequestViewTime.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RenderSurfaceMaterialTrace.h>
#include <RenderData/RenderTargetDraw.h>
#include <RenderData/RenderTerrainGrassMap.h>
#include <Renderer/RenderTargetDrawBlend.h>
#include <Renderer/RenderTargetDrawOrder.h>
#include <Renderer/RenderTargetDrawResult.h>
#include <Renderer/RenderTargetMipRun.h>
#include <TestSupport/Test.h>

// render target 그리기의 GPU 없는 부분이다(Docs/Design/RenderTargetTexture 7.2절과 7.4절): 통지의
// tag, 결과, 막힌 번호, mip 묶음, 블렌드 표.
namespace rocks::test {

namespace render_target_draw_tests_file {

constexpr render::RenderSceneId SceneA{1, 1};
constexpr render::RenderSceneId SceneB{2, 1};
constexpr uint64 NotBlocked = render::RenderTargetDrawOrder::NotBlocked;

// first부터 count개의 번호를 실은 packet이다.
struct Packet {
    static constexpr uint32 MaxRequests = 4;

    Packet(uint64 first, uint32 count, uint64 oldestLive) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            requests[index].number = first + index;
        }

        list.requests = Span<const render::RenderTargetDrawRequest>(requests, count);
        list.oldestLive = oldestLive;
    }

    render::RenderTargetDrawRequest requests[MaxRequests];
    render::RenderTargetDrawList list;
};

bool IsNear(double value, double expected) noexcept {
    constexpr double Tolerance = 1e-9;
    return math::Abs(value - expected) <= Tolerance;
}

struct Color {
    double rgb = 0.0;
    double alpha = 0.0;
};

double FactorOf(graphics::BlendFactor factor, const Color& source, const Color& target,
                double source1) noexcept {
    switch (factor) {
    case graphics::BlendFactor::Zero:
        return 0.0;
    case graphics::BlendFactor::One:
        return 1.0;
    case graphics::BlendFactor::SourceColor:
        return source.rgb;
    case graphics::BlendFactor::SourceAlpha:
        return source.alpha;
    case graphics::BlendFactor::InverseSourceAlpha:
        return 1.0 - source.alpha;
    case graphics::BlendFactor::Source1Color:
        return source1;
    default:
        // 이 표가 쓰지 않는 계수다.
        return target.alpha + 1000.0;
    }
}

// 장치가 하는 계산이다. 색의 쓰기 마스크는 RGB가 모두 켜져 있어야 한다.
Color Blend(const graphics::ColorTargetBlend& blend, const Color& source, const Color& target,
            double source1 = 0.0) noexcept {
    Color out = source;
    if (blend.enable) {
        out.rgb = source.rgb * FactorOf(blend.sourceColor, source, target, source1) +
                  target.rgb * FactorOf(blend.destinationColor, source, target, source1);
        out.alpha = source.alpha * FactorOf(blend.sourceAlpha, source, target, source1) +
                    target.alpha * FactorOf(blend.destinationAlpha, source, target, source1);
    }

    const bool writesAlpha =
        (blend.writeMask & graphics::ColorWriteMask::Alpha) == graphics::ColorWriteMask::Alpha;
    out.alpha = writesAlpha ? out.alpha : target.alpha;
    return out;
}

} // namespace render_target_draw_tests_file

using namespace render_target_draw_tests_file;

TEST(Renderer_RenderTargetDrawTagRoundTrip) {
    for (const uint64 number :
         {uint64{1}, uint64{0x12'3456'789a}, render::RenderTargetDrawNumberLimit - 1}) {
        for (const ErrorCode error : {ErrorCode::None, ErrorCode::NotReady,
                                      ErrorCode::UnsupportedCapability, ErrorCode::StaleHandle}) {
            for (const bool isWritten : {false, true}) {
                const uint64 value = render::EncodeRenderTargetDrawTag({number, error, isWritten});
                render::RenderTargetDrawTag tag;
                REQUIRE(render::DecodeRenderTargetDrawTag(value, tag));
                CHECK(tag.number == number && tag.error == error);
                // 그렸으면 늘 참이고, 다시 보낼 요청이면 늘 거짓이다.
                CHECK(tag.isWritten ==
                      (error == ErrorCode::None || (isWritten && error != ErrorCode::NotReady)));
                render::TerrainGrassMapTag grass;
                CHECK(!render::DecodeTerrainGrassMapTag(value, grass));
                CHECK(value != render::EditorPickReadbackTag);
            }
        }
    }

    render::RenderTargetDrawTag tag{7, ErrorCode::NotFound};
    CHECK(!render::DecodeRenderTargetDrawTag(0, tag));
    CHECK(!render::DecodeRenderTargetDrawTag(render::EditorPickReadbackTag, tag));
    CHECK(!render::DecodeRenderTargetDrawTag(
        render::EncodeTerrainGrassMapTag({5, ErrorCode::NotReady}), tag));
    CHECK(tag.number == 7 && tag.error == ErrorCode::NotFound);
}

// 시간 배율이 0.5인 프레임의 요청이다. 이전 프레임의 두 시간은 저마다의 간격만큼 앞이다.
TEST(Renderer_RequestViewTimeKeepsBothClocks) {
    render::RenderTargetDrawRequest draw;
    draw.time = 4.0f;
    draw.realTime = 9.0f;
    draw.deltaTime = 0.125f;
    draw.realDeltaTime = 0.25f;
    const render::ViewConstants drawn = render::MakeRequestViewTime(draw);
    CHECK(drawn.time == 4.0f && drawn.realTime == 9.0f && drawn.deltaTime == 0.125f);
    CHECK(drawn.prevTime == 3.875f && drawn.prevRealTime == 8.75f);

    render::RenderSurfaceMaterialTraceRequest trace;
    trace.time = 4.0f;
    trace.realTime = 9.0f;
    trace.deltaTime = 0.125f;
    trace.realDeltaTime = 0.25f;
    const render::ViewConstants traced = render::MakeRequestViewTime(trace);
    CHECK(traced.prevTime == 3.875f && traced.prevRealTime == 8.75f);
}

// 명령을 적은 요청은 그래프가 실패했어도 NotReady로 돌려주지 않는다. 다시 그리면 Additive가 두 번
// 더해진다. 적지 않은 요청은 다시 보낸다.
TEST(Renderer_RenderTargetDrawResultNeverRepeatsAWrite) {
    struct Case {
        ErrorCode error;
        bool isRecorded;
        bool executed;
        ErrorCode expected;
    };
    const Case cases[] = {
        {ErrorCode::None, true, true, ErrorCode::None},
        // 뒤 pass가 실패해 그래프가 멈췄다.
        {ErrorCode::None, true, false, ErrorCode::Destroyed},
        {ErrorCode::None, false, false, ErrorCode::NotReady},
        {ErrorCode::None, false, true, ErrorCode::NotReady},
        {ErrorCode::NotReady, false, true, ErrorCode::NotReady},
        {ErrorCode::UnsupportedCapability, false, true, ErrorCode::UnsupportedCapability},
        // 그린 뒤 mip을 만들지 못했다.
        {ErrorCode::OutOfMemory, true, true, ErrorCode::OutOfMemory},
        {ErrorCode::NotReady, true, true, ErrorCode::DependencyFailed}};
    constexpr uint64 Number = 9;
    for (const Case& entry : cases) {
        const render::RenderTargetDrawResult result{Number, entry.error, entry.isRecorded};
        const render::RenderTargetDrawTag tag =
            render::RenderTargetDrawTagOf(Number, &result, entry.executed);
        CHECK(tag.number == Number && tag.error == entry.expected);
        CHECK(tag.isWritten == entry.isRecorded);
    }

    // 장면을 기록하지 못했으면 요청의 기록이 없다.
    for (const bool executed : {false, true}) {
        const render::RenderTargetDrawTag tag =
            render::RenderTargetDrawTagOf(Number, nullptr, executed);
        CHECK(tag.number == Number && tag.error == ErrorCode::NotReady && !tag.isWritten);
    }
}

// 같은 대상에 이어지는 요청은 mip을 한 번 만든다. 다른 대상에 그리기 전과 끝에서 만든다.
TEST(Renderer_RenderTargetMipRunCount) {
    constexpr SlotHandle A{1, 1};
    constexpr SlotHandle B{2, 1};
    struct Draw {
        SlotHandle target;
        bool generatesMips;
        bool isDrawn;
        // 이 요청 앞에서 mip을 만드는 요청의 index다(없으면 음수).
        int32 endedBefore;
    };
    const Draw draws[] = {{A, true, true, -1}, {A, true, true, -1}, {A, true, false, -1},
                          {B, false, true, 1}, {A, true, true, -1}, {B, true, false, 4},
                          {B, true, true, -1}};
    constexpr usize Count = sizeof(draws) / sizeof(draws[0]);
    render::RenderTargetDrawRequest requests[Count];
    render::RenderTargetMipRun run;
    for (usize index = 0; index < Count; ++index) {
        const Draw& draw = draws[index];
        requests[index].target.texture = render::RenderTextureRef{draw.target};
        requests[index].generatesMips = draw.generatesMips;
        const render::RenderTargetDrawRequest* const expected =
            draw.endedBefore < 0 ? nullptr : &requests[draw.endedBefore];
        CHECK(run.EndBefore(requests[index]) == expected);
        if (draw.isDrawn) {
            run.NoteDrawn(requests[index]);
        }
    }

    CHECK(run.End() == &requests[Count - 1]);
    CHECK(run.End() == nullptr);
}

// 3이 NotReady로 돌아가면 이미 떠 있던 4, 5는 3이 다시 올 때까지 그리지 않는다.
TEST(Renderer_RenderTargetDrawOrderHoldsLaterNumbers) {
    SystemAllocator allocator;
    render::RenderTargetDrawOrder order(allocator);
    const Packet first(3, 1, 3);
    CHECK(order.Blocked(SceneA, first.list) == NotBlocked);
    order.Finish(SceneA, first.list, 3);

    const Packet second(4, 1, 3);
    CHECK(order.Blocked(SceneA, second.list) == 3);
    // 다른 장면은 막지 않는다.
    CHECK(order.Blocked(SceneB, second.list) == NotBlocked);
    order.Finish(SceneA, second.list, 4);
    // 요청이 없는 packet은 풀지 않는다.
    const Packet none(0, 0, 3);
    CHECK(order.Blocked(SceneA, none.list) == 3);
    order.Finish(SceneA, none.list, NotBlocked);
    const Packet third(5, 1, 3);
    CHECK(order.Blocked(SceneA, third.list) == 3);
    order.Finish(SceneA, third.list, 5);

    const Packet again(3, 3, 3);
    CHECK(order.Blocked(SceneA, again.list) == NotBlocked);
    order.Finish(SceneA, again.list, NotBlocked);
    CHECK(order.Blocked(SceneA, Packet(6, 1, 6).list) == NotBlocked);
}

// 막힌 번호를 취소하면 다시 오지 않는다. 남은 가장 작은 번호가 더 크면 푼다.
TEST(Renderer_RenderTargetDrawOrderReleasesCancelledNumber) {
    SystemAllocator allocator;
    render::RenderTargetDrawOrder order(allocator);
    order.Finish(SceneA, Packet(3, 2, 3).list, 3);
    CHECK(order.Blocked(SceneA, Packet(4, 1, 3).list) == 3);
    const Packet after(4, 1, 4);
    CHECK(order.Blocked(SceneA, after.list) == NotBlocked);
    // 막힌 번호가 다시 왔지만 이번에도 그리지 못했다.
    order.Finish(SceneA, after.list, 4);
    CHECK(order.Blocked(SceneA, Packet(5, 1, 4).list) == 4);
    const Packet retried(4, 2, 4);
    CHECK(order.Blocked(SceneA, retried.list) == NotBlocked);
    order.Finish(SceneA, retried.list, 5);
    CHECK(order.Blocked(SceneA, Packet(6, 1, 5).list) == 5);
    order.Remove(SceneA);
    CHECK(order.Blocked(SceneA, Packet(6, 1, 5).list) == NotBlocked);
}

// 7.2절의 표다. 색 C, 불투명도 a를 0도 1도 아닌 알파 위에 그린다.
TEST(Renderer_RenderTargetDrawBlendTable) {
    constexpr double C = 0.6;
    constexpr double A = 0.25;
    constexpr Color Target{0.4, 0.5};
    struct Case {
        BlendMode mode;
        // 셰이더의 출력이다. Additive는 셰이더가 a를 곱한다.
        Color source;
        Color expected;
    };
    const Case cases[] = {
        {BlendMode::Opaque, {C, 1.0}, {C, 1.0}},
        {BlendMode::Masked, {C, 1.0}, {C, 1.0}},
        {BlendMode::Translucent, {C, A}, {C * A + 0.4 * (1.0 - A), A + 0.5 * (1.0 - A)}},
        {BlendMode::Additive, {C * A, A}, {C * A + 0.4, 0.5}},
        {BlendMode::Modulate, {C, A}, {C * 0.4, 0.5}},
        {BlendMode::AlphaComposite, {C, A}, {C + 0.4 * (1.0 - A), A + 0.5 * (1.0 - A)}},
        {BlendMode::AlphaHoldout, {C, A}, {0.4 * (1.0 - A), 0.5 * (1.0 - A)}}};
    for (const Case& entry : cases) {
        const Color result =
            Blend(render::RenderTargetDrawBlend(entry.mode, render::TransmittanceBlend::None),
                  entry.source, Target);
        CHECK(IsNear(result.rgb, entry.expected.rgb));
        CHECK(IsNear(result.alpha, entry.expected.alpha));
    }

    // 투과를 합성하는 그리기는 블렌드 모드와 무관하다. T는 색이 있는 투과이고 t = 1 − mean(T)다.
    constexpr double Transmittance = 0.7;
    const Color thin{C, 1.0 - Transmittance};
    for (const render::TransmittanceBlend way :
         {render::TransmittanceBlend::DualSource, render::TransmittanceBlend::GreyTransmittance}) {
        const Color result = Blend(render::RenderTargetDrawBlend(BlendMode::Translucent, way), thin,
                                   Target, Transmittance);
        CHECK(IsNear(result.rgb, C + 0.4 * Transmittance));
        CHECK(IsNear(result.alpha, 0.3 + 0.5 * 0.7));
    }
}

} // namespace rocks::test
