#pragma once

#include <AssetDatabase/PluginTypeOwners.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class ModuleLoader;
class ProjectPluginSet;

} // namespace rocks

namespace rocks::editor {

class EditorNotifications;

// 빠진 타입이 있는 플러그인 하나다. owner는 그 플러그인에서 처음 만난 타입이다.
struct MissingPlugin {
    PluginTypeOwner owner;
    uint32 types = 0;
};

// 연 레벨에서 뺀 타입이 어느 플러그인의 것인지 찾아 알린다(Docs/Design/BuildTargets 3.15절
// BD63·BD64). 플러그인마다 알림 하나를 띄우고 같은 내용을 로그에 남긴다. 주인을 찾지 못한 타입은
// 레벨 열기가 번호로 남긴 로그가 전부다.
//
// 사용 예(셸 레벨 재료):
//   ShellMissingPlugins missing(allocator, plugins, modules, notifications);
//   missing.ReportLevel("Forest", session.SkippedTypes());
//
// 수명: plugins·modules·notifications보다 먼저 사라진다. UI 스레드 전용이다.
class ShellMissingPlugins final {
public:
    ShellMissingPlugins(Allocator& allocator, const ProjectPluginSet& plugins,
                        const ModuleLoader& modules, EditorNotifications& notifications) noexcept;
    ShellMissingPlugins(const ShellMissingPlugins&) = delete;
    ShellMissingPlugins& operator=(const ShellMissingPlugins&) = delete;

    // level(짧은 이름)을 열며 뺀 types의 플러그인을 알린다. types가 비면 할 일이 없다. 플러그인의
    // 타입은 처음 필요할 때 한 번 읽는다. 할당에 실패하면 Warning을 남기고 알리지 않는다.
    void ReportLevel(StringView level, Span<const TypeId> types) noexcept;

    // types를 플러그인과 상태로 묶어 found를 바꾼다(처음 만난 순서). 주인이 없는 타입은 들지
    // 않는다. 문자열은 이 객체가 갖는다. 오류: 할당 실패.
    Result<void> Collect(Span<const TypeId> types, Array<MissingPlugin>& found) noexcept;

    // plugin이 빠진 level의 알림 글이다.
    Text LevelText(StringView level, const MissingPlugin& plugin) const noexcept;

private:
    Allocator& allocator_;
    const ProjectPluginSet& plugins_;
    const ModuleLoader& modules_;
    EditorNotifications& notifications_;
    PluginTypeOwners owners_;
    bool read_ = false;
};

} // namespace rocks::editor
