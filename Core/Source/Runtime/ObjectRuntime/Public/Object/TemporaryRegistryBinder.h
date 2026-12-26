#pragma once

#include <Core/Result.h>
#include <Meta/TypeSchema.h>

// 임시 ObjectRegistry에 스크립트 runtime을 묶는 자리다(Docs/Design/ScriptRuntime/54-EI11.ko.md
// 54.3절). 쿠킹·복제·prefab 펼치기는 본문을 잠깐 쓰고 버리는 Registry에 푼다. Sparks 클래스처럼
// 값이 객체 밖에 있는 타입은 그 Registry에 runtime이 묶여 있어야 만들 수 있다(아니면
// WrongContext). 그 타입을 TypeRegistry에 등록하는 쪽이 binder도 같은 TypeRegistry에 건다. 그래서
// 임시 Registry를 만드는 쪽은 스크립트를 몰라도 되고, 어느 프로그램의 binder인지 고를 일도 없다.
namespace rocks {

class ObjectRegistry;
class TypeRegistry;

// 임시 Registry 하나를 묶고 푼다. 거는 쪽(스크립트)이 구현한다. 임시 Registry를 만드는 쪽은 직접
// 부르지 않고 `WorldBodyRegistryBinding`(WorldBody 모듈)을 쓴다.
//
// 계약: 임시 Registry를 만든 직후, 객체를 만들기 전에 Bind한다. Registry의 Shutdown이 성공한 뒤,
// 소멸하기 전에 Release한다. Bind가 실패하거나 Shutdown이 실패하면 Release하지 않는다. 묶인 동안
// 다른 임시 Registry를 만들어 함께 묶어도 된다(레벨 쿠킹 안의 prefab 펼치기). 접근 범위
// (ObjectAccessScope)는 구현이 스스로 연다. 만든 스레드 전용이다.
//
// 사용 예(거는 쪽):
//   class ProgramBinder final : public TemporaryRegistryBinder { ... };
//   ProgramBinder binder(program);
//   if (auto set = types.SetTemporaryRegistryBinder(&binder); !set) { return set; }
//   ...
//   (void)types.SetTemporaryRegistryBinder(nullptr);   // binder보다 먼저
class TemporaryRegistryBinder {
public:
    virtual ~TemporaryRegistryBinder() = default;

    // registry에 runtime을 묶는다. 묶을 프로그램이 없으면 묶지 않고 성공한다(원인은 구현이
    // 알린다 — 그 타입의 객체를 만들 때 실패한다). 오류는 그 작업의 실패다.
    virtual Result<void> Bind(ObjectRegistry& registry) const noexcept = 0;

    // Bind가 성공한 registry를 푼다.
    virtual void Release(ObjectRegistry& registry) const noexcept = 0;
};

// type의 객체를 임시 Registry에 만들려면 먼저 묶어야 하는지다. 값이 객체 밖에 있는 타입이면
// 참이다. 등록되지 않은 타입도 참이다(binder가 묶으면서 등록할 수 있다). 본문의 타입 표를 훑어,
// Sparks 클래스가 없는 본문은 묶지 않는 데 쓴다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   for (const WorldBodyType& row : graph.types) {
//       needed = needed || NeedsTemporaryRegistryBinder(types, row.type);
//   }
ROCKS_OBJECTRUNTIME_API bool NeedsTemporaryRegistryBinder(TypeRegistry& types,
                                                          TypeId type) noexcept;

} // namespace rocks
