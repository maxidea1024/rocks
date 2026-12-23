#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Projects/PluginDescriptor.h>

// 플러그인 카탈로그다(C# PluginCatalog.Discover — Docs/Design/RocksStrata 30.4절 5): 엔진 플러그인
// 폴더와 프로젝트 플러그인 폴더에서 `<이름>/<이름>.rocksplugin`을 모두 찾아 읽는다. 해석
// (EnabledPluginSet)은 켜지지 않은 플러그인까지 이 목록에서 찾는다.
namespace rocks {

// 플러그인을 찾은 뿌리다(프로젝트 manifest `plugins` 항목의 root와 같은 뜻).
enum class PluginOrigin : uint8 {
    Engine,
    Project
};

class ROCKS_PROJECTS_API PluginCatalog final {
public:
    // 실패 이유 문구 칸의 byte 수(NUL 포함)다.
    static constexpr usize ErrorTextBytes = 1024;

    // 빈 카탈로그다. 저장소는 Projects 모듈이 소유한 기본 할당자를 쓴다.
    PluginCatalog() noexcept;
    ~PluginCatalog() noexcept;

    PluginCatalog(const PluginCatalog&) = delete;
    PluginCatalog& operator=(const PluginCatalog&) = delete;

    // engineRoots(출처 Engine)와 projectRoot(출처 Project, 빈 값이면 없음) 아래를 훑어 내용을
    // 바꾼다.
    // - 폴더 `<이름>`에 `<이름>.rocksplugin` 파일이 있으면 그 플러그인이고 그 아래는 더 찾지
    // 않는다.
    // - `bin`·`obj`·`out`·`.git`과 link 폴더는 건너뛴다. 없는 뿌리는 건너뛴다.
    // - 같은 이름(대소문자 무시)이 둘이면 오류다.
    // - `Game`·`Engine`·`Project`(대소문자 무시)는 오류다. 콘텐츠 마운트 `/Game`·`/Engine`과 에셋
    //   원본 루트 `Project`의 이름이다(Docs/Design/AssetSystem 4.8절 2).
    // 결과는 이름 순(byte 순)이다. 실패하면 비고 ErrorText()가 "<경로>: <영어 이유>"다.
    //
    // 사용 예(Launch):
    //   PluginCatalog catalog;
    //   const StringView engineRoots[] = {"D:/Sdk/Engine/Plugins"};
    //   if (auto found = catalog.TryDiscover(engineRoots, "D:/Games/Scene/Plugins"); !found) {
    //       Log::Error(LogLaunch, "{Reason}", catalog.ErrorText());
    //   }
    //
    // 오류: 기술자 읽기 오류(PluginDescriptor::TryRead와 같은 코드), 이름 겹침·예약 이름
    // CorruptData, 폴더 열거 실패는 그 FileErrorCode, 경로가 너무 길면 CapacityExceeded, 할당 실패
    // OutOfMemory.
    Result<void> TryDiscover(Span<const StringView> engineRoots, StringView projectRoot) noexcept;

    // 찾은 플러그인 수와 index번째(이름 순) 기술자·출처다. index가 범위 밖이면 Fatal이다.
    usize Count() const noexcept {
        return entries_.Size();
    }

    const PluginDescriptor& At(usize index) const noexcept;

    PluginOrigin OriginAt(usize index) const noexcept;

    // 이름(대소문자 구분)이 name인 플러그인의 index다. 없으면 IndexNone이다.
    usize Find(StringView name) const noexcept;

    // 마지막 TryDiscover 실패 이유다. 성공했으면 빈 값이다.
    StringView ErrorText() const noexcept;

private:
    struct Entry {
        UniquePtr<PluginDescriptor> descriptor;
        PluginOrigin origin = PluginOrigin::Engine;
    };

    friend class PluginCatalogScan;

    Array<Entry> entries_;
    char error_[ErrorTextBytes]{};
};

} // namespace rocks
