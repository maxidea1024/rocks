#include <Graphics/SamplerTableCache.h>

namespace rocks::graphics {

bool SamplerTableCache::Key::operator==(const Key& other) const noexcept {
    if (count != other.count) {
        return false;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (samplers[index] != other.samplers[index]) {
            return false;
        }
    }

    return true;
}

uint64 SamplerTableCache::KeyHash::operator()(const Key& key) const noexcept {
    uint64 hash = MixHash(key.count);
    for (uint32 index = 0; index < key.count; ++index) {
        hash = HashCombine(hash, key.samplers[index]);
    }

    return hash;
}

SamplerTableCache::SamplerTableCache(Allocator& allocator) noexcept : tables_(allocator) {
}

const uint64* SamplerTableCache::Find(Span<const uint32> samplers) const noexcept {
    Key key;
    return MakeKey(samplers, key) ? tables_.Find(key) : nullptr;
}

void SamplerTableCache::Remember(Span<const uint32> samplers, uint64 table) noexcept {
    Key key;
    if (MakeKey(samplers, key)) {
        auto remembered = tables_.InsertOrAssign(key, table);
        (void)remembered;
    }
}

void SamplerTableCache::Clear() noexcept {
    // 렌더 그래프는 pass마다 기록을 열므로 빈 표는 훑지 않는다.
    if (!tables_.IsEmpty()) {
        tables_.Clear();
    }
}

bool SamplerTableCache::MakeKey(Span<const uint32> samplers, Key& key) noexcept {
    if (samplers.IsEmpty() || samplers.Size() > MaxStageSamplers) {
        return false;
    }

    key.count = static_cast<uint32>(samplers.Size());
    for (uint32 index = 0; index < key.count; ++index) {
        key.samplers[index] = samplers[index];
    }

    return true;
}

} // namespace rocks::graphics
