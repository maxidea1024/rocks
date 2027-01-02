#pragma once

#include "AnimationPreviewFloor.h"
#include "AnimationPreviewFollower.h"

#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorViewport/EditorPreviewMesh.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Animation/RootMotionMode.h>
#include <Object/AssetId.h>

namespace rocks {

class SkeletalMeshComponent;

} // namespace rocks

namespace rocks::editor {

class EditorPreviewScene;
class EditorPreviewViewport;
class EditorViewportModuleApi;
struct AssetEditorArgs;

// 애니메이션의 root motion을 미리 보기가 어떻게 쓰는지다(Docs/Design/AnimationGraph 23.5절).
enum class AnimationPreviewRootMotion : uint8 {
    // 캐릭터가 제자리에 있다.
    Ignore,
    // 캐릭터가 움직이고, 바닥의 끝에 닿으면 반대쪽에서 이어 간다.
    Loop,
    // Loop와 같고, 한 바퀴를 돌면 시작 자리로 돌아간다. 언제 돌았는지는 재생하는 쪽이 알므로 그쪽이
    // ResetCharacter나 PlaceCharacter를 부른다.
    LoopAndReset
};

// 애니메이션 편집기들이 함께 쓰는 캐릭터 미리 보기다(Docs/Design/AnimationGraph 23.5절): 장면,
// viewport, 캐릭터 하나, 한 프레임의 순서, root motion과 바닥. 무엇을 재생하고 얼마나 진행할지는
// 모른다. 그것은 쓰는 쪽이 SetDrive로 정한다.
//
// 한 프레임은 이 순서다: 장면의 갱신 → LOD → Drive → 바닥 안으로 → AfterDrive. viewport가 화면에
// 없으면 뒤의 넷을 하지 않는다. 다른 창이 보고 있으면(KeepPlaying) 한다.
//
// 사용 예(창 내용 짓기):
//   auto preview = UniquePtr<AnimationPreview>::TryMake(allocator, allocator);
//   if (auto built = preview.Value()->Build(args, "AnimationGraphPreview"); !built) { return built;
//   }
//   ...preview.Value()->Viewport()를 Viewport 탭 내용으로...
//   preview.Value()->SetDrive(AnimationPreview::Drive::CreateRaw(this, &Window::Advance));
//   (void)preview.Value()->ShowMesh(hero);
//   preview.Value()->Release();   // 재생하던 에셋을 놓기 전, 창보다 먼저
//
// 수명: 셸 서비스는 Release까지 산다. viewport 요소는 창이 더 쥘 수 있다(Release 뒤에는 안내 글만
// 보인다). 스레드: UI 스레드 전용이다.
class AnimationPreview final : private PreviewWorldFrameClient {
public:
    // 자동 LOD다(화면 크기로 고른다).
    static constexpr int32 AutoLod = -1;

    explicit AnimationPreview(Allocator& allocator) noexcept;
    ~AnimationPreview() noexcept;

    AnimationPreview(const AnimationPreview&) = delete;
    AnimationPreview& operator=(const AnimationPreview&) = delete;

    // viewport와 장면을 짓는다. name은 World와 로그의 이름이고 이 객체보다 오래 산다. 장면을 만들
    // 수 없으면(셸 렌더가 없음, 만들기 실패) viewport만 두고 성공이다. 까닭은 로그와 안내 글이고,
    // HasScene이 거짓이다. viewports는 viewport에서 바꾼 조명을 저장할 모듈이다(없으면 이 창에만
    // 남는다). moving은 Ignore가 아닐 때 캐릭터에 쓸 방식이다. Everything은 화면에 보이는 비율로
    // 섞고, AnimationCompositionsOnly는 보이는 슬롯과 상관없이 컴포지션의 움직임을 그대로 쓴다.
    // 오류: 이미 지음 AlreadyExists, viewport 만들기의 오류.
    Result<void> Build(const AssetEditorArgs& editor, StringView name,
                       EditorViewportModuleApi* viewports = nullptr,
                       RootMotionMode moving = RootMotionMode::Everything) noexcept;

    // 장면을 부순다. 여러 번 불러도 된다. 뒤로는 Drive와 AfterDrive를 부르지 않는다.
    void Release() noexcept;

