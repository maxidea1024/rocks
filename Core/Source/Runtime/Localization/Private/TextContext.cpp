#include "LocalizationInternal.h"
#include <Base/Compiler.h>
#include <Platform/Atomics.h>

namespace rocks::detail {

namespace {

// 다음에 만들 문맥의 revision이다(프로세스 전역 — Docs/Design/Localization 8.3절). 원문 문맥이
// SourceTextContextRevision을 쓰므로 그 다음부터 준다.
uint64 nextTextContextRevision = SourceTextContextRevision + 1;

// TextContextProviderScope가 설치한 기본 공급자다.
TextContextProvider* defaultTextContextProvider = nullptr;

void RetainContext(TextContextData* data) noexcept {
    if (data != nullptr && !data->immortal) {
        platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&data->references, 1);
    }
}

void ReleaseContext(TextContextData* data) noexcept {
    if (data == nullptr || data->immortal) {
        return;
    }

    const uint64 previous =
        platform::AtomicFetchSub<platform::MemoryOrder::AcquireRelease>(&data->references, 1);
    if (previous == 0) {
        platform::Fatal("Text context reference underflow");
    }

    if (previous == 1) {
        Allocator* allocator = data->allocator;
        NoteTextObjectDestroyed(*allocator);
        DestroyAt(data);
        if (!allocator->Deallocate(data)) {
            platform::Fatal("Text context allocation ownership mismatch");
        }
    }
}

// 원문 언어(SourceTextCulture)의 규칙이다. 원문 문맥·pseudo 문맥이 쓴다(넣은 CLDR 데이터에 늘
// 있어야 한다 — 없으면 데이터 계약 위반이라 Fatal).
CultureRules SourceCultureRules() noexcept {
    static const CultureRules rules = [] noexcept {
        auto culture = CultureTag::Parse(SourceTextCulture);
        if (!culture) {
            platform::Fatal("The source text culture is not a valid culture tag");
        }

        auto found = CultureRules::Find(culture.Value());
        if (!found) {
            platform::Fatal("The source text culture has no CLDR number and plural rules");
        }

        return found.Value();
    }();
    return rules;
}

// 원문 문맥의 데이터다. 정적 저장소에 처음 쓸 때 한 번 만들고 소멸자를 부르지 않는다(할당하지
// 않고, 정적 소멸 순서와 무관하게 다른 정적 객체가 끝까지 쓸 수 있게 — 누수 계수에도 넣지 않는다).
TextContextData* SourceContextData() noexcept {
    alignas(TextContextData) static unsigned char storage[sizeof(TextContextData)];
    static TextContextData* const data = [] noexcept {
        auto* created = InitializeAt<TextContextData>(storage, nullptr);
        created->immortal = true;
        created->revision = SourceTextContextRevision;
        auto culture = CultureTag::Parse(SourceTextCulture);
        if (!culture) {
            platform::Fatal("The source text culture is not a valid culture tag");
        }

        created->culture = culture.Value();
        created->formatCulture = culture.Value();
        created->rules = SourceCultureRules();
        return created;
    }();
    return data;
}

} // namespace

} // namespace rocks::detail

