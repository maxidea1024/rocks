#include "NetClientReferences.h"
#include "NetClientWriteGuard.h"
#include "NetFieldChange.h"
#include "NetSumReferences.h"

#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/NetApplyContext.h>
#include <Object/ObjectRegistry.h>

// 이쪽이 예측하는 부분을 다루는 곳이다(Docs/Design/GameNetworking 9.22·9.23절). 받은 값은
// 저장소에서 기다리고, 예측이 틀렸을 때만 객체에 쓴다.
namespace rocks::net {

bool NetClientReplication::PredictedFilter::IsMuted(ObjectHandle object,
                                                    const Guid& field) const noexcept {
    for (uint32 at = 0; at < owner_.predictedCount_; ++at) {
        const NetStateRef ref = owner_.StateOf(owner_.predicted_[at]);
        if (!ref.IsValid() || owner_.store_.Object(ref) != object) {
            continue;
        }

        const NetTypeSchema& type = *owner_.store_.Type(ref);
        const uint32 number = type.Type().NetFieldIndex(field);
        if (number != NetFieldIndexNone &&
            type.Schema().PredictedFields().Test(type.SchemaFields(number).first)) {
            return true;
        }
    }

    return false;
}

NetClientReplication::Part*
NetClientReplication::FindPredicted(const NetObjectReference& reference) noexcept {
    Slot* slot = FindSlot(reference.object.Index());
    if (slot == nullptr || slot->generation != reference.object.Generation()) {
        return nullptr;
    }

    for (usize at = 0; at < slot->parts.Size(); ++at) {
        Part& part = slot->parts[at];
        if (PartNumber(*slot, at) == reference.part) {
            return part.ref.IsValid() && part.made && part.finished ? &part : nullptr;
        }
    }

    return nullptr;
}

bool NetClientReplication::IsHeldBack(const Slot& slot, const Part& part,
                                      uint32 number) const noexcept {
    const NetTypeSchema& type = *store_.Type(part.ref);
    // 이미 쓰기 시작한 것은 끝낸다. 그만두면 알릴 것이 남는다.
    return part.predicted &&
           type.Schema().PredictedFields().Test(type.SchemaFields(number).first) &&
           (!slot.changes || slot.changes->Find(part.ref, number) == nullptr);
}

void NetClientReplication::StopPredicting(const NetObjectReference& reference,
                                          Part& part) noexcept {
    part.predicted = false;
    const NetSchema& schema = store_.Type(part.ref)->Schema();
    for (uint32 field = 0; field < schema.Fields().Size(); ++field) {
        if (schema.PredictedFields().Test(field) && store_.FieldRevisions(part.ref)[field] != 0) {
            store_.MarkDirty(part.ref, NetTypeSchema::FieldRange{.first = field, .count = 1});
        }
    }

    Enqueue(reference.object.Index(), *FindSlot(reference.object.Index()));
}

void NetClientReplication::SetPredicted(Span<const NetObjectReference> parts) noexcept {
    const Working working(*this);
    ROCKS_ASSERT(parts.Size() <= NetMaxPredictedParts);
    const auto contains = [](const NetObjectReference* list, usize count,
                             const NetObjectReference& wanted) noexcept {
        for (usize at = 0; at < count; ++at) {
            if (list[at] == wanted) {
                return true;
            }
        }

        return false;
    };
    for (uint32 at = 0; at < predictedCount_; ++at) {
        Part* part = FindPredicted(predicted_[at]);
        if (part != nullptr && part->predicted &&
            !contains(parts.Data(), parts.Size(), predicted_[at])) {
            StopPredicting(predicted_[at], *part);
        }
    }

    predictedCount_ = 0;
    for (const NetObjectReference& reference : parts) {
        Part* part = FindPredicted(reference);
        if (part == nullptr || contains(predicted_, predictedCount_, reference)) {
            continue;
        }

        if (!part->predicted) {
            part->predicted = true;
            (void)FinishTimed(reference.object.Index(), *FindSlot(reference.object.Index()));
            // 지금까지 받은 것이 어느 tick의 것인지 따로 적지 않았다. 가장 늦게 잡는다.
            predictedTick_ = math::Max(predictedTick_, lastServerTick_);
        }

        predicted_[predictedCount_++] = reference;
    }
}

void NetClientReplication::EndPrediction() noexcept {
    endsPrediction_ = working_;
    if (!working_) {
        SetPredicted({});
    }
}

Result<void> NetClientReplication::PlacePredicted(uint32 index, Slot& slot, Part& part,
                                                  const NetValueContext& context) noexcept {
    const ObjectHandle handle = store_.Object(part.ref);
    auto borrowed = registry_->ResolveForWrite<Object>(access_, handle);
    auto object = borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
    if (!object) {
        // 게임이 먼저 없앤 것은 쓸 곳이 없다.
        return IsTransient(object.Error()) ? Result<void>::Failure(object.Error())
                                           : Result<void>::Success();
    }

    const RuntimeReferenceOwner owner{.registry = registry_, .access = &access_, .object = handle};
    NetValueContext own = context;
    own.owner = &owner;
    const NetTypeSchema& type = *store_.Type(part.ref);
    const Span<const NetSchemaField> fields = type.Schema().Fields();
    auto placed = Result<void>::Success();
    for (usize field = 0; field < fields.Size(); ++field) {
        // 이쪽에 보이지 않아 받은 적이 없는 필드는 저장소에 값이 없다.
        if (!type.Schema().PredictedFields().Test(field) ||
            store_.FieldRevisions(part.ref)[field] == 0) {
            continue;
        }

        const uint32 number = fields[field].source;
        const RuntimeFieldOps& ops = *type.Type().FieldOps(type.Type().NetFieldAt(number));
        const bool isListened = ops.apply != nullptr || ops.onReplicated != nullptr ||
                                registry_->HasSubscribers(access_, handle, ops.fieldId);
        if (isListened && (!slot.changes || slot.changes->Find(part.ref, number) == nullptr)) {
            auto begun = BeginChange(slot, part, number, *object.Value(), own);
            if (!begun) {
                return Result<void>::Failure(begun.Error());
            }

            begun.Value()->kind = NetApplyKind::Reconcile;
        }

        // 나머지도 마저 쓴다. 객체가 늘 받지 않는 값 하나 때문에 모두 옛것으로 두지 않는다.
        if (auto written = WriteField(index, part.ref, field, ops.fieldId, *object.Value(), own);
            !written && IsTransient(written.Error())) {
            placed = Move(written);
        }
    }

    return placed;
}

Result<bool> NetClientReplication::CapturePredicted(const NetObjectReference& reference,
                                                    NetPredictedState& out,
                                                    const NetValueContext& given) noexcept {
    using Captured = Result<bool>;
    const Working working(*this);
    out.Reset();
    const Part* part = FindPredicted(reference);
    if (part == nullptr || !part->predicted) {
        return Captured::Failure(ErrorCode::NotFound);
    }

    auto borrowed = registry_->ResolveForWrite<Object>(access_, store_.Object(part->ref));
    auto object = borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
    if (!object) {
        return Captured::Failure(object.Error());
    }

    const NetValueContext context = WithReferences(given);
    const NetTypeSchema& type = *store_.Type(part->ref);
    const NetSchema& schema = type.Schema();
    if (auto begun = out.TryBegin(schema); !begun) {
        return Captured::Failure(begun.Error());
    }

    // 줄인 값을 담는다. 한 번 줄인 값도 다시 줄이면 달라질 수 있고, 서버도 이것을 보낸다.
    const bool settled = !type.SettlePredicted(*object.Value(), context).IsEmpty();
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        if (!schema.PredictedFields().Test(field)) {
            continue;
        }

        const auto made =
            schema.Quantize(field, type.Value(*object.Value(), field), out.State(), context);
        if (made) {
            continue;
        }

        if (IsTransient(made.Error())) {
            out.Reset();
            return Captured::Failure(made.Error());
        }

        out.refused_.Set(field);
    }

