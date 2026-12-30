#include "LocalizationInternal.h"
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Localization/CodeTextId.h>
#include <Localization/Loc.h>
#include <Localization/LocalizationLog.h>
#include <Localization/TextMemory.h>

// 코드 문구 intern 표다(Docs/Design/Localization 4.4절). TextLiteral → Text 변환이 쓴다.
//
// - 주소 표: (key 주소, source 주소) → 노드. 읽기는 잠그지 않는다(변환의 빠른 길 — 매 프레임
//   Loc(...)을 불러도 원자 읽기와 몇 번의 비교뿐이다). 쓰기·키우기·지우기는 gate 아래에서 한다.
//   항목과 옛 표는 해제하지 않는다(잠그지 않는 읽기가 언제든 볼 수 있으므로). 개수는 모듈 이미지에
//   든 리터럴 수와 실행 중 모듈 해제 횟수로 묶인다.
// - 내용 표: (형태, key, source) → 노드. gate 아래에서만 읽고 쓴다(주소 표에 없을 때만 — 리터럴
//   주소마다 한 번). 같은 문구가 다른 모듈·주소에서 와도 노드는 하나다.
// - 노드: 기본 문구 allocator에 만들고(시험 override와 무관) 해제하지 않는다. 참조 계수를 쓰지
//   않는다(RetainText·ReleaseText가 건너뛴다).
namespace rocks::detail {

class TextInterner {
public:
    static Text Wrap(TextNode* node) noexcept {
        return Text(node);
    }
};

namespace {

// 주소 표 항목이다. 게시 뒤 바뀌지 않는다.
struct LiteralAddressEntry {
    const char* key = nullptr;
    const char* source = nullptr;
    TextNode* node = nullptr;
};

// 주소 표다. capacity는 2의 거듭제곱이다.
struct LiteralAddressTable {
    usize capacity = 0;
    platform::Atomic<LiteralAddressEntry*>* slots = nullptr;
};

// 첫 표의 칸 수다(그 뒤로 두 배씩).
constexpr usize InitialLiteralAddressCapacity = 256;
constexpr usize InitialInternContentCapacity = 256;

// 지운 칸의 표지다(탐색은 넘어가고, 넣기는 다시 쓴다).
constinit LiteralAddressEntry RemovedLiteralAddress{};

struct InternState {
    platform::Mutex gate;
    platform::Atomic<LiteralAddressTable*> addresses{nullptr};
    // 지금 주소 표의 쓴 칸(살아 있는 항목 + 지운 표지)과 살아 있는 항목 수다(gate 아래).
    usize addressUsed = 0;
    platform::Atomic<uint64> addressLive{0};
    // 내용 표(gate 아래).
    TextNode** contentSlots = nullptr;
    usize contentCapacity = 0;
    platform::Atomic<uint64> contentCount{0};
    // 키 표: 키 → intern한 Loc 노드(gate 아래 — CodeLiteral 읽기가 찾는다). 같은 키의 새 노드(다른
    // 원문 — 모듈을 다시 읽어 원문이 바뀐 Loc)가 생기면 그것으로 바꾼다(지금 코드의 원문이 이긴다,
    // 4.9절). 한 바이너리 안의 같은 키·다른 원문은 text-check가 오류로 보고한다(4.3절).
    TextNode** keySlots = nullptr;
    usize keyCapacity = 0;
    usize keyCount = 0;
};

constinit InternState internState;

uint64 HashAddress(const char* key, const char* source) noexcept {
    const uint64 keyBits = static_cast<uint64>(reinterpret_cast<uptr>(key));
    const uint64 sourceBits = static_cast<uint64>(reinterpret_cast<uptr>(source));
    return MixHash(MixHash(keyBits) ^ sourceBits);
}

uint64 HashContent(bool invariant, StringView key, StringView source) noexcept {
    return MixHash(HashStringBytes(key) ^ MixHash(HashStringBytes(source)) ^ (invariant ? 1 : 0));
}

void* InternAllocate(usize bytes, usize alignment) noexcept {
    // 기본 문구 allocator는 실패하면 이미 Fatal이다. 그래도 계약을 바로 확인한다.
    auto memory = DefaultTextAllocator().Allocate(bytes, alignment);
    if (!memory || !memory.Value()) {
        platform::Fatal("Out of memory while interning a text literal");
    }

    return memory.Value();
}

TextNode* FindAddress(const LiteralAddressTable& table, const char* key,
                      const char* source) noexcept {
    const usize mask = table.capacity - 1;
    usize index = static_cast<usize>(HashAddress(key, source)) & mask;
    for (usize probe = 0; probe < table.capacity; ++probe, index = (index + 1) & mask) {
        LiteralAddressEntry* entry = table.slots[index].Load<platform::MemoryOrder::Acquire>();
        if (!entry) {
            return nullptr;
        }

        if (entry != &RemovedLiteralAddress && entry->key == key && entry->source == source) {
            return entry->node;
        }
    }

    return nullptr;
}

LiteralAddressTable* NewAddressTable(usize capacity) noexcept {
    auto* table = InitializeAt<LiteralAddressTable>(
        InternAllocate(sizeof(LiteralAddressTable), alignof(LiteralAddressTable)));
    using Slot = platform::Atomic<LiteralAddressEntry*>;
    auto* slots = static_cast<Slot*>(InternAllocate(sizeof(Slot) * capacity, alignof(Slot)));
    for (usize index = 0; index < capacity; ++index) {
        InitializeAt<Slot>(slots + index, nullptr);
    }

    table->capacity = capacity;
    table->slots = slots;
    return table;
}

// 빈 칸이나 지운 칸에 넣는다(gate 아래, 같은 주소 쌍이 없음을 확인한 뒤). 칸 수를 돌려준다:
// 빈 칸을 쓰면 1, 지운 칸을 다시 쓰면 0.
usize PlaceAddress(LiteralAddressTable& table, LiteralAddressEntry* entry) noexcept {
    const usize mask = table.capacity - 1;
    usize index = static_cast<usize>(HashAddress(entry->key, entry->source)) & mask;
    for (;; index = (index + 1) & mask) {
        LiteralAddressEntry* current = table.slots[index].Load<platform::MemoryOrder::Relaxed>();
        if (!current || current == &RemovedLiteralAddress) {
            table.slots[index].Store<platform::MemoryOrder::Release>(entry);
            return current ? 0 : 1;
        }
    }
}

// 주소 항목을 더한다(gate 아래). 쓴 칸이 절반을 넘으면 살아 있는 항목만 옮긴 새 표를 게시한다(옛
// 표는 잠그지 않는 읽기가 볼 수 있어 남긴다).
void AddAddress(InternState& state, const char* key, const char* source, TextNode* node) noexcept {
    LiteralAddressTable* table = state.addresses.Load<platform::MemoryOrder::Relaxed>();
    const uint64 live = state.addressLive.Load<platform::MemoryOrder::Relaxed>();
    if (!table || (state.addressUsed + 1) * 2 > table->capacity) {
        usize capacity = InitialLiteralAddressCapacity;
        while (capacity < (live + 1) * 4) {
            capacity *= 2;
        }

        LiteralAddressTable* grown = NewAddressTable(capacity);
        usize used = 0;
        for (usize index = 0; table && index < table->capacity; ++index) {
            LiteralAddressEntry* entry = table->slots[index].Load<platform::MemoryOrder::Relaxed>();
            if (entry && entry != &RemovedLiteralAddress) {
                used += PlaceAddress(*grown, entry);
            }
        }

        state.addressUsed = used;
        state.addresses.Store<platform::MemoryOrder::Release>(grown);
        table = grown;
    }

    auto* entry = InitializeAt<LiteralAddressEntry>(
        InternAllocate(sizeof(LiteralAddressEntry), alignof(LiteralAddressEntry)));
    entry->key = key;
    entry->source = source;
    entry->node = node;
    state.addressUsed += PlaceAddress(*table, entry);
    state.addressLive.Store<platform::MemoryOrder::Relaxed>(live + 1);
}

bool SameContent(const TextNode& node, bool invariant, StringView key, StringView source) noexcept {
    return (node.kind == TextKind::Invariant) == invariant && node.key.View() == key &&
           node.source.View() == source;
}

TextNode* FindContent(const InternState& state, bool invariant, StringView key,
                      StringView source) noexcept {
    if (state.contentCapacity == 0) {
        return nullptr;
    }

    const usize mask = state.contentCapacity - 1;
    usize index = static_cast<usize>(HashContent(invariant, key, source)) & mask;
    for (;; index = (index + 1) & mask) {
        TextNode* node = state.contentSlots[index];
        if (!node || SameContent(*node, invariant, key, source)) {
            return node;
        }
    }
}

void PlaceContent(TextNode** slots, usize capacity, TextNode* node) noexcept {
    const usize mask = capacity - 1;
    const bool invariant = node->kind == TextKind::Invariant;
    usize index =
        static_cast<usize>(HashContent(invariant, node->key.View(), node->source.View())) & mask;
    while (slots[index]) {
        index = (index + 1) & mask;
    }

    slots[index] = node;
}

// 내용 항목을 더한다(gate 아래). 절반을 넘으면 두 배로 옮긴다(옛 배열은 gate 아래에서만 읽으므로
// 바로 반환한다).
void AddContent(InternState& state, TextNode* node) noexcept {
    const uint64 count = state.contentCount.Load<platform::MemoryOrder::Relaxed>();
    if ((count + 1) * 2 > state.contentCapacity) {
        const usize capacity =
            state.contentCapacity == 0 ? InitialInternContentCapacity : state.contentCapacity * 2;
        auto** slots = static_cast<TextNode**>(
            InternAllocate(sizeof(TextNode*) * capacity, alignof(TextNode*)));
        for (usize index = 0; index < capacity; ++index) {
            slots[index] = nullptr;
        }

        for (usize index = 0; index < state.contentCapacity; ++index) {
            if (state.contentSlots[index]) {
                PlaceContent(slots, capacity, state.contentSlots[index]);
            }
        }

        if (state.contentSlots && !DefaultTextAllocator().Deallocate(state.contentSlots)) {
            platform::Fatal("Text intern table ownership mismatch");
        }

        state.contentSlots = slots;
        state.contentCapacity = capacity;
    }

    PlaceContent(state.contentSlots, state.contentCapacity, node);
    state.contentCount.Store<platform::MemoryOrder::Relaxed>(count + 1);
}

// 원문 UTF-8은 컴파일 때 보지 않으므로(Loc.h 컴파일 시간 메모, LD28) 주소 표에 없는 느린 길에서
// 본다 — 리터럴 주소마다 한 번이고, 어기면 코드 버그라 Fatal이다. 잠금 밖에서 부른다(log sink나
// Fatal 처리가 Loc을 변환해도 gate에서 멈추지 않게).
void CheckLiteralUtf8(StringView key, StringView source) noexcept {
    if (const usize invalid = source.FindInvalidUtf8(); invalid != IndexNone) {
        Log::Error(LogLocalization,
                   "Code text '{Key}' has invalid UTF-8 at source byte {Offset}; use valid UTF-8 "
                   "in Loc and Invariant literals",
                   key.Data() ? key : StringView("(Invariant)"), invalid);
        platform::Fatal("A Loc or Invariant literal is not valid UTF-8");
    }
}

// Loc 원문의 서식 인자를 모아 노드에 둔다(Format 대조가 원문을 다시 읽지 않게 — 리터럴마다 한 번).
// 이름은 노드 원문을 가리킨다(노드는 해제하지 않고 원문은 바뀌지 않는다). 문법은 Loc이 컴파일 때
// 이미 보았으므로({·} 가 든 원문) 실패는 계약 위반이다.
void CollectPatternArguments(TextNode& node) noexcept {
    const StringView source = node.source.View();
    if (!platform::FindByte(source.Data(), '{', source.ByteCount())) {
        return;
    }

    TextPatternArgumentSet parsed;
    if (CheckTextPattern(source, parsed).Failed()) {
        platform::Fatal("A Loc literal has invalid format syntax");
    }

    if (!node.patternArguments.TryReserve(parsed.count)) {
        platform::Fatal("Out of memory while interning a text literal");
    }

    for (uint32 index = 0; index < parsed.count; ++index) {
        if (!node.patternArguments.TryPushBack({parsed.Name(index), parsed.Use(index)})) {
            platform::Fatal("Out of memory while interning a text literal");
        }
    }
}

// 키 표에서 키로 찾는다(gate 아래).
TextNode* FindKey(const InternState& state, StringView key) noexcept {
    if (state.keyCapacity == 0) {
        return nullptr;
    }

    const usize mask = state.keyCapacity - 1;
    usize index = static_cast<usize>(MixHash(HashStringBytes(key))) & mask;
    for (;; index = (index + 1) & mask) {
        TextNode* node = state.keySlots[index];
        if (!node || node->key.View() == key) {
            return node;
        }
    }
}

void PlaceKey(TextNode** slots, usize capacity, TextNode* node) noexcept {
    const usize mask = capacity - 1;
    usize index = static_cast<usize>(MixHash(HashStringBytes(node->key.View()))) & mask;
    while (slots[index]) {
        index = (index + 1) & mask;
    }

    slots[index] = node;
}

// Loc 노드를 키 표에 둔다(gate 아래). 같은 키가 있으면 새 노드로 바꾼다. 절반을 넘으면 두 배로
// 옮긴다.
void AddKey(InternState& state, TextNode* node) noexcept {
    if (state.keyCapacity != 0) {
        const usize mask = state.keyCapacity - 1;
        usize index = static_cast<usize>(MixHash(HashStringBytes(node->key.View()))) & mask;
        for (; state.keySlots[index]; index = (index + 1) & mask) {
            if (state.keySlots[index]->key.View() == node->key.View()) {
                state.keySlots[index] = node;
                return;
            }
        }
    }

    if ((state.keyCount + 1) * 2 > state.keyCapacity) {
        const usize capacity =
            state.keyCapacity == 0 ? InitialInternContentCapacity : state.keyCapacity * 2;
        auto** slots = static_cast<TextNode**>(
            InternAllocate(sizeof(TextNode*) * capacity, alignof(TextNode*)));
        for (usize index = 0; index < capacity; ++index) {
            slots[index] = nullptr;
        }

        for (usize index = 0; index < state.keyCapacity; ++index) {
            if (state.keySlots[index]) {
                PlaceKey(slots, capacity, state.keySlots[index]);
            }
        }

        if (state.keySlots && !DefaultTextAllocator().Deallocate(state.keySlots)) {
            platform::Fatal("Text intern table ownership mismatch");
        }

        state.keySlots = slots;
        state.keyCapacity = capacity;
    }

    PlaceKey(state.keySlots, state.keyCapacity, node);
    ++state.keyCount;
}

// intern 노드를 만든다. id·revision을 미리 채운다(4.3절).
TextNode* NewInternNode(bool invariant, StringView key, StringView source) noexcept {
    Allocator& allocator = DefaultTextAllocator();
    auto* node =
        InitializeAt<TextNode>(InternAllocate(sizeof(TextNode), alignof(TextNode)), allocator,
                               invariant ? TextKind::Invariant : TextKind::Localized);
    node->interned = true;
    if (!node->key.TryAssign(key) || !node->source.TryAssign(source)) {
        platform::Fatal("Out of memory while interning a text literal");
    }

    if (!invariant) {
        node->patternSyntax = true;
        node->codeLiteral = true;
        node->id = CodeKeyTextId(key);
        node->sourceRevision = CodeTextSourceRevision(source);
        CollectPatternArguments(*node);
    }

    return node;
}

} // namespace

Text InternTextLiteral(StringView key, StringView source) noexcept {
    InternState& state = internState;

    // 빠른 길: 리터럴 주소로 찾는다(잠그지 않음).
    if (LiteralAddressTable* table = state.addresses.Load<platform::MemoryOrder::Acquire>()) {
        if (TextNode* node = FindAddress(*table, key.Data(), source.Data())) {
            return TextInterner::Wrap(node);
        }
    }

    CheckLiteralUtf8(key, source);
    platform::LockGuard lock(state.gate);
    // 다른 스레드가 그 사이 같은 주소를 넣었을 수 있다.
    if (LiteralAddressTable* table = state.addresses.Load<platform::MemoryOrder::Relaxed>()) {
        if (TextNode* node = FindAddress(*table, key.Data(), source.Data())) {
            return TextInterner::Wrap(node);
        }
    }

    const bool invariant = key.Data() == nullptr;
    TextNode* node = FindContent(state, invariant, key, source);
    if (!node) {
        node = NewInternNode(invariant, key, source);
        AddContent(state, node);
        if (!invariant) {
            AddKey(state, node);
        }
    }

    AddAddress(state, key.Data(), source.Data(), node);
    return TextInterner::Wrap(node);
}

TextNode* FindInternedCodeText(StringView key) noexcept {
    platform::LockGuard lock(internState.gate);
    return FindKey(internState, key);
}

uint64 InternedTextNodeCount() noexcept {
    return internState.contentCount.Load<platform::MemoryOrder::Relaxed>();
}

uint64 InternedLiteralAddressCount() noexcept {
    return internState.addressLive.Load<platform::MemoryOrder::Relaxed>();
}

uint64 InternedLiteralAddressCapacity() noexcept {
    const LiteralAddressTable* table = internState.addresses.Load<platform::MemoryOrder::Acquire>();
    return table ? table->capacity : 0;
}

} // namespace rocks::detail

namespace rocks {

void ForgetTextLiteralAddresses(const void* begin, const void* end) noexcept {
    const uptr low = reinterpret_cast<uptr>(begin);
    const uptr high = reinterpret_cast<uptr>(end);
    auto inside = [low, high](const char* address) noexcept {
        const uptr value = reinterpret_cast<uptr>(address);
        return address && value >= low && value < high;
    };

    detail::InternState& state = detail::internState;
    platform::LockGuard lock(state.gate);
    detail::LiteralAddressTable* table = state.addresses.Load<platform::MemoryOrder::Relaxed>();
    if (!table) {
        return;
    }

    uint64 live = state.addressLive.Load<platform::MemoryOrder::Relaxed>();
    for (usize index = 0; index < table->capacity; ++index) {
        detail::LiteralAddressEntry* entry =
            table->slots[index].Load<platform::MemoryOrder::Relaxed>();
        if (entry && entry != &detail::RemovedLiteralAddress &&
            (inside(entry->key) || inside(entry->source))) {
            table->slots[index].Store<platform::MemoryOrder::Release>(
                &detail::RemovedLiteralAddress);
            --live;
        }
    }

    state.addressLive.Store<platform::MemoryOrder::Relaxed>(live);
}

} // namespace rocks
