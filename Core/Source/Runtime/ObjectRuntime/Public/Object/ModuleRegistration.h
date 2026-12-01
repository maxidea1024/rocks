#pragma once

#include <Core/Containers/Array.h>
#include <Object/TypeRegistry.h>

namespace rocks {

// 모듈 단위 타입 등록의 기록이다. MetaCompiler가 모듈마다 내는 등록 함수 RegisterModuleTypes가 이
// 객체에 타입을 등록한다. 그 함수는 모듈 생성 헤더(<Module>/<Module>.module.generated.h)에 선언만
// 있고, 정의는 빌드가 그 모듈의 번역 단위로 한 번 컴파일하는 모듈 생성 소스에 있다(부르는 쪽은 그
// 모듈에 의존해 링크한다). 모듈 생성 헤더는 타입별 생성 헤더를 include하지 않으므로
// GeneratedType<T>를 쓰는 코드는 <Module/Type.generated.h>를 따로 include하고, 등록은 .cpp에서
// 한다(손으로 쓴 헤더는 모듈 생성 헤더를 include하지 않는다 —
// Docs/Design/ReflectionGeneratedSources.ko.md 8절).
// 의존 모듈의 타입을 먼저 등록하고, 같은 ID·같은 native 타입으로 이미 등록된 타입은 새로 등록하지
// 않고 그 타입의 lease를 붙잡는다. 그래서 여러 모듈이 같은 의존 모듈을 공유해도 한 번만 등록되고,
// 공유 타입을 먼저 등록한 쪽이 해제를 시도해도 그 타입을 쓰는 다른 기록이 남아 있으면 Busy로
// 멈춘다(쓰는 쪽이 타입을 잃지 않는다).
//
// 사용 예(.cpp):
//   #include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
//   ModuleRegistration registration(types, allocator);
//   auto registered = generated::ReflectionTestFixtures::RegisterModuleTypes(registration);
//   if (!registered) {
//       ...   // 실패하면 이 호출의 기록(등록·lease)은 이미 역순으로 되돌려졌다
//   }
//   ...
//   if (auto removed = registration.Unregister(); !removed) { ... }   // 남은 사용이 있으면 Busy
//
// 소멸자는 등록한 타입을 해제하지 않는다(Registry가 먼저 Shutdown될 수 있고, 해제가 Busy일 수 있다)
// — 호출자가 Unregister를 부른다. 붙잡은 lease는 소멸자에서도 놓는다. lease가 남아 있으면
// TypeRegistry::Shutdown은 Busy이므로 모든 기록을 Unregister한 뒤 Shutdown한다. TypeRegistry와
// allocator는 이 객체보다 오래 살아야 한다. 등록·해제는 TypeRegistry와 같은 생성 스레드에서만 한다.
// 복사·이동하지 않는다.
class ROCKS_OBJECTRUNTIME_API ModuleRegistration {
public:
    ModuleRegistration(TypeRegistry& registry, Allocator& allocator) noexcept;
    ModuleRegistration(const ModuleRegistration&) = delete;
    ModuleRegistration& operator=(const ModuleRegistration&) = delete;

    // 기록 수다. 이 객체가 등록한 타입, 이미 등록되어 있어 lease로 붙잡은 타입, 들어온 모듈을 모두
    // 센다. UnregisterFrom의 mark로 쓴다.
    usize Size() const noexcept;

    // 모듈 집계 함수(RegisterModuleTypes)가 처음에 부른다. key는 모듈마다 하나인 정적 객체의
    // 주소다. 이 객체에 같은 모듈이 이미 들어와 있으면 false(이미 등록됨 — 의존 그래프의 여러
    // 경로로 다시 불려도 모듈마다 한 번만 등록한다), 아니면 모듈 기록을 남기고 true다. 모듈 기록은
    // UnregisterFrom이 되돌린다. 실패는 OutOfMemory·InvalidArgument(key가 null)이며 기록은 호출
    // 전과 같다.
    Result<bool> EnterModule(const void* key) noexcept;

    // schema.id가 등록되어 있지 않으면 등록하고 true다. 같은 ID가 같은 native
    // 타입(ops.nativeType)으로 이미 등록되어 있으면 등록하지 않고 그 타입의 lease를 붙잡아 기록하고
    // false다. 같은 ID가 다른 native 타입이면 AlreadyExists. 그 밖의 실패는 할당(OutOfMemory)과
    // TypeRegistry::Register·Acquire의 오류(InvalidArgument 등)이며, 실패하면 기록과 Registry
    // 상태는 호출 전과 같다.
    Result<bool> RegisterIfAbsent(const TypeSchema& schema, RuntimeTypeOps ops) noexcept;

