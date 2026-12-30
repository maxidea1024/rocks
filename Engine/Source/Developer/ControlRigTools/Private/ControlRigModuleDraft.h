#pragma once

#include "ControlRigModuleDraftEntry.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/ControlRigModuleProblem.h>
#include <ControlRig/ControlRigModuleRig.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRigTools/ControlRigModuleChange.h>
#include <ControlRigTools/ControlRigModuleEditContext.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class ControlRig;
class ControlRigModuleRigs;

#if ROCKS_WITH_EDITOR_DATA

// 조립 rig의 모듈 목록의 초안이다(Docs/Design/ControlRig 18.10절). 편집 명령은 이것을 고치고 검사한
// 뒤 한 번에 에셋에 넣는다. 그래서 실패하면 에셋은 그대로다.
class ControlRigModuleDraft {
public:
    using Entry = ControlRigModuleDraftEntry;
    using Changes = Array<ControlRigModuleChange>;

    static constexpr uint32 None = NumericLimits<uint32>::Max();

    // rig는 부르는 쪽이 이것보다 오래 쓰기용으로 빌린다(ObjectRegistry::ResolveForWrite).
    ControlRigModuleDraft(const ControlRigModuleEditContext& context, ControlRig& rig) noexcept;

    ControlRigModuleDraft(const ControlRigModuleDraft&) = delete;
    ControlRigModuleDraft& operator=(const ControlRigModuleDraft&) = delete;

    // 에셋의 목록을 베끼고, 이미 있는 잘못을 기억한다. 오류: rig의 요소에 잘못이 있음
    // InvalidArgument, OutOfMemory.
    Result<void> Load() noexcept;

    // source와 같게 한다. 같은 rig의 초안이어야 한다. 오류: OutOfMemory.
    Result<void> CopyFrom(const ControlRigModuleDraft& source) noexcept;

    const ControlRigModuleEditContext& Context() const noexcept {
        return context_;
    }

    ControlRig& Rig() const noexcept {
        return rig_;
    }

    // 배열의 원소까지 모두 이것으로 만든다. 에셋의 것과 같으므로 넣을 때 베끼지 않는다.
    Allocator& GetAllocator() const noexcept {
        return entries_.GetAllocator();
    }

    Array<Entry>& Entries() noexcept {
        return entries_;
    }

    const Array<Entry>& Entries() const noexcept {
        return entries_;
    }

    // 조립 rig 자신의 요소의 계층이다.
    const RigHierarchy& Base() const noexcept {
        return base_;
    }

    // 없으면 None이다.
    uint32 Find(Name module) const noexcept;

    // module이 ancestor이거나 그 자손인지다. 서로를 부모로 삼아도 끝난다.
    bool IsUnder(uint32 module, uint32 ancestor) const noexcept;

    // 이름에 모듈이 붙은 요소를 가진 모듈이다. 조립 rig나 메시의 것이면 None이다. 오류: 이름 풀의
    // 오류.
    Result<uint32> OwnerOf(const RigElementKey& key) const noexcept;

    // 목록이 가리키는 rig들을 연다. out은 이 초안을 고치기 전까지만 쓴다. 오류: OutOfMemory.
    Result<void> OpenRigs(ControlRigModuleRigs& out) const noexcept;

    // 커넥터의 연결을 바꾼다. targets가 비어 있으면 끊는다. 바뀐 것을 알리지 않는다. 오류:
    // OutOfMemory.
    Result<void> SetConnection(uint32 module, Name connector,
                               Span<const RigElementKey> targets) noexcept;

    // 연결 하나를 끊고 대상마다 알린다. 오류: OutOfMemory.
    Result<void> Disconnect(uint32 module, usize connection, Changes& changes) noexcept;

    // connector의 항목을 모두 끊는다. 하나만 끊으면 겹쳐 적은 다음 항목이 대신 이어진다. 오류:
    // OutOfMemory.
    Result<void> DisconnectAll(uint32 module, Name connector, Changes& changes) noexcept;

    // 모듈을 뿌리로, 목록의 끝으로 옮긴다. 자손은 함께 옮겨 돈다. 번호는 마지막 것이 된다. 뒤에
    // 돌게 되어 쓸 수 없는 연결은 DropBroken이 끊는다. 오류: OutOfMemory.
    Result<void> MoveToEnd(uint32 module) noexcept;

    // 전부터 있던 module의 잘못 가운데 kinds인 것을 새 것으로 본다. 명령이 그 자리를 새로 정했을 때
    // 부른다.
    void ForgetProblems(uint32 module, Span<const ControlRigModuleProblem::Kind> kinds) noexcept;

    // 모듈의 연결을 모두 끊고 뿌리로 옮긴다. 기본 커넥터를 끊은 것이다. 오류: OutOfMemory.
    Result<void> Detach(uint32 module, Changes& changes) noexcept;

    // 고친 뒤 쓸 수 없게 된 연결, 값, 변수 잇기를 빼고 알린다. 고치기 전부터 있던 잘못은 두고, 뺄
    // 수 없는 새 잘못이 남으면 실패한다.
    //
    // 오류: AlreadyExists(이름이 겹친다), CycleDetected(서로를 부모로 삼는다), CapacityExceeded(
    // 모듈이 너무 많거나 이름이 너무 길다), NotFound(rig를 찾지 못했다), InvalidArgument(그 밖),
    // 이름 풀의 오류, OutOfMemory.
    Result<void> DropBroken(Changes& changes) noexcept;

    // 에셋의 목록을 초안으로 바꾼다. 부른 뒤에는 초안을 쓰지 않는다. 실패하면 에셋은 그대로다.
    // 오류: OutOfMemory, Busy(에셋을 저장하는 중이다).
    Result<void> Save() noexcept;

private:
    // 초안을 읽어 잘못을 모두 담는다. 오류: OutOfMemory, 이름 풀의 오류.
    Result<void> ReadProblems(Array<ControlRigModuleProblem>& out) const noexcept;
    // 고치기 전부터 있던 것인지다. problems는 지금 있는 것 모두다.
    bool IsKnown(const ControlRigModuleProblem& problem,
                 Span<const ControlRigModuleProblem> problems) const noexcept;
    // 거짓이면 뺄 수 있는 것이 아니다.
    Result<bool> Drop(const ControlRigModuleProblem& problem, Changes& changes) noexcept;
    // 쓸 수 없는 대상만 끊는다.
    Result<void> DropInvalidTargets(uint32 module, usize connection, Changes& changes) noexcept;
    // 자기나 뒤에 도는 모듈의 대상만 끊는다.
    Result<void> DropLateTargets(uint32 module, usize connection, Changes& changes) noexcept;
    // 모듈마다 도는 차례의 번호다. 오류: OutOfMemory.
    Result<void> FindPlaces(Array<uint32>& places) const noexcept;

    const ControlRigModuleEditContext& context_;
    ControlRig& rig_;
    Array<Entry> entries_;
    RigHierarchy base_;
    Array<ControlRigModuleRig::Variable> variables_;
    // module은 Entry::original과 같은 번호다.
    Array<ControlRigModuleProblem> known_;
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