namespace rocks {

TextContextSnapshot::TextContextSnapshot(const TextContextSnapshot& other) noexcept
    : data_(other.data_) {
    detail::RetainContext(data_);
}

TextContextSnapshot& TextContextSnapshot::operator=(const TextContextSnapshot& other) noexcept {
    if (data_ != other.data_) {
        detail::RetainContext(other.data_);
        detail::TextContextData* previous = data_;
        data_ = other.data_;
        detail::ReleaseContext(previous);
    }

    return *this;
}

TextContextSnapshot::TextContextSnapshot(TextContextSnapshot&& other) noexcept
    : data_(other.data_) {
    other.data_ = nullptr;
}

TextContextSnapshot& TextContextSnapshot::operator=(TextContextSnapshot&& other) noexcept {
    if (this != &other) {
        detail::TextContextData* previous = data_;
        data_ = other.data_;
        other.data_ = nullptr;
        detail::ReleaseContext(previous);
    }

    return *this;
}

TextContextSnapshot::~TextContextSnapshot() noexcept {
    detail::ReleaseContext(data_);
}

TextTranslationObserver::~TextTranslationObserver() noexcept = default;

Result<TextContextSnapshot>
TextContextSnapshot::Create(const CultureTag& culture, Span<const CatalogSnapshot> chain,
                            SharedPtr<TextTranslationObserver> observer) noexcept {
    return Create(culture, CultureTag(), chain, Move(observer));
}

Result<TextContextSnapshot>
TextContextSnapshot::Create(const CultureTag& culture, const CultureTag& formatCulture,
                            Span<const CatalogSnapshot> chain,
                            SharedPtr<TextTranslationObserver> observer) noexcept {
    if (culture.IsEmpty() || IsPseudoCulture(formatCulture) || chain.Size() > MaxTextCultureChain) {
        return Result<TextContextSnapshot>::Failure(ErrorCode::InvalidArgument);
    }

    // pseudo 언어는 catalog 없이 해석 때 바꾸고 출시 빌드에는 없다(8.5절 — LD9).
    const bool pseudo = IsPseudoCulture(culture);
    if (pseudo && IsReleaseBuild) {
        return Result<TextContextSnapshot>::Failure(ErrorCode::Unsupported);
    }

    if (pseudo && !chain.IsEmpty()) {
        return Result<TextContextSnapshot>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < chain.Size(); ++index) {
        if (!chain[index].IsValid()) {
            return Result<TextContextSnapshot>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 숫자·복수형 규칙을 한 번 정한다(5.6절 "LZ4b 구현 규칙"). pseudo는 원문 언어 규칙이고,
    // 나머지는 CultureRules::FindForText다(CLDR 숫자 데이터가 없으면 root 숫자에 그 언어 복수 규칙,
    // likely subtags 표에 없는 언어는 root).
    CultureRules rules = CultureRules::Root();
    CultureTag formats = culture;
    bool rootNumbers = false;
    if (pseudo) {
        rules = detail::SourceCultureRules();
        formats = detail::SourceContextData()->culture;
    } else {
        auto found = CultureRules::FindForText(culture, rootNumbers);
        if (!found) {
            return Result<TextContextSnapshot>::Failure(found.Error());
        }

        rules = found.Value();
    }

    // 서식 언어를 따로 골랐으면 표기만 바꾼다(8.8절 — 복수·서수는 화면 언어 그대로).
    if (!formatCulture.IsEmpty()) {
        auto found = CultureRules::FindForText(formatCulture, rootNumbers);
        if (!found) {
            return Result<TextContextSnapshot>::Failure(found.Error());
        }

        rules = rules.WithFormatsOf(found.Value());
        formats = formatCulture;
    }

    Allocator& allocator = detail::CurrentTextAllocator();
    auto memory =
        allocator.Allocate(sizeof(detail::TextContextData), alignof(detail::TextContextData));
    if (!memory) {
        return Result<TextContextSnapshot>::Failure(memory.Error());
    }

    if (memory.Value() == nullptr) {
        platform::Fatal("Allocator returned null text context data");
    }

    detail::NoteTextObjectCreated(allocator);
    TextContextSnapshot owned(InitializeAt<detail::TextContextData>(memory.Value(), &allocator));
    for (usize index = 0; index < chain.Size(); ++index) {
        auto copy = chain[index].Clone();
        if (!copy) {
            return Result<TextContextSnapshot>::Failure(copy.Error());
        }

        owned.data_->chain[index] = Move(copy.Value());
        owned.data_->count = index + 1;
    }

    owned.data_->culture = culture;
    owned.data_->formatCulture = formats;
    owned.data_->pseudo = pseudo;
    owned.data_->rules = rules;
    owned.data_->rootNumbers = rootNumbers;
    owned.data_->observer = Move(observer);

    // 다 만든 뒤에 받는다(실패한 Create가 번호를 쓰지 않게 — 번호가 비어도 문제는 없다).
    owned.data_->revision = platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
        &detail::nextTextContextRevision, 1);
    return Result<TextContextSnapshot>::Success(Move(owned));
}

TextContextSnapshot TextContextSnapshot::Source() noexcept {
    return TextContextSnapshot(detail::SourceContextData());
}

bool TextContextSnapshot::IsValid() const noexcept {
    return data_ != nullptr;
}

Span<const CatalogSnapshot> TextContextSnapshot::Chain() const noexcept {
    return data_ != nullptr ? Span<const CatalogSnapshot>(data_->chain, data_->count)
                            : Span<const CatalogSnapshot>();
}

uint64 TextContextSnapshot::Revision() const noexcept {
    return data_ != nullptr ? data_->revision : 0;
}

StringView TextContextSnapshot::Culture() const noexcept {
    return data_ != nullptr ? data_->culture.View() : StringView();
}

StringView TextContextSnapshot::FormatCulture() const noexcept {
    return data_ != nullptr ? data_->formatCulture.View() : StringView();
}

bool TextContextSnapshot::IsPseudo() const noexcept {
    return data_ != nullptr && data_->pseudo;
}

CultureRules TextContextSnapshot::Rules() const noexcept {
    return data_ != nullptr ? data_->rules : CultureRules::Root();
}

bool TextContextSnapshot::UsesRootNumbers() const noexcept {
    return data_ != nullptr && data_->rootNumbers;
}

TextContextProvider::~TextContextProvider() noexcept = default;

SourceTextContextProvider::SourceTextContextProvider() noexcept
    : changed_(detail::DefaultTextAllocator()) {
}

SourceTextContextProvider::~SourceTextContextProvider() noexcept = default;

TextContextSnapshot SourceTextContextProvider::Acquire() const noexcept {
    return TextContextSnapshot::Source();
}

MulticastDelegate<void(uint64)>& SourceTextContextProvider::OnTextRevisionChanged() noexcept {
    return changed_;
}

TextContextProviderScope::TextContextProviderScope(TextContextProvider* provider) noexcept
    : installed_(provider),
      previous_(platform::AtomicExchange(&detail::defaultTextContextProvider, provider)) {
}

TextContextProviderScope::~TextContextProviderScope() noexcept {
    TextContextProvider* current =
        platform::AtomicExchange(&detail::defaultTextContextProvider, previous_);
    if (current != installed_) {
        platform::Fatal("TextContextProviderScope instances were not closed innermost first");
    }
}

TextContextProvider* DefaultTextContextProvider() noexcept {
    return platform::AtomicLoad(&detail::defaultTextContextProvider);
}

TextContextSnapshot CurrentTextContext() noexcept {
    const TextContextProvider* provider = DefaultTextContextProvider();
    return provider != nullptr ? provider->Acquire() : TextContextSnapshot::Source();
}

} // namespace rocks
