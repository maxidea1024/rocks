#include "ShaderLexedSource.h"

#include <Base/PlacementNew.h>
#include <ContentHashing/ContentHasher.h>
#include <Platform/Memory.h>

// 셰이더 원문 캐시(Docs/Design/ShaderSystem 16.6절 SSD98, 16.10절 SSD123)다. 규칙은 공개 헤더
// 주석을 따른다.
namespace rocks::shader {

using preprocess_detail::CachedSource;
using preprocess_detail::SymbolTable;

struct ShaderSourceCache::State {
    explicit State(Allocator& allocator) noexcept
        : allocator(allocator), symbols(allocator), entries(allocator), index(allocator) {
    }

    ~State() noexcept {
        for (CachedSource* entry : entries) {
            Destroy(entry);
        }
    }

    void Destroy(CachedSource* entry) noexcept {
        entry->~CachedSource();
        (void)allocator.Deallocate(entry);
    }

    Allocator& allocator;
    SymbolTable symbols;
    platform::Mutex mutex;
    Array<CachedSource*> entries;
    // 항목의 열쇠(항목 저장소를 빌린 view) → entries 색인이다.
    HashMap<StringView, uint32> index;
    // 항목이 쥔 메모리의 합이다.
    usize bytes = 0;
};

ShaderSourceCache::ShaderSourceCache(const ShaderSourceTree& tree, Allocator& allocator,
                                     usize fileBytes, usize cacheBytes) noexcept
    : tree_(tree), allocator_(allocator), fileBytes_(fileBytes), cacheBytes_(cacheBytes) {
    auto memory = allocator_.Allocate(sizeof(State), alignof(State));
    if (memory) {
        state_ = ::new (memory.Value()) State(allocator_);
    }
}

ShaderSourceCache::~ShaderSourceCache() noexcept {
    if (state_ != nullptr) {
        state_->~State();
        (void)allocator_.Deallocate(state_);
    }
}

bool ShaderSourceCache::IsValid() const noexcept {
    return state_ != nullptr && state_->symbols.IsValid();
}

SymbolTable& ShaderSourceCache::Symbols() noexcept {
    return state_->symbols;
}

usize ShaderSourceCache::EntryCount() const noexcept {
    if (state_ == nullptr) {
        return 0;
    }

    platform::LockGuard lock(state_->mutex);
    return state_->entries.Size();
}

usize ShaderSourceCache::MemoryBytes() const noexcept {
    if (state_ == nullptr) {
        return 0;
    }

    platform::LockGuard lock(state_->mutex);
    return state_->bytes;
}

CachedSource* ShaderSourceCache::Find(StringView key) const noexcept {
    platform::LockGuard lock(state_->mutex);
    const uint32* found = state_->index.Find(key);
    return found != nullptr ? state_->entries[*found] : nullptr;
}

CachedSource* ShaderSourceCache::Make(StringView key, StringView virtualPath) noexcept {
    auto memory = allocator_.Allocate(sizeof(CachedSource), alignof(CachedSource));
    if (!memory) {
        return nullptr;
    }

    CachedSource* made = ::new (memory.Value()) CachedSource(allocator_);
    if (!made->lexed.arena.Copy(key, made->key)) {
        state_->Destroy(made);
        return nullptr;
    }

    // 열쇠는 경로로 시작한다.
    made->path = StringView(made->key.Data(), virtualPath.ByteCount());
    return made;
}

const CachedSource* ShaderSourceCache::Add(CachedSource* made, bool& transient) noexcept {
    const usize bytes = sizeof(CachedSource) + made->lexed.MemoryBytes();
    platform::LockGuard lock(state_->mutex);
    if (const uint32* found = state_->index.Find(made->key)) {
        // 다른 스레드가 먼저 넣었다(같은 원문이라 결과가 같다 — 먼저 넣은 쪽을 쓴다).
        state_->Destroy(made);
        return state_->entries[*found];
    }

    if (bytes > cacheBytes_ || state_->bytes > cacheBytes_ - bytes) {
        transient = true;
        return made;
    }

    const uint32 slot = static_cast<uint32>(state_->entries.Size());
    if (!state_->entries.TryPushBack(made)) {
        state_->Destroy(made);
        return nullptr;
    }

    if (!state_->index.Insert(made->key, slot)) {
        (void)state_->entries.TryPopBack();
        state_->Destroy(made);
        return nullptr;
    }

    state_->bytes += bytes;
    return made;
}

void ShaderSourceCache::Release(const CachedSource* source) noexcept {
    state_->Destroy(const_cast<CachedSource*>(source));
}

const CachedSource* ShaderSourceCache::GetFile(StringView virtualPath, bool& transient) noexcept {
    transient = false;
    if (const CachedSource* found = Find(virtualPath)) {
        return found;
    }

    // 잠금 밖에서 읽고 나눈다(파일 읽기가 다른 경로의 조회를 막지 않는다).
    CachedSource* made = Make(virtualPath, virtualPath);
    if (made == nullptr) {
        return nullptr;
    }

    Array<uint8> bytes(allocator_);
    made->loadStatus = tree_.Load(made->path, bytes, fileBytes_);
    if (made->loadStatus) {
        made->hash = ContentHasher::Hash(bytes.View());
        preprocess_detail::TextArena arena(allocator_);
        StringView text;
        made->normalizeStatus =
            preprocess_detail::NormalizeSource(bytes.View(), made->path, arena, text);
        if (made->normalizeStatus && !preprocess_detail::LexSource(allocator_, state_->symbols,
                                                                   made->path, text, made->lexed)) {
            state_->Destroy(made);
            return nullptr;
        }
    }

    // 메모리 부족은 원문의 성질이 아니므로 캐시에 남기지 않는다.
    if (made->loadStatus.code == ShaderSourceError::OutOfMemory ||
        made->normalizeStatus.code == ShaderSourceError::OutOfMemory) {
        state_->Destroy(made);
        return nullptr;
    }

    return Add(made, transient);
}

const CachedSource* ShaderSourceCache::GetGenerated(StringView virtualPath, StringView contents,
                                                    bool& transient) noexcept {
    transient = false;
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(contents.Data()),
                                  contents.ByteCount());
    const ContentHash hash = ContentHasher::Hash(bytes);

