#pragma once

#include <Core/Math/Vector4.h>
#include <Object/ObjectRegistry.h>

namespace rocks::ui {

// 애니메이션 속성 값의 종류다(Docs/Design/UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md
// 53.6.2절 2항 — 여백은 Left·Top·Right·Bottom, 색은 R·G·B·A 칸 넷).
enum class WidgetAnimationPropertyKind : uint8 {
    Margin,
    Color
};

// 속성 트랙이 값을 읽고 쓰는 접근자다(UE MovieScene 속성 바인딩). 값은 칸 넷이다(여백
// Left·Top·Right·Bottom, 색 R·G·B·A). owner는 위젯이거나(slot 트랙이 아니면) 그 slot 객체다.
// 쓰기는 위젯·slot의 공개 setter를 거쳐 화면 요소에도 들어간다. setter가 거부한 값(예: 음수
// 여백)은 그 오류를 그대로 돌려준다.
struct WidgetAnimationProperty {
    WidgetAnimationPropertyKind kind = WidgetAnimationPropertyKind::Margin;
    Result<Vec4> (*read)(ObjectRegistry& objects, ObjectHandle owner) noexcept = nullptr;
    Result<void> (*write)(ObjectRegistry& objects, ObjectHandle owner,
                          Vec4 value) noexcept = nullptr;
};

// owner 형식(slot이면 slot 형식)의 이름 name 속성이다(53.6.2절 2항 테이블). 오류: 테이블에 없으면
// NotFound.
Result<WidgetAnimationProperty> FindWidgetAnimationProperty(const TypeLease& owner, bool slot,
                                                            StringView name) noexcept;

} // namespace rocks::ui
