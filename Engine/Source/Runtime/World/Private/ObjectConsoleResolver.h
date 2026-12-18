#pragma once

#include <Object/ObjectAccessContext.h>
#include <ReflectionText/TextReference.h>

namespace rocks {

class ObjectRegistry;

// 객체 콘솔의 참조 값 텍스트 resolver다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.5절 —
// obj.get·obj.set). 강한·weak 참조는 출력이 `#<slot>:<generation>`이고 입력은 객체 지정 세
// 형식(cheat_console::FindConsoleObject)을 받는다(같은 Registry, expected 타입이면 그 파생만).
// 소프트 참조는 `<AssetId>` 또는 `<AssetId>:<객체 경로>`다(로드하지 않는다).
//
// 사용 예:
//   ObjectConsoleResolver resolver(registry, access);
//   options.resolver = &resolver;
//
// 수명: registry를 빌린다(codec 호출 동안 살아 있어야 한다). 스레드: access의 스레드 전용이다.
class ObjectConsoleResolver final : public reflection_text::TextReferenceResolver {
public:
    ObjectConsoleResolver(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : registry_(registry), access_(access) {
    }

    ObjectConsoleResolver(const ObjectConsoleResolver&) = delete;
    ObjectConsoleResolver& operator=(const ObjectConsoleResolver&) = delete;

    // 오류: 없는 객체 NotFound, 기대 타입의 파생이 아니면 TypeMismatch, 소프트 형식 오류
    // InvalidArgument, 할당 실패.
    Result<void> Resolve(StringView text, TypeId expected, reflection_text::TextReferenceKind kind,
                         FieldValue& out) noexcept override;

    // 오류: 할당 실패.
    Result<void> Format(reflection_text::TextReferenceKind kind, const FieldValue& value,
                        StringBuilderBase& out) noexcept override;

private:
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
};

} // namespace rocks
