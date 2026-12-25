#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// 그래프 주인(PlumeSystem·PlumeEmitterVersion·PlumeScriptVersion)의 포트 기본값 객체를 담는 편집
// 전용 holder다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.5절 — PUD262). 그래프
// 주인의 하위 객체이고 이름은 PlumePortDefaultHolderName("PortDefaults")이며, portDefaults 표의
// 포트 객체는 모두 이 객체 아래 있다. 필드가 없다.
//
// 수명: 쿠킹 쓰기는 EditorOnly class 객체와 그 부분 트리를 export에서 빼므로 holder와 기본값
// 객체는 쿠킹 결과에 남지 않는다(실행 사본은 PlumeSystem::portObjects — 쿠킹이 만든다). UE에서
// Input 노드의 포트 객체가 에디터 전용 노드 아래 있는 것과 같다. 만드는 쪽은
// PlumeNewPortDefault(PlumeSchema)다.
ROCKS_CLASS(EditorOnly)
class ROCKS_PLUME_API PlumePortDefaultObjects final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumePortDefaultObjects(Allocator& allocator) noexcept : Object(allocator) {
    }
};

// holder 객체의 이름이다(그래프 주인 아래 하나).
inline constexpr StringView PlumePortDefaultHolderName = "PortDefaults";

} // namespace rocks
