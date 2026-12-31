#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class ModuleLoader;
class ProjectPluginSet;

// 등록되지 않은 타입의 주인 플러그인이 지금 어떤 상태인지다.
enum class PluginTypeState : uint8 {
    // 프로젝트가 켜지 않았다. 켜고 에디터를 다시 시작하면 된다.
    Disabled,
    // 켰지만 이 실행 파일에 그 모듈이 없다.
    NotInBuild,
    // 플러그인이 그 타입을 없앴다(켜도 돌아오지 않는다).
    Retired,
    // 켰고 모듈도 있다. 타입이 등록되지 않았다면 모듈이 시작하지 못한 것이다.
    Available,
};

// 타입의 주인이다. 문자열은 PluginTypeOwners가 다시 읽거나 사라질 때까지 유효하다.
struct PluginTypeOwner {
    // 플러그인 이름(기술자 파일 이름)이다. 같은 플러그인의 타입을 묶을 때 쓴다.
    StringView plugin;
    // 사용자에게 보일 플러그인 이름이다(기술자의 friendlyName, 비었으면 plugin).
    StringView pluginTitle;
    // 띄어 쓴 타입 이름이다("Texture Graph").
    StringView typeName;
    PluginTypeState state = PluginTypeState::Available;
};

// 타입 번호로 그 타입을 가진 플러그인을 찾는다(Docs/Design/BuildTargets 3.15절 BD63). 끈 플러그인의
// 타입은 등록되지 않아 이름도 알 수 없으므로, 플러그인마다 모듈의
// `Source/<모듈>/<모듈>.rocksids.json`을 읽는다. 켜졌는지는 프로젝트 기술자로 정한다.
//
// 언제 쓰나: TypeRegistry가 모르는 타입을 만나 사용자에게 알릴 때. 파일을 읽으므로 모르는 타입을
// 처음 만났을 때 한 번 Read한다.
//
// 사용 예:
//   PluginTypeOwners owners(allocator);
//   if (auto read = owners.Read(plugins, modules); !read) { return read; }
//   if (const Optional<PluginTypeOwner> owner = owners.Find(type)) {
//       Log::Warning(LogMyHost, "{Type} comes from the {Plugin} plugin", owner->typeName,
//                    owner->pluginTitle);
//   }
//
// 스레드: 한 스레드에서 쓴다.
class ROCKS_ASSETDATABASE_API PluginTypeOwners final {
public:
    explicit PluginTypeOwners(Allocator& allocator) noexcept;
    PluginTypeOwners(const PluginTypeOwners&) = delete;
    PluginTypeOwners& operator=(const PluginTypeOwners&) = delete;

    // plugins(Load와 Resolve를 마친 것)가 찾은 모든 플러그인의 타입을 읽어 다시 채운다. modules는
    // 이 실행 파일에 모듈이 있는지 본다. 파일이 없는 모듈은 넘어가고(리플렉션이 없다), 읽지
    // 못하거나 깨진 파일은 Warning을 남기고 넘어간다. 오류: 할당 실패(그때 비어 있다).
    Result<void> Read(const ProjectPluginSet& plugins, const ModuleLoader& modules) noexcept;

    // type의 주인이다. 어느 플러그인의 것도 아니면 빈 값이다.
    Optional<PluginTypeOwner> Find(const TypeId& type) const noexcept;

    // 읽은 타입 수다(지운 타입 포함).
    usize Count() const noexcept {
        return types_.Size();
    }

private:
    struct Plugin {
        String name;
        String title;
        bool enabled = false;
    };

    struct Type {
        TypeId id{};
        String name;
        uint32 plugin = 0;
        bool retired = false;
        bool isLinked = false;
    };

    Result<void> ReadPlugins(const ProjectPluginSet& plugins, const ModuleLoader& modules) noexcept;
    Result<void> ReadModule(StringView path, uint32 plugin, bool isLinked) noexcept;

    Allocator* allocator_;
    Array<Plugin> plugins_;
    Array<Type> types_;
};

} // namespace rocks
