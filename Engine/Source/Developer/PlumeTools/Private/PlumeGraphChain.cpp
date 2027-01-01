#include <PlumeTools/PlumeGraphChain.h>

#include <Core/Containers/Array.h>

// 단계 맵 사슬 구현이다(Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.3절).
namespace rocks {

namespace {

// 맵 노드의 입출력 핀 이름이다(PlumeSchema 규칙 — 호출·맵 쓰기는 Source·Dest, 이미터 참조는
// InputMap·OutputMap).
constexpr StringView ChainSourcePin = "Source";
constexpr StringView ChainDestPin = "Dest";
constexpr StringView ChainRefInputPin = "InputMap";
constexpr StringView ChainRefOutputPin = "OutputMap";

} // namespace

Result<void> PlumeGraphChain::Then(Guid next) noexcept {
    if (auto connected = graph_.Connect(front_, frontPin_, next, ChainSourcePin); !connected) {
        return connected;
    }

    front_ = next;
    frontPin_ = ChainDestPin;
    return Result<void>::Success();
}

Result<void> PlumeGraphChain::ThroughEmitterRefs(Span<const Guid> refs) noexcept {
    for (const Guid ref : refs) {
        if (auto connected = graph_.Connect(front_, frontPin_, ref, ChainRefInputPin); !connected) {
            return connected;
        }

        front_ = ref;
        frontPin_ = ChainRefOutputPin;
    }

    return Result<void>::Success();
}

Result<Guid> PlumeGraphChain::Write(StringView name, StringView type, Span<const uint8> bytes,
                                    bool isStatic) noexcept {
    const PlumeGraphPinSpec pins[] = {{name, type, isStatic}};
    auto set = graph_.MapSet(Span<const PlumeGraphPinSpec>(pins));
    if (!set) {
        return set;
    }

    if (auto stored = graph_.SetValue(set.Value(), name, bytes); !stored) {
        return Result<Guid>::Failure(stored.Error());
    }

    if (auto linked = Then(set.Value()); !linked) {
        return Result<Guid>::Failure(linked.Error());
    }

    return set;
}

Result<Guid> PlumeGraphChain::WriteFloats(StringView name, StringView type,
                                          Span<const float> values) noexcept {
    const uint8* raw = reinterpret_cast<const uint8*>(values.Data());
    return Write(name, type, Span<const uint8>(raw, values.Size() * sizeof(float)));
}

Result<Guid> PlumeGraphChain::WriteInts(StringView name, StringView type,
                                        Span<const int32> values) noexcept {
    const uint8* raw = reinterpret_cast<const uint8*>(values.Data());
    return Write(name, type, Span<const uint8>(raw, values.Size() * sizeof(int32)));
}

Result<Guid> PlumeGraphChain::Store(Guid value, StringView pin, StringView target,
                                    StringView type) noexcept {
    const PlumeGraphPinSpec pins[] = {{target, type}};
    auto set = graph_.MapSet(Span<const PlumeGraphPinSpec>(pins));
    if (!set) {
        return set;
    }

    if (auto connected = graph_.Connect(value, pin, set.Value(), target); !connected) {
        return Result<Guid>::Failure(connected.Error());
    }

    if (auto linked = Then(set.Value()); !linked) {
        return Result<Guid>::Failure(linked.Error());
    }

    return set;
}

Result<void> PlumeGraphChain::Copy(StringView from, StringView to, StringView type) noexcept {
    const PlumeGraphPinSpec reads[] = {{from, type}};
    auto get = graph_.MapGet(Span<const PlumeGraphPinSpec>(reads));
    if (!get) {
        return Result<void>::Failure(get.Error());
    }

    if (auto connected = graph_.Connect(front_, frontPin_, get.Value(), ChainSourcePin);
        !connected) {
        return connected;
    }

    auto set = Store(get.Value(), from, to, type);
    return set ? Result<void>::Success() : Result<void>::Failure(set.Error());
}

Result<void> PlumeGraphChain::End(Guid output) noexcept {
    return graph_.Connect(front_, frontPin_, output, ChainSourcePin);
}

} // namespace rocks
