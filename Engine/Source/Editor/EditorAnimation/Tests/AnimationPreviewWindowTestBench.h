#pragma once

#include "../../EditorFramework/Tests/ShellUnsavedEditsTestSupport.h"
#include "../Private/Preview/AnimationPreview.h"
#include "AnimationEditorShellTestBench.h"
#include "AnimationPreviewServicesTestSupport.h"

#include <AnimationRuntime/AnimationClipData.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Platform/File.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/ManualClock.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// 미리 보기가 있는 에셋 창의 시험이 함께 쓰는 장면이다(Docs/Design/AnimationBlend 10.10절). 창은
// 셸처럼 등록이 만든다.
namespace rocks::editor::animation_preview_window_test_support {

using namespace animation_editor_shell_test_support;
using namespace animation_preview_services_test_support;

// root motion이 있는 클립이 +X로 가는 속도(cm/s)다.
inline constexpr double RootSpeed = 60.0;

// app이 시계 delegate를 쥐므로 장면보다 먼저 만들고 늦게 부순다.
struct PreviewBenchClock {
    ui::ManualClock clock;
};

// clip의 root가 +X로 간다. clip은 방금 만든 사본이라 아직 아무도 읽지 않는다.
inline bool MoveClipRoot(AnimationClipShared& clip) noexcept {
    clip.rootMotion.enable = true;
    Array<Vec3>& keys = clip.playback.tracks[0].translation;
    keys.Clear();
    const uint32 last = clip.playback.sampleCount - 1;
    for (uint32 key = 0; key <= last; ++key) {
        const double moved = RootSpeed * key / last;
        if (!keys.TryPushBack(Vec3(static_cast<float>(moved), 0.0f, 0.0f))) {
            return false;
        }
    }

    return true;
}

// Bench는 EditorShellBench에서 온 장면이다. 쓰는 장면은 등록과 창을 더하고 Shown을 준다.
//
// 사용 예:
//   struct MyBench : PreviewWindowBench<MyEditorBench> {
//       MyBench() noexcept : PreviewWindowBench(MyAssetId), registration(screen.allocator) { ... }
//       ~MyBench() noexcept { CloseContent(); registration.Release(); }
//       AnimationPreview& Shown() const noexcept override { ... }
//   };
template <class Bench>
struct PreviewWindowBench : PreviewServices, PreviewBenchClock, Bench {
    explicit PreviewWindowBench(uint64 opened) noexcept
        : previews(this->screen.allocator), assetId(opened) {
        // 세 기둥과 그 안의 탭이 모두 보이는 크기다.
        this->screen.size = {1000, 700};
        this->screen.app.SetClock(this->clock.Function());
        this->ready =
            this->ready && HasServices() && MakePreviewMeshes(this->assets) && StartEdits();
    }

    // 쓰는 장면의 소멸자가 창을 먼저 닫는다.
    virtual ~PreviewWindowBench() noexcept {
        applied.Reset();
        unsaved.Reset();
    }

    // 창의 미리 보기다. 창이 있을 때만 부른다.
    virtual AnimationPreview& Shown() const noexcept = 0;

    AssetEditorArgs PreviewArgs() noexcept {
        AssetEditorArgs args = this->EditorArgs();
        auto document = this->assets.editing->OpenDocument(FixedId(assetId));
        CHECK(document);
        args.details.document = document ? document.Value() : nullptr;
        args.details.object = this->assets.Asset(assetId);
        args.appliedEdits = hasAppliedEdits ? applied.Get() : nullptr;
        args.preview.worlds = &host;
        return args;
    }

    // 셸 host처럼 창을 만들어 화면에 단다.
    bool OpenContent(TypeId type) noexcept {
        auto made = this->extensions.MakeAssetEditor(type, PreviewArgs());
        if (!made) {
            return false;
        }

        content = Move(made.Value());
        return this->root->TryAddChild(content.element) && this->screen.Paint();
    }

    // 툴바를 채운다. 그때 창의 갱신이 시작된다. 장면이 있으면 Realtime을 켠다.
    template <class Window>
    bool StartWindow(Window& window) noexcept {
        ui::ToolBarBuilder builder(this->screen.allocator, this->screen.MakeShaper(), {},
                                   ui::ToolBarKind::Slim);
        if (!window.FillToolBar(builder)) {
            return false;
        }

        if (Shown().HasScene()) {
            // 처음 값은 원격 접속이면 꺼짐이다.
            View().SetRealtime(true);
        }

        return Settle();
    }

    // host가 창을 닫는 순서다. 두 번째 호출은 할 일이 없다.
    void ReleaseContent() noexcept {
        if (content.release.IsBound()) {
            content.release.Execute();
        }

        if (content.element) {
            CHECK(this->root->RemoveChild(*content.element));
        }

        content = {};
    }

    // 셸의 프레임 하나다.
    bool Frame() noexcept {
        this->clock.Advance(PlayFrame);
        this->screen.app.BeginFrame();
        applied->Tick();
        unsaved->Tick();
        return this->screen.Paint();
    }

