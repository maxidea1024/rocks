#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <MaterialCook/MaterialCookRunBinding.h>
#include <ProductCookProcessors/ProductCookProcessors.h>

// 명령 실행 파일의 쿠킹 처리기 묶음이다(Docs/Design/RocksStrata 39장 STD212): 공용 제품 처리기
// 묶음(ProductCookProcessors)과, 쿠킹 산출물 단계(셰이더 라이브러리)가 쓰는 프로세스 전역 머티리얼
// 셰이더 묶음 원천 연결(MaterialSystem 12.8절 MS3d4)이다.
//
// 사용 예(CommandletHost):
//   CommandletCookProcessors cook(allocator);
//   assetContext.cookProcessors = {&RegisterCommandletCookProcessors, &cook,
//                                  &PrepareCommandletCookProcessors, &ReleaseCommandletCookTypes};
namespace rocks {

class ModuleLoader;

namespace commandlet_host {
struct EditSession;
} // namespace commandlet_host

// 명령 동안 산다. 전역 원천 연결은 처음 등록이 만들고 묶음이 파괴될 때 뗀다.
struct CommandletCookProcessors {
    // 배치는 세션을 연 뒤 PrepareCommandletCookProcessors가 넣는다.
    explicit CommandletCookProcessors(Allocator& allocator) noexcept
        : processors(allocator, nullptr) {
    }

    ProductCookProcessors processors;
    // 플러그인 처리기의 등록부를 찾을 로더다(PrepareCommandletCookProcessors가 넣는다 —
    // Docs/Design/ BuildTargets 3.13절).
    ModuleLoader* modules = nullptr;
    UniquePtr<MaterialCookRunBinding> binding;
};

// state(CommandletCookProcessors*)의 처리기가 session의 프로젝트에서 태그 원본을 찾게 한다
// (Docs/Design/Abilities 3.6절). 등록 앞에 부른다. session은 등록이 끝날 때까지 산다. 오류: null
// state InvalidArgument.
Result<void> PrepareCommandletCookProcessors(void* state,
                                             const commandlet_host::EditSession& session) noexcept;

// state(CommandletCookProcessors*)의 제품 처리기와 플러그인 처리기를 table에 등록하고, 아직 없으면
// 실행 안 표·다시 만들기 hook을 전역 원천에 건다. 오류: null state InvalidArgument,
// RegisterProductCookProcessors와 RegisterPluginCookProcessors의 오류, 연결 할당 실패, 원천이 다른
// 명령에 걸려 있음 Busy(처리기 등록 뒤에 판정한다 — 실패한 명령의 표는 버려진다).
Result<void> RegisterCommandletCookProcessors(void* state, CookProcessorTable& table) noexcept;

// 처리기가 기억한 타입 lease를 놓는다(AssetCookProcessorSetup::releaseTypes — 묶음이 명령의
// TypeRegistry보다 오래 산다).
void ReleaseCommandletCookTypes(void* state) noexcept;

} // namespace rocks
