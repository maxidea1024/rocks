#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>

namespace rocks {

class NamePool;
class TypeRegistry;
class WorldSubsystemCatalog;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::tags {

class TagDictionary;

} // namespace rocks::tags

namespace rocks::editor {

class ShellOuterSubsystems;
class ShellSceneRendering;

// 미리보기 World 재료다(편집 레벨 세션이 쓰는 것과 같은 값 — EditorLevelSessionConfig). 모두 이
// 객체와 만든 World보다 오래 산다.
struct ShellPreviewWorldConfig {
    // 필수 — World·LevelAssets 형이 등록된 Registry다.
    TypeRegistry* types = nullptr;
    // 필수 — 장면 연결이 섰는지 본다.
    const ShellSceneRendering* scenes = nullptr;
    // 필수 — 렌더 장면 연결과 AssetManager를 담은 셸 바깥 표다.
    const ShellOuterSubsystems* outer = nullptr;
    // 선택 — 없으면 그 재료 없는 World다(EditorLevelSessionConfig와 같은 규칙).
    NamePool* names = nullptr;
    const tags::TagDictionary* tags = nullptr;
    const WorldSubsystemCatalog* subsystemCatalog = nullptr;
    config::ConfigContext* settings = nullptr;
};

// 셸의 PreviewWorldHost다(Docs/Design/RocksStrata 48.4절 2). 바깥 subsystem은 렌더 장면 연결과
// AssetManager 둘만 보인다 — 편집 World용 Sparks session이 미리보기 World에 묶이지 않는다.
//
// 사용 예(RunShell):
//   ShellPreviewWorlds previews(allocator, {.types = &assets.Types(), .scenes = &scenes,
//                                           .outer = &outerSubsystems, ...});
//   ...ShellAssetEditors(..., {.worlds = &previews, .scenes = &scenes, ...})...
//   previews.UpdateFrames(seconds);   // 장면을 그리기 바로 앞
class ShellPreviewWorlds final : public PreviewWorldHost {
public:
    ShellPreviewWorlds(Allocator& allocator, const ShellPreviewWorldConfig& config) noexcept;

    // 남은 client는 계약 위반이다(Error로 수를 남긴다).
    ~ShellPreviewWorlds() noexcept;

    ShellPreviewWorlds(const ShellPreviewWorlds&) = delete;
    ShellPreviewWorlds& operator=(const ShellPreviewWorlds&) = delete;

    bool IsReady() const noexcept override;
    Result<UniquePtr<World>> MakeWorld(StringView name) noexcept override;
    Result<void> AddFrameClient(PreviewWorldFrameClient& client) noexcept override;
    void RemoveFrameClient(PreviewWorldFrameClient& client) noexcept override;

    // 모든 미리보기의 프레임 갱신을 부른다(더한 순서).
    void UpdateFrames(double seconds) noexcept;

    uint32 FrameClientCount() const noexcept;

private:
    Allocator& allocator_;
    ShellPreviewWorldConfig config_;
    // 만든 World 수다(문맥 id의 아랫자리 — 살아 있는 World끼리 겹치지 않는다).
    uint64 made_ = 0;
    // 갱신을 받는 쪽이다. 갱신 도중에 빠지면 자리를 비웠다가 갱신이 끝난 뒤 지운다.
    Array<PreviewWorldFrameClient*> clients_;
    bool updating_ = false;
};

} // namespace rocks::editor
