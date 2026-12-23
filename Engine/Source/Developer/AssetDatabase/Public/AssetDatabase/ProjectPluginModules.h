#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class ModuleLoader;
class ProjectLayout;

// 프로젝트가 켠 플러그인의 실행 모듈 이름을 모은다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.5절 6항 b, Docs/Design/BuildTargets 3.10절 2항): 플러그인이 정의한
// 에셋 타입이 있어야 그 패키지를 열고 쿠킹한다. 프로젝트를 여는 도구(에셋 명령, 에디터 원천 세션)가
// AssetTypeSession::SetExtraModules에 넘긴다. 문맥은 UE 쿠커(에디터 프로세스)처럼 Editor
// 타깃·호스트 플랫폼·이 빌드의 구성이고, 형식은 Runtime·ClientOnly·ServerOnly다(Developer·Editor
// 모듈과 loadingPhase None은 빼고, 임포터 플러그인은 호스트가 따로 등록한다).
//
// 사용 예:
//   ProjectPluginModules plugins(allocator);
//   if (auto collected = plugins.Collect(layout, modules); !collected) { report
//   plugins.ErrorText(); } for (StringView name : plugins.NotLinked()) { warn(name); }
//   types.SetExtraModules(plugins.Linked());
//   (void)types.Start();
//
// 스레드: 한 스레드에서 쓴다.
class ROCKS_ASSETDATABASE_API ProjectPluginModules {
public:
    explicit ProjectPluginModules(Allocator& allocator) noexcept;
    ProjectPluginModules(const ProjectPluginModules&) = delete;
    ProjectPluginModules& operator=(const ProjectPluginModules&) = delete;

    // layout(Initialize한 프로젝트 배치)의 프로젝트 기술자와 플러그인 폴더(엔진 디렉터리가 있으면
    // `<엔진>/Plugins`, `<프로젝트>/Plugins`)를 읽어 다시 채운다. 모듈은 시작하지 않는다. 오류:
    // 프로젝트 기술자 없음 NotFound, 기술자 읽기·카탈로그·해석 오류 그대로(대개 CorruptData), 할당
    // 실패 OutOfMemory. 실패하면 목록은 비고 ErrorText()가 이유다.
    Result<void> Collect(const ProjectLayout& layout, const ModuleLoader& modules) noexcept;

    // 이 실행 파일이 링크한(로더 표에 있는) 모듈이다 — 켠 순서(의존이 먼저). 다음 Collect나
    // 소멸까지 유효하다.
    Span<const StringView> Linked() const noexcept {
        return linked_.View();
    }

    // 켰지만 이 실행 파일에 없는 모듈이다(타깃이 그 플러그인을 참조하지 않았다). 그 에셋 타입은
    // 등록되지 않으므로 호스트가 경고한다. 다음 Collect나 소멸까지 유효하다.
    Span<const StringView> NotLinked() const noexcept {
        return notLinked_.View();
    }

    // 마지막 Collect 실패의 `<경로>: <이유>`다(성공이나 할당 실패면 빈 문자열).
    StringView ErrorText() const noexcept {
        return error_.View();
    }

private:
    Result<void> CollectNames(const ProjectLayout& layout) noexcept;
    // error_를 `<path>: <reason>`으로 쓰고 error를 돌려준다(할당 실패면 OutOfMemory).
    Result<void> Fail(ErrorCode error, StringView path, StringView reason) noexcept;

    Allocator* allocator_;
    // 두 목록이 빌리는 이름이다.
    Array<String> names_;
    Array<StringView> linked_;
    Array<StringView> notLinked_;
    String error_;
};

} // namespace rocks
