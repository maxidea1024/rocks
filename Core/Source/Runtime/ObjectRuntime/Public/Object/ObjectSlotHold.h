#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;

// 회수 뒤에도 handle 값을 보존하는 슬롯 묶음이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md
// 17.4절 — 에디터 삭제의 undo가 같은 handle로 객체를 되살린다, UE는 객체를 메모리에 남겨 같은
// 포인터를 되살린다). ObjectRegistry::HoldSlots가 만든다.
//
// - 붙잡기: 등록한 슬롯의 객체가 회수되면 슬롯은 빈 목록으로 돌아가지 않고 같은 generation으로
//   붙잡힌다(Held). 그 handle의 풀기·weak Resolve는 Destroyed이고 InspectLifecycle은 Retired다.
//   붙잡힌 슬롯에는 객체가 없어 GC 대상이 아니고, 묶음은 root가 아니다(객체 수명을 늘리지 않는다).
// - 되살리기: ConstructionContext::ReviveFrom으로 이 묶음을 준 트랜잭션의 Create는 (Outer, 이름)이
//   등록 항목과 같으면 그 슬롯에 같은 handle로 새 객체를 만든다(선언 subobject 생성도 같다).
//   생성 출처(ObjectOrigin)는 옛 객체의 것이다(트랜잭션 출처가 아니다 — 선언 subobject 여부는
//   클래스 구조가 정한다, Docs/Design/Prefab 14.2절). 그
//   슬롯이 아직 붙잡히지 않았으면(살아 있음·회수 대기·이미 되살림) InvalidArgument다. 되살린 생성이
//   Rollback되면 슬롯은 같은 generation으로 다시 붙잡힌다. 등록은 되살린 뒤에도 남아 같은 객체를
//   다시 파괴하면(redo) 또 붙잡힌다.
// - 놓기: Release·소멸·이동 대입. 붙잡힌 슬롯은 generation을 올려 빈 목록으로 돌아가고(그 뒤
//   풀기는 StaleHandle, generation 끝이면 Exhausted), 살아 있는 슬롯은 등록만 지운다.
//
// 일치 열쇠는 등록 때의 Outer handle과 이름 비교 열쇠(대소문자·NFC 정규화)다. Outer도 이름도 없는
// 객체(World의 Actor)는 열쇠가 없어 순서로 맞춘다: 그 트랜잭션에서 Outer도 이름도 없는 Create가
// 나올 때마다 열쇠 없는 항목을 HoldSlots에 준 순서대로 하나씩 받는다(스냅샷 노드 순서와 같은
// 목록으로 붙잡으면 맞는다). 받을 항목이 남지 않았으면 보통 생성이다. 이동 전용이다. Registry보다
// 먼저 놓아야 한다 (살아 있는 묶음을 둔 채 Registry를 소멸하면 Fatal). 놓기는 Registry 소유
// 스레드에서 한다(아니면 Fatal).
//
// 사용 예(삭제와 되돌리기):
//   auto hold = registry.HoldSlots(access, subtree.View()); // Discard 전에
//   if (!hold) {
//       return Result<void>::Failure(hold.Error());
//   }
//
//   registry.Discard(access, actor);
//   registry.Collect(access); // 회수된 슬롯이 Held가 된다
//   ...
//   ConstructionContext transaction(registry, access);
//   transaction.ReviveFrom(hold.Value());
//   auto revived = transaction.Create<Actor>(ActorType, level, "Chair"); // 옛 handle과 같다
class ROCKS_OBJECTRUNTIME_API ObjectSlotHold {
public:
    ObjectSlotHold() noexcept = default;
    ~ObjectSlotHold();
    ObjectSlotHold(ObjectSlotHold&& other) noexcept;
    ObjectSlotHold& operator=(ObjectSlotHold&& other) noexcept;
    ObjectSlotHold(const ObjectSlotHold&) = delete;
    ObjectSlotHold& operator=(const ObjectSlotHold&) = delete;

    bool IsEmpty() const noexcept {
        return count_ == 0;
    }

    // 등록한 슬롯 수다(HoldSlots에 준 handle 수와 같다).
    usize Size() const noexcept {
        return count_;
    }

    // 등록 순서와 무관한 position 번째 항목의 handle이다(position < Size()).
    ObjectHandle HandleAt(usize position) const noexcept;

    // 모든 등록을 놓는다(위 '놓기'). 빈 묶음이면 무동작이다.
    void Release() noexcept;

private:
    friend class ObjectRegistry;
    friend class ConstructionContext;

    // 이름 비교 열쇠의 해시 순으로 정렬해 둔다(되살리기 조회는 이분 탐색). keyed가 거짓인
    // 항목(Outer도 이름도 없음)은 뒤에 등록 순서(order)대로 모인다.
    struct Entry {
        ObjectHandle handle{};
        ObjectHandle outer{};
        uint64 keyHash = 0;
        uint32 keyOffset = 0;
        uint32 keyBytes = 0;
        // HoldSlots에 준 목록 안 위치다(열쇠 없는 항목의 되살리기 순서).
        uint32 order = 0;
        bool keyed = false;
    };

    // (Outer, 열쇠 해시, 열쇠)가 같은 항목의 handle이다. 없으면 null handle이다.
    ObjectHandle Find(ObjectHandle outer, uint64 keyHash, StringView key) const noexcept;

    // 열쇠 없는 항목 수와 그 index 번째(등록 순서) handle이다.
    uint32 UnkeyedCount() const noexcept {
        return count_ - keyedCount_;
    }

    ObjectHandle UnkeyedAt(uint32 index) const noexcept {
        return entries_[keyedCount_ + index].handle;
    }

    ObjectRegistry* registry_ = nullptr;
    // 항목 배열과 열쇠 byte를 담은 한 블록이다(Registry allocator).
    void* block_ = nullptr;
    Entry* entries_ = nullptr;
    const char* keys_ = nullptr;
    uint32 count_ = 0;
    uint32 keyedCount_ = 0;
};

} // namespace rocks
