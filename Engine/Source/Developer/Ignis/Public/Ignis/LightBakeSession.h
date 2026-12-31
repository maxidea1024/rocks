#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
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
// 조명이 무효로 보인다. 진행은 ProgressHub의 작업 하나로 보이고 거기서 취소할 수 있다.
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
    // 실패: Busy(이미 돌고 있거나 World가 Tick·hook 안임), InvalidArgument(요청에 빈 칸이 있거나,
    // 잠금이 이 프로젝트의 것이 아니거나, 구울 Level이 없거나, buildLevels가 잘못됨), OutOfMemory,
    // 폴더와 장면 파일을 쓰지 못한 IO 오류. 실패해도 상태는 Finished이고(Busy는 빼고)
    // Outcome().error가 같은 오류다.
    Result<void> Start(World& world, const LightBakeRequest& request) noexcept;

    // 할 일을 조금 한다: atlas 하나나 Level 하나를 저장한다. 프레임마다 부른다. 할 일이 없으면 바로
    // 돌아온다. world는 결과를 적용할 World다. 그동안 레벨을 닫았으면 null이나 다른 World를 넘긴다.
    // 그때는 파일만 저장한다.
    //
    // 실패: OutOfMemory, outputDirectory에 쓰지 못한 IO 오류. 세션은 Finished가 되고
    // Outcome().error가 같은 오류다. worker와 게시의 실패는 오류가 아니라 Outcome()에 있다.
    Result<void> Update(World* world) noexcept;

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
    // 미리보기가 없거나 멈췄으면 비어 있다. 그 밖에는 굽기가 끝날 때까지 같다. 돌려준 것은 다음
    // Start, Update, Cancel까지 유효하다.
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
