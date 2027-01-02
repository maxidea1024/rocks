#pragma once

#include <AssetDatabase/AssetMount.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/PluginMountDesc.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>

// 프로젝트 디렉터리 배치와 논리 경로 ↔ 파일 경로
// 대응이다(Docs/Design/AssetSystem 4.2절, 4.7절, 7.1절 10 — A2a·EC1a). 디렉터리 이름은 UE와 같다:
// `<루트>/Content`(마운트 `/Game`), `Config`, `Intermediate` (잠금·색인 캐시), `Saved`. 엔진
// 디렉터리의 `Content`가 마운트 `/Engine`이다(UE FPaths::EngineContentDir). 켜진 플러그인의
// `Content`는 마운트 `/<플러그인 이름>`이다(4.8절 — SetPlugins).
//
// 사용 예:
//   ProjectLayout layout(allocator);
//   if (!layout.Initialize("D:/Games/MyGame", "D:/Rocks/Engine")) { ... }
//   auto path = layout.ParsePath("/Game/Characters/Hero").Value();
//   String file(allocator);
//   layout.TryMakeFilePath(path, file);   // "D:/Games/MyGame/Content/Characters/Hero.rasset"
namespace rocks {

// 에디터 패키지 파일 확장자다(4.2절).
inline constexpr StringView EditorPackageExtension = ".rasset";
// 저장 임시 파일 접미사 `.<guid 36자>.tmp`의 byte 수다(5.5절 2 — 경로 상한 검사에 넣는다).
inline constexpr usize TemporaryFileSuffixBytes = 1 + 36 + 4;
// 파일 시스템이 이름을 정규화해 돌려주는지다(macOS는 NFD로 저장하고 어느 형태로 열어도 같은 파일 —
// 그 밖은 byte로 비교한다). 열거한 비 NFC 이름을 받을지 정한다(7.1절 10).
inline constexpr bool FileSystemNormalizesNames = IsMac;

// 절대 OS 경로의 byte 상한이다(UTF-8 byte로 센다 — 끝 NUL은 넣지 않는다). Windows는 긴 경로 32767
// UTF-16 단위에서 NUL, PlatformBase가 붙이는 UNC 긴 경로 접두의 실질 증가(6), 파일 시스템 필터의
// 몫을 뺀 값이고(UTF-8 byte 수 ≥ UTF-16 단위 수라 보수적이다), POSIX PATH_MAX(Darwin — macOS·iOS
// 1024, 그 밖 4096)는 NUL을 포함하므로 1을 뺀다.
inline constexpr usize WindowsLongPathUnits = 32767;
inline constexpr usize WindowsUncPrefixGrowth = 6;
// 백신 같은 필터가 경로에 볼륨 이름 등을 덧붙이므로 드라이브에 따라 더 일찍 실패한다. 재 보니
// 시스템 드라이브는 32690까지 되고 32700은 실패했다. 필터마다 다르므로 넉넉히 둔다.
inline constexpr usize WindowsFilterHeadroom = 260;
inline constexpr usize DarwinPathMax = 1024;
inline constexpr usize PosixPathMax = 4096;

constexpr usize MaxNativePathBytes() noexcept {
    if constexpr (IsWindows) {
        return WindowsLongPathUnits - 1 - WindowsUncPrefixGrowth - WindowsFilterHeadroom;
    } else if constexpr (IsApple) {
        return DarwinPathMax - 1;
    } else {
        return PosixPathMax - 1;
    }
}

class ROCKS_ASSETDATABASE_API ProjectLayout {
public:
    explicit ProjectLayout(Allocator& allocator) noexcept;

    ProjectLayout(const ProjectLayout&) = delete;
    ProjectLayout& operator=(const ProjectLayout&) = delete;

    // projectRoot(프로젝트 디렉터리 — `*.rocksproject`가 있는 곳, Projects FindProjectFrom이
    // 찾는다)와 engineRoot(엔진 디렉터리 — HostConfig FindEngineDirectory의 `Engine`)로 디렉터리를
    // 정한다(4.7절 1). 빈 projectRoot는 엔진 전용(마운트 `/Engine`만 — Root·Config·Intermediate·
    // Saved가 엔진 디렉터리의 것), 빈 engineRoot는 `/Engine` 없는 구성(단위 시험 — 그 마운트의
    // 경로는 ContentDirectory가 비고 TryMakeFilePath가 InvalidArgument)이다. 상대 경로는 현재 작업
    // 디렉터리 기준 절대 경로로 바꾸고(UE FPaths::ConvertRelativePathToFull), 정규화한 뒤 구분자를
    // '/'로 쓴다. 루트뿐인 경로("C:/"·"/")는 그대로 두고 자식을 그 뒤에 붙인다. 디스크는 보지
    // 않는다. 다시 부르면 바꾸고 플러그인 마운트를 비운다. 오류: 둘 다 빔, Windows 현재 드라이브
    // 루트("/x")·드라이브 상대("C:x")는 InvalidArgument, 작업 디렉터리 조회 실패는 그 파일 오류,
    // 할당 실패(실패하면 이전 값 그대로).
    Result<void> Initialize(StringView projectRoot, StringView engineRoot) noexcept;

