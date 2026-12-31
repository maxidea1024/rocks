#pragma once

#include <AssetDatabase/PluginSetList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class AssetTypeHookRegistration;
class AssetTypeHookTable;
class ModuleLoader;

// 에셋 타입 hook 묶음 하나를 table에 등록하고 토큰을 tokens에 붙이는
// 함수다(RegisterProductTypeHooks와 같은 꼴).
using AssetTypeHookSetFunction = Result<void> (*)(
    void* state, AssetTypeHookTable& table, Array<AssetTypeHookRegistration>& tokens) noexcept;

// 적재된 플러그인 모듈의 에셋 타입 hook 묶음 목록이다(Docs/Design/BuildTargets 3.13절). 색인 태그,
// 빌드 의존, 설정 정규화처럼 저장과 쿠킹이 부르는 hook을 플러그인의 에셋 타입에도 건다.
// AssetDatabase 모듈이 호스트 서비스로 올리고, 플러그인의 Developer 모듈이 Startup에서 Add,
// Shutdown에서 Remove한다. 에셋을 여는 호스트(셸, 에셋 명령, 에디터 소스)는 제품 hook 다음에
// RegisterPluginTypeHooks를 부른다. 로더 스레드에서만 쓴다.
//
// 사용 예(플러그인 모듈):
//   Result<void> Startup(ModuleStartContext& context) noexcept override {
//       registry_ = context.Services().Find<AssetTypeHookSetRegistry>();
//       return registry_ != nullptr ? registry_->Add("Foliage", &RegisterFoliageTypeHooks, nullptr)
//                                   : Result<void>::Failure(ErrorCode::NotFound);
//   }
//   void Shutdown() noexcept override { registry_->Remove("Foliage"); }
class ROCKS_ASSETDATABASE_API AssetTypeHookSetRegistry final {
public:
    // allocator는 목록 저장소용이며 이 객체보다 오래 산다.
    explicit AssetTypeHookSetRegistry(Allocator& allocator) noexcept;

    AssetTypeHookSetRegistry(const AssetTypeHookSetRegistry&) = delete;
    AssetTypeHookSetRegistry& operator=(const AssetTypeHookSetRegistry&) = delete;

    // name(사람이 읽는 묶음 이름 — 로그)으로 묶음을 더한다. name의 글자와 state는 Remove할 때까지
    // 살아야 하고, 그 묶음을 등록한 표보다 오래 산다. 오류: 빈 이름·null 함수 InvalidArgument, 같은
    // 이름 AlreadyExists, 할당 실패(목록은 그대로다).
    Result<void> Add(StringView name, AssetTypeHookSetFunction registerSet, void* state) noexcept;

    // name 묶음을 뺀다. 없으면 거짓이다. 이미 표에 등록한 hook은 그대로다.
    bool Remove(StringView name) noexcept;

    // 더한 순서로 모든 묶음을 table에 등록하고 토큰을 tokens에 붙인다. 한 묶음이 실패하면 그 묶음의
    // hook은 하나도 남기지 않고, 이름을 Error로 남긴 뒤 그 오류로 멈춘다(앞 묶음은 등록돼 있다).
    // hook이 빠진 채 저장하면 색인 태그와 의존이 틀리므로 호스트는 세션을 열지 않는다.
    Result<void> RegisterAll(AssetTypeHookTable& table,
                             Array<AssetTypeHookRegistration>& tokens) const noexcept;

    // 더한 묶음 수다.
    usize Count() const noexcept {
        return sets_.Count();
    }

private:
    PluginSetList<AssetTypeHookSetFunction> sets_;
};

// modules의 서비스에서 AssetTypeHookSetRegistry를 찾아 RegisterAll을 부른다. 서비스가
// 없으면(플러그인이 없는 호스트) 할 일 없이 성공이다. 오류는 RegisterAll과 같다.
//
// 사용 예:
//   if (auto registered = RegisterProductTypeHooks(nullptr, hooks, tokens); !registered) { ... }
//   if (auto registered = RegisterPluginTypeHooks(modules, hooks, tokens); !registered) { ... }
ROCKS_ASSETDATABASE_API Result<void>
RegisterPluginTypeHooks(ModuleLoader& modules, AssetTypeHookTable& table,
                        Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::AssetTypeHookSetRegistry, ROCKS_ASSETDATABASE_API)
