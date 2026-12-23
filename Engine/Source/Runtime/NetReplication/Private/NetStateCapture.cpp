#include "NetReplicationLog.h"

#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetStateCapture.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

namespace rocks::net {

namespace {

// refs_를 한 번에 늘리는 단위다. 객체를 하나씩 더할 때 매번 옮기지 않게 한다.
constexpr usize RefGrowth = 1024;

} // namespace

NetStateCapture::NetStateCapture(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 NetSchemaCache& schemas, NetStateStore& store) noexcept
    : registry_(&registry), access_(access), schemas_(&schemas), store_(&store),
      refs_(NetAllocator()), changed_(NetAllocator()) {
}

NetStateCapture::~NetStateCapture() {
    for (const NetStateRef ref : refs_) {
        if (ref.IsValid()) {
            Remove(store_->Object(ref));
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

Result<SharedPtr<const NetTypeSchema>> NetStateCapture::SchemaOf(ObjectHandle object) noexcept {
    auto type = registry_->AcquireType(access_, object);
    if (!type) {
        return Result<SharedPtr<const NetTypeSchema>>::Failure(type.Error());
    }

    return schemas_->Find(type.Value());
}

Result<NetStateRef> NetStateCapture::Add(ObjectHandle object, NetStateOrigin origin,
                                         const NetValueContext& context) noexcept {
    if (!IsAttached()) {
        return Result<NetStateRef>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(object).IsValid()) {
        return Result<NetStateRef>::Failure(ErrorCode::AlreadyExists);
    }

    auto schema = SchemaOf(object);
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
        store_->Remove(ref);
        return Result<NetStateRef>::Failure(ready.Error());
    }

    refs_[object.slot] = ref;
    return added;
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

    const NetTypeSchema& type = *store_->Type(ref);
    for (usize field = 0; field < type.Schema().Fields().Size(); ++field) {
        const auto done = type.Schema().Quantize(
            field, type.Value(static_cast<const Object&>(*object.Value()), field),
            store_->State(ref), context);
        if (!done && done.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(done.Error());
        }
    }

    return Result<void>::Success();
}

void NetStateCapture::Forget(ObjectHandle object, NetStateRef ref) noexcept {
    refs_[object.slot] = NetStateRef{};
    store_->Remove(ref);
}

void NetStateCapture::Remove(ObjectHandle object) noexcept {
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

void NetStateCapture::MarkAllDirty(ObjectHandle object) noexcept {
    if (const NetStateRef ref = Find(object); ref.IsValid()) {
        store_->MarkAllDirty(ref);
    }
}

Result<NetCaptureResult> NetStateCapture::Capture(uint32 revision,
                                                  const NetValueContext& context) noexcept {
    if (revision <= lastRevision_ || revision == NetRevisionPending) {
        return Result<NetCaptureResult>::Failure(ErrorCode::InvalidArgument);
    }

    // 자리를 먼저 잡는다. 순번을 적은 객체가 목록에서 빠지면 변경이 나가지 않는다.
    changed_.Clear();
    if (auto reserved = changed_.TryReserve(store_->DirtyCount()); !reserved) {
        return Result<NetCaptureResult>::Failure(reserved.Error());
    }

    lastRevision_ = revision;
    NetCaptureResult result;
    ErrorCode failed = ErrorCode::None;
    store_->VisitDirty([&](NetStateRef ref) noexcept {
        auto borrowed = registry_->Resolve<Object>(access_, store_->Object(ref));
        if (!borrowed) {
            if (borrowed.Error() != ErrorCode::Destroyed &&
                borrowed.Error() != ErrorCode::StaleHandle) {
                failed = borrowed.Error();
                return false;
            }

            store_->KeepDirty(ref, NetFieldMask{});
            return true;
        }

        auto object = borrowed.Value().Get();
        if (!object) {
            failed = object.Error();
            return false;
        }

        ++result.objects;
        CaptureObject(ref, *object.Value(), revision, context, result);
        return true;
    });

    if (context.stats != nullptr) {
        context.stats->Set(StatReplObjects, static_cast<double>(store_->Count()));
        context.stats->Add(StatReplDirtyObjects, result.objects);
        context.stats->Add(StatReplQuantized, result.fields);
        context.stats->Add(StatReplUnchanged, result.unchanged);
    }

    return failed == ErrorCode::None ? Result<NetCaptureResult>::Success(result)
                                     : Result<NetCaptureResult>::Failure(failed);
}

void NetStateCapture::CaptureObject(NetStateRef ref, const Object& object, uint32 revision,
                                    const NetValueContext& context,
                                    NetCaptureResult& result) noexcept {
    const NetTypeSchema& type = *store_->Type(ref);
    const NetSchema& schema = type.Schema();
    const Span<uint8> state = store_->State(ref);
    const NetFieldMask dirty = store_->DirtyFields(ref);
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
            const auto done = schema.Quantize(field, type.Value(object, field), state, context);
            if (!done && done.Error() == ErrorCode::OutOfMemory) {
                remaining.Set(field);
                ++result.deferred;
            }

            if (created || (done && done.Value())) {
                store_->SetFieldRevision(ref, field, revision);
                changed = true;
            } else if (done) {
                ++result.unchanged;
            }
        }
    }

    // 새 객체는 모든 필드를 담은 다음에야 내보낸다. 일부만 담으면 받는 쪽이 틀린 값으로 만든다.
    if (created && !remaining.IsEmpty()) {
        store_->KeepDirty(ref, dirty);
        return;
    }

    store_->KeepDirty(ref, remaining);
    if (created) {
        store_->SetCreation(ref, revision);
    }

    if (changed && !changed_.TryPushBack(ref)) {
        platform::Fatal("Reserved net capture push failed");
    }
}

void NetStateCapture::OnNetFieldDirty(ObjectHandle object, uint32 field) noexcept {
    if (const NetStateRef ref = Find(object); ref.IsValid()) {
        store_->MarkDirty(ref, store_->Type(ref)->SchemaFields(field));
    }
}

void NetStateCapture::OnNetObjectReclaimed(ObjectHandle object) noexcept {
    if (const NetStateRef ref = Find(object); ref.IsValid()) {
        Forget(object, ref);
    }
}

void NetStateCapture::OnNetTypeReplaced(ObjectHandle object) noexcept {
    const NetStateRef old = Find(object);
    if (!old.IsValid()) {
        return;
    }

    auto schema = SchemaOf(object);
    auto added =
        schema ? store_->Add(schema.Value(), object) : Result<NetStateRef>::Failure(schema.Error());
    if (!added) {
        Log::Error(LogNetRepl,
                   "An object of {Type} stopped replicating after its type was reloaded: {Error}",
                   store_->Type(old)->Schema().Name(), ErrorCodeName(added.Error()));
        Remove(object);
        return;
    }

    // 새 배치의 상태는 처음부터 다시 채운다. 받는 쪽도 새 schema로 모두 다시 받아야 한다.
    store_->SetCreation(added.Value(), NetRevisionPending);
    store_->MarkAllDirty(added.Value());
    store_->Remove(old);
    refs_[object.slot] = added.Value();
}

} // namespace rocks::net