    // 경로 문자열의 저장소다(이 배치에서 만드는 경로가 쓴다).
    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    StringView Root() const noexcept {
        return root_.View();
    }

    // 플러그인 마운트를 바꾼다(4.8절 1·2 — 이전 플러그인 마운트는 사라진다). 번호는 이름 키 순서로
    // 2부터다. 디스크는 보지 않는다(켜진 플러그인을 디스크에서 모으는 일은 ProjectPluginMounts가
    // 한다). 색인·서비스가 이 배치를 쓰기 시작한 뒤에는 부르지 않는다. 오류: Initialize 전, 이름이
    // 4.2절 구성 요소 규칙을 어기거나 `Game`·`Engine`, 빈 디렉터리, 배치에 없는 소유자의 루트는
    // InvalidArgument, 같은 이름(대소문자 무시)이 둘이면 AlreadyExists, MaxPluginMounts를 넘으면
    // CapacityExceeded, 할당 실패(실패하면 이전 값 그대로).
    //
    //   const StringView needs[] = {"Inventory"};
    //   const PluginMountDesc plugins[] = {
    //       {.name = "Fishing", .directory = "D:/Games/MyGame/Plugins/Fishing",
    //        .dependencies = needs}};
    //   (void)layout.SetPlugins(plugins);
    //   layout.MountName(layout.FindMount("fishing"));   // "/Fishing"
    Result<void> SetPlugins(Span<const PluginMountDesc> plugins) noexcept;

    // 마운트 번호의 끝이다(번호는 0부터 이 값 앞까지). `/Game`·`/Engine` 가운데 없는 것도 번호를
    // 차지하므로 HasMount로 거른다.
    usize MountCount() const noexcept {
        return AssetMountIndex(AssetMount::FirstPlugin) + plugins_.Size();
    }

    // 마운트의 콘텐츠 디렉터리다(없는 마운트면 빈 view).
    StringView ContentDirectory(AssetMount mount) const noexcept;
    // 마운트의 설정 디렉터리다(`/Game`은 프로젝트 Config, `/Engine`은 엔진 Config, 플러그인은
    // `<플러그인>/Config` — 없는 마운트면 빈 view).
    StringView MountConfigDirectory(AssetMount mount) const noexcept;

    // 플러그인 마운트의 플러그인 폴더다(`<플러그인>` — 플러그인 마운트가 아니면 빈 view).
    StringView PluginDirectory(AssetMount mount) const noexcept;

    // 마운트가 있는지다.
    bool HasMount(AssetMount mount) const noexcept {
        return !ContentDirectory(mount).IsEmpty();
    }

    // 마운트 표기("/Game"·"/Engine"·"/Fishing")다. `/Game`·`/Engine`은 배치에 없어도 준다. 모르는
    // 번호면 빈 view다.
    StringView MountName(AssetMount mount) const noexcept;
    // 마운트의 비교 키("game"·"engine"·"fishing" — LogicalPath::MountKey)다. 모르는 번호면 빈
    // view다.
    StringView MountKey(AssetMount mount) const noexcept;
    // 진단에 적는 마운트 폴더다(끝 '/' 포함): `/Game`은 빈 문자열, `/Engine`은 "Engine/",
    // 플러그인은 프로젝트나 엔진 기준 폴더("Plugins/Fishing/"·"Engine/Plugins/Runtime/Water/")다.
    StringView MountLabel(AssetMount mount) const noexcept;
    // 마운트의 소유자다(모르는 번호면 Project).
    AssetMountOwner MountOwner(AssetMount mount) const noexcept;

    // 엔진 소유 마운트인지다(`/Engine`과 엔진 플러그인 — 쓰기에 엔진 쓰기 잠금이 있어야 하고 삭제에
    // force가 있어야 하는 마운트, 4.8절 4).
    bool IsEngineOwned(AssetMount mount) const noexcept {
        return MountOwner(mount) == AssetMountOwner::Engine;
    }

    // 게임 기능 플러그인의 마운트인지다(기술자의 `gameFeature`). 모르는 번호면 거짓이다.
    bool IsGameFeature(AssetMount mount) const noexcept;

    // from의 패키지가 to의 패키지를 참조해도 되는지다(4.8절 5). 같은 마운트는 늘 되고, `/Engine`은
    // 자기만 본다. 엔진 플러그인은 `/Engine`과 기술자에 적은 플러그인을, `/Game`은 `/Engine`과 게임
    // 기능이 아닌 플러그인을, 프로젝트 플러그인은 `/Engine`·`/Game`과 기술자에 적은 플러그인을
    // 본다. 배치에 없는 마운트는 거짓이다.
    bool CanReference(AssetMount from, AssetMount to) const noexcept;

