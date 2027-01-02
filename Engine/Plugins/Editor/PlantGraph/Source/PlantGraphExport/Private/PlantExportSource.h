#pragma once

#include "PlantAssetPlaces.h"

#include <AssetDatabase/AssetService.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <PlantGraph/PlantBarkRecord.h>
#include <PlantGraph/PlantExportRecord.h>
#include <PlantGraph/PlantGraphInstance.h>
#include <PlantGraphTools/Export/PlantBarkSheetNodes.h>
#include <PlantGraphTools/Export/PlantExportNodes.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Parameters/PlantResolvedDocument.h>

// 내보낼 것을 식물 그래프나 그 인스턴스에서 읽는다(Docs/Design/Foliage 21.7, 21.9절).
namespace rocks::plant {

// 인스턴스의 시트나 Subgraph 안의 시트를 구워 넣을 머티리얼이다. 그래프의 머티리얼을 부모로 한다.
struct PlantSheetMaterial {
    explicit PlantSheetMaterial(Allocator& allocator) noexcept
        : parent(allocator), path(allocator), problem(allocator) {
    }

    // 노드가 가리키는 그래프의 머티리얼이다. null이면 만들지 않는다.
    SoftObjectRef<MaterialInstance> parent;
    // 그래프에 바로 있는 시트면 거짓이다. 노드가 가리키는 머티리얼에 그대로 굽는다.
    bool isSeparate = false;
    String path;
    AssetId id{};
    bool isThere = false;
    // 쓸 수 없는 자리의 까닭이다.
    PlantPlaceProblem problem;
};

// 에셋을 열면 빌린 그래프를 쓸 수 없으므로 내용을 복사해 둔다.
struct PlantExportSource {
    explicit PlantExportSource(Allocator& allocator) noexcept
        : resolved(allocator), problems(allocator), warnings(allocator), exports(allocator),
          sheets(allocator), sheetUses(allocator), sheetMaterials(allocator),
          missingMaterials(allocator), records(allocator), sheetRecords(allocator) {
    }

    struct SheetUse {
        usize exportNode = 0;
        usize sheet = 0;
    };

    // index번째 Export 노드가 at번째 시트를 쓰는지다.
    bool UsesSheet(usize index, usize at) const noexcept {
        for (const SheetUse& use : sheetUses) {
            if (use.exportNode == index && use.sheet == at) {
                return true;
            }
        }

        return false;
    }

    // 기록을 남길 PlantGraph나 PlantGraphInstance다.
    ObjectHandle owner{};
    bool isInstance = false;
    // 밖으로 낸 값을 넣은 문서와 넣다가 찾은 문제다.
    PlantResolvedDocument resolved;
    Array<PlantGraphProblem> problems;
    // 결과는 나오지만 알릴 것이다. 영어 문장이다.
    Array<String> warnings;
    // 설정의 폴더와 이름은 인스턴스의 것으로 바꾼 뒤다.
    Array<PlantExportNode> exports;
    // exports가 쓰는 시트다. 하나씩만 든다. 그래프와 똑같아 함께 쓰는 시트는 없다.
    Array<PlantBarkSheetNode> sheets;
    Array<SheetUse> sheetUses;
    // sheets마다 하나다.
    Array<PlantSheetMaterial> sheetMaterials;
    // 그 가운데 지금 없는 것이다.
    Array<AssetId> missingMaterials;
    Array<PlantExportRecord> records;
    Array<PlantBarkRecord> sheetRecords;
};

// 에셋의 논리 경로다. 어디에도 없으면 비운다. 오류: 할당 실패.
Result<void> NamePlantAsset(AssetService& service, AssetId asset, String& out) noexcept;

// 문제를 사람이 읽을 영어 문장으로 쓴다. Subgraph 안의 것이면 안쪽 그래프와 노드도 적는다. 오류:
// 할당 실패.
Result<void> DescribePlantProblem(AssetService& service, const PlantGraphProblem& problem,
                                  StringBuilder<>& out) noexcept;

// id의 PlantGraph나 PlantGraphInstance를 out에 읽는다. 연 것은 부른 쪽이 닫는다. isCheck면 아직
// 없는 머티리얼을 문서에 넣지 않는다.
//
// 오류: 여는 오류, 두 종류가 아니면 TypeMismatch, 그래프를 정하지 않은 인스턴스 NotFound, 넣을 수
// 없는 값 InvalidArgument(problems에 까닭이 있다), 할당 실패.
Result<void> ReadPlantExportSource(AssetService& service, const PlantGraphNodeRegistry& nodes,
                                   AssetId id, bool isCheck, PlantExportSource& out) noexcept;

} // namespace rocks::plant
