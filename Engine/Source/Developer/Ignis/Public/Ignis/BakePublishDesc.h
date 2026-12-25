#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Ignis/BakedLightmapAtlas.h>
#include <Ignis/BakedLightmapEntry.h>
#include <IgnisCore/Backend/BakeDepthMapUnitData.h>

namespace rocks {

class AssetDatabaseLock;
class AssetService;
struct BakeExtractResult;
struct BakedVolumeParts;

namespace ignis {

struct BakeResultFile;

} // namespace ignis

// 굽기 결과를 에셋으로 저장하는 입력이다. 가리키는 것은 BakePublisher를 다 쓸 때까지 산다.
struct BakePublishDesc {
    // 편집 중인 프로젝트의 에셋 서비스와, 이미 잡은 그 프로젝트의 쓰기 잠금이다.
    AssetService* assets = nullptr;
    const AssetDatabaseLock* lock = nullptr;
    // 굽기에 쓴 추출 결과와 worker가 쓴 result.rigr이다(BakeWorkerRunResult::file). 추출이
    // Disabled면 빈 자료를 게시한다. 그때 result는 기본값이면 된다.
    const BakeExtractResult* extracted = nullptr;
    const ignis::BakeResultFile* result = nullptr;
    // BakedLightmapBuilder의 Atlases()와 Entries()다. 항목의 값은 PublishLevel을 부르기 전에 모두
    // 차 있으면 된다.
    Span<const BakedLightmapAtlas> atlases;
    Span<const BakedLightmapEntry> entries;
    // ReadBakedDepthMaps가 읽은 것이다.
    Span<const ignis::BakeDepthMapUnitData> depthMaps;
    // ReadBakedVolume이 읽은 것이다. 없으면 볼륨 라이트맵이 없는 결과다.
    const BakedVolumeParts* volume = nullptr;
    // texel 상태 파일을 둘 중간 폴더다(ProjectLayout::IntermediateDirectory). 비어 있으면 쓰지
    // 않는다. 쓰면 result의 할당 통계가 차 있어야 한다.
    StringView intermediateDirectory;
};

} // namespace rocks