    const SharedPtr<EditorPreviewViewport>& Viewport() const noexcept {
        return viewport_;
    }

    bool HasScene() const noexcept {
        return static_cast<bool>(scene_);
    }

    // 장면이다(없으면 null).
    EditorPreviewScene* Scene() const noexcept {
        return scene_.Get();
    }

    // 재생하는 캐릭터의 SkeletalMeshComponent다(장면이 없으면 null handle). ShowMesh가 메시를
    // 바꾸거나 다른 캐릭터를 따라 해도 같다.
    ObjectHandle Character() const noexcept {
        return mesh_.Component();
    }

    // 화면에 보이는 캐릭터다. 따라 하거나 자세를 고쳐 보이는 동안에는 그것을 보이는 캐릭터고, 그
    // 밖에는 Character와 같다.
    ObjectHandle ShownCharacter() const noexcept {
        return ShownMesh().Component();
    }

    // 캐릭터의 메시를 바꾼다. 빈 id면 아무것도 보이지 않는다. 재생하던 것과 자리는 남는다. 카메라는
    // 처음 보인 메시에만 맞추고, 바닥은 메시마다 맞춘다. 오류: 장면이 없음 NotReady, 할당 실패.
    // 메시를 로드하지 못한 것은 오류가 아니다(Mesh로 본다).
    Result<void> ShowMesh(AssetId mesh) noexcept;

    // 화면에 보이는 메시의 LOD 수다. 아직 로드하지 않았으면 0이다.
    int32 LodCount() const noexcept;

    // 화면에 보이는 메시의 지금 상태다(장면이 없으면 기본값).
    EditorPreviewMeshState Mesh() const noexcept;

    // 다른 World의 캐릭터를 따라 할지다(Docs/Design/AnimationGraph 26.6절). 따라 하는 동안 재생하는
    // 캐릭터는 감추고 멈춰 Drive와 AfterDrive를 부르지 않는다(KeepPlaying이면 부른다). 그만두면
    // 멈춘 데서 이어진다. 화면, 바닥, LOD는 따라 하는 캐릭터의 것이다. 오류: 따라 할 캐릭터를
    // 만들지 못함. 그때도 따라 하는 중이고 아무것도 보이지 않는다.
    //
    // 사용 예:
    //   (void)preview.SetFollowing(true);
    //   ... 프레임마다 hero의 World 안에서: (void)preview.Follow(hero);
    //   (void)preview.SetFollowing(false);
    Result<void> SetFollowing(bool isFollowing) noexcept;

    bool IsFollowing() const noexcept {
        return isFollowing_;
    }

    // 다른 창이 이 캐릭터를 보고 있다. viewport가 화면에 없거나 다른 캐릭터를 따라 하는 중이어도
    // 다음 프레임에 재생하는 캐릭터를 진행한다. 한 프레임만이므로 보는 쪽이 프레임마다 부른다.
    void KeepPlaying() noexcept {
        isWatched_ = true;
    }

    // from의 지금 모습을 복사해 다음 프레임에 보인다. 따라 하는 중이 아니거나 화면에 없으면 할 일이
    // 없다. 오류: 할당 실패. 그때는 앞의 모습이 남는다.
    Result<void> Follow(const SkeletalMeshComponent& from) noexcept;

    // 프레임마다 캐릭터를 진행하는 함수다. 캐릭터를 움직이는 일은 모두 여기서 한다. 받는 시간은
    // 지난 실제 시간(초)이다. 비우면 기준 자세나 재생하던 자세로 멈춰 있다. 부르는 대상이 부서지기
    // 전에 비운다. 돌려준 오류는 처음 한 번 로그로 남기고 Failure가 준다.
    using Drive = Delegate<Result<void>(SkeletalMeshComponent&, double seconds)>;
    void SetDrive(Drive&& drive) noexcept;

    // 진행한 뒤의 캐릭터를 읽는 함수다. 진행이 실패한 프레임에도 부른다. 읽던 것이 옛것이 된 것을
    // 알아야 한다. 그때의 캐릭터는 앞의 자세 그대로다. 부르는 대상이 부서지기 전에 비운다.
    using AfterDrive = Delegate<void(SkeletalMeshComponent&)>;
    void SetAfterDrive(AfterDrive&& after) noexcept;

