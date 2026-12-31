#pragma once

#include "AgentObjectIds.h"

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <ReflectionText/TextReference.h>
#include <World/World.h>

namespace rocks {
class AssetIndex;
} // namespace rocks

namespace rocks::editor {

// 값 안의 참조를 에이전트의 글로 바꾼다: 레벨 객체는 `#12`, 에셋은 `/Game/...` 경로다. 에셋을 직접
// 드는 참조(Hard)는 읽기만 한다 — `<타입>`으로 보이고 쓰면 Unsupported다.
//
// 사용 예:
//   AgentReferences references(allocator, world, ids, index);
//   options.resolver = &references;
class AgentReferences final : public reflection_text::TextReferenceResolver {
public:
    // assets가 null이면 에셋 경로를 다루지 못한다.
    AgentReferences(Allocator& allocator, World& world, AgentObjectIds& ids,
                    const AssetIndex* assets) noexcept
        : world_(world), ids_(ids), assets_(assets), aliases_(allocator) {
    }

    Result<void> Resolve(StringView text, TypeId expected, reflection_text::TextReferenceKind kind,
                         FieldValue& out) noexcept override;
    Result<void> Format(reflection_text::TextReferenceKind kind, const FieldValue& value,
                        StringBuilderBase& out) noexcept override;

    // object를 name으로도 부르게 한다(같은 호출에서 막 만든 객체). name은 이 객체가 사는 동안 산다.
    Result<void> AddAlias(StringView name, ObjectHandle object) noexcept {
        return aliases_.TryPushBack(Alias{.name = name, .object = object});
    }

    // `#12`나 별명이 가리키는 객체다. 없으면 빈 handle이다.
    ObjectHandle ObjectOf(StringView text) const noexcept;

private:
    struct Alias {
        StringView name;
        ObjectHandle object;
    };

    World& world_;
    AgentObjectIds& ids_;
    const AssetIndex* assets_;
    Array<Alias> aliases_;
};

// `#12`나 `12`를 번호로 읽는다. 번호가 아니면 0이다.
uint32 ParseAgentId(StringView text) noexcept;

} // namespace rocks::editor