    // 비교 키 key("fishing")의 마운트다. 배치에 없으면 None이다.
    AssetMount FindMount(StringView key) const noexcept;
    // path의 마운트다. 배치에 없으면 None이다.
    AssetMount MountOf(const LogicalPath& path) const noexcept {
        return FindMount(path.MountKey());
    }

    // text가 이 배치에 있는 마운트의 이름만(앞 '/' 포함 — "/Game"·"/fishing", 대소문자 무시)이면 그
    // 마운트, 아니면 None이다. 오류: 할당 실패(잘못된 UTF-8은 None).
    Result<AssetMount> ParseMount(StringView text) const noexcept;

    // 사람이나 파일이 준 경로 텍스트를 읽는다(4.8절 3): ParseLogicalPath와 같고, 마운트가 이 배치에
    // 있어야 하며 표기를 그 마운트의 철자로 맞춘다("/fishing/Rod" → "/Fishing/Rod"). 오류: 규칙
    // 위반과 없는 마운트(UnknownMount)는 InvalidArgument(failure에 사유), 할당 실패(failure는
    // None).
    Result<LogicalPath> ParsePath(StringView text,
                                  LogicalPathFailure* failure = nullptr) const noexcept;

    // 엔진 디렉터리다(없으면 빈 view).
    StringView EngineDirectory() const noexcept {
        return engine_.View();
    }

    StringView ConfigDirectory() const noexcept {
        return config_.View();
    }

    StringView IntermediateDirectory() const noexcept {
        return intermediate_.View();
    }

    StringView SavedDirectory() const noexcept {
        return saved_.View();
    }

    // path의 새 에디터 패키지 파일 경로("<그 마운트 Content>/<Relative>.rasset")를 out에 쓴다(out을
    // 바꾼다). 이름은 path의 NFC 철자다 — 이미 있는 파일의 실제 이름은 색인이 가진다(7.1절 10).
    // 오류: 임시 접미사를 붙인 절대 경로가 MaxNativePathBytes를 넘으면 CapacityExceeded(호출자는
    // InvalidPath로 보고한다), Initialize 전이거나 path의 마운트가 없으면 InvalidArgument, 할당
    // 실패.
    Result<void> TryMakeFilePath(const LogicalPath& path, String& out) const noexcept;

    // mount의 Content 아래 상대 이름(열거·감시가 준 byte 그대로, 구분자 '/', 확장자 포함)을 그
    // 마운트의 논리 경로로 바꾼다. 확장자가 `.rasset`(ASCII 대소문자 무시 — UE와 같다)이 아니면
    // InvalidArgument(failure None — 패키지 파일이 아니다), 이름이 NFC가 아니고
    // FileSystemNormalizesNames가 거짓이면 InvalidArgument(NotNfcOnDisk — 그 NFC 이름으로는 같은
    // 파일을 열 수 없다), 그 밖은 ParseLogicalPath와 같다.
    Result<LogicalPath> TryMakeLogicalPath(AssetMount mount, StringView contentRelative,
                                           LogicalPathFailure* failure = nullptr) const noexcept;
    // mount의 Content 아래 디렉터리 상대 이름("Dir/Sub" — 열거 byte 그대로, 구분자 '/', 확장자
    // 없음)을 폴더 논리 경로("/Game/Dir/Sub")로 바꾼다(7.1절 25 A2j). 규칙은 TryMakeLogicalPath와
    // 같고 확장자만 보지 않는다(빈 이름은 InvalidArgument — Content 자신은 폴더가 아니다).
    Result<LogicalPath> TryMakeFolderPath(AssetMount mount, StringView contentRelative,
                                          LogicalPathFailure* failure = nullptr) const noexcept;

private:
    // 플러그인 마운트 하나다.
    struct PluginMount {
        explicit PluginMount(Allocator& allocator) noexcept;

        String name;    // "/Fishing"
        String key;     // "fishing"
        String content; // "<플러그인>/Content"
        String config;  // "<플러그인>/Config"
        String label;   // "Plugins/Fishing/"
        AssetMountOwner owner = AssetMountOwner::Project;
        bool gameFeature = false;
        // 기술자에 적은 의존 플러그인의 이름 키다.
        Array<String> dependencies;
    };

    // mount의 플러그인이다. 플러그인 마운트가 아니면 nullptr다.
    const PluginMount* FindPlugin(AssetMount mount) const noexcept;
    Result<void> MakePlugin(const PluginMountDesc& desc, PluginMount& out) const noexcept;

    Allocator* allocator_;
    String root_;
    String engine_;
    String gameContent_;
    String engineContent_;
    String engineConfig_;
    String config_;
    String intermediate_;
    String saved_;
    // 이름 키 순서다.
    Array<PluginMount> plugins_;
};

} // namespace rocks
