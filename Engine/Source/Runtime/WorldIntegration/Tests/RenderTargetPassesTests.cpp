#include "RenderTargetDrawTestSupport.h"

#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderGraph/RenderTargetPasses.h>
#include <WorldIntegration/Rendering/RenderTargetPassSource.h>

// 다른 모듈이 render target에 그리는 요청의 시험이다(Docs/Design/ScreenCanvas 7장): 준비를 기다림,
// 다시 보내기, 거절, 취소, 다른 요청과 섞인 순서, 소스의 수명. 렌더러가 pass를 부르는 것은
// Sandbox의 화면 시험이 본다.
using namespace rocks;
using namespace rocks::test::render_target_draw_test_support;

namespace render_target_passes_tests_file {

// 시험이 바꾸고 보는 값이다. 소스보다 오래 산다.
struct PassProbe {
    ErrorCode readiness = ErrorCode::None;
    // 이 대상을 읽는다고 답한다.
    RenderTargetRef reads;
    uint32 preloads = 0;
    uint32 records = 0;
    uint32 live = 0;
};

class ProbePasses final : public render::RenderTargetPasses {
public:
    Result<void> AddPasses(const render::RenderTargetPassContext&) const noexcept override {
        return Result<void>::Success();
    }
};

class ProbeSource final : public RenderTargetPassSource {
public:
    explicit ProbeSource(PassProbe& probe) noexcept : probe_(probe) {
        ++probe_.live;
    }

    ~ProbeSource() noexcept override {
        --probe_.live;
    }

    bool ReadsTarget(const RenderTargetRef& target) const noexcept override {
        return !probe_.reads.IsNull() && probe_.reads == target;
    }

    void Preload() noexcept override {
        ++probe_.preloads;
    }

    Result<void> Prepare() noexcept override {
        return probe_.readiness == ErrorCode::None ? Result<void>::Success()
                                                   : Result<void>::Failure(probe_.readiness);
    }

