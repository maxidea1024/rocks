#pragma once

#include <AssetDatabase/AssetService.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <PlantGraphExport/PlantExportIssue.h>

// 만들 에셋의 자리에 무엇이 있는지 본다(Docs/Design/Foliage 19.4절).
namespace rocks::plant {

struct PlantExportTarget {
    explicit PlantExportTarget(Allocator& allocator) noexcept : path(allocator) {
    }

    String path;
    // 고칠 에셋이다. 새로 만들면 null이다.
    AssetId existing{};
};

// 쓸 수 없는 자리와 까닭이다.
struct PlantPlaceProblem {
    explicit PlantPlaceProblem(Allocator& allocator) noexcept : path(allocator) {
    }

    PlantExportIssue issue = PlantExportIssue::None;
    String path;
    // NotWritable의 까닭이다.
    AssetDiagnostic diagnostic;
};

// 메서드는 쓸 수 없는 자리를 만나면 성공하고 problem에 적는다. 그 밖의 오류: 색인이나 별칭을 읽지
// 못함, 할당 실패.
class PlantAssetPlaces {
public:
    PlantAssetPlaces(AssetService& service, PlantPlaceProblem& problem) noexcept
        : service_(service), packages_(service.Packages()), problem_(problem) {
    }

    bool HasIssue() const noexcept {
        return problem_.issue != PlantExportIssue::None;
    }

    Result<void> Stop(PlantExportIssue issue, const PlantExportTarget& target) noexcept;

    // path를 target의 자리로 정한다.
    Result<void> Place(StringView path, PlantExportTarget& target) noexcept;

    // 그 경로를 이미 쓰는 것이다. 없으면 entry가 null이고 issue가 None이다. problem에는 적지
    // 않는다.
    Result<void> Look(const PlantExportTarget& target, const AssetIndexEntry*& entry,
                      PlantExportIssue& issue) noexcept;

    // 고칠 수 있는 종류의 에셋이 있으면 target.existing과 entry에 적는다.
    Result<void> FindExisting(PlantExportTarget& target, TypeId type,
                              const AssetIndexEntry*& entry) noexcept;

    // target의 자리에 있는 asset을 열어 저장할 수 있는지 본다. 연 것은 부른 쪽이 닫는다. approved는
    // 저장하기 전에 다시 이을, 지금은 끊긴 참조다.
    Result<void> CheckWritable(AssetId asset, const PlantExportTarget& target,
                               Span<const EditorApprovedDrop> approved = {}) noexcept;

private:
    AssetService& service_;
    EditorPackageSet& packages_;
    PlantPlaceProblem& problem_;
};

} // namespace rocks::plant
