#pragma once

#include <AssetDatabase/PluginMountDesc.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class ProjectLayout;

// 프로젝트가 켠 플러그인 가운데 `Content` 폴더가 있는 것을 마운트 목록으로
// 모은다(Docs/Design/AssetSystem 4.8절 1). 해석은 ProjectPluginModules와 같다(Editor 타깃·호스트
// 플랫폼·이 빌드의 구성). 프로젝트를 여는 도구는 `ProjectLayout::Initialize` → `Collect` →
// `ProjectLayout::SetPlugins` 순서로 부른다. 한 번에 하려면 MountProjectPlugins를 쓴다.
//
// 사용 예:
//   ProjectPluginMounts plugins(allocator);
//   if (auto collected = plugins.Collect(layout); !collected) { report(plugins.ErrorText()); }
//   (void)layout.SetPlugins(plugins.Mounts());
//
// 스레드: 한 스레드에서 쓴다.
class ROCKS_ASSETDATABASE_API ProjectPluginMounts {
public:
    explicit ProjectPluginMounts(Allocator& allocator) noexcept;
    ProjectPluginMounts(const ProjectPluginMounts&) = delete;
    ProjectPluginMounts& operator=(const ProjectPluginMounts&) = delete;

    // layout(Initialize한 프로젝트 배치)의 기술자와 플러그인 폴더를 읽어 다시 채운다. 엔진 전용
    // 배치는 빈 목록이다(엔진 플러그인도 프로젝트가 켜야 있다). 오류: 프로젝트 기술자 없음
    // NotFound, 기술자·카탈로그·해석 오류 그대로(대개 CorruptData), `Content`가 있는 플러그인
    // 이름이 콘텐츠 경로 이름 규칙(AssetSystem 4.2절)을 어김 InvalidArgument,
    // 상한(MaxPluginMounts)을 넘음 CapacityExceeded, 파일 시스템 오류, 할당 실패 OutOfMemory.
    // 실패하면 목록은 비고 ErrorText()가 이유다.
    Result<void> Collect(const ProjectLayout& layout) noexcept;

    // 모은 마운트다(의존 순서). 다음 Collect나 소멸까지 유효하다.
    Span<const PluginMountDesc> Mounts() const noexcept {
        return mounts_.View();
    }

    // 마지막 Collect 실패의 `<경로>: <이유>`다(성공이나 할당 실패면 빈 문자열).
    StringView ErrorText() const noexcept {
        return error_.View();
    }

private:
    // 마운트 하나의 문자열이다(기술자는 Collect에서 사라지므로 복사한다).
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept
            : name(allocator), directory(allocator), dependencies(allocator) {
        }

        String name;
        String directory;
        AssetMountOwner owner = AssetMountOwner::Project;
        bool gameFeature = false;
        Array<String> dependencies;
    };

    Result<void> CollectEntries(const ProjectLayout& layout) noexcept;
    // entries_에서 mounts_를 만든다(배열이 다 찬 뒤 view를 만든다).
    Result<void> MakeMounts() noexcept;

    Allocator* allocator_;
    Array<Entry> entries_;
    // mounts_의 dependencies가 빌리는 view다(entries_ 순서로 잇는다).
    Array<StringView> dependencies_;
    Array<PluginMountDesc> mounts_;
    String error_;
};

// layout의 플러그인 마운트를 디스크에서 모아 건다(Collect 뒤 SetPlugins — 프로젝트를 여는 도구가
// Initialize 바로 뒤에 부른다). error는 실패 이유 `<경로>: <이유>`를 받는다(할당 실패면 빈 문자열).
// 오류: ProjectPluginMounts::Collect·ProjectLayout::SetPlugins와 같다. 예:
//   String error(allocator);
//   if (auto mounted = MountProjectPlugins(layout, error); !mounted) { report(error.View()); }
ROCKS_ASSETDATABASE_API Result<void> MountProjectPlugins(ProjectLayout& layout,
                                                         String& error) noexcept;

} // namespace rocks