    // 재생한 자세를 고치는 함수다(Docs/Design/IkRig 6.8절 — UE IK Rig 편집기의 anim instance).
    // mesh는 이번 프레임을 재생한 캐릭터고 읽기만 한다. local은 그 캐릭터의 모든 본의 부모 기준
    // 자세고, 고친 것이 같은 프레임에 보인다. mesh의 메시는 로드되어 있다.
    using PoseEdit =
        Delegate<Result<void>(const SkeletalMeshComponent& mesh, Span<Transform3f> local)>;

    // 걸어 두면 재생하는 캐릭터는 감춘 채 LOD 0으로 진행하고, 고친 자세를 다른 캐릭터가 보인다.
    // 자리, morph, 고른 LOD는 그 캐릭터도 따른다. edit이 오류를 주면 재생한 자세를 그대로 보이고
    // Failure가 그 오류다. 비우면 재생하는 캐릭터를 다시 보인다. Build 뒤에 부르고, 부르는 대상이
    // 부서지기 전에 비운다. 장면이 없으면 할 일이 없다. 오류: 다른 캐릭터를 따라 하는 중
    // Unsupported, 보일 캐릭터를 만들지 못함(걸리지 않는다).
    //
    // 사용 예:
    //   (void)preview.SetPoseEdit(AnimationPreview::PoseEdit::CreateRaw(this,
    //   &IkRigPreview::Solve));
    Result<void> SetPoseEdit(PoseEdit&& edit) noexcept;

    bool IsEditingPose() const noexcept {
        return edit_.IsBound();
    }

    // 마지막 프레임의 오류다(없으면 None).
    ErrorCode Failure() const noexcept {
        return failure_;
    }

    // 그릴 LOD를 정한다(AutoLod면 자동). 다음 프레임부터 쓴다. 메시의 LOD보다 크면 마지막 LOD다.
    // 오류: AutoLod보다 작음 InvalidArgument.
    Result<void> SetLod(int32 lod) noexcept;

    int32 Lod() const noexcept {
        return lod_;
    }

    // root motion을 쓰는 법을 정한다. Ignore로 바꾸면 캐릭터가 원점으로 돌아간다. 장면이 없으면
    // 기억만 한다. 오류: 캐릭터를 옮기는 오류(방식은 바뀌었다).
    Result<void> SetRootMotion(AnimationPreviewRootMotion motion) noexcept;

    AnimationPreviewRootMotion RootMotion() const noexcept {
        return rootMotion_;
    }

    // 재생하는 동안 난 이벤트의 이름을 보일지다(Docs/Design/AnimationComposition 13.16.8절). 화면에
    // 쓰는 일은 AnimationPreviewPanel이 한다.
    void ShowEvents(bool isShown) noexcept {
        areEventsShown_ = isShown;
    }

    bool AreEventsShown() const noexcept {
        return areEventsShown_;
    }

    // 캐릭터를 원점에 처음 방향으로 돌려놓는다. 재생을 처음부터 다시 시작할 때 부른다. 장면이
    // 없으면 할 일이 없다. 오류: 캐릭터를 옮기는 오류.
    Result<void> ResetCharacter() noexcept;

    // 위와 같다. Drive와 AfterDrive 안에서는 캐릭터를 이미 잡고 있으므로 받은 컴포넌트로 부른다.
    // 계약: 장면이 있다.
    Result<void> ResetCharacter(SkeletalMeshComponent& mesh) noexcept;

    // 캐릭터를 원점에서 place만큼 옮긴 자리에 놓는다. 바닥 밖이면 안으로 접은 자리다. 자리를
    // 스스로 계산하는 재생이 프레임마다 부른다. isContinuous는 앞의 자리에서 이어서 움직인
    // 것인지다. 거짓이거나 접으면서 반대쪽 가장자리로 건너뛰었으면 장면의 속도를 지워, 화면을
    // 가로지르는 잔상이 생기지 않게 한다. 배율은 쓰지 않는다. 계약: 장면이 있다. 오류: 캐릭터를
    // 옮기는 오류.
    //
    // 사용 예(Drive 안):
    //   return preview.PlaceCharacter(mesh, moved, !hasRestarted);
    Result<void> PlaceCharacter(SkeletalMeshComponent& mesh, const Transform& place,
                                bool isContinuous) noexcept;

