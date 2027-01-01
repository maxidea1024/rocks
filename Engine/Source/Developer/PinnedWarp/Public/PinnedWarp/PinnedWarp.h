#pragma once

#include <Base/Types.h>
#include <Platform/File.h>
#include <ThirdPartyStore/ThirdPartyStore.h>

// 시험이 쓰는 고정한 소프트웨어 Direct3D 장치(WARP)다(Docs/Design/PinnedWarp.ko.md). Windows에 든
// d3d10warp.dll은 OS 판마다 다르고 결함도 다르다. LoadPinnedWarp는 bootstrap이 저장소에 넣은 파일을
// 전체 경로로 먼저 연다. 그 뒤 그 프로세스에서 만드는 D3D11·D3D12 WARP 장치는 모두 이 파일을 쓴다.
//
// 시험 프로그램만 쓴다. 다른 모듈이 참조하면 정책 검사 pinned-warp-use가 거부한다.
//
// 사용 예:
//   if (auto loaded = warp::LoadPinnedWarp(); !loaded) {
//       fprintf(stderr, "%s\n", warp::PinnedWarpMessage(loaded.code));
//       return;                       // 시스템 WARP로 넘어가지 않는다
//   }
//   desc.preferSoftware = true;
//   auto device = graphics::CreateD3D12Device(allocator, desc);
//   warp::LoadedWarp used;
//   if (!warp::QueryLoadedWarp(used) || !warp::IsPinnedWarp(used)) { ... }
//
// 스레드: LoadPinnedWarp는 D3D 장치를 만들기 전에 스레드 하나에서만 부른다. 나머지는 상태를 바꾸지
// 않는다.
namespace rocks::warp {

enum class PinnedWarpCode : uint8 {
    Success,
    // 이 플랫폼이나 아키텍처에는 고정한 WARP가 없다(Windows x64만 있다).
    Unsupported,
    // 저장소 루트가 절대 경로가 아니다.
    InvalidArgument,
    // 저장소에 파일이 없다. bootstrap을 실행해야 한다.
    NotBootstrapped,
    // 저장소 파일의 크기나 해시가 manifest와 다르다.
    DigestMismatch,
    // 저장소 파일을 읽지 못했다(file에 OS 원인). 경로가 너무 긴 경우도 이 값이다.
    ReadFailed,
    // 다른 d3d10warp.dll이 이미 올라와 있다. 장치를 만든 뒤에 불렀거나 다른 코드가 열었다.
    OtherWarpLoaded,
    // Windows가 파일을 올리지 못했다(file에 OS 원인). 개발자 모드가 아닌 Windows에 든 판이 고정한
    // 판과 같거나 더 새것이면 그렇다.
    LoadFailed
};

struct [[nodiscard]] PinnedWarpStatus {
    PinnedWarpCode code = PinnedWarpCode::Success;
    platform::FileStatus file;

    explicit operator bool() const noexcept {
        return code == PinnedWarpCode::Success;
    }
};

// 이 프로세스에 올라온 d3d10warp.dll이다.
struct LoadedWarp {
    // 올라온 파일의 전체 경로(UTF-8)다. 옮길 수 없으면 빈 문자열이다.
    char path[third_party::MaxStorePathBytes]{};
    // 파일 버전의 네 수다(예: 1, 0, 23, 0). 읽지 못하면 모두 0이다.
    uint32 version[4]{};
    // 이름이 d3d10warp.dll인 모듈의 수다. 둘 이상이면 path·version은 먼저 올라온 것이고, 장치가
    // 어느 것을 쓰는지 알 수 없다.
    uint32 count = 0;
};

// 고정한 WARP의 버전이다(manifest version, 예: "1.0.23"). 정적 수명이다. 빌드가 정의를 만든다.
ROCKS_PINNEDWARP_API const char* PinnedWarpVersion() noexcept;

// 빌드 대상 호스트의 고정한 파일이다. 없으면 null이다. 정적 수명이다. 빌드가 정의를 만든다.
ROCKS_PINNEDWARP_API const third_party::StoredFile* PinnedWarpFile() noexcept;

// 사용자에게 보일 영어 안내문이다(정적 수명). NotBootstrapped·DigestMismatch는 bootstrap 명령을
// 담는다.
ROCKS_PINNEDWARP_API const char* PinnedWarpMessage(PinnedWarpCode code) noexcept;

// storeRoot(UTF-8 절대 경로, 길이 지정) 아래의 고정한 파일을 대조하고 연다. 연 파일은 프로세스가
// 끝날 때까지 닫지 않는다. 고정한 판이 이미 올라와 있으면 아무 일도 하지 않고 Success다.
ROCKS_PINNEDWARP_API PinnedWarpStatus LoadPinnedWarp(const char* storeRoot,
                                                     usize storeRootBytes) noexcept;

// 기본 저장소(third_party::GetStoreRoot)에서 연다.
ROCKS_PINNEDWARP_API PinnedWarpStatus LoadPinnedWarp() noexcept;

// 지금 올라온 d3d10warp.dll을 찾아 loaded에 쓴다. 없으면 false이고 loaded는 빈 값이다.
ROCKS_PINNEDWARP_API bool QueryLoadedWarp(LoadedWarp& loaded) noexcept;

// loaded가 고정한 판 하나인지다. 여러 판이 올라왔으면 거짓이다.
ROCKS_PINNEDWARP_API bool IsPinnedWarp(const LoadedWarp& loaded) noexcept;

} // namespace rocks::warp
