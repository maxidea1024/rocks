#include "ObjectRegistryInternal.h"

#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

// 객체의 타입 revision 교체다(Docs/Design/TypeRevision.ko.md TR-D5 — Sparks 핫 리로드 R1·R2):
// 객체를 다시 만들지 않고 슬롯의 타입 lease·GC 타입·변경 통지 번호를 같은 TypeId의 새 revision으로
// 바꾼다. 검사는 잠금 안에서 하고, 할당(GC 타입 표·통지 bit)은 처리 표시 아래 잠금 밖에서 한다
// (객체 생성과 같은 규칙 — 표는 처리 표시 아래에서만 자란다).
namespace rocks {

using namespace registry_detail;

Result<uint32> ObjectRegistry::ReplaceRevision(const ObjectAccessContext& access,
                                               ObjectHandle handle,
                                               const TypeLease& revision) noexcept {
    if (auto valid = CheckAccess(access); !valid) {
        return Result<uint32>::Failure(valid.Error());
    }

    if (!revision.IsValid() || revision.Kind() != TypeKind::Class || !revision.IsCurrent()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto next = revision.Clone();
    if (!next) {
        return Result<uint32>::Failure(next.Error());
    }

    bool firstForRecord = false;
    {
        platform::LockGuard lock(gate_);
        if (closed_) {
            return Result<uint32>::Failure(ErrorCode::ShuttingDown);
        }

        // reload 경계는 GC cycle·처리·묶음 게시·편집·통지 묶음 밖이다(호출자가 GC cycle을 마친다).
        if (processing_ || gcPhase_ != GcPhase::Idle || batchActive_ || interactiveEdits_ != 0 ||
            notifyGroupDepth_ != 0) {
            return Result<uint32>::Failure(ErrorCode::Busy);
        }

        Slot* slot = FindSlot(handle);
        if (auto live = CheckLive(slot, nullptr); !live) {
            return Result<uint32>::Failure(live.Error());
        }

        // 그 객체를 쥔 접근·고정·대기 통지·발행 중 통지가 옛 schema를 보고 있다.
        bool pending = false;
        for (const PendingNotify& waiting : notifyPending_) {
            pending = pending || waiting.object == handle;
        }

        UniquePtr<NotifyState>* state = notifyStates_.Find(slot->index);
        if (slot->borrows != 0 || slot->encodePins != 0 || ColdOf(*slot).backendHolds != 0 ||
            pending || (state != nullptr && (**state).active != 0)) {
            return Result<uint32>::Failure(ErrorCode::Busy);
        }

        const TypeLease& current = slot->type;
        if (current.Id() != revision.Id() || revision.Revision() <= current.Revision()) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        // 엔진 부분이 다르면 같은 저장소를 새 schema로 읽을 수 없다(R3 재생성 대상).
        const usize recorded = revision.ObjectOffset();
        if (!current.HasSameObjectLayout(revision) ||
            (recorded != TypeLease::NoObjectOffset && recorded != current.ObjectOffset())) {
            return Result<uint32>::Failure(ErrorCode::TypeMismatch);
        }

        // host instance가 붙은 객체는 새 revision도 release hook을 가져야 하고, 붙지 않은 객체는
        // hook 없는 revision으로만 바꾼다(교체는 attach를 다시 부르지 않는다 — ExternalFieldStorage
        // XF-D6·XF-D9).
        if (slot->externalAttached != (revision.Ops().externalInstance.release != nullptr)) {
            return Result<uint32>::Failure(ErrorCode::TypeMismatch);
        }

        firstForRecord = recorded == TypeLease::NoObjectOffset;
        processing_ = true;
    }

    // 처리 표시가 등록·해제·회수·GC를 막으므로 슬롯과 객체가 그대로다.
    Slot* slot = FindSlot(handle);
    Array<UniquePtr<MulticastDelegate<void(ObjectHandle, Guid)>>> removed(allocator_);
    const auto fail = [&](ErrorCode error) noexcept {
        platform::LockGuard lock(gate_);
        processing_ = false;
        return Result<uint32>::Failure(error);
    };
    auto gcType = AcquireGcType(revision.Ops());
    if (!gcType) {
        return fail(gcType.Error());
    }

    // 새 revision의 첫 객체가 이 객체다 — 저장소 기준 offset을 기록한다(IF1b 범위 검사 포함).
    if (firstForRecord && !next.Value().RecordObjectOffset(slot->type.ObjectOffset())) {
        return fail(ErrorCode::TypeMismatch);
    }

    auto dropped = RemapNotifyTargets(slot->index, slot->type, next.Value(), removed);
    if (!dropped) {
        return fail(dropped.Error());
    }

    PrepareReferenceLayout(gcType.Value(), *slot->object, firstForRecord,
                           slot->type.ObjectOffset());
    TypeLease previous;
    {
        platform::LockGuard lock(gate_);
        previous = Move(slot->type);
        slot->type = Move(next.Value());
        GcHot& hot = HotOf(slot->index);
        hot.type = gcType.Value();
        const uint64 bit = uint64(1) << (slot->index % SlotsPerChunk);
        if (gcTypes_[hot.type].leaf) {
            BitsOf(slot->index).leaf |= bit;
        } else {
            BitsOf(slot->index).leaf &= ~bit;
        }

        // 클러스터 장부는 다시 보지 않는다 — 엔진 부분이 같아 trace가 같은 참조 집합을 낸다.
        // 객체를 바꿀 수 있는 지점이다(MutationStamp — 보수적으로 올린다).
        ++slot->mutations;
        processing_ = false;
    }

    // 아래 소멸자가 복제 필드를 고치면 새 타입의 번호로 표시한다. 그 전에 sink가 새 타입을 안다.
    if (slot->netWatched) {
        BindNetContainers(*slot);
        netDirtySink_->OnNetTypeReplaced(handle);
    }

    // 지운 구독의 소멸(포획 값의 소멸자가 Registry를 다시 부를 수 있다)과 옛 lease 반환은 상태를 다
    // 바꾼 뒤 잠금 밖이다.
    removed.Clear();
    previous.Reset();

    return Result<uint32>::Success(dropped.Value());
}

} // namespace rocks
