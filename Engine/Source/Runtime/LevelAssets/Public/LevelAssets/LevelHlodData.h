#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssets/HlodActorRecord.h>
#include <LevelAssets/HlodCellRecord.h>
#include <LevelAssets/HlodGridRecord.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class LevelAsset;

// LevelHlodData의 형식 번호다. 칸의 뜻을 바꾸면 올린다.
inline constexpr uint32 LevelHlodDataFormatVersion = 1;

// 레벨 하나의 HLOD 굽기 결과다(Docs/Design/Hlod 2.4절). LevelAsset::hlodData가 Soft로 가리킨다. 이
// 에셋의 저장이 굽기의 확정이다. 쿠킹이 읽어 셀로 나누고, 게임에는 이 에셋이 없다.
//
// id는 레벨의 id에서 나온다(LevelHlodDataId). 그래서 어느 자료가 이 레벨의 것인지 고를 일이 없고,
// 복사한 레벨은 원본의 자료를 자기 것으로 쓰지 않는다.
//
// 표의 규칙(Validate가 본다):
// - grids: 단계 순. 이름은 비지 않고 서로 다르다. 크기와 범위는 1 이상이고
//   원점은 유한하다.
// - cells: (단계, cell) 순, 겹치지 않는다.
// - actors: (단계, sourceCell, layer) 순, 겹치지 않는다. sourceCell은 같은 단계의 cells에 있고
//   grid는 같은 단계의 격자다.
// - publishId가 비었으면 굽지 않은 것과 같고 나머지도 모두 비어 있다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_LEVELASSETS_API LevelHlodData final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit LevelHlodData(Allocator& allocator) noexcept
        : hlodLevel(allocator), grids(allocator), cells(allocator), actors(allocator) {
    }

    // 확정할 때마다 새로 만드는 번호다.
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "HLOD Data") Guid publishId;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "HLOD Data")
    uint32 formatVersion = LevelHlodDataFormatVersion;
    // HlodActor만 든 레벨이다. 대신이 하나도 없으면 비어 있다.
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "HLOD Data")
    SoftObjectRef<LevelAsset> hlodLevel;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "HLOD Data") Array<HlodGridRecord> grids;
    // 상한은 LevelAsset::streamingCells와 같다.
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, MaxElements = 1048576, Category = "HLOD Data")
    Array<HlodCellRecord> cells;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, MaxElements = 1048576, Category = "HLOD Data")
    Array<HlodActorRecord> actors;

    // 형식 번호와 표의 규칙을 본다. 객체를 바꾸지 않는다. 오류: 어긋나면 CorruptData. 저장하기
    // 전과 쿠킹·굽기가 읽은 뒤에 부른다.
    Result<void> Validate() const noexcept;
};

// level의 굽기 결과가 갖는 에셋 id다. 같은 레벨이면 늘 같다.
ROCKS_LEVELASSETS_API AssetId LevelHlodDataId(AssetId level) noexcept;

// 층 layer가 셀 sourceCell을 대신하게 만든 HlodActor의 entity다. 다시 구워도 같다.
ROCKS_LEVELASSETS_API Guid HlodActorEntityId(AssetId layer, const Guid& sourceCell) noexcept;

} // namespace rocks
