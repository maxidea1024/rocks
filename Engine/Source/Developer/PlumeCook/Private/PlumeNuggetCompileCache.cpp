#include "PlumeNuggetCompileCache.h"

#include <AssetNugget/NuggetRecord.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// 에셋 너겟 위의 Plume 컴파일 캐시다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b2, PUD180).
namespace rocks {

namespace {

// 너겟 값 id다(PlumeCompileCacheEntry의 두 칸).
constexpr uint32 FormatValueId = 0;
constexpr uint32 MessagesValueId = 1;
constexpr uint32 ValueCount = 2;

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0);
}

// 값 id의 byte다(없으면 null).
const NuggetValue* FindValue(const NuggetCacheGetResult& got, uint32 id) noexcept {
    for (const NuggetValue& value : got.values) {
        if (value.id == id) {
            return &value;
        }
    }

    return nullptr;
}

} // namespace

PlumeNuggetCompileCache::PlumeNuggetCompileCache(Allocator& allocator, NuggetCache& nuggets,
                                                 const NuggetProcessorId& processor,
                                                 bool verify) noexcept
    : allocator_(&allocator), nuggets_(&nuggets), processor_(processor), verify_(verify) {
}

void PlumeNuggetCompileCache::Note(ErrorCode error) noexcept {
    if (firstError_ == ErrorCode::None) {
        firstError_ = error != ErrorCode::None ? error : ErrorCode::IoError;
    }
}

Result<ContentHash> PlumeNuggetCompileCache::NuggetKeyOf(const ContentHash& key) const noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, processor_, nuggets_->ProjectGeneration());
    writer.WriteDigest(key);
    return writer.Finish();
}

Result<Optional<PlumeCompileCacheEntry>>
PlumeNuggetCompileCache::Find(const ContentHash& key) noexcept {
    using Found = Result<Optional<PlumeCompileCacheEntry>>;
    if (verify_) {
        return Found::Success(Optional<PlumeCompileCacheEntry>());
    }

    // 키를 못 만들면 너겟 실패로 기록하고 놓친 것으로 본다(메모리 부족만 위로 전한다).
    auto nuggetKey = NuggetKeyOf(key);
    if (!nuggetKey) {
        Note(nuggetKey.Error());
        return nuggetKey.Error() == ErrorCode::OutOfMemory
                   ? Found::Failure(nuggetKey.Error())
                   : Found::Success(Optional<PlumeCompileCacheEntry>());
    }

    NuggetCacheGetResult got = nuggets_->Get(NuggetCacheGet{NuggetBucketPlume, nuggetKey.Value()});
    if (got.failed) {
        Note(got.error);
        return Found::Success(Optional<PlumeCompileCacheEntry>());
    }

    if (got.status != NuggetStatus::Hit) {
        return Found::Success(Optional<PlumeCompileCacheEntry>());
    }

    const NuggetValue* format = FindValue(got, FormatValueId);
    const NuggetValue* messages = FindValue(got, MessagesValueId);
    hasHit_ = true;
    hitKey_ = key;
    hitDigest_ = got.digest;
    PlumeCompileCacheEntry entry;
    if (format == nullptr || messages == nullptr) {
        // 값이 빠진 원소는 손상이다(컴파일 캐시가 다시 컴파일해 Store한다 — Reject 뒤 Put).
        return Found::Success(Optional<PlumeCompileCacheEntry>());
    }

    if (auto copied = entry.format.TryAppend(format->bytes.View()); !copied) {
        Note(copied.Error());
        return Found::Failure(copied.Error());
    }

    if (auto copied = entry.messages.TryAppend(messages->bytes.View()); !copied) {
        Note(copied.Error());
        return Found::Failure(copied.Error());
    }

    ++hits_;
    return Found::Success(Optional<PlumeCompileCacheEntry>(Move(entry)));
}

Result<void> PlumeNuggetCompileCache::Store(const ContentHash& key,
                                            const PlumeCompileCacheEntry& entry) noexcept {
    // 키를 못 만들면 너겟 실패로 기록하고 저장을 건너뛴다(메모리 부족만 위로 전한다).
    auto nuggetKey = NuggetKeyOf(key);
    if (!nuggetKey) {
        Note(nuggetKey.Error());
        return nuggetKey.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(nuggetKey.Error())
                   : Result<void>::Success();
    }

    // 적중한 원소를 다시 쓰는 것은 손상 원소를 다시 컴파일한 경우다(치우지 않으면 Conflict).
    if (hasHit_ && hitKey_ == key) {
        hasHit_ = false;
        auto rejected = nuggets_->Reject(NuggetBucketPlume, nuggetKey.Value(), hitDigest_);
        if (!rejected) {
            Note(rejected.Error());
        }
    }

    NuggetValue values[ValueCount] = {NuggetValue(*allocator_), NuggetValue(*allocator_)};
    values[0].id = FormatValueId;
    values[1].id = MessagesValueId;
    if (auto copied = values[0].bytes.TryAppend(entry.format.View()); !copied) {
        Note(copied.Error());
        return copied;
    }

    if (auto copied = values[1].bytes.TryAppend(entry.messages.View()); !copied) {
        Note(copied.Error());
        return copied;
    }

    const NuggetCachePutResult stored = nuggets_->Put(NuggetCachePut{
        NuggetBucketPlume, nuggetKey.Value(), Span<NuggetValue>(values, ValueCount)});
    if (stored.failed) {
        Note(stored.error);
        return Result<void>::Success();
    }

    if (!verify_) {
        return Result<void>::Success();
    }

    if (stored.status == NuggetStatus::Conflict) {
        mismatched_ = true;
        return Result<void>::Success();
    }

    if (stored.status != NuggetStatus::Exists) {
        return Result<void>::Success();
    }

    // 같은 값이 이미 있다고 했으면 byte로 대조한다(digest만 같고 값이 다른 경우를 잡는다).
    NuggetCacheGetResult got = nuggets_->Get(NuggetCacheGet{NuggetBucketPlume, nuggetKey.Value()});
    if (got.failed) {
        Note(got.error);
        return Result<void>::Success();
    }

    const NuggetValue* format = FindValue(got, FormatValueId);
    const NuggetValue* messages = FindValue(got, MessagesValueId);
    if (got.status != NuggetStatus::Hit || format == nullptr || messages == nullptr ||
        !SameBytes(format->bytes.View(), entry.format.View()) ||
        !SameBytes(messages->bytes.View(), entry.messages.View())) {
        mismatched_ = true;
    }

    return Result<void>::Success();
}

} // namespace rocks
