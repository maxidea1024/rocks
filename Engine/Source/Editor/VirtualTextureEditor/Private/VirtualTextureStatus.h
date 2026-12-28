#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureStatusIssue.h"
#include "VirtualTextureStatusQueries.h"
#include "VirtualTextureVolumeList.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class World;

} // namespace rocks

namespace rocks::editor {

class VolumePainterSearches;

// 가상 텍스처를 쓰는 객체의 문제를 찾는다(Docs/Design/VirtualTexture 9.1.3절). World와 열린
// 패키지를 읽기만 한다. 아직 읽는 중이라 모르는 것은 문제로 치지 않는다.
//
// 사용 예:
//   VirtualTextureStatus status(world, packages, painters, queries);
//   if (auto begun = status.Begin(); !begun) { return begun; }
//   Array<VirtualTextureStatusIssue> issues(allocator);
//   (void)status.Check(volumeComponent, issues);
class VirtualTextureStatus {
public:
    // 넷은 이 객체보다 오래 산다. painters는 다음에 볼 때 다시 준다. Actor가 많은 World에서는
    // 볼륨에 그리는 물체를 여러 번에 나눠 찾기 때문이다.
    VirtualTextureStatus(World& world, EditorPackageSet& packages, VolumePainterSearches& painters,
                         const VirtualTextureStatusQueries& queries) noexcept
        : world_(world), packages_(packages), painters_(painters), queries_(queries) {
    }

    VirtualTextureStatus(const VirtualTextureStatus&) = delete;
    VirtualTextureStatus& operator=(const VirtualTextureStatus&) = delete;

    // World의 볼륨을 읽고 painters의 새 차례를 시작한다. Check보다 먼저 부르고, World가 바뀌었으면
    // 다시 부른다. World 객체를 빌리지 않은 자리에서 부른다. 오류: VirtualTextureVolumeList::Read의
    // 것.
    Result<void> Begin() noexcept;

    // target의 문제를 out에 더한다. target은 가상 텍스처 볼륨, 물체, 지형의 Actor(TerrainProxy)
    // 가운데 하나다. 그 밖의 것과 가상 텍스처를 쓰지 않는 물체에는 문제가 없다. 오류: 객체를 읽지
    // 못함, 할당 실패.
    Result<void> Check(ObjectHandle target, Array<VirtualTextureStatusIssue>& out) noexcept;

    // 볼륨에 그리는 물체를 아직 찾는 중이라 다음에 이어서 보아야 하는지다. Begin이 지운다.
    bool IsSearching() const noexcept {
        return isSearching_;
    }

private:
    struct Drawer;

    Result<void> CheckVolume(const VirtualTextureVolumeFacts& volume,
                             Array<VirtualTextureStatusIssue>& out) noexcept;
    Result<void> CheckTerrainFit(const VirtualTextureVolumeFacts& volume,
                                 Array<VirtualTextureStatusIssue>& out) const noexcept;
    Result<void> ReadPrimitive(ObjectHandle primitive, Drawer& out) const noexcept;
    Result<void> ReadTerrain(ObjectHandle proxy, Drawer& out) const noexcept;
    // 지형 component 하나의 범위와 머티리얼을 더한다.
    Result<void> AddTerrainPart(ObjectHandle component, Drawer& out) const noexcept;
    Result<void> CheckDrawer(const Drawer& drawer,
                             Array<VirtualTextureStatusIssue>& out) const noexcept;
    // drawer가 texture의 페이지에 그려지지 않는 까닭을 찾는다. 그려지거나 모르면 비어 있다. used는
    // volumes_.FindUsed(texture)다. traits는 아는 머티리얼의 것이고, 모르는 것이 있으면
    // knowsMaterials가 거짓이다.
    Optional<VirtualTextureStatusProblem>
    FindEntryProblem(const Drawer& drawer, AssetId texture, const VirtualTextureVolumeFacts* used,
                     Span<const material::MaterialShaderTraitsFixed> traits,
                     bool knowsMaterials) const noexcept;
    // 새로 만들어 아직 파일이 없는 에셋인지다.
    bool IsUnsaved(AssetId texture) const noexcept;

    World& world_;
    EditorPackageSet& packages_;
    VolumePainterSearches& painters_;
    const VirtualTextureStatusQueries& queries_;
    VirtualTextureVolumeList volumes_;
    bool isSearching_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
