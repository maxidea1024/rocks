#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>
#include <Projects/DescriptorValueSet.h>
#include <Projects/DescriptorValues.h>
#include <Projects/ModuleDescriptor.h>
#include <Projects/PluginReference.h>

// 플러그인 기술자(`<폴더>/<이름>.rocksplugin`) 읽기다(Docs/Design/RocksStrata 30.4절 5 — UE
// FPluginDescriptor 대응). 형식·값 규칙은 C# Rocks.Build `DescriptorReader.ReadPlugin`과 같다: 파일
// 이름이 폴더 이름과 같음, 필수 fileVersion(=1)·version(1 이상)·versionName·friendlyName, 선택
// description·category·enabledByDefault(기본 거짓)·modules·plugins(의존 — `{ name, enabled: true
// }`만)· platforms(지원 플랫폼, 생략은 모두)·gameFeature(게임 기능 플러그인 —
// `{ "initialState": "Registered" }`, initialState 필수, Docs/Design/ModularGameplay 5.1절).
namespace rocks {

namespace detail {
class DescriptorReader;
} // namespace detail

class ROCKS_PROJECTS_API PluginDescriptor final {
public:
    // 실패 이유 문구 칸의 byte 수(NUL 포함)다.
    static constexpr usize ErrorTextBytes = 1024;

    PluginDescriptor() noexcept;
    ~PluginDescriptor() noexcept;

    PluginDescriptor(const PluginDescriptor&) = delete;
    PluginDescriptor& operator=(const PluginDescriptor&) = delete;

    // path(UTF-8) 기술자를 읽어 내용을 바꾼다. 실패하면 내용은 비고 ErrorText()가 "<경로>: <영어
    // 이유>"다. 오류 코드는 ProjectDescriptor::TryRead와 같다.
    //
    // 사용 예:
    //   PluginDescriptor plugin;
    //   if (auto read = plugin.TryRead("D:/Game/Plugins/Water/Water.rocksplugin"); !read) {
    //       Log::Error(LogLaunch, "{Reason}", plugin.ErrorText());
    //   }
    Result<void> TryRead(StringView path) noexcept;

    // 플러그인 이름(파일 이름)이다. 아래 접근자가 주는 문자열은 다음 TryRead 전까지 유효하다.
    StringView Name() const noexcept {
        return name_;
    }

    // 읽은 경로(TryRead에 준 그대로)다.
    StringView FilePath() const noexcept;

    // 플러그인 폴더다(FilePath가 있는 폴더 — 끝 '/' 없음). FilePath를 가리킨다.
    StringView Directory() const noexcept;

    int64 Version() const noexcept {
        return version_;
    }

    StringView VersionName() const noexcept {
        return versionName_;
    }

    StringView FriendlyName() const noexcept {
        return friendlyName_;
    }

    StringView Description() const noexcept {
        return description_;
    }

    StringView Category() const noexcept {
        return category_;
    }

    // 참조가 없을 때 켜지는가다(Program 타깃은 보지 않는다 — BuildTargets BD34).
    bool EnabledByDefault() const noexcept {
        return enabledByDefault_;
    }

    // modules 수와 항목이다(기술자 순서). index가 범위 밖이면 Fatal이다.
    usize ModuleCount() const noexcept {
        return modules_.Size();
    }

    const ModuleDescriptor& Module(usize index) const noexcept;

    // 의존 플러그인 참조 수와 항목이다(기술자 순서, 모두 enabled). index가 범위 밖이면 Fatal이다.
    usize DependencyCount() const noexcept {
        return dependencies_.Size();
    }

    const PluginReference& Dependency(usize index) const noexcept;

    // 지원 플랫폼이다(적지 않았으면 모든 플랫폼 — BuildTargets 3.6절 BD13).
    DescriptorValueSet Platforms() const noexcept {
        return platforms_;
    }

    // 게임 기능 플러그인인지다(기술자에 gameFeature가 있다 — Docs/Design/ModularGameplay 5.1절).
    // 게임 기능은 실행 중에 켜고 끄므로, 늘 켜진 플러그인과 게임 콘텐츠는 여기에 기대지 못한다.
    bool IsGameFeature() const noexcept {
        return isGameFeature_;
    }

    // 게임 기능이 엔진 시작 때 자동으로 갈 상태다(게임 기능이 아니면 Installed — 뜻이 없다).
    DescriptorGameFeatureState GameFeatureInitialState() const noexcept {
        return gameFeatureInitialState_;
    }

    // 마지막 TryRead 실패 이유다(영어, 경로 포함). 성공했으면 빈 값이다.
    StringView ErrorText() const noexcept;

private:
    void Clear() noexcept;
    bool ReadContent() noexcept;
    // root의 선택 gameFeature다(없으면 게임 기능이 아니다).
    bool ReadGameFeature(detail::DescriptorReader& reader, JsonValue root) noexcept;

    Array<char> path_;
    JsonDocument document_;
    Array<ModuleDescriptor> modules_;
    Array<PluginReference> dependencies_;
    StringView name_;
    StringView versionName_;
    StringView friendlyName_;
    StringView description_;
    StringView category_;
    DescriptorValueSet platforms_;
    int64 version_ = 0;
    bool enabledByDefault_ = false;
    bool isGameFeature_ = false;
    DescriptorGameFeatureState gameFeatureInitialState_ = DescriptorGameFeatureState::Installed;
    ErrorCode code_ = ErrorCode::None;
    char error_[ErrorTextBytes]{};
};

} // namespace rocks
