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

// OS 모달 대화상자를 여는 task다. owner를 부모로 대화상자를 열고 결과를 그 안에서 처리한다.
using SystemModalTask = Delegate<void(const SystemModalOwner&)>;

// 창 호스트가 주는 시스템 모달 서비스다(Docs/Design/RocksStrata 23장 STD59 — UE
// FScopedSystemModalMode). OS 모달 대화상자(파일 열기 등)는 자기 메시지 루프를 돌리므로, 그동안
// 다른 창의 입력을 끄고 열린 팝업을 닫아야 한다. 요소는 붙은 창을 모르므로 UiHostServices로 찾아
// task를 맡긴다. 창 호스트(UiWindowHost UiWindow)가 창마다 단다.
//
// task는 바로 돌지 않는다: 창 호스트가 이번 프레임을 낸 뒤(Step 끝) 차례로 돌린다 — 모든 창의
// 팝업을 닫고 다시 그린 뒤 owner 밖 창의 입력을 끄고, task가 끝나면 켠다. task 안에서 맡긴 task는
// 다음 프레임에 돈다. 대상(보기 등)이 그 사이 사라질 수 있으므로 약한 고리(CreateWeak·
// CreateWeakLambda)로 만든다.
//
// 스레드: 게임 lane에서만 부른다.
//
// 사용 예(요소):
//   const UiHostServices* host = FindUiHostServices();
//   if (host != nullptr && host->SystemModal()) {
//       auto posted = host->SystemModal()->Post(SystemModalTask::CreateWeakLambda(
//           self, [](const SystemModalOwner& owner) noexcept { /* ShowOpenFileDialog */ }));
//   }
class SystemModalService {
public:
    virtual ~SystemModalService() noexcept = default;
    // task를 맡긴다. 오류: 빈 task InvalidArgument, 할당 실패 OutOfMemory, 창이 이미 빠짐 NotFound.
    virtual Result<void> Post(SystemModalTask&& task) noexcept = 0;
};

} // namespace rocks::ui
