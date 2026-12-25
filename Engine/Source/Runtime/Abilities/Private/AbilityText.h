#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagId.h>

namespace rocks {

class World;

namespace detail {

struct AbilityGrant;
struct AttributeNode;

// 진단 글의 조각들이다(Docs/Design/Abilities 11.1.1절). 실패는 out이 기억한다
// (StringBuilderBase::Status).

// 네임스페이스를 뺀 클래스 이름이다. name을 빌린다. 예: rocks::Hero는 "Hero"다.
StringView ShortTypeName(StringView name) noexcept;

// "Hero#12"다. 없는 객체면 "none", 사라진 객체면 "gone#12"다. 숫자는 World 안에서 한 객체에
// 하나다.
void AppendObjectName(World& world, ObjectHandle object, StringBuilderBase& out) noexcept;

// "State.Stunned, State.Rooted"다.
void AppendTagNames(const tags::TagDictionary& dictionary, Span<const tags::TagId> tags,
                    StringBuilderBase& out) noexcept;

// "HealthSet.health"다. 값이 있는 수치여야 한다.
void AppendAttributeName(const AttributeNode& node, StringBuilderBase& out) noexcept;

// 에셋의 경로다. 경로를 모르면 에셋 id다.
void AppendAssetPath(const World& world, AssetId asset, StringBuilderBase& out) noexcept;

// 능력 정의의 이름이다. 아직 읽고 있으면 AppendAssetPath와 같다.
void AppendAbilityName(const World& world, const AbilityGrant& grant,
                       StringBuilderBase& out) noexcept;

} // namespace detail
} // namespace rocks