    // 장면의 프레임 하나와 그 뒤의 셸 프레임이다.
    bool Step(double seconds = PlayFrame) noexcept {
        RunScenes(seconds);
        return Frame();
    }

    // 시간을 보내지 않고 편집이 장면까지 가게 한다: 미리 보기 에셋을 쓰고, 다음 프레임에 쓸 수 있게
    // 되고, 그다음 장면의 프레임에 재생한다.
    bool Settle() noexcept {
        return Step(0.0) && Step(0.0) && Step(0.0);
    }

    EditorPreviewViewport& Viewport() const noexcept {
        return *Shown().Viewport();
    }

    EditorViewportView& View() const noexcept {
        return Viewport().View();
    }

    template <class Body>
    bool With(Body&& body) noexcept {
        bool passed = false;
        const auto entered = Shown().Scene()->GetWorld().template With<SkeletalMeshComponent>(
            Shown().Character(),
            [&](SkeletalMeshComponent& mesh) noexcept { passed = body(mesh); });
        return entered && passed;
    }

    // 지금 메시의 로드가 끝났다.
    bool LoadMesh(uint32 lodCount = 2) noexcept {
        const auto shared = MakeLoadedMesh({}, lodCount);
        return shared && With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedSkinnedMesh(mesh.GetSkinnedAsset().asset, shared).IsOk();
               }) &&
               Step(0.0);
    }

    // 캐릭터의 arm 자리다. 자세가 없으면 -1이다.
    double Arm() noexcept {
        double arm = -1.0;
        CHECK(With([&](SkeletalMeshComponent& mesh) noexcept {
            const Span<const Transform3f> pose = mesh.ComponentSpaceTransforms();
            arm = pose.Size() > ArmBone ? pose[ArmBone].translation.x : arm;
            return true;
        }));
        return arm;
    }

    // 캐릭터가 +X로 간 거리다.
    double Walked() noexcept {
        double at = 0.0;
        CHECK(With([&](SkeletalMeshComponent& mesh) noexcept {
            at = mesh.WorldLocation().x;
            return true;
        }));
        return at;
    }

    // arm이 1초에 ArmSpeed만큼 가는 1초 클립이다. armOffset만큼 떨어져 있다. hasEvents면
    // step(0.3초) 이벤트가 있다. swing(0.5–0.7초)은 늘 있다. 실패하면 null이다.
    SharedPtr<const AnimationClipShared> MakePlayedClip(bool hasEvents, bool hasRootMotion,
                                                        double armOffset) noexcept {
        const SharedPtr<const AnimationClipShared> clip = mesh_fixture::MakeAnimatedClip(
            host.allocator, meshes.skeleton, meshes.Intern("m0"),
            hasEvents ? meshes.Intern("step") : Name{}, meshes.Intern("swing"));
        if (!clip) {
            return {};
        }

        // 방금 만든 사본이라 아직 아무도 읽지 않는다.
        AnimationClipShared& data = const_cast<AnimationClipShared&>(*clip);
        data.skeleton = FixedId(SkeletonId);
        for (Vec3& key : data.playback.tracks[ArmBone].translation) {
            key.x += static_cast<float>(armOffset);
        }

        return hasRootMotion && !MoveClipRoot(data) ? SharedPtr<const AnimationClipShared>() : clip;
    }

    // 셸의 저장이다.
    bool SaveAsset() noexcept {
        auto scope = this->assets.assets.session.BeginWrite();
        return scope && this->assets.editing->Save(FixedId(assetId), scope.Value().Lock()).IsOk() &&
               Settle();
    }

    // 미리 보기 에셋을 쓴 횟수다.
    uint32 PreviewWrites() const noexcept {
        return previews.previewCalls;
    }

    shell_unsaved_edits_test::FakeEditsHost previews;
    UniquePtr<ShellUnsavedEdits> unsaved;
    UniquePtr<ShellAppliedEdits> applied;
    AssetEditorContent content;
    // 창을 열 에셋이다.
    uint64 assetId = 0;
    // 거짓이면 미리 보기 에셋을 만들지 못하는 셸이다. 창은 원래 에셋을 재생한다. 창을 열기 전에
    // 정한다.
    bool hasAppliedEdits = true;

private:
    bool StartEdits() noexcept {
        Allocator& allocator = this->screen.allocator;
        auto madeUnsaved = UniquePtr<ShellUnsavedEdits>::TryMake(
            allocator, allocator, this->assets.Packages(), platform::PhysicalFileSystem(),
            this->assets.assets.session.Layout().SavedDirectory(), previews);
        if (!madeUnsaved) {
            return false;
        }

        unsaved = Move(madeUnsaved.Value());
        unsaved->Start();
        auto madeApplied = UniquePtr<ShellAppliedEdits>::TryMake(allocator, allocator,
                                                                 *this->assets.editing, *unsaved);
        if (!madeApplied) {
            return false;
        }

        applied = Move(madeApplied.Value());
        return true;
    }
};

} // namespace rocks::editor::animation_preview_window_test_support
