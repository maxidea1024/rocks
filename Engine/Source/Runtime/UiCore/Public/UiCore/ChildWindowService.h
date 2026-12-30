#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Element;

// 자식 창 번호다(0은 없음).
using ChildWindowId = uint64;

// 자식 창 요청이다(Docs/Design/UiToolkit 33.27절). Text를 쥐어 이동 전용이다.
struct ChildWindowRequest {
    // 창 제목이다. 창이 쥐고 언어가 바뀌면 다시 푼다. 무효면 제목이 없다.
    Text title{};
    // client 크기와 사용자가 줄일 수 있는 가장 작은 크기다(논리 픽셀). minSize가 0이면 OS 기본이다.
    Vec2 size{};
    Vec2 minSize{};
    bool resizable = false;
    // resizable일 때만 본다.
    bool maximizable = false;
    // 연 창의 UI 좌표(PointerEvent::position과 같다)로 준 점 옆에 연다. 비었거나 플랫폼이 자리를
    // 모르면 연 창 가운데다.
    Optional<Vec2> beside{};
    // CloseChild 없이 창이 빠진 뒤(사용자가 닫음, 연 창이 빠짐) 한 번 부른다.
    Delegate<void()> onClosed{};
};

// 창 호스트가 주는 자식 창 서비스다(Docs/Design/UiToolkit 33.27절 — UE
// FSlateApplication::AddWindowAsNativeChild). 모달이 아닌 창을 이 창 위에 띄운다. 요소는
// UiFramework의 ChildWindow로 쓴다.
//
// 스레드: 게임 lane에서만 부른다.
class ChildWindowService {
public:
    virtual ~ChildWindowService() noexcept = default;
    // content를 담은 창을 연다. content가 비었거나 이미 트리에 있거나 크기가 1보다 작거나
    // 비유한이면 InvalidArgument, 연 창이 이미 빠졌으면 NotFound, 창을 만들지 못하면 그 오류다.
    virtual Result<ChildWindowId> OpenChild(ChildWindowRequest&& request,
                                            const SharedPtr<Element>& content) noexcept = 0;
    // 창을 닫는다(다음 프레임에 빠진다). 없거나 닫는 중이면 NotFound다.
    virtual Result<void> CloseChild(ChildWindowId id) noexcept = 0;
    // 창을 앞으로 가져온다. 없거나 닫는 중이면 NotFound다.
    virtual Result<void> RevealChild(ChildWindowId id) noexcept = 0;
};

} // namespace rocks::ui
