#pragma once

#include "../../EditorFramework/Tests/ShellUnsavedEditsTestSupport.h"
#include "../Private/Blend/AnimationBlendRegistration.h"
#include "../Private/Blend/Preview/AnimationBlendPreview.h"
#include "../Private/Preview/AnimationPreview.h"
#include "../Private/Preview/AnimationPreviewCommands.h"
#include "AnimationBlendEditorTestBench.h"
#include "AnimationPreviewServicesTestSupport.h"

#include <AnimationRuntime/Blend/AnimationBlendLayout.h>
#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Platform/File.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/ManualClock.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

#include <Base/InitializerList.h>

// 블렌드 창의 미리 보기 시험이 함께 쓰는 장면이다(Docs/Design/AnimationBlend 10.10절). 창은 셸처럼
// 등록이 만든다. 미리 보기 World는 에셋을 읽지 않으므로 LoadMesh와 LoadBlend가 로드가 끝난 것을
// 흉내 낸다.
namespace rocks::editor::animation_blend_preview_test_support {

using namespace animation_blend_editor_test_support;
using namespace animation_preview_services_test_support;

// 왼쪽 표본의 클립은 오른쪽 표본의 클립보다 arm이 이만큼 멀다(cm). 섞인 비율이 arm에 나온다.
inline constexpr double LeftArmOffset = 100.0;
// root motion이 있는 클립이 +X로 가는 속도(cm/s)다.
inline constexpr double RootSpeed = 60.0;

// 로드한 블렌드의 모양이다. 가로축은 0–600이고 표본은 0과 300에 있다. 클립은 모두 1초다.
struct PlayedBlendSpec {
    // 클립에 step(0.3초)과 swing(0.5–0.7초) 이벤트가 있다.
    bool hasEvents = false;
    bool hasRootMotion = false;
    // 모든 표본이 한 장이다. 섞인 길이가 0이다.
    bool isSingleFrame = false;
    // 가로축의 완화 시간(초)이다.
    float smoothingTime = 0.0f;
    AdditiveType additiveType = AdditiveType::None;
};

// app이 시계 delegate를 쥐므로 장면보다 먼저 만들고 늦게 부순다.
struct BlendBenchClock {
    ui::ManualClock clock;
};

struct BlendPreviewBench : PreviewServices, BlendBenchClock, BlendEditorBench {
    BlendPreviewBench() noexcept : previews(screen.allocator), registration(screen.allocator) {
        // 세 기둥과 그 안의 탭이 모두 보이는 크기다.
        screen.size = {1000, 700};
        screen.app.SetClock(clock.Function());
        ready = ready && HasServices() && MakePreviewMeshes(assets) && StartEdits() && Register();
    }

    ~BlendPreviewBench() noexcept {
        (void)screen.app.SetCommands({}, {});
        CloseContent();
        registration.Release();
        applied.Reset();
        unsaved.Reset();
    }

    AssetEditorArgs PreviewArgs() noexcept {
        AssetEditorArgs args = EditorArgs();
        auto document = assets.editing->OpenDocument(FixedId(blendId));
        CHECK(document);
        args.details.document = document ? document.Value() : nullptr;
        args.details.object = assets.Asset(blendId);
        args.appliedEdits = applied.Get();
        args.preview.worlds = &host;
        return args;
    }

    // 셸 host처럼 창을 만들어 화면에 단다. 툴바를 채우면 창의 갱신이 시작된다.
    bool Open() noexcept {
        auto made = extensions.MakeAssetEditor(ObjectTypeIdOf<AnimationBlend>(), PreviewArgs());
        if (!made) {
            return false;
        }

        content = Move(made.Value());
        window = registration.FindWindow(content.docks.Get());
        if (!window || !root->TryAddChild(content.element) || !screen.Paint()) {
            return false;
        }

        ui::ToolBarBuilder builder(screen.allocator, screen.MakeShaper(), {},
                                   ui::ToolBarKind::Slim);
        if (!window->FillToolBar(builder)) {
            return false;
        }

        if (Shown().HasScene()) {
            // 처음 값은 원격 접속이면 꺼짐이다.
            View().SetRealtime(true);
        }

        return Settle();
    }