    // PreviewWorldHost가 프레임마다 부른다. 장면보다 나중이다.
    void UpdateFrame(double seconds) noexcept override;

private:
    // 마지막으로 그린 캐릭터다. Realtime이 꺼진 동안 다시 그릴지 견준다.
    struct Drawn {
        explicit Drawn(Allocator& allocator) noexcept : pose(allocator), morphs(allocator) {
        }

        Array<Transform3f> pose;
        Array<float> morphs;
        Vec3d location{};
        Quatd rotation = Quatd::Identity();
        uint64 generation = 0;
        int32 lod = 0;
        bool isVisible = false;
        bool isKnown = false;
    };

    Result<void> BuildScene(const AssetEditorArgs& editor) noexcept;
    void ReleaseScene() noexcept;
    Result<void> Advance(SkeletalMeshComponent& mesh, double seconds) noexcept;
    Result<void> KeepOnFloor(SkeletalMeshComponent& mesh) noexcept;
    void ApplyRootMotion(SkeletalMeshComponent& mesh) const noexcept;
    // 화면에 보이는 캐릭터다.
    const EditorPreviewMesh& ShownMesh() const noexcept {
        return isFollowing_ || edit_.IsBound() ? follower_.Mesh() : mesh_;
    }

    // 재생하는 캐릭터를 감추거나 보인다.
    Result<void> ShowPlayed(bool isShown) noexcept;
    // 재생한 자세를 고쳐 follower_에 넘긴다.
    Result<void> EditPose(const SkeletalMeshComponent& mesh) noexcept;

    // 재생하는 캐릭터와 따라 하는 캐릭터의 한 프레임이다. isShown은 재생하는 캐릭터가 화면에
    // 보이는지다.
    Result<void> UpdatePlayed(double seconds, bool isShown) noexcept;
    Result<void> UpdateFollower() noexcept;
    // 그린 것과 달라졌으면 다시 그리게 한다.
    void DrawChange(const SkeletalMeshComponent& mesh) noexcept;
    // 새 메시가 로드되면 바닥을 맞춘다.
    void FollowMesh(const SkeletalMeshComponent& mesh) noexcept;
    // 그린 것과 달라졌으면 적어 두고 참이다. 적어 둘 메모리가 없으면 늘 참이다.
    bool TakeChange(const SkeletalMeshComponent& mesh) noexcept;
    void ReportFailure(ErrorCode error) noexcept;
    Optional<Box<double>> TargetBounds() const noexcept;
    Optional<Box<double>> RestBounds() const noexcept;

    Allocator& allocator_;
    StringView name_;
    PreviewWorldHost* worlds_ = nullptr;
    SharedPtr<EditorPreviewViewport> viewport_;
    UniquePtr<EditorPreviewScene> scene_;
    EditorPreviewMesh mesh_;
    AnimationPreviewFollower follower_;
    Drive drive_;
    AfterDrive after_;
    PoseEdit edit_;
    // EditPose가 쓰는 부모 기준 자세와 component 공간의 자세다.
    Array<Transform3f> local_;
    Array<Transform3f> edited_;
    Drawn drawn_;
    // 바닥을 맞춘 메시의 세대다(0이면 아직 없다).
    uint64 stagedGeneration_ = 0;
    int32 lod_ = AutoLod;
    AnimationPreviewRootMotion rootMotion_ = AnimationPreviewRootMotion::Loop;
    RootMotionMode moving_ = RootMotionMode::Everything;
    // PlaceCharacter가 지나온 길이다.
    PreviewFloorPath placed_;
    ErrorCode failure_ = ErrorCode::None;
    // 경계가 빈 메시를 맞췄다. 경계가 생기면 한 번 다시 맞춘다.
    bool isFramedEmpty_ = false;
    bool areEventsShown_ = true;
    bool isFollowing_ = false;
    // 다음 프레임까지다.
    bool isWatched_ = false;
    // 재생하는 캐릭터가 이어지지 않은 자리로 옮겨졌다. 보이는 캐릭터를 옮길 때 지운다.
    bool hasJumped_ = false;
};

} // namespace rocks::editor
