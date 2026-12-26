#pragma once

#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {
class Allocator;
class ProjectLayout;
class ProjectPluginSet;
} // namespace rocks

namespace rocks::tags {
class TagDictionary;
} // namespace rocks::tags

namespace rocks::editor {

class EditorNotifications;

// 셸 태그 사전 하나다(Docs/Design/RocksStrata 40.12절 SN1b — UE `UGameplayTagsManager`가 프로세스에
// 하나인 것과 같은 결과). 셸 시작 때 한 번 Sparks 사전 내보내기와 같은 원천(등록된 C++ 선언, 엔진·
// 프로젝트·켜진 플러그인 `Config/Tags` — SparksConfigSources)으로 빌드하고 C++ 선언에 결합한다.
// 모든 레벨 편집 World(EditorLevelSessionConfig::tags)와 Tryout Engine(TryoutStartArgs::tags →
// EngineConfig::sharedTags)이 이것을 빌려 같은 번호를 쓴다(Sparks S2 — `ScriptSession::Rebind`
// 전제).
//
// 사용 예(셸 — 에셋 재료 뒤·레벨 재료 앞):
//   ShellTags shellTags(allocator);
//   (void)shellTags.Start(assets.Session().Layout(), plugins);   // 실패해도 셸은 사전 없이 계속
//   ShellLevels levels(..., shellTags.Dictionary());
//   ... 알림 목록이 창에 붙은 뒤
//   shellTags.NotifyIfFailed(notifications);
//
// 실패 규칙: 원천 오류·결합 실패는 원인 Error 로그 뒤 사전이 없다(Dictionary() nullptr — 편집
// World의 태그 판정·Sparks 태그 리터럴이 거부된다). 셸을 멈추지 않는 것은 깨진 원천 파일을 고칠
// 편집기가 떠 있어야 해서다. 원천이 바뀌어도 다시 빌드하지 않는다(실행 중 재빌드는 TagDictionary
// TDD6 — Sparks reload 몫).
// 수명: 모든 편집 World·Tryout Engine보다 오래 산다(소멸이 결합을 풀고 사전을 버린다). UI 스레드
// 전용이다.
class ShellTags final {
public:
    explicit ShellTags(Allocator& allocator) noexcept;
    ~ShellTags() noexcept;

    ShellTags(const ShellTags&) = delete;
    ShellTags& operator=(const ShellTags&) = delete;

    // layout과 켜진 plugins의 원천으로 사전을 빌드하고 결합한다. 오류: 두 번 부르면
    // AlreadyExists(로그 없음 — 호출 순서 오류), 원천 오류·결합 실패 InvalidArgument(원인 Error
    // 로그), 할당 실패. 실패면 Dictionary()가 nullptr이고 NotifyIfFailed가 알린다.
    Result<void> Start(const ProjectLayout& layout, const ProjectPluginSet& plugins) noexcept;

    // 셸 사전이다(Start 전·실패면 nullptr).
    const tags::TagDictionary* Dictionary() const noexcept {
        return dictionary_.Get();
    }

    // Start가 실패했으면 셸 알림을 하나 띄운다(Output Log 링크 포함 — 원인은 Error 로그). 알림
    // 목록이 창에 붙은 뒤 부른다(그 전 알림은 보이지 않는다). 한 번만 띄운다.
    void NotifyIfFailed(EditorNotifications& notifications) noexcept;

private:
    // 사전을 빌드·결합한다. 실패 원인을 Error로 남겼으면 causeLogged가 참이다.
    Result<void> Build(const ProjectLayout& layout, const ProjectPluginSet& plugins,
                       bool& causeLogged) noexcept;

    Allocator& allocator_;
    UniquePtr<tags::TagDictionary> dictionary_;
    // Start 실패 원인이다(None이면 실패 없음 또는 이미 알림).
    ErrorCode failure_ = ErrorCode::None;
    bool started_ = false;
};

} // namespace rocks::editor
