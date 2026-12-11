#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 프로젝트 기술자(`<이름>.rocksproject`) 읽기다(Docs/Design/RocksStrata 30.4절 5 — UE
// FProjectDescriptor 대응). 형식은 C# Rocks.Build Descriptors와 같은 엄격한 JSON(주석·끝 쉼표
// 없음, 1 MiB 이하)이다. 지금 단계(ST7b1)는 Launch가 프로젝트 manifest를 붙일지 정하는 데 필요한
// `modules[].name` 목록만 읽고 다른 키는 보지 않는다. 모든 키의 엄격한 읽기는 ST7b2다.
namespace rocks {

class ROCKS_PROJECTS_API ProjectDescriptor final {
public:
    // 기술자 파일 크기 한도다(C# Descriptors.MaximumBytes와 같다).
    static constexpr uint64 MaxDescriptorBytes = 1024 * 1024;
    // 실패 이유 문구 칸의 byte 수(NUL 포함)다.
    static constexpr usize ErrorTextBytes = 256;

    // 빈 기술자다(모듈 없음). 저장소는 Projects 모듈이 소유한 기본 할당자를 쓴다.
    ProjectDescriptor() noexcept;
    ~ProjectDescriptor() noexcept;

    ProjectDescriptor(const ProjectDescriptor&) = delete;
    ProjectDescriptor& operator=(const ProjectDescriptor&) = delete;

    // path(UTF-8) 기술자를 읽어 내용을 바꾼다. 실패하면 내용은 빈 기술자이고 ErrorText()가 영어
    // 이유다.
    //
    // 사용 예(Launch — 프로젝트 manifest가 필요한지):
    //   ProjectDescriptor descriptor;
    //   if (auto read = descriptor.TryRead("D:/Games/Scene/Scene.rocksproject"); !read) {
    //       Log::Error(LogLaunch, "{Reason}", descriptor.ErrorText());
    //   }
    //   const bool needsModules = descriptor.ModuleCount() != 0;
    //
    // 오류: 파일이 없으면 NotFound, 한도를 넘으면 CapacityExceeded, 읽기 실패는 FileErrorCode,
    // JSON이 아니거나 모양(최상위 객체, modules 배열, 원소 객체의 name이 겹치지 않는 C 식별자)이
    // 틀리면 CorruptData, 할당 실패.
    Result<void> TryRead(StringView path) noexcept;

    // 기술자 modules의 모듈 수다(키가 없으면 0 — C#과 같다).
    usize ModuleCount() const noexcept {
        return names_.Size();
    }

    // index번째 모듈 이름이다(기술자 순서). index가 ModuleCount() 이상이면 Fatal이다. 다음 TryRead
    // 전까지 유효하다.
    StringView ModuleName(usize index) const noexcept;

    // 마지막 TryRead 실패 이유다(영어, 경로 포함). 성공했으면 빈 값이다.
    StringView ErrorText() const noexcept;

private:
    void Clear() noexcept;

    // 모듈 이름을 NUL로 이어 둔 저장소와 각 이름의 시작 위치다.
    Array<char> text_;
    Array<usize> names_;
    char error_[ErrorTextBytes]{};
};

} // namespace rocks
