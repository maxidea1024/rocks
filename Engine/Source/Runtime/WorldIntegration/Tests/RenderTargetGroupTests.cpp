#include "RenderTargetDrawTestSupport.h"

#include <Base/InitializerList.h>

// render target의 여러 쓰기와 읽기를 한 차례로 잇는 묶음의 시험이다(Docs/Design/RenderTargetTexture
// 7.7절): 순서, 읽기를 올리는 때, 실패, 막아 둔 대상, 취소, 연결을 뗌.
using namespace rocks;
using namespace rocks::texture_cache_test;
using namespace rocks::test::render_target_draw_test_support;

namespace render_target_group_tests_file {

using render::testing::RecordingDevice;

constexpr uint32 PixelBytes = 8;
constexpr uint8 ReadFill = 0x3c;
constexpr graphics::TextureRegion2D OnePixel{0, 0, 1, 1};

// 읽을 대상 하나와 쓸 대상 하나를 가진 장치다. 쓸 대상은 rig.target이다.
struct GroupRig : DrawRig {
    bool BeginPair() noexcept {
        if (!Begin()) {
            return false;
        }

        textures.device.SetReadbackFill(ReadFill);
        auto made = Targets().Create(Desc());
        input = made ? made.Value() : RuntimeRenderTargetId{};
        return made.IsOk() && Send() == 0;
    }

    // 한 텍셀을 올린다.
    Result<void> UploadPixel(const RenderTargetRef& to) noexcept {
        const uint8 pixel[PixelBytes] = {};
        return Targets().Upload(to, 0, OnePixel, sizeof(pixel), pixel);
    }

    // 텍스처 lane에 오른 일을 끝내고 통지를 캐시에 넘긴 뒤, 줄을 한 번 돌린다.
    bool Turn() noexcept {
        (void)textures.DeliverNotices();
        return PassNotices();
    }

    uint32 Uploads() noexcept {
        (void)textures.DeliverNotices();
        return textures.CountOps(RecordingDevice::Op::UpdateTextureRegion);
    }

    uint32 Reads() noexcept {
        (void)textures.DeliverNotices();
        return textures.CountOps(RecordingDevice::Op::RequestReadback);
    }

