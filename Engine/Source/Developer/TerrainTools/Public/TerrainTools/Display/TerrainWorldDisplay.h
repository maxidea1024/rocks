#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Render/TerrainViewMode.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Display/TerrainBrushDisplay.h>
#include <TerrainTools/Display/TerrainContributionTarget.h>
#include <TerrainTools/Display/TerrainLayerColorSource.h>
#include <TerrainTools/Display/TerrainToolDisplay.h>

namespace rocks {

class World;

namespace terrain {
class TerrainDisplayScene;
}

// World 하나에 있는 지형의 편집 표시다(Docs/Design/Terrain 7.8절 — UE FLandscapeComponentSceneProxy
// 의 편집 그리기와 GLandscapeViewMode). 보기 모드, 선택 영역, 고른 component, mask, 붓을 받아
// component마다 무엇을 그릴지 정하고 TerrainComponent::SetEditorDisplay로 보낸다.
//
// - 입력 함수는 값을 적기만 한다. 장면은 Update()가 프레임에 한 번 바꾼다.
// - 선택과 영역은 여기에 넣지 않는다. TerrainInfo::Selection()을 읽는다.
// - 편집 view에만 보인다. 저장하지 않고 component의 필드와 undo 기록도 바꾸지 않는다.
// - 렌더 연결이 없으면 기다렸다가 연결이 생기면 보인다.
//
// 사용 예:
//   TerrainWorldDisplay display(world, layerColors);
//   display.SetViewMode(TerrainViewMode::Lod);
//   display.SetToolsActive(true);
//   (void)display.SetBrush(terrainGuid, brush);   // 마우스가 움직일 때마다
//   display.Update();                             // 프레임마다, 병합 처리 뒤
//
// 수명: World와 colors가 더 오래 살아야 한다. 파괴하면 표시를 모두 걷는다. 스레드: World의 게임
// 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainWorldDisplay final {
public:
    TerrainWorldDisplay(World& world, TerrainLayerColorSource& colors) noexcept;
    ~TerrainWorldDisplay();
    TerrainWorldDisplay(const TerrainWorldDisplay&) = delete;
    TerrainWorldDisplay& operator=(const TerrainWorldDisplay&) = delete;

    // 보기 모드다. LayerDebug와 LayerContribution은 편집 모드가 켜져 있을 때만 보인다.
    void SetViewMode(TerrainViewMode mode) noexcept;

    TerrainViewMode ViewMode() const noexcept {
        return inputs_.viewMode;
    }

    // 지형 편집 모드가 켜져 있는지다. 꺼져 있으면 선택, mask, 붓이 보이지 않는다.
    void SetToolsActive(bool active) noexcept;

    void SetToolDisplay(const TerrainToolDisplay& display) noexcept;

    // 원형 붓을 terrainGuid 지형 위에 보인다. component 붓은 사라진다. 오류(앞 붓 그대로): null
    // GUID, 유한하지 않은 값, 0 이하의 반경, 0–1 밖의 falloff, 그림과 크기가 다른 자리
    // InvalidArgument.
    Result<void> SetBrush(const Guid& terrainGuid, const TerrainBrushDisplay& brush) noexcept;

    // component 붓이 가리키는 component를 보인다. canPaint가 거짓이면 빨간색이다. 원형 붓은
    // 사라진다. 오류(앞 붓 그대로): null GUID나 null handle InvalidArgument, 할당 실패.
    Result<void> SetComponentBrush(const Guid& terrainGuid, Span<const ObjectHandle> components,
                                   bool canPaint) noexcept;
    void ClearBrush() noexcept;

    // Layer Debug에서 terrainGuid 지형의 layerName을 보일 색이다. channels는 RedChannel,
    // GreenChannel, BlueChannel의 합이고 0이면 보이지 않는다(처음 값). 한 색에 layer가 둘이면
    // component 배치의 뒤쪽이 보인다. 오류(그대로): null GUID나 빈 이름, 모르는 bit
    // InvalidArgument, 할당 실패.
    static constexpr uint8 RedChannel = 1;
    static constexpr uint8 GreenChannel = 2;
    static constexpr uint8 BlueChannel = 4;
    Result<void> SetLayerDebugChannels(const Guid& terrainGuid, Name layerName,
                                       uint8 channels) noexcept;

    // Layer Contribution이 보일 대상이다. 다른 지형은 기여가 없는 것으로 보인다.
    void SetContribution(const Guid& terrainGuid, const TerrainContributionTarget& target) noexcept;

    // 칠 layer의 표시 색이 바뀌었을 수 있다. 다음 Update()가 색을 다시 묻는다.
    void LayerColorsChanged() noexcept;

    // 바뀐 것을 장면에 보낸다. 프레임마다 병합 처리 뒤에 부른다. 실패한 component는 앞 표시를 두고
    // Error를 한 번 남기며, 입력이나 그 component가 바뀔 때 다시 한다.
    void Update() noexcept;

    // 표시를 모두 걷고 만든 머티리얼과 텍스처를 놓는다. 입력은 남아 다음 Update()가 다시 보인다.
    void Clear() noexcept;

    // Layer Debug에서 layer 하나를 보일 색이다.
    struct LayerChannels {
        Guid terrain{};
        Name layerName;
        uint8 channels = 0;
    };

    // Update()가 읽는 입력이다.
    struct Inputs {
        TerrainViewMode viewMode = TerrainViewMode::Normal;
        bool toolsActive = false;
        TerrainToolDisplay tool{};
        // 붓이 있는 지형이다(없으면 null).
        Guid brushTerrain{};
        // 원형 붓이다(없으면 component 붓).
        Optional<TerrainBrushDisplay> circle;
        HashSet<ObjectHandle> brushComponents{TerrainAllocator()};
        bool canPaintComponents = true;
        Array<LayerChannels> debugChannels{TerrainAllocator()};
        Guid contributionTerrain{};
        TerrainContributionTarget contribution{};
        // 바뀔 때마다 오른다: 붓 말고 나머지, 붓, 기여 대상, layer 색.
        uint64 stateRevision = 1;
        uint64 brushRevision = 1;
        uint64 contributionRevision = 1;
        uint64 colorRevision = 1;
    };

    // 지금까지 받은 입력이다(시험과 진단). 다음 Update()가 보일 것이고, 참조는 이 객체와 함께 산다.
    const Inputs& CurrentInputs() const noexcept {
        return inputs_;
    }

private:
    bool WantsDisplay() const noexcept;

    World& world_;
    TerrainLayerColorSource& colors_;
    Inputs inputs_;
    // 보일 것이 있는 동안만 있다.
    UniquePtr<terrain::TerrainDisplayScene> scene_;
    // scene_을 만들지 못한 입력 번호다(같은 입력으로 프레임마다 다시 하지 않는다).
    uint64 failedState_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
