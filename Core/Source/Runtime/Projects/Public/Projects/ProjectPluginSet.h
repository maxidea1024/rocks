#pragma once

#include <Core/Containers/Array.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Projects/EnabledPluginSet.h>
#include <Projects/PluginCatalog.h>
#include <Projects/PluginResolveContext.h>
#include <Projects/ProjectDescriptor.h>

// 프로젝트가 켠 플러그인 목록이다(UE IPluginManager의 켜진 플러그인 —
// Docs/Design/ModularGameplay 6.1절). 기술자 파일이 정본이다.
namespace rocks {

// 프로젝트 기술자와 플러그인 폴더를 디스크에서 읽고 문맥에 맞게 해석한 결과를 갖는다. 게임 호스트와
// 에디터 셸은 하나를 만들어 HostServices에 올리고, 실행 중의 시스템(게임 기능 등)은 거기서 찾는다.
// 콘텐츠 마운트와 쿠킹 같은 도구도 이것으로 해석하므로 모두 같은 플러그인을 켜진 것으로 본다.
//
// 사용 예(게임 호스트):
//   ProjectPluginSet plugins;
//   Result<void> ready = plugins.Load(projectDirectory, engineDirectory);
//   if (ready) {
//       ready = plugins.Resolve(MakePluginContext(DescriptorTargetType::Server));
//   }
//   if (!ready) {
//       Log::Error(LogMyHost, "The plugins could not be resolved: {Reason}", plugins.ErrorText());
//   }
//   for (usize index = 0; index < plugins.Count(); ++index) { Use(plugins.At(index)); }
//
// 스레드: Load와 Resolve는 한 스레드에서 부른다. 그 뒤의 읽기는 어느 스레드에서나 된다.
class ROCKS_PROJECTS_API ProjectPluginSet final {
public:
    // 실패 이유 문구 칸의 byte 수(NUL 포함)다.
    static constexpr usize ErrorTextBytes = 1024;

    ProjectPluginSet() noexcept;
    ~ProjectPluginSet() noexcept;

    ProjectPluginSet(const ProjectPluginSet&) = delete;
    ProjectPluginSet& operator=(const ProjectPluginSet&) = delete;

    // projectDirectory(프로젝트 기술자가 있는 폴더 — 위로 올라가 찾지 않는다)의 기술자와 플러그인
    // 폴더(`<엔진>/Plugins`, `<프로젝트>/Plugins`)를 읽는다. 빈 projectDirectory는 프로젝트가 없는
    // 실행이고 목록이 빈다. 빈 engineDirectory면 프로젝트 플러그인만 찾는다. 성공은 한 번이다.
    // 오류: 이미 읽었으면 AlreadyExists, 폴더에 기술자가 없으면 NotFound, 기술자·카탈로그 오류
    // 그대로(대개 CorruptData), 파일 시스템 오류, 할당 실패 OutOfMemory.
    Result<void> Load(StringView projectDirectory, StringView engineDirectory) noexcept;

    // context에서 켜지는 플러그인을 정한다. 다시 부르면 바꾼다(쿠킹은 구성마다 부른다). 실패하면
    // 목록이 빈다. 오류: EnabledPluginSet::TryResolve와 같다(프로젝트가 없으면 늘 성공).
    Result<void> Resolve(const PluginResolveContext& context) noexcept;

    // 읽은 프로젝트 기술자의 경로다(이 객체가 사는 동안 유효하다). 프로젝트가 없으면 빈 값이다.
    StringView ProjectFile() const noexcept {
        return hasProject_ ? project_.FilePath() : StringView();
    }

    // 찾은 플러그인 전부(켜지지 않은 것 포함, 이름 순)다.
    const PluginCatalog& Catalog() const noexcept {
        return catalog_;
    }

    // 켜진 플러그인이다(마지막 Resolve 결과).
    const EnabledPluginSet& Enabled() const noexcept {
        return enabled_;
    }

    // 마지막으로 성공한 Resolve가 받은 타깃 종류다(한 적이 없으면 Game). 실행 파일이 클라이언트
    // 쪽과 서버 쪽 콘텐츠 가운데 무엇을 쓰는지 여기서 안다.
    DescriptorTargetType TargetType() const noexcept {
        return targetType_;
    }

    // 켜진 플러그인 수와 index번째(의존 순서 — 기대는 플러그인이 뒤) 기술자·출처다. index가 범위
    // 밖이면 Fatal이다.
    usize Count() const noexcept {
        return enabled_.Count();
    }

    const PluginDescriptor& At(usize index) const noexcept {
        return enabled_.At(index);
    }

    PluginOrigin OriginAt(usize index) const noexcept {
        return catalog_.OriginAt(enabled_.CatalogIndex(index));
    }

    // 켜진 플러그인의 폴더를 의존 순서로 out 뒤에 더한다. view는 이 객체를 가리킨다. 오류: 할당
    // 실패(더한 데까지 남는다).
    Result<void> AppendDirectories(Array<StringView>& out) const noexcept;

    // 마지막 Load·Resolve의 실패 이유다(영어, 대개 `<경로>: ` 머리). 성공했으면 빈 값이다.
    StringView ErrorText() const noexcept {
        return StringView(error_);
    }

private:
    Result<void> Fail(ErrorCode error, StringView path, StringView reason) noexcept;
    // 이미 경로를 담은 이유를 옮긴다.
    Result<void> Fail(ErrorCode error, StringView reason) noexcept;

    ProjectDescriptor project_;
    PluginCatalog catalog_;
    EnabledPluginSet enabled_;
    DescriptorTargetType targetType_ = DescriptorTargetType::Game;
    char error_[ErrorTextBytes]{};
    bool loaded_ = false;
    bool hasProject_ = false;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::ProjectPluginSet, ROCKS_PROJECTS_API)
