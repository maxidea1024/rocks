#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class World;

namespace editor {

class EditorWorldServices;

} // namespace editor

// 지형 component에 구멍을 낼 수 있는지 답한다(Docs/Design/Terrain 8.9.6절 — UE
// ULandscapeComponent::IsLandscapeHoleMaterialValid). component의 구멍 머티리얼, proxy의 구멍
// 머티리얼, component의 머티리얼, proxy의 지형 머티리얼 가운데 처음 있는 것이
// Terrain.VisibilityMask 노드를 가져야 한다. LOD마다의 덮어쓰기는 보지 않는다(UE).
//
// 머티리얼마다 답을 기억한다. 저장하지 않은 편집도 본다. 읽지 못한 머티리얼은 구멍을 낼 수 없는
// 것이고 Warning을 한 번 남긴다. 패키지가 바뀌어도 다시 남기지 않고, 읽힌 뒤 또 읽지 못하면 다시
// 남긴다. 메모리 부족처럼 지나가는 오류는 기억하지 않고 다음에 다시 읽는다.
//
// 사용 예:
//   if (!service.HoleMasks().CanShowHoles(world, components)) { ... 붓을 막는다 ... }
//
// 수명: services를 빌리고 그보다 먼저 부순다. 게임 스레드 전용이고, 서비스 목록이 에셋을 열 수 있는
// 자리에서 World의 객체를 빌리지 않은 채 부른다(EditorWorldServices::OpenAsset).
class ROCKS_TERRAINEDITOR_API TerrainEditorHoleMasks final {
public:
    explicit TerrainEditorHoleMasks(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

    TerrainEditorHoleMasks(const TerrainEditorHoleMasks&) = delete;
    TerrainEditorHoleMasks& operator=(const TerrainEditorHoleMasks&) = delete;

    // components가 모두 구멍을 보일 수 있는지다. 비어 있으면 참이다. 사라진 component와 지형
    // component가 아닌 객체는 거짓이다.
    bool CanShowHoles(World& world, Span<const ObjectHandle> components) noexcept;

    // 기억한 답과 남긴 Warning의 기록을 버린다.
    void Clear() noexcept {
        known_.Clear();
        warned_.Clear();
    }

    // 패키지가 바뀌었다. 머티리얼이 쓰는 함수만 바뀌어도 답이 달라지므로 어느 것이든 모두 버린다.
    void PackagesChanged() noexcept;

    // PackagesChanged가 답을 버렸을 때 부를 콜백이다. 편집 모드가 붓과 패널을 다시 본다. 빈 것을
    // 주면 부르지 않는다. 콜백 안에서 이 객체를 바꾸지 않는다.
    void SetOnDropped(Delegate<void()>&& callback) noexcept {
        onDropped_ = Move(callback);
    }

private:
    bool HasMask(const AssetId& material) noexcept;

    editor::EditorWorldServices& services_;
    HashMap<AssetId, bool, SeededHash<AssetId>> known_{TerrainAllocator()};
    // 읽지 못한다고 알린 머티리얼이다.
    HashSet<AssetId, SeededHash<AssetId>> warned_{TerrainAllocator()};
    Delegate<void()> onDropped_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
