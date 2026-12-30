#pragma once

#include <Ai/Blackboard/BlackboardTypes.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class BlackboardComponent;
class World;

// EQS item 형식 서술자다(UE UEnvQueryItemType의 CDO — Docs/Design/AiRuntime 11.4절, AID65). item
// 값은 ValueSize byte의 trivially copyable 값으로 질의 raw 자료에 놓이고, 형식이 그 값을 읽는다.
// 형식은 정적 단일 객체(Get())이고 Parent 사슬이 UE 클래스 계층이다. 리플렉션하지 않으며 에셋은
// 형식을 가리키지 않는다(생성기가 정한다).
//
// 사용 예:
//   const EnvQueryItemType& type = *result.itemType;
//   if (type.IsChildOf(EnvQueryItemTypeVectorBase::Get())) { ... }
//
// 스레드: 불변이라 어느 스레드에서도 읽을 수 있다. 값 읽기 함수는 World의 게임 스레드에서 부른다.
class ROCKS_AI_API EnvQueryItemType {
public:
    EnvQueryItemType(const EnvQueryItemType&) = delete;
    EnvQueryItemType& operator=(const EnvQueryItemType&) = delete;

    virtual ~EnvQueryItemType() = default;

    // 계층 뿌리 표지다(UE UEnvQueryItemType — 모든 item 형식을 받는 시험의 ValidItemType).
    static const EnvQueryItemType& Get() noexcept;

    // 계층의 부모다(뿌리는 null).
    const EnvQueryItemType* Parent() const noexcept {
        return parent_;
    }

    // 이 형식이 other이거나 other의 파생인지다(UE IsChildOf).
    bool IsChildOf(const EnvQueryItemType& other) const noexcept;

    // item 값 하나의 byte 수다(UE ValueSize — 추상 형식은 0).
    uint16 ValueSize() const noexcept {
        return valueSize_;
    }

    // 짧은 형식 이름이다(로그·설명 — UE GetShortTypeName).
    StringView Name() const noexcept {
        return name_;
    }

    // raw 값의 설명을 out 끝에 붙인다(UE GetDescription — 기본 "item"). 오류: 할당 실패.
    virtual Result<void> AppendDescription(World& world, const uint8* raw,
                                           String& out) const noexcept;

    // raw 값을 blackboard key에 쓴다(UE StoreInBlackboard — 기본은 쓰지 않음). key 종류가 형식과
    // 맞으면 쓰고 참이다. 쓰기 오류(할당)는 Error 로그 뒤 거짓이다.
    virtual bool StoreInBlackboard(World& world, BlackboardComponent& blackboard, BlackboardKey key,
                                   const uint8* raw) const noexcept;

protected:
    constexpr EnvQueryItemType(StringView name, uint16 valueSize,
                               const EnvQueryItemType* parent) noexcept
        : name_(name), valueSize_(valueSize), parent_(parent) {
    }

private:
    StringView name_;
    uint16 valueSize_ = 0;
    const EnvQueryItemType* parent_ = nullptr;
};

} // namespace rocks
