#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>
#include <Projects/DescriptorValueSet.h>
#include <Projects/ModuleDescriptor.h>
#include <Projects/PluginReference.h>

// 프로젝트 기술자(`<이름>.rocksproject`) 읽기다(Docs/Design/RocksStrata 30.4절 5 — UE
// FProjectDescriptor 대응). 형식·값 규칙은 C# Rocks.Build `DescriptorReader.ReadProject`와 같다:
// 엄격한 JSON(주석·끝 쉼표·중복 키 없음, 1 MiB 이하, 깊이 16), 모르는 키 오류, 필수
// fileVersion(=1)· engineVersion("주.부"), 선택 engineAssociation·description·modules·plugins(조건
// 칸 포함)· targetPlatforms(생략은 모든 플랫폼). 참조의 platforms 조건은 targetPlatforms 안이어야
// 한다.
namespace rocks {

class ROCKS_PROJECTS_API ProjectDescriptor final {
public:
    // 실패 이유 문구 칸의 byte 수(NUL 포함)다.
    static constexpr usize ErrorTextBytes = 1024;

    // 빈 기술자다(모듈·참조 없음). 저장소는 Projects 모듈이 소유한 기본 할당자를 쓴다.
    ProjectDescriptor() noexcept;
    ~ProjectDescriptor() noexcept;

    ProjectDescriptor(const ProjectDescriptor&) = delete;
    ProjectDescriptor& operator=(const ProjectDescriptor&) = delete;

    // path(UTF-8) 기술자를 읽어 내용을 바꾼다. 이름은 파일 이름(확장자 `.rocksproject` 앞,
    // 식별자)이다. 실패하면 내용은 빈 기술자이고 ErrorText()가 "<경로>: <영어 이유>"다(C#과 같은
    // 문장).
    //
    // 사용 예(Launch — 프로젝트 manifest가 필요한지):
    //   ProjectDescriptor descriptor;
    //   if (auto read = descriptor.TryRead("D:/Games/Scene/Scene.rocksproject"); !read) {
    //       Log::Error(LogLaunch, "{Reason}", descriptor.ErrorText());
    //   }
    //   const bool needsModules = descriptor.ModuleCount() != 0;
    //
    // 오류: 파일이 없으면 NotFound, 1 MiB를 넘으면 CapacityExceeded, 읽기 실패는 FileErrorCode,
    // JSON·이름·키·값 위반은 CorruptData, 할당 실패 OutOfMemory.
    Result<void> TryRead(StringView path) noexcept;

    // 프로젝트 이름(파일 이름에서 확장자를 뺀 것)이다. 아래 접근자가 주는 문자열은 다음 TryRead
    // 전까지 유효하다.
    StringView Name() const noexcept {
        return name_;
    }

    // 읽은 경로(TryRead에 준 그대로)다.
    StringView FilePath() const noexcept;

    // engineVersion의 주·부 값이다.
    uint16 EngineMajorVersion() const noexcept {
        return engineMajor_;
    }

    uint16 EngineMinorVersion() const noexcept {
        return engineMinor_;
    }

    // engineAssociation(설치 SDK 경로 또는 등록 ID)이다. 없으면 빈 값이다.
    StringView EngineAssociation() const noexcept {
        return engineAssociation_;
    }

    StringView Description() const noexcept {
        return description_;
    }

    // modules 수와 항목이다(기술자 순서, 키가 없으면 0). index가 범위 밖이면 Fatal이다.
    usize ModuleCount() const noexcept {
        return modules_.Size();
    }

    const ModuleDescriptor& Module(usize index) const noexcept;

    // plugins 참조 수와 항목이다(기술자 순서). index가 범위 밖이면 Fatal이다.
    usize PluginCount() const noexcept {
        return plugins_.Size();
    }

    const PluginReference& Plugin(usize index) const noexcept;

    // targetPlatforms다(적지 않았으면 모든 플랫폼).
    DescriptorValueSet TargetPlatforms() const noexcept {
        return targetPlatforms_;
    }

    // 마지막 TryRead 실패 이유다(영어, 경로 포함). 성공했으면 빈 값이다.
    StringView ErrorText() const noexcept;

private:
    void Clear() noexcept;
    bool ReadContent() noexcept;

    Array<char> path_;
    JsonDocument document_;
    Array<ModuleDescriptor> modules_;
    Array<PluginReference> plugins_;
    StringView name_;
    StringView engineAssociation_;
    StringView description_;
    DescriptorValueSet targetPlatforms_;
    uint16 engineMajor_ = 0;
    uint16 engineMinor_ = 0;
    ErrorCode code_ = ErrorCode::None;
    char error_[ErrorTextBytes]{};
};

} // namespace rocks
