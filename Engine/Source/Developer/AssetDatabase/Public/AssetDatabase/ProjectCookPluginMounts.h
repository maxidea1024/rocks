#pragma once

#include <AssetDatabase/AssetMount.h>
#include <AssetDatabase/CookUnavailableType.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class PluginDescriptor;
class ProjectLayout;

// 쿠킹 대상에서 꺼지는 플러그인의 마운트(Docs/Design/AssetSystem 4.8절 8)와, 대상의 게임이 모르는
// 플러그인 타입(Docs/Design/BuildTargets 3.15절 BD66)을 찾는다. 배치는
// 에디터에서 켜진 플러그인을 보지만 게임에서 켜지는 플러그인은 다를 수 있다(참조의
// `targets`·`platforms` 조건, 플러그인의 지원 플랫폼). 대상 플랫폼의 Game 타깃으로 한 번 더
// 해석해서 견준다. `configurations` 조건은 쿠킹이 대상 구성을 모르므로 어느 구성에서든 켜지면 켜진
// 것으로 본다.
//
// 사용 예:
//   ProjectCookPluginMounts mounts(allocator);
//   if (auto collected = mounts.Collect(layout, "Android"); !collected) {
//   report(mounts.ErrorText()); } request.disabledMounts = mounts.Disabled();
//
// 스레드: 한 스레드에서 쓴다.
class ROCKS_ASSETDATABASE_API ProjectCookPluginMounts {
public:
    explicit ProjectCookPluginMounts(Allocator& allocator) noexcept;
    ProjectCookPluginMounts(const ProjectCookPluginMounts&) = delete;
    ProjectCookPluginMounts& operator=(const ProjectCookPluginMounts&) = delete;

    // layout(플러그인 마운트를 건 프로젝트 배치)과 profileId(대상 프로파일 이름 —
    // Windows·Mac·Android· IOS·IOSSimulator)로 다시 채운다. 엔진 전용 배치와 플러그인이 하나도 없는
    // 프로젝트는 빈 목록이다. 오류: 플러그인이 있는데 profileId의 플랫폼을 모름 Unsupported,
    // 대상에서만 켜진 플러그인에 `Content` 폴더가 있음 InvalidArgument(그 콘텐츠는 배치에 없어
    // 쿠킹할 수 없다 — 조용히 빼지 않는다), 대상에서 켜진 게임 기능에 `Content` 폴더가 없음
    // InvalidArgument(데이터 에셋이 없다, Docs/Design/ModularGameplay 6.3절), 그 밖은
    // ProjectPluginMounts::Collect와 같다. 게임에 들지 않는 모듈의 타입 번호 파일을 읽지 못하면 그
    // 오류다(깨졌으면 CorruptData). 실패하면 목록은 비고 ErrorText()가 이유다.
    Result<void> Collect(const ProjectLayout& layout, StringView profileId) noexcept;

    // 대상에서 꺼지는 마운트다(번호 순서). 다음 Collect나 소멸까지 유효하다.
    Span<const AssetMount> Disabled() const noexcept {
        return disabled_.View();
    }

    // 대상의 게임에 들지 않는 모듈의 타입이다(type의 GuidLess 순서, 지운 타입 제외). 꺼지는
    // 플러그인의 모듈 모두와, 켜졌지만 어느 구성의 게임에도 들지 않는 모듈이다. 다음 Collect나
    // 소멸까지 유효하다.
    Span<const CookUnavailableType> UnavailableTypes() const noexcept {
        return unavailable_.View();
    }

    // 마지막 Collect 실패의 `<경로>: <이유>`다(성공이나 할당 실패면 빈 문자열).
    StringView ErrorText() const noexcept {
        return error_.View();
    }

private:
    Result<void> CollectDisabled(const ProjectLayout& layout, StringView profileId) noexcept;
    // plugin의 모듈 module의 타입을 unavailable_ 뒤에 더한다.
    Result<void> CollectModuleTypes(const PluginDescriptor& plugin, StringView module,
                                    bool isPluginEnabled) noexcept;

    Allocator* allocator_;
    Array<AssetMount> disabled_;
    Array<CookUnavailableType> unavailable_;
    String error_;
};

} // namespace rocks
