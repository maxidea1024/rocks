#pragma once

#include "../../AssetRuntime/Tests/GateStreamedIoTestSupport.h"
#include "../../AssetRuntime/Tests/ManagerTestSupport.h"
#include "../../AssetRuntime/Tests/PrepareTestSupport.h"
#include "FontAssetScene.h"

#include <Core/Containers/Array.h>
#include <Font/FontAssetProvider.h>

// 쿠킹한 글꼴을 AssetManager로 로드하는 시험의 환경이다(Docs/Design/Font 13.8절 C).
namespace rocks::font_test {

// 패키지 하나와 그 sidecar의 byte다.
struct CookedAsset {
    explicit CookedAsset(Allocator& allocator) noexcept : package(allocator), sidecar(allocator) {
    }

    uint64 id = 0;
    Array<uint8> package;
    Array<uint8> sidecar;
};

// scene의 face 객체를 source를 담아 쿠킹한다. source가 비면 서버 쿠킹처럼 원본이 없다.
CookedAsset CookFace(FontAssetScene& scene, uint64 id, ObjectHandle package, ObjectHandle face,
                     Span<const uint8> source, PackageBulkPlacement placement) noexcept;

// scene의 기본 face와 글꼴을 쿠킹한다.
CookedAsset CookFace(FontAssetScene& scene, Span<const uint8> source,
                     PackageBulkPlacement placement) noexcept;
CookedAsset CookFont(FontAssetScene& scene) noexcept;
// scene에 더한 다른 글꼴을 쿠킹한다.
CookedAsset CookFont(FontAssetScene& scene, uint64 id, ObjectHandle package) noexcept;

// 같은 에셋들을 다시 저장한 판이다. assets는 이 객체보다 오래 산다.
struct SavedFonts {
    SavedFonts() noexcept : scene(env) {
    }

    bool Cook(Span<const CookedAsset> assets) noexcept;

    asset_test::AssetEnv env;
    asset_test::LoaderScene scene;
};

struct FontRigOptions {
    // 거짓이면 sidecar 파일이 디스크에 없다.
    bool sidecars = true;
    // 거짓이면 호스트가 파일의 일부를 읽지 못한다.
    bool streamedIo = true;
    // 에디터처럼 새 판으로 바꿀 수 있다.
    bool refreshable = false;
    // 0이 아니면 FacePackage의 한국어 판이다.
    uint64 koreanFace = 0;
    // 0이 아니면 FontPackage의 한국어 판이다.
    uint64 koreanFont = 0;
};

struct FontManagerRig {
    FontManagerRig() noexcept : streamed(env.allocator), emptyManifest(env.allocator), rig(env) {
    }

    // assets를 로드할 수 있는 AssetManager를 띄운다. assets는 이 객체보다 오래 산다.
    bool Start(Span<const CookedAsset> assets, const FontRigOptions& options = {}) noexcept;
    // scene의 sidecar 파일을 놓는다.
    bool AddSidecars(asset_test::LoaderScene& scene) noexcept;
    // id를 끝까지 로드한다. 실패하면 빈 lease다.
    AssetLease Load(uint64 id) noexcept;
    // Font를 로드해 provider로 푼다. 실패하면 null이다.
    UniquePtr<ResolvedFontSpec> Resolve(FontAssetProvider& provider) noexcept;
    // 아무도 쥐지 않은 패키지가 모두 내려갈 때까지 진행한다. 의존은 그것을 쥔 패키지보다 한 번 늦게
    // 내려간다.
    bool Drain() noexcept;
    // saved를 디스크의 내용으로 삼고 id를 새 판으로 바꾼다.
    bool Refresh(SavedFonts& saved, uint64 id) noexcept;

    AssetManager& Manager() noexcept {
        return *rig.manager;
    }

    asset_test::AssetEnv env;
    asset_test::GateStreamedIo streamed;
    asset_test::TestPreparer preparer;
    CookedManifest emptyManifest;
    asset_test::ManagerRig rig;
};

} // namespace rocks::font_test
