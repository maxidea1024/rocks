#include <Tags/NativeTag.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Sync.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>

namespace rocks::tags {

namespace {

constexpr LogCategory LogNativeTags{"Tags"};

} // namespace

// process 전역 NativeTag 목록이다(Docs/Design/TagDictionary.ko.md 4절). 정적 초기화 중에도 쓰이므로
// 함수 안 정적 객체로 둔다.
class NativeTagRegistry {
public:
    static NativeTagRegistry& Get() noexcept {
        static NativeTagRegistry registry;
        return registry;
    }

    void Link(NativeTag& tag) noexcept {
        platform::LockGuard lock(mutex_);
        tag.next_ = head_;
        if (head_ != nullptr) {
            head_->previous_ = &tag;
        }

        head_ = &tag;
        if (bound_ != nullptr) {
            Log::Error(LogNativeTags,
                       "C++ tag '{Tag}' from module '{Module}' was registered after the tag "
                       "dictionary was built; "
                       "it is not in the dictionary and its id stays 0",
                       tag.Name(), tag.Module());
        }
    }

    void Unlink(NativeTag& tag) noexcept {
        platform::LockGuard lock(mutex_);
        if (tag.previous_ != nullptr) {
            tag.previous_->next_ = tag.next_;
        } else {
            head_ = tag.next_;
        }

        if (tag.next_ != nullptr) {
            tag.next_->previous_ = tag.previous_;
        }

        tag.previous_ = nullptr;
        tag.next_ = nullptr;
    }

    uint32 Bind(const TagDictionary& dictionary) noexcept {
        platform::LockGuard lock(mutex_);
        bound_ = &dictionary;
        uint32 missing = 0;
        for (NativeTag* tag = head_; tag != nullptr; tag = tag->next_) {
            const TagId found = dictionary.Find(tag->Name());
            if (found.IsValid() && dictionary.Name(found) == tag->Name()) {
                tag->id_ = found;
                continue;
            }

            tag->id_ = TagId{};
            ++missing;
            Log::Error(LogNativeTags,
                       "C++ tag '{Tag}' from module '{Module}' is not in the tag dictionary; its "
                       "id stays 0",
                       tag->Name(), tag->Module());
        }

        return missing;
    }

    void Unbind(const TagDictionary& dictionary) noexcept {
        platform::LockGuard lock(mutex_);
        if (bound_ != &dictionary) {
            return;
        }

        bound_ = nullptr;
        for (NativeTag* tag = head_; tag != nullptr; tag = tag->next_) {
            tag->id_ = TagId{};
        }
    }

    Result<void> TryAddTo(TagDictionaryBuilder& builder, Allocator& allocator) noexcept {
        platform::LockGuard lock(mutex_);
        StringBuilder<128> origin(allocator);
        for (NativeTag* tag = head_; tag != nullptr; tag = tag->next_) {
            origin.Clear();
            if (auto formatted = origin.TryAppendFormat("C++ tag in module '{}'", tag->Module());
                !formatted) {
                return formatted;
            }

            if (auto added = builder.TryAddNative(tag->Name(), origin.View()); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

private:
    NativeTagRegistry() noexcept = default;

    platform::Mutex mutex_;
    NativeTag* head_ = nullptr;
    const TagDictionary* bound_ = nullptr;
};

NativeTag::NativeTag(const char* name, const char* module) noexcept : name_(name), module_(module) {
    NativeTagRegistry::Get().Link(*this);
}

NativeTag::~NativeTag() {
    NativeTagRegistry::Get().Unlink(*this);
}

uint32 BindNativeTags(const TagDictionary& dictionary) noexcept {
    return NativeTagRegistry::Get().Bind(dictionary);
}

void UnbindNativeTags(const TagDictionary& dictionary) noexcept {
    NativeTagRegistry::Get().Unbind(dictionary);
}

Result<void> TagDictionaryBuilder::TryAddRegisteredNatives() noexcept {
    return NativeTagRegistry::Get().TryAddTo(*this, *allocator_);
}

} // namespace rocks::tags
