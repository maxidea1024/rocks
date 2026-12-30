#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <WorldBody/WorldBodyTypes.h>

// 본문을 푸는 임시 Registry의 스크립트 묶음이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절).
namespace rocks {

class ObjectRegistry;
class TemporaryRegistryBinder;
class TypeRegistry;

// 임시 Registry 하나를 그 TypeRegistry에 걸린 binder(TemporaryRegistryBinder)로 묶고 푼다. 레벨과
// prefab의 쿠킹·복제·펼치기가 함께 쓴다. binder가 걸려 있지 않으면 아무 일도 하지 않는다(그 본문의
// Sparks 클래스는 WrongContext로 실패한다).
//
// kind·use는 로그에 쓴다("Level", "cooking"). 문자열은 이 객체보다 오래 산다.
//
// 사용 예:
//   ObjectRegistry temporary(allocator, types, context, options);
//   WorldBodyRegistryBinding binding("Level", level.value, "cooking");
//   Result<void> done = binding.Bind(temporary);
//   if (done) { done = ...본문 작업...; }
//   const auto closed = temporary.Shutdown(temporary.OwnerAccess());
//   binding.Release(closed.IsOk());   // Bind 뒤 이 줄 앞에서 return하지 않는다
class ROCKS_WORLDBODY_API WorldBodyRegistryBinding final {
public:
    WorldBodyRegistryBinding(StringView kind, Guid asset, StringView use) noexcept
        : kind_(kind), asset_(asset), use_(use) {
    }

    // 에셋을 로그에 쓸 이름(경로 등)으로 받는다.
    WorldBodyRegistryBinding(StringView kind, StringView asset, StringView use) noexcept
        : kind_(kind), name_(asset), use_(use) {
    }

    // 묶인 채 소멸하면 Fatal이다(Release를 빠뜨렸다 — runtime이 사라진 Registry를 가리킨다).
    ~WorldBodyRegistryBinding();

    WorldBodyRegistryBinding(const WorldBodyRegistryBinding&) = delete;
    WorldBodyRegistryBinding& operator=(const WorldBodyRegistryBinding&) = delete;

    // registry를 묶는다. 오류: binder의 오류(Error 로그), 이미 묶었음 InvalidArgument. 실패하면
    // 묶이지 않는다(Release를 불러도 아무 일도 하지 않는다).
    Result<void> Bind(ObjectRegistry& registry) noexcept;

    // Shutdown이 성공했으면(shutDown) 푼다. 실패했으면(객체가 남았다) 풀지 않고 Error 로그를
    // 남긴다. 그때 runtime은 묶인 채 남는다. 묶지 않았으면 아무 일도 하지 않는다.
    void Release(bool shutDown) noexcept;

    bool IsBound() const noexcept {
        return registry_ != nullptr;
    }

private:
    StringView kind_;
    Guid asset_{};
    // 비면 asset_을 쓴다.
    StringView name_;
    StringView use_;
    const TemporaryRegistryBinder* binder_ = nullptr;
    ObjectRegistry* registry_ = nullptr;
};

// 본문 타입 표에 묶어야 만들 수 있는 타입이 있는지다(NeedsTemporaryRegistryBinder). 한 번에
// 많이 푸는 prefab 펼치기가, Sparks 클래스가 없는 본문을 묶지 않는 데 쓴다(묶을 때마다 프로그램
// 전체를 링크한다).
//
// 사용 예:
//   const bool scripted = WorldBodyNeedsBinding(types, archetypeGraph.types.View());
ROCKS_WORLDBODY_API bool WorldBodyNeedsBinding(TypeRegistry& types,
                                               Span<const WorldBodyType> rows) noexcept;

} // namespace rocks