    // Open 뒤에 메시와 블렌드의 로드까지 끝난 창이다. 재생 중이고 처음에 있다.
    bool OpenPlaying(const PlayedBlendSpec& spec = {}) noexcept {
        return ready && Open() && LoadMesh() && LoadBlend(spec);
    }

    // host가 창을 닫는 순서다. 두 번째 호출은 할 일이 없다.
    void CloseContent() noexcept {
        if (content.release.IsBound()) {
            content.release.Execute();
        }

        if (content.element) {
            CHECK(root->RemoveChild(*content.element));
        }

        content = {};
        window.Reset();
    }

    // 셸의 프레임 하나다.
    bool Frame() noexcept {
        clock.Advance(PlayFrame);
        screen.app.BeginFrame();
        applied->Tick();
        unsaved->Tick();
        return screen.Paint();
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

    AnimationBlendPreview& Preview() const noexcept {
        return *window->Preview();
    }

    AnimationPreview& Shown() const noexcept {
        return *Preview().Preview();
    }

    EditorPreviewViewport& Viewport() const noexcept {
        return *Shown().Viewport();
    }

    EditorViewportView& View() const noexcept {
        return Viewport().View();
    }

    AnimationBlendGridView& GridView() const noexcept {
        return window->Grid().View();
    }

    template <class Body>
    bool With(Body&& body) noexcept {
        bool passed = false;
        const auto entered = Shown().Scene()->GetWorld().With<SkeletalMeshComponent>(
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

    // 재생하기로 한 블렌드의 로드가 끝났다.
    bool LoadBlend(const PlayedBlendSpec& spec = {}) noexcept {
        const SharedPtr<const AnimationBlendShared> shared = MakePlayed(spec);
        const AssetId asset = Preview().PlayedAsset();
        return shared && With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedAnimationBlend(asset, shared).IsOk();
               }) &&
               Step(0.0);
    }

    SharedPtr<const AnimationBlendShared> MakePlayed(const PlayedBlendSpec& spec) noexcept {
        auto made = SharedPtr<AnimationBlendShared>::TryMake(host.allocator, host.allocator);
        if (!made) {
            return {};
        }

        AnimationBlendShared& blend = *made.Value();
        blend.skeleton = FixedId(SkeletonId);
        blend.hasRootMotion = spec.hasRootMotion;
        blend.additiveType = spec.additiveType;
        AnimationBlendAxis axis;
        axis.max = 600.0f;
        axis.smoothingTime = spec.smoothingTime;
        const bool filled =
            blend.axes.TryPushBack(axis) && AddClip(blend, spec, 0.0f, LeftArmOffset) &&
            AddClip(blend, spec, 300.0f, 0.0) &&
            BuildAnimationBlendLayout(blend.axes.View(), blend.samples.View(), false,
                                      AnimationBlendDiagonal::Tangential, blend.layout) &&
            BuildAnimationBlendMarkers(blend.samples.View(), blend.clips.View(), blend.markers);
        return filled ? SharedPtr<const AnimationBlendShared>(made.Value())
                      : SharedPtr<const AnimationBlendShared>();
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

    // 오른쪽 표본의 클립이 seconds에 있는 자세인지다. 창을 열면 점이 그 표본 위에 있다.
    bool IsPosedAt(double seconds) noexcept {
        return IsNear(Arm(), ArmStart + ArmSpeed * seconds);
    }

    // 자리와 자세가 모두 seconds인지다. 한 바퀴가 1초라 비율과 초가 같다.
    bool IsAt(double seconds) noexcept {
        return IsNear(Preview().Position(), seconds) && IsPosedAt(seconds);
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

    // 재생을 멈추고 position으로 간다.
    bool SeekTo(double position) noexcept {
        Preview().Seek(position);
        return Step(0.0);
    }

    static constexpr Guid CommandId(AnimationPreviewCommand command) noexcept {
        return AnimationPreviewCommandId(AnimationBlendEditorCommandDomain, command);
    }

    bool IsEnabled(AnimationPreviewCommand command) const noexcept {
        return content.commands->IsEnabled(CommandId(command));
    }

    bool IsChecked(AnimationPreviewCommand command) const noexcept {
        return content.commands->IsChecked(CommandId(command));
    }

    bool Run(AnimationPreviewCommand command) noexcept {
        return IsEnabled(command) && content.commands->Execute(CommandId(command));
    }

    // 표본의 가로 자리를 바꾼다. 실행 취소 한 단계다.
    bool Place(uint32 sample, float x) noexcept {
        AnimationBlendEdits& edits = window->Edits();
        if (!edits.BeginEdit(Text::FromValue("Move Sample"))) {
            return false;
        }

        const bool isMoved = edits.MoveSample({.sample = sample, .position = Vec2(x, 0.0f)}).IsOk();
        edits.EndEdit(isMoved);
        return isMoved && Settle();
    }

    bool RemoveSamples() noexcept {
        while (!window->Edits().Samples().IsEmpty()) {
            if (!window->Edits().RemoveSample("Remove", 0)) {
                return false;
            }
        }

        return Settle();
    }

    // 셸의 저장이다.
    bool SaveBlend() noexcept {
        auto scope = assets.assets.session.BeginWrite();
        return scope && assets.editing->Save(FixedId(blendId), scope.Value().Lock()) && Settle();
    }

    // 미리 보기 에셋을 쓴 횟수다.
    uint32 PreviewWrites() const noexcept {
        return previews.previewCalls;
    }

    shell_unsaved_edits_test::FakeEditsHost previews;
    UniquePtr<ShellUnsavedEdits> unsaved;
    UniquePtr<ShellAppliedEdits> applied;
    AnimationBlendRegistration registration;
    AssetEditorContent content;
    // 창을 열 블렌드다.
    uint64 blendId = BlendId;
    SharedPtr<AnimationBlendWindow> window;

private:
    bool StartEdits() noexcept {
        auto madeUnsaved = UniquePtr<ShellUnsavedEdits>::TryMake(
            screen.allocator, screen.allocator, assets.Packages(), platform::PhysicalFileSystem(),
            assets.assets.session.Layout().SavedDirectory(), previews);
        if (!madeUnsaved) {
            return false;
        }

        unsaved = Move(madeUnsaved.Value());
        unsaved->Start();
        auto madeApplied = UniquePtr<ShellAppliedEdits>::TryMake(screen.allocator, screen.allocator,
                                                                 *assets.editing, *unsaved);
        if (!madeApplied) {
            return false;
        }

        applied = Move(madeApplied.Value());
        return true;
    }

    bool Register() noexcept {
        return registration
            .Register({.extensions = extensions,
                       .kinds = kinds,
                       .commands = shell.commands,
                       .menus = menus,
                       .notifications = notifications,
                       .platform = BlendWindowBench::Clipboard(),
                       .viewports = &viewports},
                      {})
            .IsOk();
    }

    bool AddClip(AnimationBlendShared& blend, const PlayedBlendSpec& spec, float at,
                 double armOffset) noexcept {
        const SharedPtr<const AnimationClipShared> clip = mesh_fixture::MakeAnimatedClip(
            host.allocator, meshes.skeleton, meshes.Intern("m0"),
            spec.hasEvents ? meshes.Intern("step") : Name{}, meshes.Intern("swing"));
        if (!clip) {
            return false;
        }

        // 방금 만든 사본이라 아직 아무도 읽지 않는다.
        AnimationClipShared& data = const_cast<AnimationClipShared&>(*clip);
        data.skeleton = FixedId(SkeletonId);
        for (Vec3& key : data.playback.tracks[ArmBone].translation) {
            key.x += static_cast<float>(armOffset);
        }

        if (spec.hasRootMotion && !MoveRoot(data)) {
            return false;
        }

        AnimationBlendSample sample;
        sample.clip = static_cast<uint32>(blend.clips.Size());
        sample.position = Vec2(at, 0.0f);
        sample.useSingleFrame = spec.isSingleFrame;
        return blend.samples.TryPushBack(sample) &&
               blend.clips.TryPushBack(SharedAnimationClip{
                   .data = SharedPtr<const AnimationClipData>(clip, clip.Get())});
    }

    static bool MoveRoot(AnimationClipShared& clip) noexcept {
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
};

} // namespace rocks::editor::animation_blend_preview_test_support
