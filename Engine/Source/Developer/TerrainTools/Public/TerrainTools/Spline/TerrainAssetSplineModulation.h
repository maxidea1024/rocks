#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Layers/TerrainSplineModulationColorMask.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineModulation.h>
#include <TerrainTools/Spline/TerrainSplineModulationSource.h>
#include <TerrainTools/World/TerrainOpenedAsset.h>

namespace rocks {

// 칠 layer info의 spline 감쇠 변조를 에셋에서 읽는 소스의 공통 부분이다(Docs/Design/Terrain
// 8.12.3절). 에셋을 여는 방법(Open)만 구현마다 다르다: 편집 World는 TerrainEditorSplineModulation,
// 편집 World가 없는 도구는 TerrainPackageSplineModulation이다.
//
// layer info의 값(tiling, bias, scale)은 물을 때마다 읽고, 텍스처의 값은 풀어서 쥐고 있다가
// 텍스처나 channel이 바뀌면 다시 읽는다. 콘솔 변수 terrain.spline_falloff_modulation이 꺼져 있으면
// 변조가 없다.
//
// Find의 오류: 에셋을 열지 못함(Open의 오류), layer info나 Texture2D가 아니면 InvalidArgument,
// 텍스처 패키지가 없어졌거나 원본이 없으면 NotFound(없어진 것은 텍스처를 되살린 뒤 layer info를
// 다시 열거나, 변조를 비우고 저장해야 풀린다), 텍스처에 고른 channel이 없으면 Unsupported(UE도
// 오류다), 텍스처 풀기의 오류, 할당 실패. 읽지 못한 것은 쥐지 않아 다음에 다시 읽는다.
//
// 게임 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainAssetSplineModulation : public TerrainSplineModulationSource {
public:
    TerrainAssetSplineModulation(const TerrainAssetSplineModulation&) = delete;
    TerrainAssetSplineModulation& operator=(const TerrainAssetSplineModulation&) = delete;

    // 돌려준 포인터는 Clear나 같은 layer info의 다음 Find까지 유효하다. PackagesChanged는 값을
    // 그대로 두므로 갱신이 도는 동안 불려도 된다.
    Result<const TerrainSplineModulation*> Find(const AssetId& layerInfo) noexcept override;

    // 에셋 패키지가 바뀌었다. 물은 변조의 텍스처가 packages에 있으면 참이다: 다음 Find가 다시
    // 읽으니 spline을 다시 칠해야 한다. 읽지 못했던 텍스처도 든다. 이미 다시 읽기로 한 것은 세지
    // 않는다. packages가 비면 무엇이 바뀌었는지 모르는 것이라 물은 텍스처 모두다. layer info의
    // 변경은 칠 layer를 쓰는 지형을 찾는 쪽 (TerrainEditorMerge::ReservePaintLayersChanged)이 본다.
    bool PackagesChanged(Span<const AssetId> packages) noexcept;

    // 콘솔 변수가 지난 호출과 달라졌는지다. 그러면 모든 spline을 다시 칠한다.
    bool TakeSettingChange() noexcept;

    // 쥔 텍스처 값을 모두 놓는다.
    void Clear() noexcept {
        entries_.Clear();
    }

protected:
    TerrainAssetSplineModulation() noexcept = default;
    ~TerrainAssetSplineModulation() = default;

private:
    // asset 패키지를 열고(열린 패키지면 찾기만 한다) 대표 에셋을 찾는다. 성공하면 set은 null이
    // 아니다. 다른 문맥(ObjectAccessScope)에서 불릴 수 있다.
    virtual Result<TerrainOpenedAsset> Open(const AssetId& asset) noexcept = 0;

    // 칠 layer info 하나의 변조다.
    struct Entry {
        AssetId layerInfo;
        AssetId texture;
        TerrainSplineModulationColorMask channel = TerrainSplineModulationColorMask::Red;
        // samples가 비었으면 아직 읽지 못했다.
        TerrainSplineModulation modulation;
        // 텍스처가 바뀌었다. 다음 Find가 다시 읽는다.
        bool isStale = false;
    };

    // layerInfo의 지금 값을 entry에 담는다. 변조가 없으면 entry.texture가 null이다.
    Result<void> ReadValues(const AssetId& layerInfo, Entry& entry) noexcept;

    // entry의 텍스처를 풀어 담는다.
    Result<void> ReadSamples(Entry& entry) noexcept;

    // layerInfo의 자리다. 없으면 Size()다.
    usize IndexOf(const AssetId& layerInfo) const noexcept;

    // Find가 돌려준 포인터가 다른 layer를 더해도 그대로여야 하므로 하나씩 만든다.
    Array<UniquePtr<Entry>> entries_{TerrainAllocator()};
    bool wasEnabled_ = true;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
