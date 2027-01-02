#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Platform/Fatal.h>

namespace rocks::editor::detail {

// T의 필드 ID다(실효 이름 — ROCKS_PROPERTY(Name="…") 또는 멤버 이름으로 찾는다). World 장부 필드가
// 없어지면 거르기가 조용히 빠지므로 계약 위반이다. 부르는 cpp가 T의 .generated.h를 include한다.
template <class T>
Guid LedgerFieldOf(const char* name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == StringView(name)) {
            return field.id;
        }
    }

    platform::Fatal("A world ledger field of the structural edit filter is missing");
}

// World 장부 간선 필드다: Level의 actors, spawnedActors, levelScript와 Actor의 components,
// rootComponent. 구조 기록이 이 간선의 위치를 맡으므로 참조를 끊거나 옮기는 쪽은 건드리지 않는다.
class WorldLedgerFields {
public:
    WorldLedgerFields() noexcept;

    bool Contains(const Guid& field) const noexcept;

private:
    static constexpr usize Count = 5;

    Guid fields_[Count] = {};
};

} // namespace rocks::editor::detail
