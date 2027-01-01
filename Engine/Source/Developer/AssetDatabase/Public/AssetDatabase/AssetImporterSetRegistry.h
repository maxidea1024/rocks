#pragma once

#include <AssetDatabase/PluginSetList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class AssetImporterRegistration;
class AssetImporterTable;
class DisabledPluginImporters;
class ProjectPluginSet;

// 임포터 묶음 하나를 table에 등록하고 토큰을 tokens에 붙이는 함수다(RegisterGltfImporters 등).
using AssetImporterSetFunction = Result<void> (*)(
    void* state, AssetImporterTable& table, Array<AssetImporterRegistration>& tokens) noexcept;

// 적재된 플러그인 모듈의 임포터 묶음 목록이다(Docs/Design/MeshEditor 10.12절 2 — UE Interchange
// 모듈이 시작 때 번역기를 관리자에 올리는 것과 같다). AssetDatabase 모듈 Startup이 만들어 호스트
// 서비스로 올린다. 플러그인 모듈이 Startup에서 Add하고 Shutdown에서 Remove한다. 편집기 셸은 세션의
// 임포터 표를 만들 때 RegisterAll을 부른다. 호스트가 플러그인을 링크하지 않아도 되고, 끈 플러그인의
// 임포터는 나타나지 않는다. 로더 스레드에서만 쓴다.
//
// 사용 예(플러그인 모듈):
//   Result<void> Startup(ModuleStartContext& context) noexcept override {
//       registry_ = context.Services().Find<AssetImporterSetRegistry>();
//       return registry_ != nullptr
//                  ? registry_->Add("GltfImporter", &RegisterGltfImporters, &importers_)
//                  : Result<void>::Failure(ErrorCode::NotFound);
//   }
//   void Shutdown() noexcept override { registry_->Remove("GltfImporter"); }
class ROCKS_ASSETDATABASE_API AssetImporterSetRegistry final {
public:
    // allocator는 목록 저장소용이며 이 객체보다 오래 산다.
    explicit AssetImporterSetRegistry(Allocator& allocator) noexcept;

    AssetImporterSetRegistry(const AssetImporterSetRegistry&) = delete;
    AssetImporterSetRegistry& operator=(const AssetImporterSetRegistry&) = delete;

    // name으로 묶음을 더한다. name은 올리는 모듈의 이름이다 — 어느 플러그인의 묶음인지 이 이름으로
    // 찾는다(RegisterEnabled). name의 글자와 state는 Remove할 때까지 살아야 하고, 그 묶음을 등록한
    // 표보다 오래 산다. 오류: 빈 이름·null 함수 InvalidArgument, 같은 이름 AlreadyExists, 할당
    // 실패(목록은 그대로다).
    Result<void> Add(StringView name, AssetImporterSetFunction registerSet, void* state) noexcept;

    // name 묶음을 뺀다. 없으면 거짓이다. 이미 표에 등록한 임포터는 그대로다.
    bool Remove(StringView name) noexcept;

    // 더한 순서로 모든 묶음을 table에 등록하고 토큰을 tokens에 붙인다. 한 묶음이 실패하면 그 묶음의
    // 임포터는 하나도 남기지 않고, 이름을 Error로 남긴 뒤 다음 묶음으로 간다. 처음 실패한 오류를
    // 돌려준다(나머지 묶음은 등록돼 있다).
    Result<void> RegisterAll(AssetImporterTable& table,
                             Array<AssetImporterRegistration>& tokens) const noexcept;

    // plugins(Load와 Resolve를 마친 것)가 켠 플러그인의 묶음은 RegisterAll처럼 table에 등록하고, 끈
    // 플러그인의 묶음은 disabled에 더한다(Docs/Design/BuildTargets 3.15절 BD68 — 끈 플러그인의
    // 모듈도 시작하는 명령 도구가 쓴다). 어느 플러그인의 것도 아닌 묶음은 table에 등록한다.
    // disabled에 더하지 못한 묶음은 Warning으로 남긴다(알림을 돕는 정보다). 오류: table 등록의 처음
    // 오류, 할당 실패.
    //
    // 사용 예:
    //   auto registered = sets->RegisterEnabled(plugins, table, tokens, disabled);
    Result<void> RegisterEnabled(const ProjectPluginSet& plugins, AssetImporterTable& table,
                                 Array<AssetImporterRegistration>& tokens,
                                 DisabledPluginImporters& disabled) const noexcept;

    // 더한 묶음 수다.
    usize Count() const noexcept {
        return sets_.Count();
    }

private:
    PluginSetList<AssetImporterSetFunction> sets_;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::AssetImporterSetRegistry, ROCKS_ASSETDATABASE_API)
