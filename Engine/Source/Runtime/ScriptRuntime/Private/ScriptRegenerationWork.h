#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>
#include <ScriptRuntime/ScriptRegeneration.h>
#include <SparksVm/VmSession.h>

// R3 재생성 한 묶음의 작업 기록이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.42절 c4b-D2·
// c4b-D3): ReloadModulesIn이 쥐고 ReloadClasses가 채우며(집합·값 보관·종료), 모듈 확정 뒤나 거부
// 정리 뒤 ScriptRuntime::FinishRegeneration이 새 객체를 만든다.
namespace rocks::detail {

struct ScriptClassRecord;

inline constexpr uint32 NoRegenerationParent = NumericLimits<uint32>::Max();

// 재생성 뿌리의 선언 subobject 하나다(32.47절 c5-D3 — 펼친 표 순서, 엔진 component의 중첩 선언
// subobject는 너비 우선): 부모 부분 번호(뿌리 바로 아래면 NoRegenerationParent), SubobjectGuid, 옛
// 객체 타입, 옛 객체, 이 runtime의 Sparks instance인지와 그 열쇠·보관한 VM 값, 짝 지은 새 객체.
struct ScriptRegenerationPart {
    explicit ScriptRegenerationPart(Allocator& allocator) noexcept : saved(allocator) {
    }

    uint32 parent = NoRegenerationParent;
    Guid id{};
    TypeId type{};
    ObjectHandle old;
    bool script = false;
    // 처리기가 알려 준 실행 중 부분이다(32.62절 c5c3-D2 — 새 객체는 FreshRuntimePart로 짝 짓는다).
    bool runtime = false;
    uint64 vm = 0;
    sparks::VmSavedValues saved;
    ObjectHandle fresh;
    // 새 부분을 만들지 못해 잃었다(CarryRegenerationParts — 자식 부분도 잃은 것으로 본다, 32.75절
    // c6a-D6).
    bool lost = false;
};

// 재생성할 객체 하나다: 옛 instance 열쇠(instances_ key — VM 참조 교체의 from), 옛 객체, 옛 클래스
// 기록(로그 이름 — 확정 뒤에도 SettleReload까지 retired로 산다), 보관한 VM 값, 만든 새 객체,
// 선언 subobject 부분(c5-D3).
struct ScriptRegenerationItem {
    explicit ScriptRegenerationItem(Allocator& allocator) noexcept
        : saved(allocator), parts(allocator) {
    }

    uint64 vm = 0;
    ObjectHandle old;
    const ScriptClassRecord* record = nullptr;
    sparks::VmSavedValues saved;
    ObjectHandle fresh;
    Array<ScriptRegenerationPart> parts;
    // 처리기 Restore의 엔진 필드 결과다(생성을 끝내야 보고에 옮긴 수로 센다 — 32.56절 c5b2-D3).
    ScriptRegenerationRestoreReport fields;
    // 처리기가 다른 객체 뒤에 끝내라 한 새 객체인지다(42장 ls3-D4 — 끝내기 전에 모두 판정한다).
    bool finishLast = false;
    // 같은 묶음의 다른 객체가 새로 만든다(ScriptRegenerationHandler::MakerOf). 끝내기만 한다.
    bool madeByOther = false;
};

struct ScriptRegeneration {
    explicit ScriptRegeneration(Allocator& allocator) noexcept
        : items(allocator), frozen(allocator) {
    }

    ScriptRegeneration(const ScriptRegeneration&) = delete;
    ScriptRegeneration& operator=(const ScriptRegeneration&) = delete;

    Array<ScriptRegenerationItem> items;
    // 종료 동안 새 객체를 붙이지 않을 클래스 기록이다(32.44절 c4c-D1 — 이번 reload가 바꾸거나 지울
    // 클래스).
    Array<const ScriptClassRecord*> frozen;
    // 옛 객체를 끝냈는지다(되돌릴 수 없는 첫 단계 뒤 — 거부여도 새 객체를 만들어야 한다).
    bool ended = false;
};

} // namespace rocks::detail
