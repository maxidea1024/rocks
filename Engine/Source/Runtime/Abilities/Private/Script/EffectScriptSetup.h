#pragma once

#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/EffectCaptureIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/PropertyBag.h>
#include <Object/TypeLease.h>

namespace rocks {

class EffectDataReader;
struct EffectScriptCapture;

namespace detail {

// 효과 에셋의 Sparks 규칙 하나를 읽은 것이다(Docs/Design/Abilities 9.7절). 효과의 사본이 갖고,
// 만든 뒤에는 바뀌지 않는다.
struct EffectScriptSetup {
    // 에셋의 하위 객체에 적힌 것이다. 부르는 동안만 쓴다.
    struct Request {
        TypeId script;
        // 스크립트가 파생해야 하는 C++ 기반이다.
        TypeId base;
        const PropertyBag& values;
        // 조건이면 비었다.
        Span<const EffectScriptCapture> captures{};
    };

    struct Capture {
        explicit Capture(Allocator& allocator) noexcept : name(allocator), attribute(allocator) {
        }

        String name;
        // 수치가 든 묶음과 그 안의 이름이다. 스크립트에 AttributeRef로 준다.
        ClassRef<AttributeSet> set;
        String attribute;
        AttributeKey key{};
        EffectCaptureIndex index{};
    };

    explicit EffectScriptSetup(Allocator& allocator) noexcept
        : className(allocator), captures(allocator) {
    }

    // 에셋의 잘못은 reader에 모으고 성공을 돌려준다. 그때 돌려준 것은 쓰이지 않는다. 오류: 할당
    // 실패, 등록소를 읽는 오류.
    static Result<SharedPtr<const EffectScriptSetup>> Make(const EffectDataReader& reader,
                                                           const Request& request) noexcept;

    // 없으면 null이다. ASCII 대소문자를 가리지 않는다.
    const Capture* FindCapture(StringView name) const noexcept;

    TypeId script{};
    TypeId base{};
    // 로그에 쓴다.
    String className;
    PropertyBag values;
    Array<Capture> captures;

private:
    Result<void> ReadClass(const EffectDataReader& reader, const Request& request) noexcept;
    Result<void> ReadValues(const EffectDataReader& reader, const TypeLease& type,
                            const PropertyBag& source) noexcept;
    Result<void> ReadCapture(const EffectDataReader& reader,
                             const EffectScriptCapture& source) noexcept;
};

} // namespace detail
} // namespace rocks