    Result<const render::RenderTargetPasses*> Record(FrameArena& arena) noexcept override {
        using Recorded = Result<const render::RenderTargetPasses*>;
        ++probe_.records;
        auto made = arena.TryNew<ProbePasses>();
        return made ? Recorded::Success(made.Value()) : Recorded::Failure(made.Error());
    }

private:
    PassProbe& probe_;
};

// 줄에 남은 소스보다 오래 살도록 첫 기반 클래스에 둔다.
struct ProbeHolder {
    PassProbe probe;
};

struct PassRig : ProbeHolder, DrawRig {
    Result<uint64> DrawPasses(DoneLog* done = nullptr) noexcept {
        auto made = UniquePtr<ProbeSource>::TryMake(DrawRig::rig.allocator, probe);
        if (!made) {
            return Result<uint64>::Failure(made.Error());
        }

        return Targets().DrawPasses(target, UniquePtr<RenderTargetPassSource>(Move(made.Value())),
                                    done != nullptr ? done->Watch(rig.allocator)
                                                    : RenderTargetDrawDone{});
    }
};

// 준비되면 앞뒤의 지우기, 머티리얼과 부른 순서로 나가고, 끝나면 소스를 지운다.
TEST(WorldIntegration_RenderTargetPassesKeepTheOrder) {
    PassRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    const uint64 first = rig.Draw(MaterialAsset);
    auto passes = rig.DrawPasses(&done);
    REQUIRE((first != 0 && passes));
    REQUIRE(rig.Targets().Clear(rig.target, LinearColor()));
    rig.probe.readiness = ErrorCode::NotReady;
    // 앞의 것만 나가고 뒤의 지우기도 기다린다.
    REQUIRE(rig.Send() == 1);
    CHECK((rig.sent[0].number == first && rig.probe.records == 0));
    rig.probe.readiness = ErrorCode::None;
    REQUIRE(rig.Send() == 2);
    CHECK((rig.sent[0].kind == render::RenderTargetDrawKind::Passes &&
           rig.sent[0].number == passes.Value() && rig.sent[0].passes != nullptr));
    CHECK((rig.sent[1].kind == render::RenderTargetDrawKind::Clear &&
           rig.sent[1].number > passes.Value()));
    const uint64 cleared = rig.sent[1].number;
    const uint64 content = rig.ContentRevision();
    REQUIRE((rig.Answer(first) && rig.Answer(passes.Value())));
    REQUIRE(rig.Send() == 0);
    CHECK((done.calls == 1 && done.error == ErrorCode::None && rig.probe.live == 0));
    CHECK(rig.ContentRevision() > content);
    REQUIRE(rig.Answer(cleared));
    REQUIRE(rig.Send() == 0);
    CHECK((rig.Users() == 1 && !rig.rig.connection->HasRenderTargetDraws()));
}

// packet이 거절되거나 렌더러가 NotReady를 돌려주면 기록을 다시 만들고, 그린 뒤에는 만들지 않는다.
TEST(WorldIntegration_RenderTargetPassesAreRecordedAgain) {
    PassRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    auto passes = rig.DrawPasses(&done);
    REQUIRE(passes);
    REQUIRE((rig.Send(false) == 1 && rig.probe.records == 1));
    REQUIRE((rig.Send() == 1 && rig.probe.records == 2));
    // 결과를 기다리는 동안에는 보내지 않는다.
    REQUIRE((rig.Send() == 0 && rig.probe.records == 2));
    REQUIRE(rig.Answer(passes.Value(), ErrorCode::NotReady));
    REQUIRE((rig.Send() == 1 && rig.probe.records == 3 && done.calls == 0));
    CHECK(rig.sent[0].number == passes.Value());
    REQUIRE(rig.Answer(passes.Value()));
    REQUIRE((rig.Send() == 0 && rig.probe.records == 3));
    CHECK((done.calls == 1 && rig.probe.live == 0));
}

// 막힌 동안에는 미리 읽게 하고, 취소하거나 준비가 실패하면 보내지 않고 지운다.
TEST(WorldIntegration_RenderTargetPassesEndWithoutDrawing) {
    PassRig rig;
    REQUIRE(rig.Begin());
    DoneLog done;
    DoneLog second;
    rig.probe.readiness = ErrorCode::NotReady;
    auto waiting = rig.DrawPasses(&done);
    auto behind = rig.DrawPasses(&second);
    REQUIRE((waiting && behind && rig.probe.live == 2));
    REQUIRE((rig.Send() == 0 && rig.probe.preloads == 1));
    rig.Targets().CancelDraw(waiting.Value());
    rig.probe.readiness = ErrorCode::DependencyFailed;
    {
        LogErrorCapture errors("WorldIntegration.RenderTargets");
        REQUIRE(rig.Send() == 0);
        // done은 호스트가 통지를 넘길 때 부른다.
        REQUIRE(rig.PassNotices());
    }

    CHECK((done.calls == 0 && second.calls == 1 && second.error == ErrorCode::DependencyFailed));
    CHECK((rig.probe.live == 0 && rig.probe.records == 0 && rig.Users() == 1));
}

// 자기 대상을 읽는 것과 잘못된 대상은 바로 거절하고, 모양이 바뀐 대상에는 그리지 않는다.
TEST(WorldIntegration_RenderTargetPassesRefuseBadTargets) {
    PassRig rig;
    REQUIRE(rig.Begin());
    rig.probe.reads = rig.target;
    CHECK(rig.DrawPasses().Error() == ErrorCode::InvalidArgument);
    CHECK(rig.Targets().DrawPasses(rig.target, {}).Error() == ErrorCode::InvalidArgument);
    CHECK((rig.probe.live == 0 && rig.Users() == 1));
    rig.probe.reads = {};

    DoneLog done;
    LogErrorCapture errors("WorldIntegration.RenderTargets");
    REQUIRE(rig.DrawPasses(&done));
    // 부른 뒤에 대상을 읽게 되어도 그리지 않는다.
    rig.probe.reads = rig.target;
    REQUIRE((rig.Send() == 0 && rig.PassNotices()));
    CHECK((done.calls == 1 && done.error == ErrorCode::InvalidArgument));
    rig.probe.reads = {};

    REQUIRE(rig.DrawPasses(&done));
    RenderTargetShape shape;
    shape.sizeX = TargetWidth * 2;
    shape.sizeY = TargetHeight;
    shape.format = RenderTargetTextureFormat::RGBA16Float;
    REQUIRE(rig.Targets().Reshape(rig.target, shape));
    REQUIRE((rig.Send() == 0 && rig.PassNotices()));
    CHECK((done.calls == 2 && done.error == ErrorCode::StaleHandle));
    CHECK((rig.probe.live == 0 && rig.probe.records == 0));
}

} // namespace render_target_passes_tests_file
