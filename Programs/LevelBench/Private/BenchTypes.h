#pragma once

#include <Core/Memory/Allocator.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/TypeRegistry.h>

namespace rocks::level_bench {

// 측정 하나가 쓰는 타입 레지스트리다. 모듈(의존 폐포 포함)의 리플렉션 타입은 모듈 로더가
// 등록한다(ModuleLoader 3.11절). 등록기는 레지스트리보다 먼저 뗀다.
//
// 사용 예:
//   BenchTypes types(memory, context.Modules());
//   if (!types.Open("LevelAssets")) { return 2; }
class BenchTypes final {
public:
    BenchTypes(Allocator& memory, ModuleLoader& modules) noexcept
        : modules_(modules), registry_(memory), registrations_(registry_, memory) {
    }

    ~BenchTypes() noexcept {
        if (attached_) {
            modules_.DetachTypeRegistrar(registrations_);
        }
    }

    BenchTypes(const BenchTypes&) = delete;
    BenchTypes& operator=(const BenchTypes&) = delete;

    // module을 적재하고 적재한 모듈의 타입을 등록한다. 한 번만 부른다.
    bool Open(StringView module) noexcept {
        if (!modules_.Load(module).IsOk()) {
            return false;
        }

        attached_ = modules_.AttachTypeRegistrar(registrations_).IsOk();
        return attached_;
    }

    TypeRegistry& Registry() noexcept {
        return registry_;
    }

private:
    ModuleLoader& modules_;
    TypeRegistry registry_;
    ModuleTypeRegistrations registrations_;
    bool attached_ = false;
};

} // namespace rocks::level_bench