    RuntimeRenderTargetId input;
};

// 부른 순서로 돈다. 첫 올리기는 바로 나가고, 읽기와 그 뒤의 올리기는 앞 그리기의 결과가 온 뒤에
// 나간다. done은 읽기까지 끝난 뒤 한 번이다.
TEST(WorldIntegration_RenderTargetGroupKeepsOrder) {
    GroupRig rig;
    REQUIRE(rig.BeginPair());
    RenderTargetScene& targets = rig.Targets();
    DoneLog done;
    auto group = targets.BeginGroup();
    REQUIRE(group);
    CHECK(targets.BeginGroup().Error() == ErrorCode::Busy);
    REQUIRE(rig.UploadPixel(rig.input));
    REQUIRE(targets.Copy(rig.target, rig.input));
    const uint64 drawn = rig.Draw(MaterialAsset);
    REQUIRE(drawn != 0);
    auto first = targets.Read(rig.target);
    REQUIRE(first);
    REQUIRE(rig.UploadPixel(rig.input));
    REQUIRE(targets.Clear(rig.target, LinearColor()));
    auto second = targets.Read(rig.target);
    REQUIRE(second);
    CHECK(rig.Uploads() == 0);
    REQUIRE(targets.EndGroup(done.Watch(rig.rig.allocator)));
    CHECK(rig.Uploads() == 1 && rig.rig.connection->HasRenderTargetDraws());

    REQUIRE(rig.Send() == 2);
    const render::RenderTargetDrawRequest copy = rig.sent[0];
    CHECK((copy.kind == render::RenderTargetDrawKind::Copy && copy.number < drawn));
    CHECK((copy.target.texture == rig.sent[1].target.texture &&
           copy.source.texture != copy.target.texture));
    CHECK((copy.source.width == TargetWidth && copy.source.height == TargetHeight));
    CHECK((rig.sent[1].kind == render::RenderTargetDrawKind::Material &&
           rig.sent[1].number == drawn));
    // 결과가 하나라도 남아 있으면 읽지 않는다.
    REQUIRE((rig.Answer(copy.number) && rig.Send() == 0));
    CHECK(rig.Reads() == 0);
    CHECK(targets.TakeRead(first.Value()).Error() == ErrorCode::NotReady);

    // 앞이 끝나면 읽기, 올리기, 뒤의 지우기가 같은 프레임에 이어진다.
    REQUIRE(rig.Answer(drawn));
    CHECK(rig.Reads() == 1 && rig.Uploads() == 2);
    REQUIRE(rig.Send() == 1);
    CHECK(rig.sent[0].kind == render::RenderTargetDrawKind::Clear);
    REQUIRE(rig.Answer(rig.sent[0].number));
    CHECK(done.calls == 0 && !targets.Drawing().IsBusy());
    // 읽기만 남아도 쉬는 호스트가 프레임을 낸다.
    CHECK(rig.rig.connection->HasRenderTargetDraws());
    REQUIRE(rig.Turn());
    CHECK(done.calls == 1 && done.error == ErrorCode::None);
    CHECK((!rig.rig.connection->HasRenderTargetDraws() && rig.Users() == 1));
    for (const uint64 number : {first.Value(), second.Value()}) {
        auto read = targets.TakeRead(number);
        REQUIRE(read);
        CHECK((read.Value().width == TargetWidth && read.Value().height == TargetHeight));
        CHECK(read.Value().pixels.View()[0] == ReadFill);
    }

    // 묶음이 끝나면 올리기는 다시 바로 한다.
    REQUIRE(rig.UploadPixel(rig.input));
    CHECK(rig.Uploads() == 3);
}

// 돌아온 그리기를 다시 그리기 전에는 읽지 않는다.
TEST(WorldIntegration_RenderTargetGroupReadWaitsForResend) {
    GroupRig rig;
    REQUIRE(rig.BeginPair());
    DoneLog done;
    REQUIRE(rig.Targets().BeginGroup());
    const uint64 drawn = rig.Draw(MaterialAsset);
    auto read = rig.Targets().Read(rig.target);
    REQUIRE((drawn != 0 && read));
    REQUIRE(rig.Targets().EndGroup(done.Watch(rig.rig.allocator)));
    REQUIRE((rig.Send() == 1 && rig.Answer(drawn, ErrorCode::NotReady)));
    CHECK(rig.Reads() == 0);
    REQUIRE((rig.Send() == 1 && rig.sent[0].number == drawn && rig.Answer(drawn)));
    CHECK(rig.Reads() == 1);
    REQUIRE(rig.Turn());
    CHECK(done.calls == 1 && done.error == ErrorCode::None);
    CHECK(rig.Targets().TakeRead(read.Value()));
}

// 하나가 실패하면 나머지를 버리고 첫 오류로 끝난다. 읽기는 놓인다. 다음 묶음은 그대로 돈다.
TEST(WorldIntegration_RenderTargetGroupStopsAtFailure) {
    LogErrorCapture logs("WorldIntegration.RenderTargets");
    REQUIRE(logs.started);
    GroupRig rig;
    REQUIRE(rig.BeginPair());
    RenderTargetScene& targets = rig.Targets();
    DoneLog done;
    DoneLog draw;
    DoneLog next;
    REQUIRE(targets.BeginGroup());
    const uint64 failed = rig.Draw(MaterialAsset);
    REQUIRE((failed != 0 && targets.Read(rig.input)));
    const uint64 dropped = rig.Draw(MaterialAsset, &draw);
    auto read = targets.Read(rig.target);
    REQUIRE((dropped != 0 && read));
    REQUIRE(targets.EndGroup(done.Watch(rig.rig.allocator)));
    REQUIRE(targets.BeginGroup());
    const uint64 later = rig.Draw(MaterialAsset);
    REQUIRE((later != 0 && targets.EndGroup(next.Watch(rig.rig.allocator))));

    REQUIRE((rig.Send() == 1 && rig.sent[0].number == failed));
    REQUIRE(rig.Answer(failed, ErrorCode::DependencyFailed));
    CHECK(done.calls == 1 && done.error == ErrorCode::DependencyFailed);
    CHECK(draw.calls == 1 && draw.error == ErrorCode::Cancelled);
    CHECK((rig.Reads() == 0 && next.calls == 0 && logs.Errors() == 1));
    CHECK(targets.TakeRead(read.Value()).Error() == ErrorCode::NotFound);
    REQUIRE((rig.Send() == 1 && rig.sent[0].number == later && rig.Answer(later)));
    CHECK((next.calls == 1 && next.error == ErrorCode::None && rig.Users() == 1));
}

// 곧바로 거절된 부르기도 묶음의 실패다. 부른 쪽이 오류를 보지 않아도 done이 안다. 그 앞과 뒤의
// 요청은 나가지 않는다.
TEST(WorldIntegration_RenderTargetGroupCountsRefusedCalls) {
    LogErrorCapture logs("WorldIntegration.RenderTargets");
    REQUIRE(logs.started);
    GroupRig rig;
    REQUIRE(rig.BeginPair());
    RenderTargetScene& targets = rig.Targets();
    enum class Refused : uint8 {
        NullMaterial,
        UnknownTarget,
        ProtectedDraw,
        ProtectedClear,
        CopyToItself
    };
    CHECK(targets.GroupError() == ErrorCode::None);
    uint32 warnings = 0;
    for (const Refused refused :
         {Refused::NullMaterial, Refused::UnknownTarget, Refused::ProtectedDraw,
          Refused::ProtectedClear, Refused::CopyToItself}) {
        DoneLog done;
        REQUIRE(targets.BeginGroup());
        REQUIRE(rig.Draw(MaterialAsset) != 0);
        CHECK(targets.GroupError() == ErrorCode::None);
        ErrorCode expected = ErrorCode::InvalidArgument;
        switch (refused) {
        case Refused::NullMaterial:
            CHECK(!targets.DrawMaterial(rig.target, SceneMaterialRef{}));
            break;
        case Refused::UnknownTarget: {
            auto gone = targets.Create(DrawRig::Desc());
            REQUIRE((gone && targets.Release(gone.Value())));
            CHECK(!rig.UploadPixel(gone.Value()));
            expected = ErrorCode::NotFound;
            break;
        }
        case Refused::ProtectedDraw:
            targets.ProtectInGroup(rig.input);
            CHECK(!targets.DrawMaterial(rig.input, MaterialAsset));
            ++warnings;
            break;
        case Refused::ProtectedClear:
            targets.ProtectInGroup(rig.input);
            CHECK(!targets.Clear(rig.input, LinearColor()));
            ++warnings;
            break;
        case Refused::CopyToItself:
            CHECK(!targets.Copy(rig.target, rig.target));
            break;
        }

        targets.ProtectInGroup(RenderTargetRef{});
        CHECK(targets.GroupError() == expected);
        REQUIRE(rig.Draw(MaterialAsset) != 0);
        REQUIRE(targets.EndGroup(done.Watch(rig.rig.allocator)));
        CHECK(targets.GroupError() == ErrorCode::None);
        CHECK(rig.Send() == 0 && done.calls == 0);
        REQUIRE(rig.PassNotices());
        CHECK(done.calls == 1 && done.error == expected);
        CHECK((rig.Users() == 1 && !rig.rig.connection->HasRenderTargetDraws()));
    }

    CHECK(logs.Warnings() == warnings && logs.Errors() == 0);
    // 막아 둔 대상은 읽을 수 있고, 묶음이 닫히면 풀린다.
    REQUIRE(targets.BeginGroup());
    targets.ProtectInGroup(rig.input);
    CHECK((targets.Copy(rig.target, rig.input) && targets.Read(rig.input)));
    REQUIRE(targets.EndGroup());
    CHECK(targets.Clear(rig.input, LinearColor()));
}

// 크기나 형식이 다른 복사는 실을 때 안다.
TEST(WorldIntegration_RenderTargetCopyNeedsTheSameShape) {
    LogErrorCapture logs("WorldIntegration.RenderTargets");
    REQUIRE(logs.started);
    GroupRig rig;
    REQUIRE(rig.BeginPair());
    RenderTargetTextureDesc wide = DrawRig::Desc();
    wide.sizeX = TargetWidth * 2;
    RenderTargetTextureDesc other = DrawRig::Desc();
    other.format = RenderTargetTextureFormat::R32Float;
    for (const RenderTargetTextureDesc& desc : {wide, other}) {
        auto source = rig.Targets().Create(desc);
        REQUIRE(source);
        // 묶음 밖의 복사도 줄에 선다.
        REQUIRE(rig.Targets().Copy(rig.target, source.Value()));
        CHECK(rig.Targets().Release(source.Value()));
        CHECK(rig.Send() == 0);
        REQUIRE(rig.PassNotices());
        // 같은 대상의 같은 까닭은 한 번만 적는다.
        CHECK(logs.Errors() == 1);
        CHECK((rig.Users() == 1 && rig.Targets().Store().Find(source.Value()) == nullptr));
    }

    // 묶음 안에서 실을 때 실패하면 뒤 요청도 싣지 않는다.
    DoneLog done;
    auto wrong = rig.Targets().Create(wide);
    REQUIRE((wrong && rig.Targets().BeginGroup()));
    REQUIRE(rig.Targets().Copy(rig.target, wrong.Value()));
    REQUIRE(rig.Draw(MaterialAsset) != 0);
    REQUIRE(rig.Targets().EndGroup(done.Watch(rig.rig.allocator)));
    CHECK(rig.Send() == 0);
    REQUIRE(rig.PassNotices());
    CHECK(done.calls == 1 && done.error == ErrorCode::InvalidArgument);
    CHECK(rig.Targets().Release(wrong.Value()));

    // 보낸 뒤 원본의 모양을 바꾸면 보내지 않은 복사만 실패한다.
    RenderTargetShape shape;
    shape.sizeX = TargetWidth;
    shape.sizeY = TargetHeight * 2;
    shape.format = RenderTargetTextureFormat::RGBA16Float;
    REQUIRE(rig.Targets().Copy(rig.target, rig.input));
    REQUIRE((rig.Send() == 1 && rig.Targets().Copy(rig.target, rig.input)));
    REQUIRE(rig.Targets().Reshape(rig.input, shape));
    REQUIRE(rig.Answer(rig.sent[0].number));
    CHECK(rig.Send() == 0);
    REQUIRE(rig.PassNotices());
    CHECK((rig.Users() == 1 && !rig.Targets().Drawing().IsBusy()));
}

// 취소하면 done이 불리지 않고, 기다리던 요청과 읽기가 없어진다.
TEST(WorldIntegration_RenderTargetGroupCancel) {
    GroupRig rig;
    REQUIRE(rig.BeginPair());
    RenderTargetScene& targets = rig.Targets();
    DoneLog done;
    DoneLog draw;
    auto group = targets.BeginGroup();
    REQUIRE(group);
    const uint64 sent = rig.Draw(MaterialAsset, &draw);
    auto read = targets.Read(rig.target);
    REQUIRE((sent != 0 && read && rig.Draw(MaterialAsset, &draw) != 0));
    REQUIRE(targets.EndGroup(done.Watch(rig.rig.allocator)));
    REQUIRE(rig.Send() == 1);
    targets.CancelGroup(group.Value());
    targets.CancelGroup(group.Value());
    CHECK(targets.TakeRead(read.Value()).Error() == ErrorCode::NotFound);
    REQUIRE((rig.Answer(sent) && rig.Send() == 0));
    CHECK((done.calls == 0 && draw.calls == 0 && rig.Reads() == 0 && rig.Users() == 1));

    // 열린 묶음을 취소하면 닫을 것이 없다.
    group = targets.BeginGroup();
    REQUIRE((group && rig.Draw(MaterialAsset) != 0));
    targets.CancelGroup(group.Value());
    CHECK(targets.EndGroup(done.Watch(rig.rig.allocator)).Error() == ErrorCode::InvalidArgument);
    REQUIRE((rig.Send() == 0 && rig.PassNotices()));
    CHECK((done.calls == 0 && rig.Users() == 1 && !rig.rig.connection->HasRenderTargetDraws()));
}

// 연결을 떼면 끝낸 묶음은 Cancelled로 끝난다. 연결 없이는 열지 못한다.
TEST(WorldIntegration_RenderTargetGroupDetach) {
    GroupRig rig;
    REQUIRE(rig.BeginPair());
    RenderTargetScene& targets = rig.Targets();
    DoneLog done;
    REQUIRE(targets.BeginGroup());
    REQUIRE((rig.Draw(MaterialAsset) != 0 && targets.Read(rig.target)));
    REQUIRE(targets.EndGroup(done.Watch(rig.rig.allocator)));
    REQUIRE(rig.Send() == 1);
    targets.Drawing().Detach(true);
    CHECK(done.calls == 1 && done.error == ErrorCode::Cancelled);
    CHECK((rig.Users() == 1 && !targets.Drawing().HasGroups()));
    CHECK(targets.BeginGroup().Error() == ErrorCode::Unsupported);
}

// 빈 묶음도 다음 프레임에 끝난다. done이 다시 연 묶음은 그다음 프레임에 끝난다.
TEST(WorldIntegration_RenderTargetGroupRestartsFromDone) {
    GroupRig rig;
    REQUIRE(rig.BeginPair());
    RenderTargetScene& targets = rig.Targets();
    uint32 calls = 0;
    struct Again {
        RenderTargetScene* targets = nullptr;
        Allocator* allocator = nullptr;
        uint32* calls = nullptr;

        void Start() noexcept {
            CHECK(targets->BeginGroup());
            auto done = RenderTargetDrawDone::TryCreate(
                *allocator, [again = *this](Result<void> result) mutable noexcept {
                    CHECK(result);
                    ++*again.calls;
                    again.Start();
                });
            CHECK((done && targets->EndGroup(Move(done.Value()))));
        }
    };
    Again{&targets, &rig.rig.allocator, &calls}.Start();
    CHECK(calls == 0);
    REQUIRE(rig.PassNotices());
    CHECK(calls == 1);
    REQUIRE(rig.PassNotices());
    CHECK(calls == 2);
}

} // namespace render_target_group_tests_file
