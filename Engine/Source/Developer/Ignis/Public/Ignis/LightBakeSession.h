#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Ignis/BakeDiagnostic.h>
#include <Ignis/LightBakeEditStatus.h>
#include <Ignis/LightBakeOutcome.h>
#include <Ignis/LightBakePreviewStatus.h>
#include <Ignis/LightBakeRequest.h>
#include <Ignis/LightBakeState.h>

namespace rocks {

struct LightBakeKey;
struct LightBakePreviewObject;
class World;

// 레벨 조명을 처음부터 끝까지 굽는다(Docs/Design/Ignis 14.16.4절 — UE FStaticLightingManager와
// FStaticLightingSystem의 Build). 에디터의 "Build Lighting"과 bake-lighting 명령이 함께 쓴다.
//
//   Start: 검사와 추출(게임 스레드가 막힌다) → 계산(worker 프로세스) → atlas 만들기·저장 →
//   Level마다 확정하고 World에 적용
//
// 계산하는 동안 World를 편집해도 된다. 결과는 Start를 부른 때의 장면이고, 그 뒤 바뀐 물체는 구운
// 조명이 무효로 보인다. 요청의 followEdits를 켜면 고친 장면으로 worker를 다시 띄우고 마지막 장면의
// 결과를 저장한다. 진행은 ProgressHub의 작업 하나로 보이고 거기서 취소할 수 있다.
//
// 스레드: 게임 스레드에서만 쓴다. 계산은 세션이 만든 스레드가 기다린다.
//
// 예:
//   LightBakeSession session;
//   LightBakeRequest request;
//   request.assets = &service;
//   request.lock = &lock;
//   request.intermediateDirectory = layout.IntermediateDirectory();
//   request.profile = &hostEditorProfile;
//   request.formats = formats.View();
//   if (auto started = session.Start(world, request); !started) { return started; }
//   while (session.IsRunning()) {          // 에디터는 프레임마다 한 번 부른다
//       (void)session.Update(&world);
//       ...
//   }
//   if (session.Outcome().result == LightBakeResult::Succeeded) { ... }
//
// 예(고친 것을 따라가는 에디터의 프레임):
//   if (document.Revision() != seenRevision) { seenRevision = ...; session.NoteEdited(); }
//   session.SetEditing(document.HasOpenTransaction());
//   (void)session.Update(&world);           // 알린 뒤에 부른다
class ROCKS_IGNIS_API LightBakeSession {
public:
    LightBakeSession() noexcept;
    // 돌고 있으면 취소하고 worker가 끝나기를 기다린다. 확정하지 않은 결과는 버린다.
    ~LightBakeSession();
    LightBakeSession(const LightBakeSession&) = delete;
    LightBakeSession& operator=(const LightBakeSession&) = delete;

    // 굽기를 시작한다. World에 미룬 편집이 있으면 먼저 끝내고(World::Settle), 검사와 추출이 끝난 뒤
    // 돌아온다. 굽지 못하는 까닭이 진단에 있으면(저장하지
    // 않은 Level, 잘못된 머티리얼 등) 성공을 돌려주고 바로 Finished가 된다.
    //
    // 요청의 followEdits가 켜져 있으면 검사만 하고 돌아온다. 장면은 Update가 조금씩 읽고, 그동안의
    // 상태는 Extracting이다. 읽다가 나온 까닭이나 실패는 Update에서 끝난다.
    //
    // 실패: Busy(이미 돌고 있거나 World가 Tick·hook 안임), InvalidArgument(요청에 빈 칸이 있거나,
    // 잠금이 이 프로젝트의 것이 아니거나, 구울 Level이 없거나, buildLevels가 잘못됨), OutOfMemory,
    // 폴더와 장면 파일을 쓰지 못한 IO 오류. 실패해도 상태는 Finished이고(Busy는 빼고)
    // Outcome().error가 같은 오류다.
    Result<void> Start(World& world, const LightBakeRequest& request) noexcept;

