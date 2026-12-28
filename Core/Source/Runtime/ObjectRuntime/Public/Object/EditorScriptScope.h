#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Object/ObjectHandle.h>

// 편집 World에서 스크립트를 부르는 구간이다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.3절 — UE
// FEditorScriptExecutionGuard 대응).
namespace rocks {

class EditorWriteObserver;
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
    // 호출이 바꾸는 객체를 observer가 바뀌기 직전에 받는 구간이다(실행 취소로 기록하는 편집 명령이
    // 연다). 안에서 관찰자 없이 연 구간도 이 observer에게 알린다. 관찰하는 구간에서는 World의
    // 객체 생성과 파괴가 Unsupported로 거부된다: 필드 기록으로는 되돌릴 수 없다. observer는
    // 구간보다 오래 살아야 한다. 관찰하는 구간을 겹쳐 여는 것은 계약 위반이라 즉시 종료한다.
    EditorScriptScope(ObjectRegistry& registry, EditorWriteObserver& observer) noexcept;
    ~EditorScriptScope() noexcept;
    EditorScriptScope(const EditorScriptScope&) = delete;
    EditorScriptScope& operator=(const EditorScriptScope&) = delete;

    // object의 값을 바꾸기 직전에 부른다(UE UObject::Modify 대응). 구간 안에서 빌리는 객체는
    // 엔진이 알리므로 부르지 않아도 기록된다. 기록할 수 없는 객체를 바꾸지 않고 곧바로 끝내려는
    // C++ 함수가 부른다. 관찰자가 없으면 아무것도 하지 않고 성공이다.
    //
    // 오류: 관찰자가 돌려준 오류(기록할 수 없는 객체). 한 번 실패하면 구간이 끝날 때까지 같은
    // 오류이고 호출 전체가 실패로 끝난다.
    //
    // 사용 예:
    //   void Fence::AlignPosts() noexcept {               // ROCKS_FUNCTION(EditorButton)
    //       for (const ObjectHandle post : posts) {
    //           if (!EditorScriptScope::NoteWrite(registry, post)) { return; }
    //           MoveToGround(post);
    //       }
    //   }
    static Result<void> NoteWrite(ObjectRegistry& registry, ObjectHandle object) noexcept;

    // object가 바뀔지 모른다고 알린다(EditorWriteCertainty::MayWrite). Registry가 객체를 빌려줄 때
    // 부르므로 보통은 직접 부르지 않는다. 관찰자의 실패는 Failure에 남아 호출 전체를 실패로 만든다.
    static void NoteMayWrite(ObjectRegistry& registry, ObjectHandle object) noexcept;

    // object를 방금 만들었다고 알린다(EditorWriteObserver::OnCreated). Registry가 생성을 공개할 때
    // 부르므로 직접 부르지 않는다. 관찰자의 실패는 Failure에 남아 호출 전체를 실패로 만든다.
    static void NoteCreated(ObjectRegistry& registry, ObjectHandle object) noexcept;

    // 관찰하는 구간이면 호출을 error로 실패시키고 그 오류를 돌려준다(되돌릴 수 없는 변경을 막는
    // 쪽이 부른다). 관찰자가 없으면 성공이고 아무것도 하지 않는다.
    static Result<void> RefuseChange(ObjectRegistry& registry, ErrorCode error) noexcept;

    // 지금 구간에서 처음 실패한 알림이나 거부의 오류다. 없으면 None이다.
    static ErrorCode Failure(const ObjectRegistry& registry) noexcept;

private:
    ObjectRegistry& registry_;
    // 이 구간이 관찰자를 달았다(닫을 때 뗀다).
    bool observes_ = false;
};

} // namespace rocks
