#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorFramework/Tests/ShellUnsavedEditsTestSupport.h"
#include "../Private/Preview/AnimationAppliedEdits.h"
#include "AnimationBlendEditsTestBench.h"

#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <Platform/File.h>

// 컴파일이 없는 애니메이션 에셋의 적용한 상태다(Docs/Design/AnimationBlend 10.7.5, 10.11.4절):
// 언제 미리 보기 에셋을 쓰고 무엇을 재생하는지. 문제가 있는지는 시험이 정한다.
namespace animation_applied_edits_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_blend_edits_test_support;

namespace {

constexpr StringView Domain = "AnimationAppliedEditsTests";
constexpr uint64 NewBlendId = ExtraId;

struct AppliedBench : EditsBench {
    AppliedBench() noexcept : host(env.allocator) {
        ready = ready && StartServices();
    }

    ~AppliedBench() noexcept {
        subject.Stop();
        applied.Reset();
        unsaved.Reset();
    }

    bool StartServices() noexcept {
        auto madeUnsaved = UniquePtr<ShellUnsavedEdits>::TryMake(
            env.allocator, env.allocator, Packages(), platform::PhysicalFileSystem(),
            assets.session.Layout().SavedDirectory(), host);
        if (!madeUnsaved) {
            return false;
        }

        unsaved = Move(madeUnsaved.Value());
        unsaved->Start();
        auto madeApplied =
            UniquePtr<ShellAppliedEdits>::TryMake(env.allocator, env.allocator, *editing, *unsaved);
        if (!madeApplied) {
            return false;
        }

        applied = Move(madeApplied.Value());
        return true;
    }

    AnimationEditState State() const noexcept {
        return {.revision = revision, .isPlayable = isPlayable, .isChanging = isChanging};
    }

    // 창을 연 것과 같다.
    bool Start(uint64 id = BlendId) noexcept {
        return subject
            .Start({.edits = applied.Get(), .asset = FixedId(id), .previewDomain = Domain}, State())
            .IsOk();
    }

    // 셸의 프레임 하나다.
    void Frame() noexcept {
        applied->Tick();
        unsaved->Tick();
        subject.Update(State());
    }

    // 블렌드를 고친다. 실행 취소 한 단계다.
    bool EditBlend() noexcept {
        ++revision;
        return edits
            .EditAsset("Edit",
                       AnimationBlendAssetEdit::CreateLambda([](AnimationBlend& blend) noexcept {
                           blend.samples[1].position.x += 1.0f;
                           return Result<void>::Success();
                       }))
            .IsOk();
    }

    bool PlaysPreview() const noexcept {
        const AssetId shown = subject.ShownAsset();
        return !shown.IsNull() && !(shown == FixedId(BlendId)) && !(shown == FixedId(NewBlendId));
    }

    // 미리 보기 에셋에 마지막으로 쓴 편집이 of인지다.
    bool HasWritten(uint64 of) const noexcept {
        const Optional<uint64> written = subject.WrittenRevision();
        return written && *written == of;
    }

    uint32 Writes() const noexcept {
        return host.previewCalls;
    }

    shell_unsaved_edits_test::FakeEditsHost host;
    UniquePtr<ShellUnsavedEdits> unsaved;
    UniquePtr<ShellAppliedEdits> applied;
    AnimationAppliedEdits subject;
    uint64 revision = 1;
    bool isPlayable = true;
    bool isChanging = false;
};

} // namespace

