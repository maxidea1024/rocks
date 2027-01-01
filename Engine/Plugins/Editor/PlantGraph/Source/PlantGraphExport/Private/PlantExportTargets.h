#pragma once

#include <AssetDatabase/AssetService.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <PlantGraph/Nodes/PlantExportSettings.h>
#include <PlantGraph/PlantExportRecord.h>
#include <PlantGraphExport/PlantExportIssue.h>

// 내보낼 에셋의 자리를 정한다(Docs/Design/Foliage 19.2, 19.4절).
namespace rocks::plant {

struct PlantExportTarget {
    explicit PlantExportTarget(Allocator& allocator) noexcept : path(allocator) {
    }

    String path;
    // 고칠 에셋이다. 새로 만들면 null이다.
    AssetId existing{};
};

struct PlantExportTargets {
    explicit PlantExportTargets(Allocator& allocator) noexcept
        : mesh(allocator), skeleton(allocator), physics(allocator), issuePath(allocator) {
    }

    PlantExportTarget mesh;
    PlantExportTarget skeleton;
    PlantExportTarget physics;
    // 메시가 이미 있어 내보내지 않는다(PlantExportPolicy::Skip).
    bool isSkipped = false;
    PlantExportIssue issue = PlantExportIssue::None;
    String issuePath;
    // NotWritable의 까닭이다.
    AssetDiagnostic diagnostic;
};

struct PlantTargetRequest {
    // 그래프의 논리 경로다.
    StringView graph{};
    const PlantExportSettings& settings;
    // 이 노드의 마지막 기록이다. 없으면 null이다.
    const PlantExportRecord* record = nullptr;
    // 물리 에셋을 만든다. 스켈레톤은 settings가 정한다.
    bool needsPhysics = false;
};

// 세 에셋의 경로만 정한다. Append여도 번호를 붙이지 않는다. 쓸 수 없는 경로면 성공하고 issue에
// 적는다. 오류: 할당 실패.
Result<void> NamePlantExport(AssetService& service, const PlantTargetRequest& request,
                             PlantExportTargets& out) noexcept;

// 세 에셋의 경로와 거기 있는 것을 정한다. 아무것도 만들지 않는다. 고칠 에셋은 열어서 저장할 수
// 있는지 본다. 연 것은 부른 쪽이 닫는다. 만들지 않을 것의 경로도 채운다.
//
// 내보낼 수 없는 자리면 성공하고 issue와 issuePath에 적는다.
//
// 오류: 색인이나 별칭을 읽지 못함, 할당 실패.
Result<void> FindPlantExportTargets(AssetService& service, const PlantTargetRequest& request,
                                    PlantExportTargets& out) noexcept;

} // namespace rocks::plant
