#pragma once

#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>
#include <SparksVm/VmSession.h>

// R3 재생성 한 묶음의 작업 기록이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.42절 c4b-D2·
// c4b-D3): ReloadModulesIn이 쥐고 ReloadClasses가 채우며(집합·값 보관·종료), 모듈 확정 뒤나 거부
// 정리 뒤 ScriptRuntime::FinishRegeneration이 새 객체를 만든다.
namespace rocks::detail {

struct ScriptClassRecord;

// 재생성할 객체 하나다: 옛 instance 열쇠(instances_ key — VM 참조 교체의 from), 옛 객체, 옛 클래스
// 기록(로그 이름 — 확정 뒤에도 SettleReload까지 retired로 산다), 보관한 VM 값, 만든 새 객체.
struct ScriptRegenerationItem {
    explicit ScriptRegenerationItem(Allocator& allocator) noexcept : saved(allocator) {
    }

    uint64 vm = 0;
    ObjectHandle old;
    const ScriptClassRecord* record = nullptr;
    sparks::VmSavedValues saved;
    ObjectHandle fresh;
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
