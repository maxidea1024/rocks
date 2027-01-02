#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 재생성 묶음의 옛 객체와 새 객체 한 쌍이다(ScriptRegenerationHandler::Restore).
struct ScriptRegenerationPair {
    ObjectHandle old;
    ObjectHandle fresh;
};

// 처리기 Restore 하나의 엔진 필드 결과다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.52절
// c5b-D6· 32.56절 c5b2-D2 — 처리기가 더한다). fields는 새 객체에 옮긴 엔진 필드 수, droppedFields는
// 버린 수(새 객체가 없는 부분·새 타입에 없거나 모양이 다름·참조 대상이 재생성되지 않고 끝남·분리할
// 수 없는 모양), lostFields는 쓰기 실패로 잃은 수다.
struct ScriptRegenerationRestoreReport {
    uint32 fields = 0;
    uint32 droppedFields = 0;
    uint32 lostFields = 0;
};

// R3 재생성 묶음 하나의 handle 결과다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.80절 c6c-D1
// — ScriptRuntime::LastRegeneration·ScriptSessionReload). 편집기가 선택 집합·거래 기록의 handle을
// 새 객체로 옮기고(pairs) 짝 없이 끝난 객체를 뺀다(ended). 쥔 쪽(runtime·session)이 정한 동안만
// span이 유효하다.
//   pairs: 생성을 끝낸 새 객체의 (옛, 새) 쌍이다. 뿌리(Actor·단독 component)와 짝 지은 부분(선언
//          subobject·실행 중 component)을 묶음 순서로 담고, 뿌리 뒤에 그 부분이 목록 순으로 온다.
//   ended: 재생성으로 끝났는데 짝이 없는 옛 객체다. 잃은 뿌리와 그 부분 전부, 만든 뿌리에서
//          버리거나 잃은 부분이다(순서는 pairs와 같은 규칙). 의도한 버림(새 revision이 지운
//          부분)과 실패로 잃은 부분을 구분하지 않는다 — 둘 다 선택·거래에서 뺄 객체다.
//   incomplete: 목록을 담지 못했다(할당 실패 — 두 목록이 비었고 Error 로그가 남았다). 보고의 수는
//          그대로 맞다.
//
// 사용 예(reload 관찰자 안):
//   for (const ScriptRegenerationPair& pair : result.regeneration.pairs) {
//       selection.Replace(pair.old, pair.fresh);
//   }
//   for (const ObjectHandle old : result.regeneration.ended) { selection.Remove(old); }
struct ScriptRegenerationOutcome {
    Span<const ScriptRegenerationPair> pairs{};
    Span<const ObjectHandle> ended{};
    bool incomplete = false;
};

// R3 reload가 instance를 새로 만들 때 엔진 쪽을 맡는 처리기다(Docs/Design/ScriptRuntime/
// 28-EI6-Plan.ko.md 32.40절 c4-D4·32.42절 c4b-D4 — UE FActorReplacementHelper·ReplaceActorHelper
// 대응). 기반 클래스나 엔진 객체 배치가 바뀐 Sparks 클래스의 객체는 제자리에서 바꿀 수 없어 옛
// 객체를 끝내고 같은 정체(World라면 Entity)로 새 revision 객체를 만든다. ScriptRuntime이 reload
// 안에서 순서대로 부른다:
//   Capture(옛 객체들) → [VM 값 보관] → End(옛 객체들) → [VM 적용·확정] →
//   객체마다 Spawn → [VM 값 복원] → 객체마다 Restore → [참조 교체] → 객체마다 Finish → Reset
// (Finish는 FinishesLast가 거짓인 객체 먼저, 참인 객체를 나중에 — 각 무리 안은 묶음 순서)
// 실패 정리는 Discard(새 객체)다. 모두 Registry 소유 스레드에서, VM 실행 밖에서 불린다(End·
// Finish는 스크립트 hook을 돌린다). 처리기는 떼기 전까지(ScriptRuntime::SetRegenerationHandler)
// runtime보다 오래 살아야 한다.
//
// 사용 예(ScriptWorld가 World마다 둔다):
//   class MyHandler final : public ScriptRegenerationHandler { ... };
//   runtime.SetRegenerationHandler(&handler);
class ScriptRegenerationHandler {
public:
    virtual ~ScriptRegenerationHandler() = default;

    // 옛 객체들의 엔진 상태(정체·부착 등)를 기록한다(읽기 — 아무것도 바꾸지 않는다). 받을 수 없는
    // 객체(예: World의 Actor도 component도 아닌 것)면 Unsupported이고, 실패면 기록을 남기지 않는다.
    virtual Result<void> Capture(Span<const ObjectHandle> objects) noexcept = 0;

