#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/StaticMeshBuilder.h>

#include "StaticMeshLodInputs.h"

// 쿠킹 LOD 입력 하나를 빌드한다(Docs/Design/MeshAnimationAssets 5.7.2절). 쿠킹 처리기, 굽기 LOD,
// 다른 메시의 LOD를 만드는 곳이 함께 쓴다.
namespace rocks::mesh_cook {

struct LodBuildArgs {
    const LodInput* input = nullptr;
    // 제 원본을 빌드하는 입력의 원본이다. 앞 입력을 줄이면 보지 않는다.
    const MeshSource* source = nullptr;
    // 줄일 앞 입력의 빌드 결과다(input->reduceFrom). 제 원본을 빌드하면 보지 않는다.
    const StaticMeshBuildResult* base = nullptr;
    Span<const StringView> slotNames{};
    Span<const MeshBuildSectionInfo> sectionInfo{};
    // null이면 out의 할당기다.
    Allocator* scratch = nullptr;
    WorkerScheduler* scheduler = nullptr;
};

// 원본을 빌드하고 필요하면 줄인다. 앞 입력을 줄이는 LOD는 섹션 정보(머티리얼·그림자)를 결과에
// 덮어쓴다. 오류와 failure는 BuildStaticMeshLod와 같고, 축소가 받지 않는 설정은
// InvalidSetting(InvalidArgument)이다. 실패하면 out은 그대로다.
Result<void> BuildLodInput(const LodBuildArgs& args, StaticMeshBuildResult& out,
                           MeshDiagnostic* failure) noexcept;

} // namespace rocks::mesh_cook
