#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/ElementAttribute.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Frame;

// 단추 안 아이콘을 상태에 묶는 속성이다(Docs/Design/UiToolkit 32장 개정 7 — UE 툴바 단추의
// TAttribute<FSlateIcon>). 소유 Element의 멤버로 둔다. 속성 갱신 단계마다 source를 묻고, 아이콘이
// 바뀌었을 때만 칸의 그림을 바꾼다.
//
// 사용 예:
//   icon_.Bind(iconFrame, {20, 20}, icons::Play, Delegate<VectorImageKey()>::CreateLambda(
//       [state]() noexcept { return state->window ? PlayWindowIcon : icons::Play; }));
//
// source는 UI 트리를 고치지 않는다. UI 스레드 전용이다.
class ROCKS_TOOLELEMENTS_API IconAttribute final : public AttributeBinding {
public:
    explicit IconAttribute(Element& owner) noexcept;

    // icon 칸을 source의 아이콘에 묶는다. shown은 칸이 지금 보이는 아이콘이고 size는 아이콘 크기다.
    // 앞선 묶음은 풀린다. icon·source가 비면 묶음만 푼다. source가 빈 키를 돌려주는 동안과
    // 약하게 묶은 대상이 사라진 뒤에는 앞 아이콘이 남는다.
    void Bind(SharedPtr<Frame> icon, Vec2 size, VectorImageKey shown,
              Delegate<VectorImageKey()>&& source) noexcept;

private:
    void EvaluateValue() noexcept override;

    SharedPtr<Frame> icon_;
    Vec2 size_{};
    VectorImageKey shown_{};
    Delegate<VectorImageKey()> source_;
};

} // namespace rocks::ui
