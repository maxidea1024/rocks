#pragma once

#include <AssetDatabase/PluginSetList.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 플러그인의 쿠킹 처리기를 제품 묶음에 더하는 길이다(Docs/Design/BuildTargets 3.13절).
namespace rocks {

class CookProcessorTable;
class ModuleLoader;
struct ProductCookProcessors;

// 플러그인 하나의 쿠킹 처리기 묶음이다. 제품 묶음(ProductCookProcessors)마다 하나를 만들어 제품
// 묶음이 갖는다 — 한 프로세스가 쿠킹을 여러 번 열어도(에디터의 소스 쿠킹) 처리기의 상태가 섞이지
// 않는다. 처리기는 이 객체의 멤버로 둔다.
//
// 사용 예:
//   class FoliageCookProcessors final : public PluginCookProcessorSet {
//   public:
//       Result<void> Register(ProductCookProcessors& product,
//                             CookProcessorTable& table) noexcept override {
//           if (auto added = product.level.AddComponentDataCooker(
//                   GeneratedType<FoliageComponent>::Id(), foliage_);
//               !added) {
//               return added;
//           }
//
//           return RegisterFoliageTypeCookProcessor(&type_, table);
//       }
//
//   private:
//       FoliageComponentDataCooker foliage_;
//       FoliageTypeCookProcessor type_;
//   };
class ROCKS_PRODUCTCOOKPROCESSORS_API PluginCookProcessorSet {
public:
    PluginCookProcessorSet() noexcept = default;
    PluginCookProcessorSet(const PluginCookProcessorSet&) = delete;
    PluginCookProcessorSet& operator=(const PluginCookProcessorSet&) = delete;
    virtual ~PluginCookProcessorSet();

    // 처리기를 등록한다. 제품 처리기가 모두 등록된 뒤에 한 번 불린다. product의 처리기(레벨 행
    // 쿠커, 물리 설정)와 배치·설정을 쓸 수 있다. 실패하면 쿠킹이 시작하지 않는다.
    virtual Result<void> Register(ProductCookProcessors& product,
                                  CookProcessorTable& table) noexcept = 0;

    // 기억한 TypeLease를 놓는다. 명령이 끝날 때 TypeRegistry가 없어지기 전에 불린다(묶음이 더
    // 오래 산다). 놓을 것이 없으면 재정의하지 않는다.
    virtual void ReleaseTypes() noexcept;
};

// 묶음 하나를 allocator로 만드는 함수다.
using PluginCookProcessorFactory =
    Result<UniquePtr<PluginCookProcessorSet>> (*)(void* state, Allocator& allocator) noexcept;

// 적재된 플러그인 모듈의 쿠킹 처리기 묶음 목록이다(Docs/Design/BuildTargets 3.13절).
// ProductCookProcessors 모듈이 호스트 서비스로 올리고, 플러그인의 Developer 모듈이 Startup에서 Add,
// Shutdown에서 Remove한다. 그 모듈은 loadingPhase가 Default여야 한다(쿠킹을 여는 쪽보다 먼저
// 시작해야 한다). 로더 스레드에서만 쓴다.
//
// 사용 예(플러그인 모듈):
//   Result<UniquePtr<PluginCookProcessorSet>> MakeFoliageCook(void*, Allocator& allocator) noexcept
//   {
//       auto made = UniquePtr<FoliageCookProcessors>::TryMake(allocator);
//       if (!made) {
//           return Result<UniquePtr<PluginCookProcessorSet>>::Failure(made.Error());
//       }
//
//       return Result<UniquePtr<PluginCookProcessorSet>>::Success(Move(made.Value()));
//   }
//   ...
//   registry_ = context.Services().Find<PluginCookProcessorRegistry>();
//   return registry_->Add("Foliage", &MakeFoliageCook, nullptr);
class ROCKS_PRODUCTCOOKPROCESSORS_API PluginCookProcessorRegistry final {
public:
    // allocator는 목록 저장소용이며 이 객체보다 오래 산다.
    explicit PluginCookProcessorRegistry(Allocator& allocator) noexcept;

    PluginCookProcessorRegistry(const PluginCookProcessorRegistry&) = delete;
    PluginCookProcessorRegistry& operator=(const PluginCookProcessorRegistry&) = delete;

    // name(사람이 읽는 묶음 이름 — 로그)으로 묶음을 더한다. name의 글자와 state는 Remove할 때까지
    // 산다. 오류: 빈 이름·null 함수 InvalidArgument, 같은 이름 AlreadyExists, 할당 실패(목록은
    // 그대로다).
    Result<void> Add(StringView name, PluginCookProcessorFactory make, void* state) noexcept;

    // name 묶음을 뺀다. 없으면 거짓이다. 이미 만든 묶음은 제품 묶음이 계속 갖는다.
    bool Remove(StringView name) noexcept;

    // 더한 순서로 묶음을 만들어 product에 두고 table에 등록한다. 처음 실패한 묶음의 이름을 Error로
    // 남기고 그 오류로 멈춘다. 처리기가 빠진 채 쿠킹하면 결과가 조용히 틀리므로 호스트는 쿠킹을
    // 시작하지 않고 table과 product를 버린다.
    Result<void> RegisterAll(ProductCookProcessors& product,
                             CookProcessorTable& table) const noexcept;

    // 더한 묶음 수다.
    usize Count() const noexcept {
        return sets_.Count();
    }

private:
    PluginSetList<PluginCookProcessorFactory> sets_;
};

// modules의 서비스에서 PluginCookProcessorRegistry를 찾아 RegisterAll을 부른다. 서비스가
// 없으면(플러그인이 없는 호스트) 할 일 없이 성공이다. RegisterProductCookProcessors가 성공한 다음에
// 부른다. 오류는 RegisterAll과 같다.
ROCKS_PRODUCTCOOKPROCESSORS_API Result<void>
RegisterPluginCookProcessors(ModuleLoader& modules, ProductCookProcessors& product,
                             CookProcessorTable& table) noexcept;

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::PluginCookProcessorRegistry, ROCKS_PRODUCTCOOKPROCESSORS_API)