    // 할 일을 조금 한다: 고친 장면을 몇 ms 동안 읽거나, atlas 하나나 Level 하나를 저장한다.
    // 프레임마다 부른다. 할 일이 없으면 바로 돌아온다. world는 결과를 적용할 World다. 그동안 레벨을
    // 닫았으면 null이나 다른 World를 넘긴다. 그때는 파일만 저장하고, 그 뒤로는 고친 것을 따라가지
    // 않는다. 도는 굽기도 다 읽은 장면도 없었으면(처음 장면이나, 앞의 worker를 취소하고 고친 장면을
    // 읽는 중) 구울 것이 없어 Blocked로 끝난다(NotFound).
    //
    // 실패: OutOfMemory, outputDirectory에 쓰지 못한 IO 오류. 세션은 Finished가 되고
    // Outcome().error가 같은 오류다. worker와 게시의 실패는 오류가 아니라 Outcome()에 있다.
    Result<void> Update(World* world) noexcept;

    // World를 고쳤다고 알린다. editDelayMilliseconds 동안 더 고치지 않으면 다시 읽는다. 장면이
    // 그대로면(이동 물체, 게임 값만 고침) worker를 다시 띄우지 않는다. 에셋을 고친 것은 세션이
    // 스스로 안다. 다음 Update보다 먼저 부른다. 따라가지 않으면 아무것도 하지 않는다. 다만
    // 따라가기를 끄기 전에 읽기 시작한 처음 장면은 섞이지 않게 다시 읽는다.
    void NoteEdited() noexcept;

    // 물체를 끄는 것처럼 끝나지 않은 편집이 있는지 알린다. 있는 동안은 장면을 읽지 않고 저장도
    // 시작하지 않는다. 끝나면 고친 것으로 센다. 프레임마다 불러도 된다. 따라가지 않을 때는
    // NoteEdited와 같다.
    void SetEditing(bool isEditing) noexcept;

    // 고친 장면을 기다리지 않고 지금 읽는다. 다 읽으면 돌아온다. 장면이 달라졌으면 앞의 worker를
    // 취소한 뒤이고, 새 worker는 다음 Update들이 띄운다. 구울 수 없는 장면이면 성공이고
    // EditStatus가 Blocked다. world는 Start에 준 것이다. 명령과 시험이 쓴다.
    //
    // 실패: InvalidArgument(고친 것을 따라가는 중이 아님), Busy(SetEditing으로 알린 편집이 끝나지
    // 않음), NotReady(읽는 동안 에셋이 계속 바뀜). Update의 실패도 돌려준다.
    Result<void> FlushEdits(World& world) noexcept;

    // 고친 것을 따라갈지 바꾼다. 끄면 도는 굽기로 끝내고, 도는 굽기가 없으면(처음 읽는 중이거나
    // 앞의 worker를 막 취소했음) 읽던 장면을 구운 뒤 끝낸다. 다시 켜면 그동안 고친 것이 있는지 한
    // 번 읽어 본다. 저장을 시작한 뒤에는 아무것도 바뀌지 않는다.
    void SetFollowingEdits(bool isFollowing) noexcept;

    // 고친 것을 따라가는 상태다. 마지막 Update 때의 값이다. 돌고 있지 않으면 Off다.
    LightBakeEditStatus EditStatus() const noexcept;

    // 고친 장면을 구울 수 없는 까닭이다. EditStatus가 Blocked가 아니면 비어 있다. 돌려준 것은 다음
    // Start, Update, FlushEdits까지 유효하다.
    Span<const BakeDiagnostic> EditDiagnostics() const noexcept;

    // 요청에 잠금이 없었고 이제 저장할 차례면 참이다. SetLock을 부르기 전의 Update는 아무것도
    // 저장하지 않고 기다린다. 그동안에도 취소할 수 있다.
    bool NeedsLock() const noexcept;