    // 옛 객체들을 곧바로 끝낸다(옛 revision의 Disable·Destroy hook이 돈다 — 되돌릴 수 없는 첫
    // 단계). 실패하면 아무것도 끝내지 않았어야 한다.
    virtual Result<void> End(Span<const ObjectHandle> objects) noexcept = 0;

    // 기록한 옛 객체 old 대신 새 객체를 만든다(지금 현재 revision 타입 — hook은 아직 돌지 않는다).
    virtual Result<ObjectHandle> Spawn(ObjectHandle old) noexcept = 0;

    // 새 객체 fresh에 old의 기록을 되쓴다. pairs는 지금까지 만든 묶음의 (옛, 새) 쌍 전부다(부모·
    // owner가 같이 재생성됐으면 새 객체를 가리킨다 — 짝 지은 선언 subobject 포함). 엔진 필드를
    // 옮기면 report에 더한다. 실패하면 호출자가 fresh를 Discard한다. 한 묶음의 Restore들은 같은
    // pairs(같은 버퍼·내용)를 받는다 — 처리기는 그 사이 옮김 표를 다시 쓴다(31장 32.69절 c5d4-D1).
    virtual Result<void> Restore(ObjectHandle old, ObjectHandle fresh,
                                 Span<const ScriptRegenerationPair> pairs,
                                 ScriptRegenerationRestoreReport& report) noexcept = 0;

    // 새 객체 생성을 끝낸다(Awake·Enable hook이 돈다). 실패하면 처리기가 새 객체를
    // 정리한다(호출자는 Discard하지 않는다 — 예: World FinishSpawning은 실패한 Actor를 Spawn
    // 실패처럼 정리한다).
    virtual Result<void> Finish(ObjectHandle fresh) noexcept = 0;

    // 새 객체 fresh를 묶음의 다른 객체가 모두 Finish한 뒤에 끝낼지다(42장 ls3-D4 — 예: World의
    // LevelScript는 같은 Level의 Actor가 깨어난 뒤에 깨어난다, LevelScript LD8). Restore·참조 교체
    // 뒤, Finish 전에 부른다(읽기). 기본은 거짓(묶음 순서 그대로)이다.
    virtual bool FinishesLast(ObjectHandle fresh) noexcept {
        static_cast<void>(fresh);
        return false;
    }

    // 끝내지 못한 새 객체를 버린다(실패 정리 — 실패는 처리기가 원인을 로그로 남긴다).
    virtual void Discard(ObjectHandle fresh) noexcept = 0;

    // 이번 묶음의 기록을 버린다(끝이나 거부 뒤).
    virtual void Reset() noexcept = 0;

    // 뿌리 root를 다시 만들 때 함께 다시 만들 실행 중 부분(예: World Actor에 실행 중 더한
    // component — 선언 subobject 아님)을 parts에 목록 순서로 더한다(31장 32.62절 c5c3-D1 — 읽기,
    // Capture 전 재생성 집합을 만들 때 부른다). 기본은 없음이다. 오류는 reload 거부다.
    virtual Result<void> ListRuntimeParts(ObjectHandle root, Array<ObjectHandle>& parts) noexcept {
        static_cast<void>(root);
        static_cast<void>(parts);
        return Result<void>::Success();
    }

    // object를 스스로 만들고 없애는 객체다(없으면 null). World에서는 자식 Actor면
    // ChildActorComponent이고 component면 그 Actor다(Docs/Design/EngineRuntime 47.4절). 이것을
    // 따라 올라간 객체가 같은 묶음에 있으면 object는 끝내기만 하고 다시 만들지 않는다: 새 부모가
    // 만든다. Capture 전에 부른다(읽기).
    virtual ObjectHandle MakerOf(ObjectHandle object) noexcept {
        static_cast<void>(object);
        return ObjectHandle{};
    }

    // 소유 뿌리의 Spawn 뒤 실행 중 부분 oldPart를 대신하는 새 객체다(다시 만들지 못했거나 모르면
    // null — 그 부분은 버린 부분이다).
    virtual ObjectHandle FreshRuntimePart(ObjectHandle oldPart) noexcept {
        static_cast<void>(oldPart);
        return ObjectHandle{};
    }

    // 엔진 반사 밖 참조(native handle)를 묶음의 (옛, 새) 쌍으로 옮긴다(31장 32.63절 c5d-D3 —
    // 모든 Restore 뒤 참조 교체 단계, 모든 빌드에서 부른다). 실패는 처리기가 원인을 로그로
    // 남긴다(옮기지 못한 handle은 끝난 객체를 가리킨다). 기본은 없음이다.
    virtual void ReplaceHandles(Span<const ScriptRegenerationPair> pairs) noexcept {
        static_cast<void>(pairs);
    }
};

} // namespace rocks
