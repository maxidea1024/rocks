#pragma once

#include <Base/Types.h>

// 편집 World에서 스크립트를 부르는 구간이다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.3절 — UE
// FEditorScriptExecutionGuard 대응).
namespace rocks {

class ObjectRegistry;

// 살아 있는 동안 registry의 Sparks 객체가 에디터 C++이 부르는 재정의 함수를 받는다. 편집 World는
// 게임을 돌리지 않으므로, 구간 밖에서는 재정의 가능 함수를 불러도 C++ 구현이 돈다.
//
// 구간 안에서 도는 것은 부른 함수뿐이다. Awake·Start·Tick 같은 수명 hook은 돌지 않는다. 스크립트의
// 이벤트 handler(`on X`)도 Enable 때 연결되므로 돌지 않는다. 함수가 이벤트를 내면 C++ 구독자만
// 받는다. 기다리거나 `Launch`하는 코드와 스크립트의 spawn은 그 호출의 fault로 끝난다. fault가 나면
// 다른 재정의 호출과 같이 C++ 구현이 대신 돈다. 호출이 바꾼 필드는 편집 기록(실행 취소)에 남지 않고
// 레벨을 바뀜으로 표시하지도 않는다. 필요하면 부르는 쪽이 편집 트랜잭션으로 감싼다. 쿠킹·복제에
// 쓰는 임시 Registry에서는 구간을 열어도 스크립트가 돌지 않는다.
//
// 스레드·수명: registry 소유 스레드에서 만들고 없앤다. registry보다 먼저 없앤다(열린 채 registry가
// 소멸하면 즉시 종료한다). 겹쳐 열 수 있고 마지막 것이 닫힐 때 끝난다. 다른 스레드에서 만들거나
// 없애는 것은 계약 위반이라 즉시 종료한다.
//
// 사용 예:
//   {
//       EditorScriptScope scripts(world.Objects());
//       brush.RenderLayer(target);   // Sparks 재정의가 있으면 그것이 돈다
//   }
class ROCKS_OBJECTRUNTIME_API EditorScriptScope {
public:
    explicit EditorScriptScope(ObjectRegistry& registry) noexcept;
    ~EditorScriptScope() noexcept;
    EditorScriptScope(const EditorScriptScope&) = delete;
    EditorScriptScope& operator=(const EditorScriptScope&) = delete;

private:
    ObjectRegistry& registry_;
};

} // namespace rocks
