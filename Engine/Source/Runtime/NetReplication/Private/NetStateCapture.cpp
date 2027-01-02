#include "NetReplicationLog.h"

#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetStateCapture.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>

namespace rocks::net {

namespace {

// refs_를 한 번에 늘리는 단위다. 객체를 하나씩 더할 때 매번 옮기지 않게 한다.
constexpr usize RefGrowth = 1024;

// 객체가 이제 없거나 곧 없어진다. 다시 읽어도 된 적이 없다.
constexpr bool IsGone(ErrorCode error) noexcept {
    return error == ErrorCode::Destroyed || error == ErrorCode::StaleHandle;
}

} // namespace

// 2걸음이 객체 하나에서 한 일이다. bit가 필드 번호다.
struct NetStateCapture::PlainResult {
    uint64 captured = 0;
    uint64 changed = 0;
    uint64 clamped = 0;
    // NetDelta 필드에서 바뀐 단위다(NetSchemaField::plainDelta).
    uint64 units[NetMaxPlainDeltaFields] = {};
};

namespace {

// 작업이 담을 수 있는 필드 하나가 가리키는 대상의 수다. 더 많으면 게임 스레드가 한다.
constexpr usize PlainTargets = 16;

} // namespace

// 함께 빌려 worker 하나가 맡는 객체들이다.
struct NetStateCapture::Job {
    BorrowBatch<Object> objects;
    uint32 count = 0;
    NetStateRef refs[BorrowBatch<Object>::MaxCount];
    PlainResult results[BorrowBatch<Object>::MaxCount];
    // 지금 양자화하는 필드다. 대상의 자리는 만들 때 잡는다.
    NetPlainCell cell;
};

NetStateCapture::NetStateCapture(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 NetSchemaCache& schemas, NetStateStore& store) noexcept
    : registry_(&registry), access_(access), schemas_(&schemas), store_(&store),
      refs_(NetAllocator()), changed_(NetAllocator()), targets_(NetAllocator()),
      jobs_(NetAllocator()), jobObjects_(BorrowBatch<Object>::MaxCount) {
}

NetStateCapture::~NetStateCapture() {
    for (const NetStateRef ref : refs_) {
        if (ref.IsValid()) {
            Detach(store_->Object(ref));
        }
    }

    // Registry가 먼저 없어졌으면 이미 떨어져 있다.
    if (IsAttached()) {
        if (auto detached = registry_->SetNetDirtySink(access_, nullptr); !detached) {
            Log::Error(LogNetRepl, "Could not detach from the object registry: {Error}",
                       ErrorCodeName(detached.Error()));
        }
    }
}

Result<void> NetStateCapture::TryAttach() noexcept {
    return registry_->SetNetDirtySink(access_, this);
}

NetStateRef NetStateCapture::Find(ObjectHandle object) const noexcept {
    if (object.IsNull() || object.slot >= refs_.Size()) {
        return NetStateRef{};
    }

    const NetStateRef ref = refs_[object.slot];
    return ref.IsValid() && store_->Object(ref) == object ? ref : NetStateRef{};
}

bool NetStateCapture::IsSlotUsed(uint32 slot) const noexcept {
    return slot < refs_.Size() && refs_[slot].IsValid();
}

Result<SharedPtr<const NetTypeSchema>> NetStateCapture::SchemaOf(ObjectHandle object,
                                                                 TypeId as) noexcept {
    using Found = Result<SharedPtr<const NetTypeSchema>>;
    auto type = registry_->AcquireType(access_, object);
    if (!type) {
        return Found::Failure(type.Error());
    }

    if (as == TypeId{} || as == type.Value().Id()) {
        return schemas_->Find(type.Value());
    }

    if (!type.Value().IsA(as)) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    auto base = registry_->Types().Acquire(as);
    if (!base) {
        return Found::Failure(base.Error());
    }

    // 더한 필드와 RPC가 조용히 빠지지 않게 한다. 같으면 번호도 같다.
    if (base.Value().NetFieldCount() != type.Value().NetFieldCount() ||
        base.Value().NetRpcCount() != type.Value().NetRpcCount()) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    return schemas_->Find(base.Value());
}

Result<NetStateRef> NetStateCapture::Add(ObjectHandle object, NetStateOrigin origin,
                                         const NetValueContext& context, TypeId as) noexcept {
    RequireNotCapturing();
    if (!IsAttached()) {
        return Result<NetStateRef>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(object).IsValid()) {
        return Result<NetStateRef>::Failure(ErrorCode::AlreadyExists);
    }

    auto schema = SchemaOf(object, as);
    if (!schema) {
        return Result<NetStateRef>::Failure(schema.Error());
    }

    if (object.slot >= refs_.Size()) {
        const usize size = (object.slot / RefGrowth + 1) * RefGrowth;
        if (auto grown = refs_.TryResize(size); !grown) {
            return Result<NetStateRef>::Failure(grown.Error());
        }
    }

    auto added = store_->Add(schema.Value(), object);
    if (!added) {
        return added;
    }

    const NetStateRef ref = added.Value();
    auto ready = Result<void>::Success();
    if (origin == NetStateOrigin::Baseline) {
        ready = CaptureBaseline(ref, context);
    } else {
        store_->SetCreation(ref, NetRevisionPending);
        store_->MarkAllDirty(ref);
    }

    if (ready) {
        ready = registry_->WatchNetDirty(access_, object);
    }

    if (!ready) {
        Discard(ref);
        return Result<NetStateRef>::Failure(ready.Error());
    }

    refs_[object.slot] = ref;
    return added;
}

// 상태를 가리키는 기록까지 지운다.
void NetStateCapture::Discard(NetStateRef ref) noexcept {
    uses_.RemoveState(ref);
    store_->Remove(ref);
}

void NetStateCapture::MarkUsers(ObjectHandle object) noexcept {
    RequireNotCapturing();
    uses_.VisitUsers(NetReferenceTarget::KeyOf(object),
                     [&](const NetReferenceUser& user) noexcept { MarkUser(user); });
}

void NetStateCapture::MarkUser(const NetReferenceUser& user) noexcept {
    store_->MarkDirty(user.state, NetTypeSchema::FieldRange{.first = user.field, .count = 1});
}

ObjectHandle NetStateCapture::TargetOf(uint64 target) const noexcept {
    return ObjectHandle{registry_->HandleDomain(), static_cast<uint32>(target),
                        static_cast<uint32>(target >> 32)};
}

Result<bool> NetStateCapture::QuantizeField(NetStateRef ref, const Object& object, usize field,
                                            NetValueContext& context, bool& recorded,
                                            uint64& units) noexcept {
    const NetTypeSchema& type = *store_->Type(ref);
    const bool refers = type.Schema().FieldNode(field).hasObjects;
    targets_.Clear();
    context.targets = refers ? &targets_ : nullptr;
    auto changed = type.Schema().Quantize(field, type.Value(object, field), store_->State(ref),
                                          context, &units);
    // 거절한 값이면 상태도 가리키는 것도 그대로다. 다만 그사이 없어진 대상의 번호는 남기지 않는다.
    // 남기면 나중에 들어온 상대가 없는 대상을 기다린다.
    if (refers && !changed && changed.Error() != ErrorCode::OutOfMemory &&
        type.Schema().DropObjects(field, store_->State(ref), context)) {
        recorded = true;
        units = NetAllUnits;
        return Result<bool>::Success(true);
    }

    recorded = !refers || !changed ||
               uses_.Assign(NetReferenceUser{.state = ref, .field = static_cast<uint32>(field)},
                            targets_.View());
    return changed;
}

// 거절된 필드는 처음 상태로 둔다. 받는 쪽도 같은 값을 양자화해 같은 상태에 이른다.
Result<void> NetStateCapture::CaptureBaseline(NetStateRef ref,
                                              const NetValueContext& context) noexcept {
    auto borrowed = registry_->Resolve<Object>(access_, store_->Object(ref));
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto object = borrowed.Value().Get();
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    NetValueContext stamped = context;
    stamped.revision = 0; // 쿠킹된 값 그대로다
    const NetTypeSchema& type = *store_->Type(ref);
    for (usize field = 0; field < type.Schema().Fields().Size(); ++field) {
        bool recorded = false;
        uint64 units = 0; // 순번을 적지 않는다
        const auto done = QuantizeField(ref, *object.Value(), field, stamped, recorded, units);
        if (!recorded || (!done && done.Error() == ErrorCode::OutOfMemory)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

void NetStateCapture::DropChanged(NetStateRef ref) noexcept {
    // 비운 자리는 다음 객체가 곧 다시 쓴다. 남겨 두면 목록이 엉뚱한 객체를 가리킨다. 목록은 자리
    // 순서다.
    usize low = 0;
    usize high = changed_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const NetStateRef at = changed_[middle];
        if (at.pool < ref.pool || (at.pool == ref.pool && at.cell < ref.cell)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < changed_.Size() && changed_[low] == ref) {
        (void)changed_.TryRemoveAt(low);
    }
}

void NetStateCapture::Forget(ObjectHandle object, NetStateRef ref) noexcept {
    refs_[object.slot] = NetStateRef{};
    DropChanged(ref);
    Discard(ref);
}

void NetStateCapture::Remove(ObjectHandle object) noexcept {
    RequireNotCapturing();
    Detach(object);
}

void NetStateCapture::RequireNotCapturing() const noexcept {
    if (capturing_) {
        platform::Fatal("A replicated object was marked, added or removed while NetStateCapture "
                        "was reading the changes");
    }
}

void NetStateCapture::Detach(ObjectHandle object) noexcept {
    const NetStateRef ref = Find(object);
    if (!ref.IsValid()) {
        return;
    }

    // 먼저 꺼야 표시가 빈 자리로 오지 않는다. 이미 회수된 객체는 꺼져 있다.
    if (IsAttached()) {
        (void)registry_->UnwatchNetDirty(access_, object);
    }

    Forget(object, ref);
}

bool NetStateCapture::DropIfLost(ObjectHandle object) noexcept {
    const NetStateRef ref = Find(object);
    if (!ref.IsValid() || store_->Creation(ref) != NetRevisionPending) {
        return false;
    }

    const auto live = registry_->Resolve<Object>(access_, object);
    if (live || !IsGone(live.Error())) {
        return false;
    }

    ++lostCount_;
    Detach(object);
    return true;
}

void NetStateCapture::MarkAllDirty(ObjectHandle object) noexcept {
    RequireNotCapturing();
    if (const NetStateRef ref = Find(object); ref.IsValid()) {
        store_->MarkAllDirty(ref);
    }
}

Result<NetCaptureResult> NetStateCapture::Capture(uint32 revision, const NetValueContext& context,
                                                  NetJobRunner* jobs) noexcept {
    RequireNotCapturing();
    last_ = NetCaptureResult{};
    if (revision <= lastRevision_ || revision == NetRevisionPending) {
        return Result<NetCaptureResult>::Failure(ErrorCode::InvalidArgument);
    }

    // 자리를 먼저 잡는다. 순번을 적은 객체가 목록에서 빠지면 변경이 나가지 않는다.
    const usize dirty = store_->DirtyCount();
    changed_.Clear();
    changedTrim_.EndPass(dirty, changed_);
    auto reserved = changed_.TryReserve(dirty);
    if (reserved) {
        reserved = TryReserveJobs(dirty);
    }

    if (!reserved) {
        return Result<NetCaptureResult>::Failure(reserved.Error());
    }

    lastRevision_ = revision;
    NetValueContext stamped = context;
    stamped.revision = revision;
    NetJobRunner alone;
    NetJobRunner& runner = jobs != nullptr ? *jobs : alone;
    NetCaptureResult& result = last_;
    result.offered = runner.WorkerCount();
    // 자리를 다 늘리지 못했으면 있는 만큼으로 묶음을 만든다.
    const usize batchJobs = math::Min(jobs_.Size(), usize{batchJobs_});
    ErrorCode failed = ErrorCode::None;
    // 자리 순서로 모아 함께 빌린다. 빌려 둔 작업이 count개이고 그 다음 것을 채우는 중이다.
    usize count = 0;
    uint32 filled = 0;
    const auto borrow = [&]() noexcept {
        jobs_[count]->count = filled;
        filled = 0;
        const auto done = Borrow(*jobs_[count]);
        failed = done ? ErrorCode::None : done.Error();
        count += done ? 1 : 0;
        return done.IsOk();
    };
    capturing_ = true;
    store_->VisitDirty([&](NetStateRef ref) noexcept {
        jobs_[count]->refs[filled++] = ref;
        if (filled < jobObjects_) {
            return true;
        }

        const bool isBorrowed = borrow();
        if (isBorrowed && count == batchJobs) {
            CaptureBatch(count, stamped, runner, result);
            count = 0;
        }

        return isBorrowed;
    });
    if (filled != 0) {
        (void)borrow();
    }

    // 빌리지 못한 것이 있어도 앞의 것은 담는다. 나머지는 dirty로 남는다.
    if (count != 0) {
        CaptureBatch(count, stamped, runner, result);
    }

    capturing_ = false;
    if (context.stats != nullptr) {
        context.stats->Set(StatReplObjects, static_cast<double>(store_->Count()));
        context.stats->Add(StatReplDirtyObjects, result.objects);
        context.stats->Add(StatReplQuantized, result.fields);
        context.stats->Add(StatReplQuantizedShared, result.shared);
        context.stats->Add(StatReplUnchanged, result.unchanged);
        context.stats->Add(StatReplDeferred, result.deferred);
    }

    return failed == ErrorCode::None ? Result<NetCaptureResult>::Success(result)
                                     : Result<NetCaptureResult>::Failure(failed);
}

void NetStateCapture::LimitBatches(uint32 objects, uint32 jobs) noexcept {
    RequireNotCapturing();
    jobObjects_ = math::Clamp(objects, 1u, BorrowBatch<Object>::MaxCount);
    batchJobs_ = math::Clamp(jobs, 1u, MaxBatchJobs);
}

usize NetStateCapture::MemoryBytes() const noexcept {
    return refs_.Capacity() * sizeof(NetStateRef) + changed_.Capacity() * sizeof(NetStateRef) +
           jobs_.Size() * (sizeof(Job) + PlainTargets * sizeof(NetReferenceTarget));
}

Result<void> NetStateCapture::TryReserveJobs(usize count) noexcept {
    const usize wanted = math::Min((count + jobObjects_ - 1) / jobObjects_, usize{batchJobs_});
    ErrorCode failed = ErrorCode::None;
    while (failed == ErrorCode::None && jobs_.Size() < wanted) {
        auto job = UniquePtr<Job>::TryMake(NetAllocator());
        auto added = job ? job.Value()->cell.targets.TryReserve(PlainTargets)
                         : Result<void>::Failure(job.Error());
        if (added) {
            added = jobs_.TryPushBack(Move(job.Value()));
        }

        failed = added ? ErrorCode::None : added.Error();
    }

    // 하나라도 있으면 묶음이 작아질 뿐이다.
    return failed == ErrorCode::None || !jobs_.IsEmpty() ? Result<void>::Success()
                                                         : Result<void>::Failure(failed);
}

Result<void> NetStateCapture::Borrow(Job& job) noexcept {
    ObjectHandle handles[BorrowBatch<Object>::MaxCount];
    for (uint32 index = 0; index < job.count; ++index) {
        handles[index] = store_->Object(job.refs[index]);
    }

    return registry_->ResolveMany(access_, Span<const ObjectHandle>(handles, job.count),
                                  job.objects);
}

void NetStateCapture::QuantizePlain(Job& job, const NetReferenceCodec* known) const noexcept {
    for (uint32 index = 0; index < job.count; ++index) {
        PlainResult& done = job.results[index];
        done = PlainResult{};
        const Object* const object = job.objects.At(index);
        if (object == nullptr) {
            continue;
        }

        const NetStateRef ref = job.refs[index];
        const NetTypeSchema& type = *store_->Type(ref);
        const NetSchema& schema = type.Schema();
        const uint64 wanted = store_->DirtyFields(ref).words[0] & schema.PlainFields();
        for (uint64 rest = wanted; rest != 0; rest &= rest - 1) {
            const usize field = platform::PlatformMath::CountTrailingZeros64(rest);
            const uint64 bit = uint64{1} << field;
            // 가리키는 것이 달라졌으면 기록을 고쳐야 하므로 남긴다. 가리킬 수 없던 대상은 상태에
            // null로 있어서, 상태를 견주어서는 알 수 없다.
            if (!schema.QuantizePlain(field, type.Value(*object, field), known, job.cell) ||
                (schema.FieldNode(field).hasObjects &&
                 !uses_.IsSame({.state = ref, .field = static_cast<uint32>(field)},
                               job.cell.targets.View()))) {
                continue;
            }

            done.captured |= bit;
            uint64 units = 0;
            if (schema.AdoptPlain(field, job.cell, store_->State(ref), &units)) {
                done.changed |= bit;
                if (const NetSchemaField& changed = schema.Fields()[field];
                    changed.unitCount != 0) {
                    done.units[changed.plainDelta] = units;
                }
            }

            done.clamped |= job.cell.clamped ? bit : 0;
        }
    }
}

void NetStateCapture::CaptureBatch(usize count, const NetValueContext& context,
                                   NetJobRunner& runner, NetCaptureResult& result) noexcept {
    const NetReferenceCodec* const known = context.references;
    runner.Run(count,
               [this, known](usize at, uint32) noexcept { QuantizePlain(*jobs_[at], known); });
    result.work.Add(runner.LastTimes());
    result.jobs += static_cast<uint32>(count);
    ++result.batches;

    // 여기서부터 멈추지 않는다. 상태가 바뀌었는데 순번이 없으면 그 값은 영영 나가지 않는다.
    for (usize at = 0; at < count; ++at) {
        Job& job = *jobs_[at];
        for (uint32 index = 0; index < job.count; ++index) {
            const NetStateRef ref = job.refs[index];
            const Object* const object = job.objects.At(index);
            if (object == nullptr) {
                if (!DropIfLost(store_->Object(ref))) {
                    store_->KeepDirty(ref, NetFieldMask{});
                }

                continue;
            }

            ++result.objects;
            if (CaptureObject(ref, *object, job.results[index], context, result) &&
                !changed_.TryPushBack(ref)) {
                platform::Fatal("Reserved net capture push failed");
            }
        }

        job.objects.Reset();
    }
}

bool NetStateCapture::CaptureObject(NetStateRef ref, const Object& object, const PlainResult& plain,
                                    const NetValueContext& context,
                                    NetCaptureResult& result) noexcept {
    NetValueContext own = context;
    const NetFieldMask dirty = store_->DirtyFields(ref);
    if ((plain.captured & ~dirty.words[0]) != 0) {
        platform::Fatal("A captured network field is no longer marked");
    }

    // 처음 보는 객체는 값이 schema의 처음 상태와 같아도 바뀐 것이다. 받는 쪽 객체의 기본값은 그
    // 상태와 다를 수 있다.
    const bool created = store_->Creation(ref) == NetRevisionPending;
    bool changed = created;
    NetFieldMask remaining;
    for (usize word = 0; word < NetFieldMask::WordCount; ++word) {
        uint64 rest = dirty.words[word];
        while (rest != 0) {
            const usize field =
                word * NetFieldMask::WordBits + platform::PlatformMath::CountTrailingZeros64(rest);
            rest &= rest - 1;
            ++result.fields;
            const uint64 bit = word == 0 ? uint64{1} << field : 0;
            const bool isDone = (plain.captured & bit) != 0;
            if ((plain.clamped & bit) != 0) {
                store_->Type(ref)->Schema().NoteClamped(field, context);
            }

            result.shared += isDone ? 1 : 0;

            bool recorded = isDone;
            uint64 units = NetAllUnits;
            if (isDone) {
                const NetSchemaField& schemaField = store_->Type(ref)->Schema().Fields()[field];
                units = schemaField.unitCount != 0 ? plain.units[schemaField.plainDelta] : units;
            }

            const auto done = isDone ? Result<bool>::Success((plain.changed & bit) != 0)
                                     : QuantizeField(ref, object, field, own, recorded, units);
            if (!recorded || (!done && done.Error() == ErrorCode::OutOfMemory)) {
                remaining.Set(field);
                ++result.deferred;
            }

            if (created || (done && done.Value())) {
                store_->SetUnitRevisions(ref, field, created ? NetAllUnits : units,
                                         context.revision);
                changed = true;
            } else if (done) {
                ++result.unchanged;
            }
        }
    }

    // 새 객체는 모든 필드를 담은 다음에야 내보낸다. 일부만 담으면 받는 쪽이 틀린 값으로 만든다.
    if (created && !remaining.IsEmpty()) {
        store_->KeepDirty(ref, dirty);
        return false;
    }

    store_->KeepDirty(ref, remaining);
    if (created) {
        store_->SetCreation(ref, context.revision);
    }

    return changed;
}

bool NetStateCapture::Reread(NetStateRef ref, uint32 revision,
                             const NetValueContext& context) noexcept {
    if (!store_->IsDirty(ref)) {
        return true;
    }

    auto borrowed = registry_->Resolve<Object>(access_, store_->Object(ref));
    auto live = borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
    if (!live) {
        return IsGone(live.Error());
    }

    NetValueContext stamped = context;
    stamped.revision = revision;
    NetCaptureResult result;
    (void)CaptureObject(ref, *live.Value(), PlainResult{}, stamped, result);
    return result.deferred == 0;
}

bool NetStateCapture::CaptureNow(ObjectHandle object, uint32 revision,
                                 const NetValueContext& context) noexcept {
    RequireNotCapturing();
    const NetStateRef ref = Find(object);
    if (!ref.IsValid()) {
        return false;
    }

    (void)Reread(ref, revision, context);
    if (store_->Creation(ref) != NetRevisionPending) {
        return true;
    }

    ++lostCount_;
    Remove(object);
    return false;
}

NetStateRef NetStateCapture::Finish(ObjectHandle object, uint32 revision,
                                    const NetValueContext& context, NetFieldMask* unread) noexcept {
    RequireNotCapturing();
    const NetStateRef ref = Find(object);
    if (!ref.IsValid()) {
        return ref;
    }

    if (!Reread(ref, revision, context)) {
        Log::Error(LogNetRepl, "Some last values of a {Type} could not be read",
                   store_->Type(ref)->Schema().Name());
    }

    if (unread != nullptr) {
        *unread = store_->DirtyFields(ref);
    }

    if (IsAttached()) {
        (void)registry_->UnwatchNetDirty(access_, object);
    }

    refs_[object.slot] = NetStateRef{};
    DropChanged(ref);
    uses_.RemoveState(ref);
    store_->KeepDirty(ref, NetFieldMask{});
    store_->SetObject(ref, ObjectHandle{});
    return ref;
}

Result<uint32> NetStateCapture::VerifyDirty(uint32 portion,
                                            const NetValueContext& context) noexcept {
    if (portion == 0) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 missed = 0;
    const usize slots = refs_.Size();
    for (usize left = (slots + portion - 1) / portion; left != 0; --left) {
        verifyNext_ = verifyNext_ < slots ? verifyNext_ : 0;
        const NetStateRef ref = refs_[verifyNext_++];
        if (!ref.IsValid() || store_->Creation(ref) == NetRevisionPending) {
            continue;
        }

        auto borrowed = registry_->Resolve<Object>(access_, store_->Object(ref));
        if (!borrowed) {
            if (borrowed.Error() == ErrorCode::Destroyed ||
                borrowed.Error() == ErrorCode::StaleHandle) {
                continue;
            }

            return Result<uint32>::Failure(borrowed.Error());
        }

        auto object = borrowed.Value().Get();
        if (!object) {
            return Result<uint32>::Failure(object.Error());
        }

        missed += VerifyObject(ref, *object.Value(), context);
    }

    if (context.stats != nullptr) {
        context.stats->Add(StatReplMissedDirty, missed);
    }

    return Result<uint32>::Success(missed);
}

NetFieldMask NetStateCapture::FindUnmarked(NetStateRef ref, const Object& object,
                                           const NetValueContext& context) const noexcept {
    const NetTypeSchema& type = *store_->Type(ref);
    const NetSchema& schema = type.Schema();
    const NetFieldMask& dirty = store_->DirtyFields(ref);
    NetFieldMask unmarked;
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        if (dirty.Test(field)) {
            continue;
        }

        // 지금 값을 양자화할 수 없으면 비교할 것이 없다. 거절은 양자화 패스가 이미 셌다.
        const auto same =
            schema.Matches(field, type.Value(object, field), store_->State(ref), context);
        if (same && !same.Value()) {
            unmarked.Set(field);
        }
    }

    return unmarked;
}

uint32 NetStateCapture::VerifyObject(NetStateRef ref, const Object& object,
                                     const NetValueContext& context) noexcept {
    const NetSchema& schema = store_->Type(ref)->Schema();
    const NetFieldMask unmarked = FindUnmarked(ref, object, context);
    uint32 missed = 0;
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        if (!unmarked.Test(field)) {
            continue;
        }

        ++missed;
        if (schema.CountMissed(field) == 0) {
            const ObjectHandle handle = store_->Object(ref);
            Log::Error(LogNetRepl,
                       "Field {Field} of {Type} changed without being marked (object {Slot}, "
                       "generation {Generation}). Use a setter or ROCKS_NET_DIRTY",
                       schema.Fields()[field].name, schema.Name(), handle.slot, handle.generation);
        }
    }

    return missed;
}

NetFieldMask NetStateCapture::UnmarkedFields(NetStateRef ref,
                                             const NetValueContext& context) const noexcept {
    if (store_->Creation(ref) == NetRevisionPending) {
        return NetFieldMask{};
    }

    auto borrowed = registry_->Resolve<Object>(access_, store_->Object(ref));
    auto object = borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
    return object ? FindUnmarked(ref, *object.Value(), context) : NetFieldMask{};
}

NetFieldMask NetStateCapture::FieldsWithoutTarget(NetStateRef ref) const noexcept {
    NetFieldMask fields;
    uses_.VisitTargets(ref, [&fields](uint32 field, const NetReferenceTarget& target) noexcept {
        if (target.missing) {
            fields.Set(field);
        }
    });
    return fields;
}

void NetStateCapture::OnNetFieldDirty(ObjectHandle object, uint32 field) noexcept {
    RequireNotCapturing();
    if (const NetStateRef ref = Find(object); ref.IsValid()) {
        store_->MarkDirty(ref, store_->Type(ref)->SchemaFields(field));
    }
}

void NetStateCapture::OnNetObjectReclaimed(ObjectHandle object) noexcept {
    RequireNotCapturing();
    if (const NetStateRef ref = Find(object); ref.IsValid()) {
        ++lostCount_;
        Forget(object, ref);
    }
}

void NetStateCapture::OnNetTypeReplaced(ObjectHandle object) noexcept {
    RequireNotCapturing();
    const NetStateRef old = Find(object);
    if (!old.IsValid()) {
        return;
    }

    auto schema = SchemaOf(object, store_->Type(old)->Type().Id());
    auto added =
        schema ? store_->Add(schema.Value(), object) : Result<NetStateRef>::Failure(schema.Error());
    if (!added) {
        Log::Error(LogNetRepl,
                   "An object of {Type} stopped replicating after its type was reloaded: {Error}",
                   store_->Type(old)->Schema().Name(), ErrorCodeName(added.Error()));
        ++lostCount_;
        Remove(object);
        return;
    }

    // 새 배치의 상태는 처음부터 다시 채운다. 받는 쪽도 새 schema로 모두 다시 받아야 한다.
    store_->SetCreation(added.Value(), NetRevisionPending);
    store_->MarkAllDirty(added.Value());
    DropChanged(old);
    Discard(old);
    refs_[object.slot] = added.Value();
}

} // namespace rocks::net
