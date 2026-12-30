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
        if (boundCount_ != 0) {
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

    NativeTagBindReport Bind(const TagDictionary& dictionary) noexcept {
        platform::LockGuard lock(mutex_);
        NativeTagBindReport report;
        for (uint32 index = 0; index < boundCount_; ++index) {
            if (bound_[index] == &dictionary) {
                report.bound = true;
                return report;
            }
        }

        if (boundCount_ == MaxBoundTagDictionaries) {
            Log::Error(LogNativeTags,
                       "A tag dictionary was not bound: {Count} dictionaries are already bound "
                       "(one per engine in this process)",
                       boundCount_);
            return report;
        }

        if (boundCount_ == 0) {
            report.missing = AssignIds(dictionary);
            report.bound = true;
            bound_[boundCount_++] = &dictionary;
            return report;
        }

        // 번호는 프로세스에 하나다. 둘째 사전은 같은 이름이 같은 번호인지 확인하고, 하나라도
        // 다르면 결합하지 않는다(번호를 바꾸면 결합한 다른 사전의 Engine 비교가 틀린다).
        for (NativeTag* tag = head_; tag != nullptr; tag = tag->next_) {
            const TagId found = FindExact(dictionary, tag->Name());
            if (found == tag->id_) {
                continue;
            }

            ++report.mismatched;
            Log::Error(LogNativeTags,
                       "C++ tag '{Tag}' from module '{Module}' has id {Id} in another engine's tag "
                       "dictionary but {Other} in this one; tag dictionaries in one process must "
                       "agree",
                       tag->Name(), tag->Module(), tag->id_.value, found.value);
        }

        if (report.mismatched != 0) {
            return report;
        }

        report.bound = true;
        bound_[boundCount_++] = &dictionary;
        return report;
    }

    void Unbind(const TagDictionary& dictionary) noexcept {
        platform::LockGuard lock(mutex_);
        uint32 index = 0;
        while (index < boundCount_ && bound_[index] != &dictionary) {
            ++index;
        }

        if (index == boundCount_) {
            return;
        }

        for (uint32 next = index + 1; next < boundCount_; ++next) {
            bound_[next - 1] = bound_[next];
        }

        bound_[--boundCount_] = nullptr;
        // 결합한 사전은 모두 같은 번호이므로 남은 사전이 있으면 번호를 그대로 둔다(다른 스레드의
        // Id() 읽기와 겹치는 쓰기가 없다). 마지막 사전이 빠지면 0으로 되돌린다.
        if (boundCount_ != 0) {
            return;
        }

        for (NativeTag* tag = head_; tag != nullptr; tag = tag->next_) {
            tag->id_ = TagId{};
        }
    }

    bool IsBound(const TagDictionary& dictionary) noexcept {
        platform::LockGuard lock(mutex_);
        for (uint32 index = 0; index < boundCount_; ++index) {
            if (bound_[index] == &dictionary) {
                return true;
            }
        }

        return false;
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

    static TagId FindExact(const TagDictionary& dictionary, StringView name) noexcept {
        const TagId found = dictionary.Find(name);
        return found.IsValid() && dictionary.Name(found) == name ? found : TagId{};
    }

    // 모든 선언의 번호를 dictionary에서 채운다(잠금 안). 사전에 없는 선언 수를 돌려준다.
    uint32 AssignIds(const TagDictionary& dictionary) noexcept {
        uint32 missing = 0;
        for (NativeTag* tag = head_; tag != nullptr; tag = tag->next_) {
            tag->id_ = FindExact(dictionary, tag->Name());
            if (tag->id_.IsValid()) {
                continue;
            }

            ++missing;
            Log::Error(LogNativeTags,
                       "C++ tag '{Tag}' from module '{Module}' is not in the tag dictionary; its "
                       "id stays 0",
                       tag->Name(), tag->Module());
        }

        return missing;
    }

    platform::Mutex mutex_;
    NativeTag* head_ = nullptr;
    // 결합한 사전이다(결합 순서). 첫 칸이 번호를 준 사전이다.
    const TagDictionary* bound_[MaxBoundTagDictionaries] = {};
    uint32 boundCount_ = 0;
};

NativeTag::NativeTag(const char* name, const char* module) noexcept : name_(name), module_(module) {
    NativeTagRegistry::Get().Link(*this);
}

NativeTag::~NativeTag() {
    NativeTagRegistry::Get().Unlink(*this);
}

NativeTagBindReport BindNativeTags(const TagDictionary& dictionary) noexcept {
    return NativeTagRegistry::Get().Bind(dictionary);
}

void UnbindNativeTags(const TagDictionary& dictionary) noexcept {
    NativeTagRegistry::Get().Unbind(dictionary);
}

bool IsNativeTagsBound(const TagDictionary& dictionary) noexcept {
    return NativeTagRegistry::Get().IsBound(dictionary);
}

Result<void> TagDictionaryBuilder::TryAddRegisteredNatives() noexcept {
    return NativeTagRegistry::Get().TryAddTo(*this, *allocator_);
}

} // namespace rocks::tags
