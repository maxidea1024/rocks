#pragma once

#include <Core/Containers/Span.h>
#include <Localization/CultureTag.h>
#include <Localization/Catalog.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Platform/Fatal.h>

// 언어 전환 시험 공용 공급자·문맥·문구다(Docs/Design/Localization 9.2절 — UiFramework·ToolElements
// 시험이 함께 쓴다. 유니티 묶음에서 이름이 겹치지 않게 한 곳에 둔다).

namespace rocks::ui {

// 시험이 문맥을 바꿔 끼우는 공급자다(언어 전환 흉내 — 알림은 보내지 않는다. Application은
// 프레임마다 Acquire해 revision을 본다). Application보다 오래 살아야 한다(먼저 선언).
class SwitchingTextContextProvider final : public TextContextProvider {
public:
    explicit SwitchingTextContextProvider(Allocator& allocator) noexcept
        : changed_(allocator), current_(TextContextSnapshot::Source()) {
    }

    void Set(const TextContextSnapshot& context) noexcept {
        current_ = context;
    }

    TextContextSnapshot Acquire() const noexcept override {
        ++acquires;
        return current_;
    }

    MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept override {
        return changed_;
    }

    // Acquire를 부른 수다(공급자 연결 확인).
    mutable uint32 acquires = 0;

private:
    MulticastDelegate<void(uint64)> changed_;
    TextContextSnapshot current_;
};

// language catalog 하나짜리 문맥이다. 부를 때마다 새 revision이다. 만들지 못하면 Fatal이다.
inline TextContextSnapshot MakeTestTextContext(const char* language,
                                               Span<const CatalogEntry> entries) noexcept {
    auto catalog = CatalogSnapshot::Create(language, 1, entries);
    if (!catalog) {
        platform::Fatal("The test catalog could not be created");
    }

    auto context = TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                               Span<const CatalogSnapshot>(&catalog.Value(), 1));
    if (!context) {
        platform::Fatal("The test text context could not be created");
    }

    return Move(context.Value());
}

// 시험용 지역화 문구다. 만들지 못하면 Fatal이다.
inline Text MakeTestLocalizedText(TextId id, uint64 revision, const char* source) noexcept {
    auto text = Text::Localized(id, revision, source);
    if (!text) {
        platform::Fatal("The test localized text could not be created");
    }

    return Move(text.Value());
}

} // namespace rocks::ui