    return Captured::Success(settled);
}

Result<NetFieldMask> NetClientReplication::FindMispredicted(const NetObjectReference& reference,
                                                            const NetPredictedState& state,
                                                            const NetValueContext& given) noexcept {
    using Found = Result<NetFieldMask>;
    const Working working(*this);
    const Part* part = FindPredicted(reference);
    if (part == nullptr || !part->predicted) {
        return Found::Failure(ErrorCode::NotFound);
    }

    const NetValueContext context = WithReferences(given);
    const NetSchema& schema = store_.Type(part->ref)->Schema();
    const Span<const uint8> received = store_.State(part->ref);
    const bool isCaptured = state.schema_ == &schema;
    NetFieldMask wrong;
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        if (!schema.PredictedFields().Test(field) || store_.FieldRevisions(part->ref)[field] == 0) {
            continue;
        }

        if (!isCaptured || state.refused_.Test(field)) {
            wrong.Set(field);
            continue;
        }

        if (!schema.FieldNode(field).hasObjects) {
            if (!schema.IsSame(field, received, state.State())) {
                wrong.Set(field);
            }

            continue;
        }

        // 서버가 이름으로 가리킨 대상에 번호가 생겼을 수 있고, 이쪽에 없는 대상은 null로 놓인다.
        auto made =
            renumbered_.schema_ == &schema ? Result<void>::Success() : renumbered_.TryBegin(schema);
        made = made ? schema.CopyRenumbered(field, received, renumbered_.State(), context)
                    : Move(made);
        if (!made) {
            return Found::Failure(made.Error());
        }

        if (!schema.IsSame(field, renumbered_.State(), state.State())) {
            wrong.Set(field);
        }
    }

    return Found::Success(wrong);
}

