#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Element;

// 서랍 내용을 만드는 함수다(처음 열 때 한 번 — 그 뒤에는 만든 내용을 다시 쓴다). 오류는 열기의
// 오류가 된다.
using DrawerContentFactory = Delegate<Result<SharedPtr<Element>>()>;
// 서랍이 열린 뒤 초점을 줄 요소를 고르는 함수다(내용이 만들어진 뒤 부른다 — null이면 몸체 안 첫
// 초점 가능 요소).
using DrawerFocusTarget = Delegate<SharedPtr<Element>(const SharedPtr<Element>& content)>;

// 서랍 하나의 등록 정보다(Docs/Design/RocksStrata 20.10절 STD158 — UE FWidgetDrawerConfig). 이동
// 전용이다(글이 Text다). 문자열 id는 DrawerBar::Register가 복사한다.
//
// 사용 예:
//   (void)bar->Register({.id = "OutputLog",
//                        .buttonText = Loc("Shell.Drawer.OutputLog", "Output Log"),
//                        .toolTip = Loc("Shell.Drawer.OutputLogToolTip", "Opens the Output Log"),
//                        .makeContent = DrawerContentFactory::CreateLambda(...)});
struct DrawerDesc {
    // 서랍 고정 ID다(비면 InvalidArgument).
    StringView id{};
    // 단추 글자와 툴팁이다(레이블에 묶여 그 창의 언어로 보인다 — 툴팁은 비워도 된다).
    Text buttonText{};
    Text toolTip{};
    // 단추 아이콘이다(없으면 글자만 — UE FWidgetDrawerConfig::Icon).
    Optional<VectorImageKey> icon{};
    DrawerContentFactory makeContent{};
    DrawerFocusTarget focus{};
    // 단추 바로 뒤에 둘 곁 요소를 만드는 함수다(없어도 된다 — UE FWidgetDrawerConfig::CustomWidget,
    // Output Log의 콘솔 입력). Register가 한 번 부르고 오류는 Register의 오류가 된다.
    DrawerContentFactory makeBarContent{};
    // 열기 애니메이션을 시작한 뒤·닫기를 시작한 뒤 부른다(UE OnDrawerOpened·OnDrawerDismissed).
    Delegate<void()> onOpened{};
    Delegate<void()> onDismissed{};
    // 단추 줄 순서다(작은 것이 왼쪽, 같으면 등록 순서 — UE 서랍 등록 순서를 등록 시점과 무관하게
    // 고정한다).
    int32 order = 0;
};

} // namespace rocks::ui