    // 저장에 쓸 프로젝트의 쓰기 잠금을 준다. 세션이 끝날 때까지 쥐고 있어야 한다.
    //
    // 실패: InvalidArgument(NeedsLock이 거짓이거나, 이 프로젝트의 잠금이 아님). 세션은 그대로다.
    //
    // 예:
    //   if (session.NeedsLock()) {
    //       if (auto begun = assets.BeginWrite()) {
    //           scope = Move(begun.Value());
    //           (void)session.SetLock(scope.Lock());
    //       } else if (begun.Error() != ErrorCode::Busy) {
    //           session.Fail(begun.Error());
    //       }                                  // Busy면 다음 프레임에 다시 한다
    //   }
    Result<void> SetLock(const AssetDatabaseLock& lock) noexcept;

    // 부르는 쪽의 오류로 굽기를 끝낸다. 저장할 잠금을 얻을 수 없을 때 부른다. 바로 Finished가 되고
    // Outcome().error가 error다. 결과는 저장할 차례면 PublishFailed다. 돌고 있지 않으면 아무것도
    // 하지 않는다.
    void Fail(ErrorCode error) noexcept;

    // 취소를 요청한다. Update를 계속 부르면 Finished가 된다. 돌고 있지 않으면 아무것도 하지 않는다.
    void Cancel() noexcept;

    // 돌고 있는 굽기의 취소를 요청했는지다. Cancel, 진행 표시의 취소, 요청의 token을 모두 본다.
    bool IsCancelRequested() const noexcept;

    // 굽는 중의 미리보기를 화면에서만 감추거나 다시 보인다(LightBakeRequest::preview). 감춘
    // 동안에도 받으므로 다시 보이면 바로 켜진다. 다음 Update부터다. 돌고 있지 않으면 아무것도 하지
    // 않는다.
    void SetPreviewHidden(bool isHidden) noexcept;

    // 미리보기의 진행 막대를 켜거나 끈다. 다음 Update부터다. 돌고 있지 않으면 아무것도 하지 않는다.
    void SetPreviewBars(bool areShown) noexcept;

    // 미리보기로 굽는 물체를 키 순서로 돌려준다. SetPreviewPriority에 줄 것을 고를 때 쓴다.
    // 미리보기가 없거나 멈췄으면 비어 있다. 그 밖에는 worker를 다시 띄울 때만
    // 바뀐다(EditStatus의 restarts). 돌려준 것은 다음 Start, Update, FlushEdits, Cancel까지
    // 유효하다.
    //
    // 예:
    //   for (const LightBakePreviewObject& object : session.PreviewObjects()) {
    //       if (IsOnScreen(object.bounds)) { keys.TryPushBack(object.key); }
    //   }
    //   (void)session.SetPreviewPriority(keys.View());
    Span<const LightBakePreviewObject> PreviewObjects() const noexcept;

    // 먼저 구울 물체를 중요한 것부터 알린다. 화면에 보이는 물체의 그림이 먼저 나아지게 한다. 순서만
    // 정하므로 결과는 같다. 앞에 알린 것을 대신한다. 라이트맵을 굽지 않는 물체는 건너뛰고, 할당
    // 256개까지만 쓴다. 미리보기가 없으면 아무것도 하지 않는다.
    //
    // 실패: OutOfMemory.
    Result<void> SetPreviewPriority(Span<const LightBakeKey> objects) noexcept;

    // 미리보기의 상태다. 돌고 있지 않으면 Off다.
    LightBakePreviewStatus PreviewStatus() const noexcept;

    LightBakeState State() const noexcept;

    bool IsRunning() const noexcept {
        const LightBakeState state = State();
        return state != LightBakeState::Idle && state != LightBakeState::Finished;
    }

    // 상태가 Finished일 때의 보고다. 다시 Start하면 지워진다.
    const LightBakeOutcome& Outcome() const noexcept;

private:
    struct Run;

    // 끝난 run_을 버린다.
    void CloseIfFinished() noexcept;

    LightBakeOutcome outcome_;
    UniquePtr<Run> run_;
    bool hasFinished_ = false;
};

} // namespace rocks
