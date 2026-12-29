// 겹치지 않는 Actor label 짓기(Docs/Design/RocksStrata 36.3절 15).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <EditorBackend/WorldEditing/ActorLabels.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// base의 끝 숫자로 읽는 최대 자릿수다(UE int32). 더 길면 숫자가 없는 것으로 본다.
constexpr usize ActorLabelMaxIndexDigits = 9;

// label 끝의 숫자 자리 수다(앞부분은 label에서 그만큼 뺀 것).
usize ActorLabelIndexDigits(StringView label) noexcept {
    usize digits = 0;
    const char* data = label.Data();
    while (digits < label.ByteCount()) {
        const char ch = data[label.ByteCount() - 1 - digits];
        if (ch < '0' || ch > '9') {
            break;
        }

        ++digits;
    }

    return digits;
}

// MakeUniqueActorLabel이 끝 숫자로 읽는 최대 자릿수다(uint64가 넘치지 않는 자릿수 — 10^19 < 2^64).
constexpr usize ActorLabelScanMaxDigits = 19;

// label이 빈 Actor의 이름이다: 타입의 도구 이름, 없으면 타입 이름(Outliner 행 이름과 같은 규칙).
StringView ActorLabelTypeText(const TypeSchema& schema) noexcept {
    const Span<const char> text = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return StringView(text.Data(), text.Size());
}

// MakeUniqueActorLabel이 Actor를 한 번 훑으며 모으는 것이다(label은 빌린 안에서만 본다).
struct ActorLabelScan {
    StringView base;
    // base에서 끝 숫자를 뗀 앞부분과 그 숫자다(끝 숫자가 없으면 base와 1).
    StringView prefix;
    uint64 start = 1;
    // base와 같은 이름이 있는지다.
    bool taken = false;
    // `<prefix><숫자>` 꼴(숫자는 앞 0 없음) 이름 가운데 start보다 큰 숫자들이다.
    Array<uint64>* numbers = nullptr;
};

// 보이는 이름 하나를 scan에 더한다.
Result<void> ActorLabelNote(ActorLabelScan& scan, StringView name) noexcept {
    if (EqualsIgnoringAsciiCase(name, scan.base)) {
        scan.taken = true;
    }

    const usize prefixBytes = scan.prefix.ByteCount();
    if (name.ByteCount() <= prefixBytes ||
        !EqualsIgnoringAsciiCase(StringView(name.Data(), prefixBytes), scan.prefix)) {
        return Result<void>::Success();
    }

    const usize count = name.ByteCount() - prefixBytes;
    const char* digits = name.Data() + prefixBytes;
    // 앞 0 있는 숫자는 만들 후보(앞 0 없음)와 다른 이름이다.
    if (count > ActorLabelScanMaxDigits || digits[0] == '0') {
        return Result<void>::Success();
    }

    uint64 value = 0;
    for (usize at = 0; at < count; ++at) {
        if (digits[at] < '0' || digits[at] > '9') {
            return Result<void>::Success();
        }

        value = value * 10 + static_cast<uint64>(digits[at] - '0');
    }

    return value > scan.start ? scan.numbers->TryPushBack(value) : Result<void>::Success();
}

// actor의 보이는 이름을 scan에 더한다(label이 비면 타입 도구 이름 — 없으면 타입 이름).
Result<void> ActorLabelNoteActor(World& world, ObjectHandle actor, ActorLabelScan& scan) noexcept {
    Result<void> noted = Result<void>::Success();
    bool empty = false;
    auto read = world.With<Actor>(actor, [&](Actor& value) noexcept {
        const StringView label = value.Label();
        empty = label.IsEmpty();
        if (!empty) {
            noted = ActorLabelNote(scan, label);
        }
    });
    if (!read) {
        return read;
    }

    if (!empty || !noted) {
        return noted;
    }

    auto lease = world.Objects().AcquireType(world.Access(), actor);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return ActorLabelNote(scan, ActorLabelTypeText(lease.Value().Schema()));
}

// prefix 뒤에 index의 10진 숫자를 붙여 out에 쓴다.
Result<void> ActorLabelFormat(StringView prefix, uint64 index, String& out) noexcept {
    // uint64 10진 최대 자릿수다.
    constexpr usize MaxUint64Digits = 20;
    char digits[MaxUint64Digits];
    usize count = 0;
    do {
        digits[MaxUint64Digits - 1 - count] = static_cast<char>('0' + index % 10);
        index /= 10;
        ++count;
    } while (index != 0);

    if (auto assigned = out.TryAssign(prefix); !assigned) {
        return assigned;
    }

    return out.TryAppend(StringView(digits + MaxUint64Digits - count, count));
}

} // namespace

Result<void> MakeUniqueActorLabel(World& world, StringView base, ObjectHandle ignore,
                                  String& out) noexcept {
    out.Clear();
    if (base.IsEmpty() || base.ByteCount() > Actor::MaxLabelBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 끝 숫자를 떼어 그 다음부터, 없으면 1 다음부터다(UE SetActorLabelUnique — 첫 결과는 2).
    Array<uint64> numbers(out.GetAllocator());
    ActorLabelScan scan{.base = base, .prefix = base, .numbers = &numbers};
    const usize digits = ActorLabelIndexDigits(base);
    if (digits != 0 && digits <= ActorLabelMaxIndexDigits) {
        scan.prefix = StringView(base.Data(), base.ByteCount() - digits);
        scan.start = 0;
        for (usize at = base.ByteCount() - digits; at < base.ByteCount(); ++at) {
            scan.start = scan.start * 10 + static_cast<uint64>(base.Data()[at] - '0');
        }
    }

    // Actor를 한 번 훑는다(UE FCachedActorLabels 대응 — 이름을 모아 두지 않고 필요한 것만 본다).
    Result<void> collected = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!collected || actor == ignore || world.IsPendingDestroy(actor)) {
            return;
        }

        collected = ActorLabelNoteActor(world, actor, scan);
    });
    if (!collected) {
        return collected;
    }

    if (!scan.taken) {
        return out.TryAssign(base);
    }

    // start 다음의 처음 비는 숫자다. 숫자가 m개면 start+1 … start+m+1 안에 빈 것이 있다.
    Array<uint8> used(out.GetAllocator());
    if (auto sized = used.TryResize(numbers.Size() + 1); !sized) {
        return sized;
    }

    for (usize at = 0; at < used.Size(); ++at) {
        used[at] = 0;
    }

    for (const uint64 number : numbers) {
        const uint64 offset = number - scan.start - 1;
        if (offset < used.Size()) {
            used[static_cast<usize>(offset)] = 1;
        }
    }

    usize vacant = 0;
    while (used[vacant] != 0) {
        ++vacant;
    }

    if (auto formatted = ActorLabelFormat(scan.prefix, scan.start + 1 + vacant, out); !formatted) {
        out.Clear();
        return formatted;
    }

    if (out.View().ByteCount() > Actor::MaxLabelBytes) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> ReadActorDisplayName(World& world, ObjectHandle actor, String& out) noexcept {
    out.Clear();
    Result<void> copied = Result<void>::Success();
    auto read = world.With<Actor>(
        actor, [&](Actor& value) noexcept { copied = out.TryAssign(value.Label()); });
    if (!read) {
        return read;
    }

    if (!copied || !out.IsEmpty()) {
        return copied;
    }

    auto lease = world.Objects().AcquireType(world.Access(), actor);
    return lease ? out.TryAssign(ActorLabelTypeText(lease.Value().Schema()))
                 : Result<void>::Failure(lease.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
