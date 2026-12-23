#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class AssetImporterRegistration;
class AssetImporterTable;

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
//       return registry_ != nullptr ? registry_->Add("glTF", &RegisterGltfImporters, &importers_)
//                                   : Result<void>::Failure(ErrorCode::NotFound);
//   }
//   void Shutdown() noexcept override { registry_->Remove("glTF"); }
class ROCKS_ASSETDATABASE_API AssetImporterSetRegistry final {
public:
    // allocator는 목록 저장소용이며 이 객체보다 오래 산다.
    explicit AssetImporterSetRegistry(Allocator& allocator) noexcept;

    AssetImporterSetRegistry(const AssetImporterSetRegistry&) = delete;
    AssetImporterSetRegistry& operator=(const AssetImporterSetRegistry&) = delete;

    // name(사람이 읽는 묶음 이름 — 로그)으로 묶음을 더한다. name의 글자와 state는 Remove할 때까지
    // 살아야 하고, 그 묶음을 등록한 표보다 오래 산다. 오류: 빈 이름·null 함수 InvalidArgument, 같은
    // 이름 AlreadyExists, 할당 실패(목록은 그대로다).
    Result<void> Add(StringView name, AssetImporterSetFunction registerSet, void* state) noexcept;

    // name 묶음을 뺀다. 없으면 거짓이다. 이미 표에 등록한 임포터는 그대로다.
    bool Remove(StringView name) noexcept;

    // 더한 순서로 모든 묶음을 table에 등록하고 토큰을 tokens에 붙인다. 한 묶음이 실패하면 그 묶음의
    // 임포터는 하나도 남기지 않고, 이름을 Error로 남긴 뒤 다음 묶음으로 간다. 처음 실패한 오류를
    // 돌려준다(나머지 묶음은 등록돼 있다).
    Result<void> RegisterAll(AssetImporterTable& table,
                             Array<AssetImporterRegistration>& tokens) const noexcept;

    // 더한 묶음 수다.
    usize Count() const noexcept {
        return sets_.Size();
    }

private:
    struct Entry {
        StringView name;
        AssetImporterSetFunction registerSet = nullptr;
        void* state = nullptr;
    };

    Array<Entry> sets_;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::AssetImporterSetRegistry, ROCKS_ASSETDATABASE_API)