TEST(EditorAnimation_AppliedEditsRejectsBadArguments) {
    AppliedBench bench;
    REQUIRE(bench.ready);
    AnimationAppliedEdits& subject = bench.subject;
    ShellAppliedEdits* const edits = bench.applied.Get();
    CHECK(subject.Start({.edits = edits, .asset = {}, .previewDomain = Domain}, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(subject.Start({.edits = edits, .asset = FixedId(BlendId), .previewDomain = {}}, {})
              .Error() == ErrorCode::InvalidArgument);
    // 시작하기 전에는 아무 일도 하지 않는다.
    subject.Update(bench.State());
    CHECK(subject.ShownAsset().IsNull() && bench.Writes() == 0);

    REQUIRE(bench.Start());
    CHECK(subject.Start({.edits = edits, .asset = FixedId(BlendId), .previewDomain = Domain}, {})
              .Error() == ErrorCode::AlreadyExists);
}

// 붙잡으며 쓴 사본이 지금 문서라 첫 프레임에 바로 재생한다. 문제가 없는 새 편집만 다시 쓴다.
TEST(EditorAnimation_AppliedEditsWritesPlayableEdits) {
    AppliedBench bench;
    REQUIRE(bench.ready && bench.Start());
    CHECK(bench.subject.ShownAsset().IsNull());
    bench.Frame();
    const AssetId preview = bench.subject.ShownAsset();
    const uint32 writes = bench.Writes();
    CHECK(bench.PlaysPreview() && writes == 1);
    CHECK(bench.HasWritten(bench.revision));
    bench.Frame();
    CHECK(bench.Writes() == writes);

    REQUIRE(bench.EditBlend());
    CHECK(!bench.HasWritten(bench.revision));
    bench.Frame();
    CHECK(bench.Writes() == writes + 1 && bench.subject.ShownAsset() == preview);
    const uint64 written = bench.revision;
    CHECK(bench.HasWritten(written));

    // 문제가 있는 동안에는 앞의 것이 남는다.
    bench.isPlayable = false;
    REQUIRE(bench.EditBlend());
    bench.Frame();
    CHECK(bench.Writes() == writes + 1 && bench.subject.ShownAsset() == preview);
    CHECK(bench.HasWritten(written));
    bench.isPlayable = true;
    REQUIRE(bench.EditBlend());
    bench.Frame();
    CHECK(bench.Writes() == writes + 2 && !bench.subject.HasFailed());

    // 끄는 동안의 값은 확정되지 않았다.
    bench.isChanging = true;
    REQUIRE(bench.EditBlend());
    bench.Frame();
    CHECK(bench.Writes() == writes + 2);
    bench.isChanging = false;
    bench.Frame();
    CHECK(bench.Writes() == writes + 3);
}

// 창을 다시 열어도 같은 미리 보기 에셋을 쓴다. 쿠킹 결과가 쌓이지 않는다.
TEST(EditorAnimation_AppliedEditsReusesThePreviewAsset) {
    AppliedBench bench;
    REQUIRE(bench.ready && bench.Start());
    bench.Frame();
    const AssetId preview = bench.subject.ShownAsset();
    REQUIRE(bench.PlaysPreview());
    bench.subject.Stop();
    bench.subject.Stop();
    bench.Frame();
    CHECK(bench.subject.ShownAsset().IsNull());
    for (const auto& copy : bench.host.copies) {
        CHECK(!(copy.asset == preview));
    }

    REQUIRE(bench.Start());
    bench.Frame();
    CHECK(bench.subject.ShownAsset() == preview);
}

// 문제가 있는 채로 붙잡은 사본은 재생하지 않는다.
TEST(EditorAnimation_AppliedEditsWaitsForAPlayableEdit) {
    AppliedBench bench;
    bench.isPlayable = false;
    REQUIRE(bench.ready && bench.Start());
    bench.Frame();
    CHECK(bench.subject.ShownAsset().IsNull() && !bench.subject.WrittenRevision());
    REQUIRE(bench.EditBlend());
    bench.isPlayable = true;
    // 앞의 미리 보기가 나오는 중이면 기다린다.
    bench.host.isUpdating = true;
    bench.Frame();
    CHECK(bench.subject.ShownAsset().IsNull());
    bench.host.isUpdating = false;
    bench.Frame();
    bench.Frame();
    CHECK(bench.PlaysPreview());
}

TEST(EditorAnimation_AppliedEditsOfANewAsset) {
    AppliedBench bench;
    REQUIRE(
        bench.ready && bench.Create<AnimationBlend>("/Game/NewMove", NewBlendId) &&
        bench.Change<AnimationBlend>(bench.Asset(NewBlendId), [&](AnimationBlend& blend) noexcept {
            return bench.FillBlend(blend, NewBlendId);
        }));
    REQUIRE(bench.editing->OpenDocument(FixedId(NewBlendId)) && bench.Start(NewBlendId));
    bench.Frame();
    CHECK(bench.subject.ShownAsset().IsNull() && bench.Writes() == 0);
    CHECK(bench.subject.WhyNoPreview() == UnshownEditsReason::NoFile);

    auto scope = bench.assets.session.BeginWrite();
    REQUIRE(scope && bench.editing->Save(FixedId(NewBlendId), scope.Value().Lock()));
    bench.Frame();
    bench.Frame();
    CHECK(bench.PlaysPreview() && bench.Writes() > 0);
    CHECK(bench.subject.WhyNoPreview() == UnshownEditsReason::None);
}

TEST(EditorAnimation_AppliedEditsOfAReadOnlyAsset) {
    AppliedBench bench;
    REQUIRE(bench.ready && bench.Packages().MarkWriteProtected(FixedId(BlendId)) && bench.Start());
    bench.Frame();
    CHECK(bench.subject.ShownAsset() == FixedId(BlendId) && bench.Writes() == 0);
    CHECK(bench.subject.WhyNoPreview() == UnshownEditsReason::ReadOnly);
}

// 실패는 되풀이하지 않고, 다음 편집에서 다시 쓴다.
TEST(EditorAnimation_AppliedEditsReportsFailedWrites) {
    AppliedBench bench;
    REQUIRE(bench.ready && bench.Start());
    bench.Frame();
    const AssetId preview = bench.subject.ShownAsset();
    REQUIRE(bench.PlaysPreview() && !bench.subject.HasFailed());

    bench.host.previewError = ErrorCode::IoError;
    REQUIRE(bench.EditBlend());
    bench.Frame();
    const uint32 writes = bench.Writes();
    CHECK(bench.subject.HasFailed());
    bench.Frame();
    CHECK(bench.Writes() == writes && bench.subject.HasFailed());
    CHECK(!bench.HasWritten(bench.revision));

    bench.host.previewError = ErrorCode::None;
    REQUIRE(bench.EditBlend());
    bench.Frame();
    CHECK(bench.Writes() == writes + 1 && !bench.subject.HasFailed());
    CHECK(bench.subject.ShownAsset() == preview);

    bench.host.previewError = ErrorCode::IoError;
    REQUIRE(bench.EditBlend());
    bench.Frame();
    CHECK(bench.subject.HasFailed());
    bench.subject.Stop();
    CHECK(!bench.subject.HasFailed() && !bench.subject.WrittenRevision());
}

// 셸 서비스가 없거나 사람 없는 실행이면 원래 에셋을 재생한다.
TEST(EditorAnimation_AppliedEditsWithoutTheShell) {
    AppliedBench bench;
    REQUIRE(bench.ready);
    AnimationAppliedEdits alone;
    REQUIRE(alone.Start({.asset = FixedId(BlendId), .previewDomain = Domain}, bench.State()));
    CHECK(alone.ShownAsset().IsNull());
    alone.Update({.revision = 2, .isPlayable = false});
    CHECK(alone.ShownAsset().IsNull());
    alone.Update({.revision = 3, .isPlayable = true});
    CHECK(alone.ShownAsset() == FixedId(BlendId));
    // 원래 에셋에는 고치는 대로 들어간다.
    CHECK(alone.WrittenRevision() && *alone.WrittenRevision() == 3);
    CHECK(alone.WhyNoPreview() == UnshownEditsReason::None && !alone.HasFailed());

    // Start를 부르지 않은 서비스는 붙잡지 못한다(NotReady).
    ShellUnsavedEdits idle(bench.env.allocator, bench.Packages(), platform::PhysicalFileSystem(),
                           bench.assets.session.Layout().SavedDirectory(), bench.host);
    ShellAppliedEdits service(bench.env.allocator, *bench.editing, idle);
    AnimationAppliedEdits unattended;
    REQUIRE(unattended.Start(
        {.edits = &service, .asset = FixedId(BlendId), .previewDomain = Domain}, bench.State()));
    unattended.Update(bench.State());
    CHECK(unattended.ShownAsset() == FixedId(BlendId) && bench.Writes() == 0);
}

} // namespace animation_applied_edits_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