    // 리플렉션 enum에 대한 RegisterIfAbsent다(TypeRegistry::RegisterEnum·AcquireValueType). 같은
    // ID가 같은 native enum(ops.nativeType)으로 이미 등록되어 있으면 lease를 붙잡고 false, 다른
    // native 타입이면 AlreadyExists, 같은 ID의 클래스가 있으면 TypeMismatch다. 실패하면 기록과
    // Registry 상태는 호출 전과 같다. 집계 함수는 enum을 그 enum을 쓰는 클래스보다 먼저 등록한다.
    //
    // 사용 예(생성 집계 함수가 내는 형태):
    //   registration.RegisterEnumIfAbsent(GeneratedType<TextureGroup>::Schema(),
    //                                     RuntimeEnumOps{NativeTypeKey<TextureGroup>(), module});
    Result<bool> RegisterEnumIfAbsent(const EnumSchema& schema, RuntimeEnumOps ops) noexcept;

    // 리플렉션 struct에 대한 RegisterIfAbsent다(TypeRegistry::RegisterStruct·AcquireValueType).
    // 같은 ID가 같은 native struct(ops.nativeType)로 이미 등록되어 있으면 lease를 붙잡고 false,
    // 다른 native 타입이면 AlreadyExists, 같은 ID의 다른 종류(클래스·enum) 레코드가 있으면
    // TypeMismatch다. 그 밖의 실패는 할당(OutOfMemory)과 RegisterStruct의 오류(멤버 struct·enum
    // 미등록 NotFound 등)다. 실패하면 기록과 Registry 상태는 호출 전과 같다. 집계 함수는 enum 다음,
    // 클래스 전에 struct를 멤버 struct 먼저(의존 위상 순서) 등록한다.
    //
    // 사용 예(생성 집계 함수가 내는 형태):
    //   registration.RegisterStructIfAbsent(GeneratedType<BulkDataRef>::Schema(),
    //                                       GeneratedType<BulkDataRef>::Ops(module));
    Result<bool> RegisterStructIfAbsent(const TypeSchema& schema, RuntimeStructOps ops) noexcept;

    // 리플렉션 interface에 대한 RegisterIfAbsent다(TypeRegistry::RegisterInterface·AcquireValueType
    // — Docs/Design/InterfaceReflection.ko.md IR-D3). 같은 ID가 같은 native interface로 이미
    // 등록되어 있으면 lease를 붙잡고 false, 다른 native 타입이면 AlreadyExists, 같은 ID의 다른 종류
    // 레코드면 TypeMismatch다. 그 밖의 실패는 할당(OutOfMemory)과 RegisterInterface의 오류(base
    // interface 미등록 NotFound 등)다. 실패하면 기록과 Registry 상태는 호출 전과 같다. 집계 함수는
    // enum·struct 다음, 클래스 전에 interface를 base interface 먼저 등록한다.
    //
    // 사용 예(생성 집계 함수가 내는 형태):
    //   registration.RegisterInterfaceIfAbsent(GeneratedType<IDamageable>::Schema(),
    //                                          GeneratedType<IDamageable>::Ops(module));
    Result<bool> RegisterInterfaceIfAbsent(const TypeSchema& schema,
                                           RuntimeInterfaceOps ops) noexcept;

    // mark(Size()로 얻은 값) 이후의 기록을 역순으로 되돌린다: 붙잡은 lease는 놓고, 등록한 타입은
    // 해제한다. 해제가 실패하면(그 타입의 객체나 다른 기록의 lease가 남아 Busy 등) 거기서 멈추고
    // 아직 되돌리지 못한 기록을 보존한 채 오류를 돌려준다(다시 호출할 수 있다). mark가 Size()보다
    // 크면 InvalidArgument.
    Result<void> UnregisterFrom(usize mark) noexcept;

    Result<void> Unregister() noexcept {
        return UnregisterFrom(0);
    }

private:
    // module이 null이 아니면 들어온 모듈의 기록이다. 아니면 retained가 비어 있을 때 이 객체가
    // token으로 등록한 타입이고, retained가 있으면 이미 등록된 타입을 붙잡은 lease다.
    struct Record {
        const void* module = nullptr;
        TypeRegistrationToken token{};
        TypeLease retained;
    };

    Result<void> ReserveRecord() noexcept;
    // 예약한 자리에 이미 등록된 타입의 lease(native 키가 같아야 한다)를 기록한다.
    Result<bool> Retain(TypeLease existing, const void* nativeType) noexcept;
    // 예약한 자리에 이 객체가 등록한 타입의 token을 기록한다.
    Result<bool> Keep(TypeRegistrationToken token) noexcept;

    TypeRegistry* registry_;
    Array<Record> records_;
};

} // namespace rocks
