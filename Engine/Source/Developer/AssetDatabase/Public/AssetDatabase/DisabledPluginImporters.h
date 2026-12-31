#pragma once

#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class TypeRegistry;

// 프로젝트가 끈 플러그인의 임포터 하나다. 문자열은 DisabledPluginImporters가 사라질 때까지
// 유효하다.
struct DisabledPluginImporter {
    // 임포터 이름이다(`--importer=`의 이름).
    StringView importer;
    // 플러그인 이름(기술자 파일 이름)과 사용자에게 보일 이름(friendlyName, 비었으면 plugin)이다.
    StringView plugin;
    StringView pluginTitle;
};

// 프로젝트가 끈 플러그인의 임포터 목록이다(Docs/Design/BuildTargets 3.15절 BD68). 명령 도구는 끈
// 플러그인의 모듈도 시작하므로 임포터를 안다. 가져오기에는 쓰지 않고, 임포터를 찾지 못했을 때 어느
// 플러그인을 켜야 하는지 알리는 데만 쓴다. AssetImporterSetRegistry::RegisterEnabled가 채운다.
//
// 플러그인마다 테이블을 따로 갖는다. 한 테이블에는 같은 확장자의 임포터를 둘 둘 수 없는데, 끈
// 플러그인끼리는 확장자가 겹쳐도 된다.
//
// 사용 예:
//   if (const auto disabled = session.disabledImporters.FindByExtension("glb")) {
//       report("turn on {}", disabled->pluginTitle);
//   }
//
// 수명: types와 등록부의 묶음보다 먼저 사라진다. 스레드: 한 스레드에서 쓴다.
class ROCKS_ASSETDATABASE_API DisabledPluginImporters final {
public:
    DisabledPluginImporters(Allocator& allocator, TypeRegistry& types) noexcept;
    ~DisabledPluginImporters() noexcept;

    DisabledPluginImporters(const DisabledPluginImporters&) = delete;
    DisabledPluginImporters& operator=(const DisabledPluginImporters&) = delete;

    // plugin(이름)·title(보일 이름, 비면 plugin)의 임포터 묶음을 더한다. 두 이름은 복사한다. 오류:
    // 할당 실패, 묶음 등록의 오류(그 묶음은 더하지 않는다).
    Result<void> Add(StringView plugin, StringView title, AssetImporterSetFunction registerSet,
                     void* state) noexcept;

    // 번호, 이름(대소문자 무시), 기본 확장자(점 없음, 대소문자 무시)로 찾는다. 여럿이면 먼저 더한
    // 것이고 없으면 빈 값이다.
    Optional<DisabledPluginImporter> FindById(Guid id) const noexcept;
    Optional<DisabledPluginImporter> FindByName(StringView name) const noexcept;
    Optional<DisabledPluginImporter> FindByExtension(StringView extension) const noexcept;

    // 더한 묶음 수다.
    usize Count() const noexcept {
        return sets_.Size();
    }

private:
    struct Set;

    template <class Find>
    Optional<DisabledPluginImporter> FindIn(const Find& find) const noexcept;

    Allocator* allocator_;
    TypeRegistry* types_;
    Array<UniquePtr<Set>> sets_;
};

} // namespace rocks
