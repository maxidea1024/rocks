#pragma once

#include <Localization/Text.h>
#include <Core/Containers/Array.h>

namespace rocks::detail {

enum class TextKind : uint8 {
    Invariant,
    Localized,
    Format,
    // Text::Integer·정수 서식 인자의 10진 표기다(해석은 Invariant와 같고, 저장할 수 있는 형태가
    // 아닌 것만 다르다 — 리플렉션 B9l TryGetPersistentForm).
    Integer,
    // 실수 서식 인자다. source는 locale 독립 최단 10진 표기다(언어별 표기는 LZ1c — Docs/Design/
    // Localization 5.5절).
    Real
};

struct TextArgumentData {
    explicit TextArgumentData(Allocator& allocator) noexcept : name(allocator) {
    }

    TextArgumentData(TextArgumentData&&) noexcept = default;
    TextArgumentData& operator=(TextArgumentData&&) noexcept = default;
    String name;
    TextNode* value = nullptr;
};

// raw child pointer는 이 노드가 각각 한 reference를 소유한다. 소멸자는 child를 재귀 해제하지
// 않는다. references=0이 된 노드만 cleanupNext에 연결해 할당 없는 반복 해제에 사용한다.
struct TextNode {
    TextNode(Allocator& owner, TextKind value) noexcept
        : allocator(&owner), kind(value), source(owner), arguments(owner) {
    }

    Allocator* allocator;
    platform::Mutex gate;
    uint64 references = 1;
    TextNode* cleanupNext = nullptr;
    TextKind kind;
    String source;
    TextId id;
    uint64 sourceRevision = 0;
    TextNode* pattern = nullptr;
    Array<TextArgumentData> arguments;
    // 숫자 이력의 값이다(Integer·Real). 언어별 서식(LZ1c)이 쓴다.
    int64 signedValue = 0;
    uint64 unsignedValue = 0;
    double realValue = 0.0;
    bool isUnsigned = false;
};

struct CatalogOwnedEntry {
    explicit CatalogOwnedEntry(Allocator& allocator) noexcept : translation(allocator) {
    }

    CatalogOwnedEntry(CatalogOwnedEntry&&) noexcept = default;
    CatalogOwnedEntry& operator=(CatalogOwnedEntry&&) noexcept = default;
    TextId id;
    uint64 sourceRevision = 0;
    String translation;
};

struct CatalogData {
    explicit CatalogData(Allocator& owner) noexcept
        : allocator(&owner), culture(owner), entries(owner) {
    }

    Allocator* allocator;
    platform::Mutex gate;
    uint64 references = 1;
    String culture;
    uint64 revision = 0;
    Array<CatalogOwnedEntry> entries;
};

// 호출 스레드의 문구 allocator다(Docs/Design/Localization 4.8절). 기본은 할당 실패를 Fatal로 바꾸는
// 프로세스 수명 allocator이고, 시험이 ScopedTextAllocatorOverride로 바꾼 동안은 그
// allocator다(실패를 돌려준다).
Allocator& CurrentTextAllocator() noexcept;

Result<void> RetainText(TextNode*) noexcept;
void ReleaseText(TextNode*) noexcept;
Result<void> RetainCatalog(CatalogData*) noexcept;
void ReleaseCatalog(CatalogData*) noexcept;
bool IsArgumentName(StringView) noexcept;

} // namespace rocks::detail