    // 열쇠는 경로 + NUL + 내용 해시다(가상 경로에는 NUL이 없어 트리 파일의 열쇠와 겹치지 않는다).
    char key[MaxShaderVirtualPathBytes + 1 + sizeof(ContentHash)];
    if (virtualPath.ByteCount() > MaxShaderVirtualPathBytes) {
        return nullptr;
    }

    platform::MemoryCopy(key, virtualPath.Data(), virtualPath.ByteCount());
    key[virtualPath.ByteCount()] = '\0';
    platform::MemoryCopy(key + virtualPath.ByteCount() + 1, &hash, sizeof(hash));
    const StringView keyView(key, virtualPath.ByteCount() + 1 + sizeof(hash));
    if (const CachedSource* found = Find(keyView)) {
        return found;
    }

    CachedSource* made = Make(keyView, virtualPath);
    if (made == nullptr) {
        return nullptr;
    }

    made->hash = hash;
    preprocess_detail::TextArena arena(allocator_);
    StringView text;
    made->normalizeStatus = preprocess_detail::NormalizeSource(bytes, made->path, arena, text);
    if (made->normalizeStatus &&
        !preprocess_detail::LexSource(allocator_, state_->symbols, made->path, text, made->lexed)) {
        state_->Destroy(made);
        return nullptr;
    }

    // 메모리 부족은 원문의 성질이 아니므로 캐시에 남기지 않는다.
    if (made->normalizeStatus.code == ShaderSourceError::OutOfMemory) {
        state_->Destroy(made);
        return nullptr;
    }

    return Add(made, transient);
}

} // namespace rocks::shader
