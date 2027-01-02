#include "TangentCurveKeyView.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Curves/TangentCurveSource.h>

namespace rocks::ui {

namespace {

constexpr float CurveDefaultWeightFraction = 1.0f / 3.0f;

// float 커브에 담을 수 있는 값인지다.
bool FitsCurve(double value) noexcept {
    return math::IsFinite(static_cast<float>(value));
}

float DefaultTangentWeight(float time, float tangent) noexcept {
    const float value = tangent * time;
    return math::Sqrt(time * time + value * value) * CurveDefaultWeightFraction;
}

// UE FRichCurveEditorModel::SetKeyAttributes와 같은 순서로 칸을 바꾼다. before·after는 이웃 키다
// (없으면 null).
void ApplyShapeEdit(TangentCurveKey& key, const CurveKeyEdit& edit, const TangentCurveKey* before,
                    const TangentCurveKey* after) noexcept {
    if (edit.interp) {
        key.interp = *edit.interp;
    }

    if (edit.tangentMode) {
        key.tangentMode = *edit.tangentMode;
        if (key.tangentMode == CurveTangentMode::Auto) {
            key.tangentWeight = CurveTangentWeight::None;
        }
    }

    if (edit.tangentWeight) {
        // 처음 가중치를 켜면 지금 모양을 지키는 길이에서 시작한다.
        if (key.tangentWeight == CurveTangentWeight::None) {
            if (before != nullptr) {
                key.arriveTangentWeight =
                    DefaultTangentWeight(key.time - before->time, key.arriveTangent);
            }

            if (after != nullptr) {
                key.leaveTangentWeight =
                    DefaultTangentWeight(after->time - key.time, key.leaveTangent);
            }
        }

        key.tangentWeight = *edit.tangentWeight;
        if (key.tangentWeight != CurveTangentWeight::None &&
            key.tangentMode == CurveTangentMode::Auto) {
            key.tangentMode = CurveTangentMode::User;
        }
    }

    const auto set = [&key](const Optional<float>& value, float& own, float& other) noexcept {
        if (!value) {
            return;
        }

        if (key.tangentMode == CurveTangentMode::Auto) {
            key.tangentMode = CurveTangentMode::User;
            key.tangentWeight = CurveTangentWeight::None;
        }

        own = *value;
        if (key.interp == CurveInterp::Cubic && key.tangentMode != CurveTangentMode::Break) {
            other = own;
        }
    };
    set(edit.arriveTangent, key.arriveTangent, key.leaveTangent);
    set(edit.leaveTangent, key.leaveTangent, key.arriveTangent);
    set(edit.arriveWeight, key.arriveTangentWeight, key.leaveTangentWeight);
    set(edit.leaveWeight, key.leaveTangentWeight, key.arriveTangentWeight);
}

bool IsFiniteEdit(const CurveKeyEdit& edit) noexcept {
    const auto usable = [](const Optional<float>& value) noexcept {
        return !value || math::IsFinite(*value);
    };
    return usable(edit.arriveTangent) && usable(edit.leaveTangent) && usable(edit.arriveWeight) &&
           usable(edit.leaveWeight);
}

// 핸들 값에서 자리를 찾는 정렬된 표다(위 32비트가 핸들, 아래가 자리).
constexpr uint32 CurveSlotBits = 32;

} // namespace

// 쓰기 전에 만드는 키 하나의 작업 사본이다.
struct TangentCurveSource::Entry {
    CurveKeyHandle handle;
    TangentCurveKey key;
    // 이번 쓰기로 시간이 바뀐 키다(같은 시간이면 앞에 둔다).
    bool moved = false;
    // 이번 쓰기가 이미 바꾼 키다(같은 핸들을 두 번 받지 않는다).
    bool edited = false;
    uint32 order = 0;
};

TangentCurveSource::TangentCurveSource(Allocator& allocator, TangentCurve& curve, Text name,
                                       LinearColor color) noexcept
    : allocator_(allocator), curve_(curve), handles_(allocator), name_(Move(name)), color_(color),
      knownBefore_(curve.preExtrapolation), knownAfter_(curve.postExtrapolation),
      knownDefault_(curve.defaultValue) {
}

void TangentCurveSource::SetReadOnly(bool readOnly) noexcept {
    if (readOnly_ != readOnly) {
        readOnly_ = readOnly;
        // 화면이 고른 키의 숫자 칸과 메뉴를 다시 켜거나 끈다.
        ++revision_;
    }
}

const Text& TangentCurveSource::Name() const noexcept {
    return name_;
}

LinearColor TangentCurveSource::Color() const noexcept {
    return color_;
}

bool TangentCurveSource::IsReadOnly() const noexcept {
    return readOnly_;
}

Result<void> TangentCurveSource::Sync() noexcept {
    if (knownBefore_ != curve_.preExtrapolation || knownAfter_ != curve_.postExtrapolation ||
        knownDefault_ != curve_.defaultValue) {
        knownBefore_ = curve_.preExtrapolation;
        knownAfter_ = curve_.postExtrapolation;
        knownDefault_ = curve_.defaultValue;
        ++revision_;
    }

    // 표가 커브와 같은지만 묻는다(무효 핸들은 언제나 NotFound다).
    auto checked = handles_.TryFindIndex(curve_, CurveKeyHandle::Invalid());
    if (checked || checked.Error() != ErrorCode::StaleHandle) {
        return Result<void>::Success();
    }

    ++revision_;
    return handles_.TryRebuild(curve_);
}

uint64 TangentCurveSource::Revision() noexcept {
    // 핸들을 만들지 못하면 다음에 다시 한다. 그동안 읽기와 쓰기가 오류를 돌려준다.
    (void)Sync();
    return revision_;
}

Result<void> TangentCurveSource::ReadKeys(Array<CurveKeyView>& out) noexcept {
    Array<Entry> entries(allocator_);
    out.Clear();
    if (auto begun = BeginWrite(entries); !begun) {
        return begun;
    }

    if (auto reserved = out.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    for (const Entry& entry : entries) {
        (void)out.TryPushBack(MakeCurveKeyView(entry.handle, entry.key));
    }

    return Result<void>::Success();
}

double TangentCurveSource::Evaluate(double time) const noexcept {
    return curve_.Evaluate(static_cast<float>(time));
}

Optional<Interval<double>> TangentCurveSource::ValueRange() const noexcept {
    auto range = curve_.TryGetValueRange();
    if (!range) {
        return {};
    }

    return Interval<double>(range.Value().min, range.Value().max);
}

CurveExtrapolation TangentCurveSource::ExtrapolationBefore() const noexcept {
    return curve_.preExtrapolation;
}

CurveExtrapolation TangentCurveSource::ExtrapolationAfter() const noexcept {
    return curve_.postExtrapolation;
}

Result<void> TangentCurveSource::BeginWrite(Array<Entry>& entries, usize extra) noexcept {
    if (auto synced = Sync(); !synced) {
        return synced;
    }

    const Span<const TangentCurveKey> keys = curve_.Keys();
    if (auto reserved = entries.TryReserve(keys.Size() + extra); !reserved) {
        return reserved;
    }

    const Span<const CurveKeyHandle> handles = handles_.Handles();
    for (usize index = 0; index < keys.Size(); ++index) {
        (void)entries.TryPushBack(
            Entry{handles[index], keys[index], false, false, static_cast<uint32>(index)});
    }

    return Result<void>::Success();
}

Result<void> TangentCurveSource::Write(Array<Entry>& entries, EditChange change) noexcept {
    entries.Sort([](const Entry& left, const Entry& right) noexcept {
        if (left.key.time != right.key.time) {
            return left.key.time < right.key.time;
        }

        return left.moved != right.moved ? left.moved : left.order < right.order;
    });
    Array<CurveKeyHandle> handles(allocator_);
    Array<TangentCurveKey> keys(allocator_);
    if (auto reserved = handles.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = keys.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    for (const Entry& entry : entries) {
        (void)handles.TryPushBack(entry.handle);
        (void)keys.TryPushBack(entry.key);
    }

    if (auto replaced = handles_.TryReplaceKeys(curve_, handles.View(), keys.View()); !replaced) {
        return replaced;
    }

    auto tangents = handles_.TryAutoSetTangents(curve_);
    ++revision_;
    OnChanged(change);
    return tangents;
}

Result<CurveKeyHandle> TangentCurveSource::AddKey(double time, double value,
                                                  const CurveKeyShape& shape) noexcept {
    CurveKeyView key;
    key.time = time;
    key.value = value;
    key.shape = shape;
    Array<CurveKeyHandle> added(allocator_);
    if (auto done = TangentCurveSource::AddKeys({&key, 1}, added); !done) {
        return Result<CurveKeyHandle>::Failure(done.Error());
    }

    return Result<CurveKeyHandle>::Success(added[0]);
}

Result<void> TangentCurveSource::AddKeys(Span<const CurveKeyView> keys,
                                         Array<CurveKeyHandle>& out) noexcept {
    out.Clear();
    if (readOnly_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (const CurveKeyView& key : keys) {
        if (!FitsCurve(key.time) || !FitsCurve(key.value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (keys.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<Entry> entries(allocator_);
    if (auto begun = BeginWrite(entries, keys.Size()); !begun) {
        return begun;
    }

    if (auto sized = out.TryResize(keys.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < keys.Size(); ++index) {
        const CurveKeyShape& shape = keys[index].shape;
        Entry added;
        added.moved = true;
        added.order = static_cast<uint32>(index);
        added.key.time = static_cast<float>(keys[index].time);
        added.key.value = static_cast<float>(keys[index].value);
        added.key.interp = shape.interp;
        added.key.tangentMode = shape.tangentMode;
        added.key.tangentWeight = shape.tangentWeight;
        added.key.arriveTangent = shape.arriveTangent;
        added.key.leaveTangent = shape.leaveTangent;
        added.key.arriveTangentWeight = shape.arriveWeight;
        added.key.leaveTangentWeight = shape.leaveWeight;
        (void)entries.TryPushBack(added); // BeginWrite가 자리를 잡아 두었다
    }

    if (auto written = Write(entries, EditChange::Final); !written) {
        out.Clear();
        return written;
    }

    // Write가 entries를 커브의 키 순서로 정렬했다.
    for (usize index = 0; index < entries.Size(); ++index) {
        if (!entries[index].handle.IsValid()) {
            out[entries[index].order] = handles_.Handles()[index];
        }
    }

    return Result<void>::Success();
}

Result<void> TangentCurveSource::RemoveKeys(Span<const CurveKeyHandle> keys) noexcept {
    if (readOnly_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (keys.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<Entry> entries(allocator_);
    if (auto begun = BeginWrite(entries); !begun) {
        return begun;
    }

    Array<uint32> removed(allocator_);
    if (auto reserved = removed.TryReserve(keys.Size()); !reserved) {
        return reserved;
    }

    for (const CurveKeyHandle key : keys) {
        (void)removed.TryPushBack(key.value);
    }

    removed.Sort();
    usize kept = 0, found = 0;
    for (usize index = 0; index < entries.Size(); ++index) {
        if (algo::BinarySearch(removed.View(), entries[index].handle.value) != algo::NotFound) {
            ++found;
        } else {
            entries[kept++] = entries[index];
        }
    }

    if (found != keys.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    (void)entries.TryResize(kept); // 줄이기는 실패하지 않는다
    return Write(entries, EditChange::Final);
}

Result<void> TangentCurveSource::BeginEdit(Array<Entry>& entries, Array<uint64>& slots) noexcept {
    if (readOnly_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto begun = BeginWrite(entries); !begun) {
        return begun;
    }

    if (auto reserved = slots.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        (void)slots.TryPushBack(
            (static_cast<uint64>(entries[index].handle.value) << CurveSlotBits) | index);
    }

    slots.Sort();
    return Result<void>::Success();
}

TangentCurveSource::Entry* TangentCurveSource::FindEntry(Array<Entry>& entries,
                                                         Span<const uint64> slots,
                                                         CurveKeyHandle handle) noexcept {
    const usize at = algo::LowerBound(slots, static_cast<uint64>(handle.value) << CurveSlotBits);
    if (at >= slots.Size() || (slots[at] >> CurveSlotBits) != handle.value) {
        return nullptr;
    }

    return &entries[static_cast<uint32>(slots[at])];
}

Result<void> TangentCurveSource::MoveKeys(Span<const CurveKeyMove> moves,
                                          EditChange change) noexcept {
    Array<Entry> entries(allocator_);
    Array<uint64> slots(allocator_);
    if (auto begun = BeginEdit(entries, slots); !begun) {
        return begun;
    }

    for (const CurveKeyMove& move : moves) {
        Entry* entry = FindEntry(entries, slots.View(), move.handle);
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (entry->edited || !FitsCurve(move.time) || !FitsCurve(move.value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const float time = static_cast<float>(move.time);
        entry->edited = true;
        entry->moved = entry->key.time != time;
        entry->key.time = time;
        entry->key.value = static_cast<float>(move.value);
    }

    return moves.IsEmpty() ? Result<void>::Success() : Write(entries, change);
}

Result<void> TangentCurveSource::EditKeys(Span<const CurveKeyEdit> edits,
                                          EditChange change) noexcept {
    Array<Entry> entries(allocator_);
    Array<uint64> slots(allocator_);
    if (auto begun = BeginEdit(entries, slots); !begun) {
        return begun;
    }

    for (const CurveKeyEdit& edit : edits) {
        Entry* entry = FindEntry(entries, slots.View(), edit.handle);
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (entry->edited || !IsFiniteEdit(edit)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        entry->edited = true;
        const usize at = static_cast<usize>(entry - entries.Data());
        ApplyShapeEdit(entry->key, edit, at != 0 ? &entries[at - 1].key : nullptr,
                       at + 1 < entries.Size() ? &entries[at + 1].key : nullptr);
    }

    return edits.IsEmpty() ? Result<void>::Success() : Write(entries, change);
}

Result<void> TangentCurveSource::SetExtrapolation(CurveExtrapolation before,
                                                  CurveExtrapolation after) noexcept {
    if (readOnly_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (before == curve_.preExtrapolation && after == curve_.postExtrapolation) {
        return Result<void>::Success();
    }

    curve_.preExtrapolation = before;
    curve_.postExtrapolation = after;
    // 바뀐 것을 알아채고 revision을 올린다.
    auto synced = Sync();
    OnChanged(EditChange::Final);
    return synced;
}

void TangentCurveSource::OnChanged(EditChange) noexcept {
}

} // namespace rocks::ui
