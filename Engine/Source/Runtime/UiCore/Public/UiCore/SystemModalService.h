#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>

namespace rocks::ui {

// 시스템 모달 task의 owner 창 OS 핸들이다(platform::NativeWindowHandle과 같은 값 — UiCore는
// PlatformWindow에 기대지 않는다). owner 창이 task 전에 빠졌으면 주 창의 핸들이다. task는 이
// 창을 대화상자의 부모로 넘긴다(OS 모달 대화상자가 부모를 끄고 닫기 전에 켜서 활성이 부모로
// 돌아온다 — 창 호스트는 부모를 끄지 않는다).
struct SystemModalOwner {
    void* window = nullptr;
    void* instance = nullptr;
};

// OS 모달 대화상자를 여는 task다. owner를 부모로 대화상자를 열고 결과를 둔다.
using SystemModalTask = Delegate<void(const SystemModalOwner&)>;
// task 뒤 범위를 닫고 부르는 이어짐이다(task가 둔 결과를 처리한다 — 진행 창을 여는 일은 여기서).
using SystemModalDone = Delegate<void()>;

// 창 호스트가 주는 시스템 모달 서비스다(Docs/Design/RocksStrata 23장 STD59 — UE
// FScopedSystemModalMode). OS 모달 대화상자(파일 열기 등)는 자기 메시지 루프를 돌리므로, 그동안
// 다른 창의 입력을 끄고 열린 팝업을 닫아야 한다. 요소는 붙은 창을 모르므로 UiHostServices로 찾아
// task를 맡긴다. 창 호스트(UiWindowHost UiWindow)가 창마다 단다.
//
// task는 바로 돌지 않는다: 창 호스트가 이번 프레임을 낸 뒤(Step 끝) 차례로 돌린다 — 모든 창의
// 팝업을 닫고 다시 그린 뒤 owner 밖 창의 입력을 끄고, task가 끝나면 켠 뒤 범위를 닫고 then을
// 부른다. 범위 안에서는 모달 프레임 펌프가 돌지 않으므로(진행 창이 열리지 않고 Cancel도 받지
// 못한다) 대화상자 결과로 오래 걸리는 일을 시작할 때는 결과를 task에 두고 then에서 한다(UE
// FScopedSystemModalMode도 대화상자 호출만 감싼다). task 안에서 맡긴 task는 다음 프레임에 돈다.
// 대상(보기 등)이 그 사이 사라질 수 있으므로 약한 고리(CreateWeak·CreateWeakLambda)로 만든다.
// 창 호스트가 task를 버리면(주 창 닫힘) then도 부르지 않는다.
//
// 스레드: 게임 lane에서만 부른다.
//
// 사용 예(요소):
//   const UiHostServices* host = FindUiHostServices();
//   if (host != nullptr && host->SystemModal()) {
//       auto posted = host->SystemModal()->Post(
//           SystemModalTask::CreateWeakLambda(
//               self, [](const SystemModalOwner& owner) noexcept { /* ShowOpenFileDialog */ }),
//           SystemModalDone::CreateWeakLambda(self, []() noexcept { /* 고른 파일 임포트 */ }));
//   }
class SystemModalService {
public:
    virtual ~SystemModalService() noexcept = default;
    // task를 맡긴다(이어짐 없음).
    Result<void> Post(SystemModalTask&& task) noexcept {
        return Post(Move(task), SystemModalDone());
    }

    // task와 이어짐 then(비어도 된다)을 맡긴다. 오류: 빈 task InvalidArgument, 할당 실패
    // OutOfMemory, 창이 이미 빠짐 NotFound.
    virtual Result<void> Post(SystemModalTask&& task, SystemModalDone&& then) noexcept = 0;
};

} // namespace rocks::ui