bool NetClientReplication::FindPredictedBytes(const NetObjectReference& reference, usize field,
                                              const NetPredictedState& state,
                                              Span<const uint8>& predicted,
                                              Span<const uint8>& received) noexcept {
    const Part* part = FindPredicted(reference);
    if (part == nullptr || !part->predicted) {
        return false;
    }

    const NetSchema& schema = store_.Type(part->ref)->Schema();
    return state.schema_ == &schema && !state.refused_.Test(field) &&
           schema.FindBytes(field, state.State(), predicted) &&
           schema.FindBytes(field, store_.State(part->ref), received);
}

Result<void> NetClientReplication::DescribePredicted(const NetObjectReference& reference,
                                                     usize field, const NetPredictedState* state,
                                                     StringBuilderBase& out) noexcept {
    const Part* part = FindPredicted(reference);
    if (part == nullptr || !part->predicted) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const NetSchema& schema = store_.Type(part->ref)->Schema();
    if (state != nullptr && (state->schema_ != &schema || state->refused_.Test(field))) {
        return out.TryAppend("(none)");
    }

    return schema.DescribeValue(field, state != nullptr ? state->State() : store_.State(part->ref),
                                NetAudience::Controller, sumReferences_.Get(), {}, out);
}

Result<void> NetClientReplication::BeginReconcile(const NetValueContext& given) noexcept {
    const Working working(*this);
    RequireOutsideNotifyGroup();
    ROCKS_ASSERT(!isReconciling_);
    isReconciling_ = true;
    registry_->SetNotifyFilter(access_, &predictedFilter_);
    const NetValueContext context = WithReferences(given);
    auto placed = Result<void>::Success();
    for (uint32 at = 0; at < predictedCount_; ++at) {
        Part* part = FindPredicted(predicted_[at]);
        if (part == nullptr || !part->predicted) {
            continue;
        }

        const uint32 index = predicted_[at].object.Index();
        if (auto one = PlacePredicted(index, *FindSlot(index), *part, context); !one) {
            placed = Move(one);
        }
    }

    return placed;
}

void NetClientReplication::EndReconcile(const NetValueContext&) noexcept {
    const Working working(*this);
    ROCKS_ASSERT(isReconciling_);
    isReconciling_ = false;
    registry_->SetNotifyFilter(access_, nullptr);
    for (uint32 at = 0; at < predictedCount_; ++at) {
        const uint32 index = predicted_[at].object.Index();
        Slot* slot = FindSlot(index);
        if (slot == nullptr || !slot->changes) {
            continue;
        }

        for (NetFieldChange& change : slot->changes->entries) {
            if (change.kind != NetApplyKind::Reconcile) {
                continue;
            }

            const auto borrowed = registry_->Resolve<Object>(access_, store_.Object(change.state));
            const auto object =
                borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
            change.ready = true;
            if (object) {
                Compare(change, *object.Value());
            } else {
                change.told = true;
            }
        }
    }

    // 모두 견준 뒤에 알린다. 알림을 듣는 코드가 다른 부분을 고칠 수 있다.
    for (uint32 at = 0; at < predictedCount_; ++at) {
        const uint32 index = predicted_[at].object.Index();
        Slot* slot = FindSlot(index);
        if (slot == nullptr || !slot->changes) {
            continue;
        }

        SortChanges(*slot);
        TellObject(index, *slot, NetApplyKind::Reconcile);
        slot->changes->RemoveTold();
        // 바뀌지 않은 것은 알리지 않고 told로 지웠다.
        if (slot->changes->entries.IsEmpty()) {
            slot->changes.Reset();
        }
    }
}

} // namespace rocks::net
