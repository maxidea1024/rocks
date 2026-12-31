#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Projects/ModuleDescriptor.h>
#include <Projects/PluginCatalog.h>
#include <Projects/PluginReference.h>
#include <Projects/PluginResolveContext.h>
#include <Projects/ProjectDescriptor.h>

// 켤 플러그인 해석이다(Docs/Design/RocksStrata 30.4절 5 — C# DescriptorOwner.ForProject +
// PluginCatalog.ResolveEnabled와 같은 의미·오류 문장, BuildTargets 3.6·3.9절). Rocks Strata는
// 프로젝트를 열 때 이것으로 다시 해석해 빌드가 실은 플러그인 목록과 대조한다(기술자를 고치고 다시
// 빌드하지 않은 프로젝트를 잡는다 — MD19).
namespace rocks {

// DescribeDifference가 보는 차이다.
enum class PluginDifference : uint8 {
    // 양쪽(빌드에만 있음·기술자에만 있음)을 본다(프로젝트 manifest `plugins`와 대조).
    Exact,
    // 기술자에만 있는 것만 본다(모듈 없는 프로젝트를 실행 파일 manifest `plugins`와 대조 — 실행
    // 파일이 더 실은 엔진 플러그인은 Docs/Design/RocksStrata 30.7절 한계로 둔다).
    DescriptorsOnly
};

class ROCKS_PROJECTS_API EnabledPluginSet final {
public:
    // 실패 이유 문구 칸의 byte 수(NUL 포함)다.
    static constexpr usize ErrorTextBytes = 1024;

    EnabledPluginSet() noexcept;
    ~EnabledPluginSet() noexcept;

    EnabledPluginSet(const EnabledPluginSet&) = delete;
    EnabledPluginSet& operator=(const EnabledPluginSet&) = delete;

    // context 빌드(타깃 targetName의 참조 targetPlugins + project)에 켤 플러그인을 catalog에서
    // 정한다. catalog는 이 객체를 쓰는 동안 살아 있어야 한다. 1) 타깃 참조를 검사하고(식별자,
    // 대소문자 무시 중복, 조건 규칙, platforms가 프로젝트
    //    targetPlatforms 안) 프로젝트 targetPlatforms에 이번 플랫폼이 있는지 본다.
    // 2) 타깃 참조, 그 뒤 타깃 참조와 이름이 다른 프로젝트 참조 순서로 합친다(타깃 참조가 이긴다).
    // 3) 조건이 맞는 enabled 참조를 켜고, 참조가 없는 플러그인은 Program 타깃이 아니면
    //    enabledByDefault로 켠다. 조건이 맞지 않는 참조는 enabled: false와 같다. 이번 플랫폼을
    //    지원하지 않는 플러그인은 기본 활성으로만 켜질 것이면 조용히 빼고, 참조가 켰으면 오류다.
    // 4) 켠 플러그인의 의존을 깊이 우선으로 모두 켠다(이름 순 방문, 의존하는 플러그인이 뒤).
    //    게임 기능이 아닌 플러그인이 게임 기능에 기대면 오류다(Docs/Design/ModularGameplay 5.1절 —
    //    늘 켜진 것이 꺼질 수 있는 것에 기댄다).
    // 실패하면 비고 ErrorText()가 C#과 같은 영어 문장(대개 "<기술자 경로>: " 머리)이다.
    //
    // 사용 예(Rocks Strata):
    //   EnabledPluginSet enabled;
    //   if (auto resolved = enabled.TryResolve(context, "SceneEditor", manifestTargetPlugins,
    //                                          project, catalog);
    //       !resolved) {
    //       Log::Error(LogLaunch, "{Reason}", enabled.ErrorText());
    //   }
    //
    // 오류: 해석 위반 CorruptData(모르는 플러그인·의존, 끈 플러그인 요구, 미지원 플랫폼, 순환, 게임
    // 기능이 아닌 플러그인이 게임 기능에 기댐, 참조 위반), 할당 실패 OutOfMemory.
    Result<void> TryResolve(const PluginResolveContext& context, StringView targetName,
                            Span<const PluginReference> targetPlugins,
                            const ProjectDescriptor& project,
                            const PluginCatalog& catalog) noexcept;

    // 켠 플러그인 수다(의존 순서).
    usize Count() const noexcept {
        return order_.Size();
    }

    // index번째 켠 플러그인의 catalog index·기술자다. index가 범위 밖이면 Fatal이다.
    usize CatalogIndex(usize index) const noexcept;

    const PluginDescriptor& At(usize index) const noexcept;

    // index번째 켠 플러그인에 이번 문맥에 들어가는 모듈이 있는가다(IncludesModule). 빌드는 이런
    // 플러그인만 프로젝트 manifest `plugins`에 싣는다.
    bool HasIncludedModules(usize index) const noexcept;

    // 모듈이 context 빌드에 들어가는가다(C# DescriptorModuleSet.ExclusionReason == null — 모듈
    // type 규칙 BuildTargets 3.1절, requiresEditorData는 Editor 타깃만, 모듈 platforms).
    static bool IncludesModule(const ModuleDescriptor& module,
                               const PluginResolveContext& context) noexcept;

    // 켜지 않은, 모듈이 있는 엔진 플러그인(카탈로그 출처 Engine)을 카탈로그 순서로 out 끝에
    // 더한다(Docs/Design/BuildTargets 3.13절 — Launch가 그 모듈을 로더 테이블에서 뺀다). 이번
    // 문맥에 들어가는 모듈이 없는 플러그인도 더한다. 기술자는 카탈로그가 사는 동안 유효하다.
    // 해석하지 않았거나 해석에 실패했으면 아무것도 더하지 않는다. 오류: 할당 실패(그때까지 더한
    // 것은 남는다).
    //
    // 사용 예(Launch):
    //   Array<const PluginDescriptor*> off(allocator);
    //   if (enabled.AppendDisabledEnginePlugins(off)) {
    //       for (const PluginDescriptor* plugin : off) { ... }
    //   }
    Result<void> AppendDisabledEnginePlugins(Array<const PluginDescriptor*>& out) const noexcept;

    // 모듈 있는 켠 플러그인 집합과 빌드 목록(built — 이름)을 비교한다. 같으면 빈 값이고, 다르면
    // out에 "Project plugins differ from the build (only in the build: A, B; only in the
    // descriptors: C); rebuild the project"를 쓰고 그 view를 돌려준다(이름은 byte 순). out은
    // 반환값보다 오래 산다.
    StringView DescribeDifference(Span<const StringView> built, PluginDifference mode,
                                  Span<char> out) const noexcept;

    // 마지막 TryResolve 실패 이유다. 성공했으면 빈 값이다.
    StringView ErrorText() const noexcept;

private:
    friend class PluginResolution;

    void Clear() noexcept;

    const PluginCatalog* catalog_ = nullptr;
    Array<usize> order_;
    Array<bool> included_;
    char error_[ErrorTextBytes]{};
};

} // namespace rocks
