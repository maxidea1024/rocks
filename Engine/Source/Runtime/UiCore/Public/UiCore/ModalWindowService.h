#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/Math/Vector2.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Element;

// 모달 창 번호다(0은 없음).
using ModalWindowId = uint64;

// 모달 창 요청이다(Docs/Design/UiToolkit 41.3절 — UE SWindow 인자 일부). Text를 쥐어 이동
// 전용이다.
struct ModalWindowRequest {
    // 창 제목이다(OS 제목과 직접 그린 제목 막대 — 창이 쥐고 언어가 바뀌면 다시 푼다, Docs/Design/
    // Localization 9.2b절 LZ2b5). 무효면 제목이 없다.
    Text title{};
    // client 크기다. 0(두 축 모두)이면 내용 원하는 크기에 맞춘다(UE ESizingRule::Autosized —
    // minSize· maxSize로 자른다, 0이면 그 축 제한 없음).
    Vec2 size{};
    Vec2 minSize{};
    Vec2 maxSize{};
    bool resizable = false;
    // 사용자가 창을 닫으려 할 때(X·Alt+F4) 부른다. 받는 쪽이 CloseModal로 닫는다(대화상자는 취소로
    // 본다). 비면 바로 닫는다.
    Delegate<void()> onCloseRequested{};
    // CloseModal 없이 창이 빠졌을 때(owner 창이 빠짐·창 집합 정리) 한 번 부른다(UE 창 닫힘
    // OnWindowClosed — 사유와 무관하게 결과를 알리게, Docs/Design/UiToolkit 41.8절). CloseModal로
    // 닫은 창은 부르지 않는다. 창은 이미 빠졌다(CloseModal을 부르지 않는다).
    Delegate<void()> onRemoved{};
};

// 창 호스트가 주는 모달 창 서비스다(Docs/Design/UiToolkit 41.3절 — UE FSlateApplication::
// AddModalWindow). 요청한 요소의 창이 owner이고, 열린 동안 맨 위 모달만 입력을 받는다. UI 요소는
// UiHostServices로 찾는다(UiFramework OpenModalWindow·CloseModalWindow). 창 호스트(UiWindowHost
// UiWindowSet)가 창마다 단다. 결과는 콜백으로 받는다(차단 대기 없음).
//
// 스레드: 게임 lane에서만 부른다.
//
// 사용 예(UiFramework 도우미 경로):
//   auto opened = OpenModalWindow(*button, {.title = SaveChangesTitle}, dialogContent);
//   if (opened) { id_ = opened.Value(); }
//   ...
//   (Result 확인) CloseModalWindow(*button, id_);
class ModalWindowService {
public:
    virtual ~ModalWindowService() noexcept = default;
    // content를 담은 모달 창을 연다. content가 비었거나 이미 트리에 있으면(부모 있음·다른 창의
    // 루트) InvalidArgument, 창을 만들지 못하면 그 오류다.
    virtual Result<ModalWindowId> OpenModal(ModalWindowRequest&& request,
                                            const SharedPtr<Element>& content) noexcept = 0;
    // 모달 창을 닫는다(다음 프레임에 빠진다). 없으면 NotFound다.
    virtual Result<void> CloseModal(ModalWindowId id) noexcept = 0;
};

} // namespace rocks::ui
