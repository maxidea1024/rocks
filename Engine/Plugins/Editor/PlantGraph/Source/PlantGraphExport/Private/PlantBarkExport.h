#pragma once

#include "PlantBarkMaterial.h"
#include "PlantBarkSource.h"
#include "PlantExportReport.h"
#include "PlantExportSource.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <PlantGraph/PlantBarkRecord.h>
#include <PlantGraphExport/PlantExporter.h>
#include <PlantGraphTools/Export/PlantBarkSheetNodes.h>
#include <PlantGraphTools/Surface/PlantBarkLayout.h>
#include <PlantGraphTools/Surface/PlantBarkPainter.h>

namespace rocks::plant {

// 채널의 이름이다. 구운 그림의 이름 끝에 붙는다.
StringView PlantBarkChannelName(const PlantBarkTexture& texture) noexcept;

// 구운 그림들의 이름의 앞부분이다: <폴더>/<이름>. 오류: 할당 실패.
Result<void> NamePlantBark(const ProjectLayout& layout, StringView graph,
                           const PlantBarkSheetSettings& settings, String& out) noexcept;

// Bark Sheet 노드 하나를 텍스처로 굽고 머티리얼에 넣는다(Docs/Design/Foliage 20.6, 20.7절). Check
// 다음에 Bake를 한 번 부른다. 연 것은 부른 쪽이 닫는다.
//
// 결과는 item에 적는다. 시트의 잘못이나 에셋의 문제면 성공하고 item이 Failed다. 두 함수의 오류:
// 취소, 할당 실패.
class PlantBarkExport : PlantExportReport {
public:
    struct Settings {
        AssetService& service;
        // 쓰지 않으면 null이다.
        const AssetDatabaseLock* lock;
        const PlantExportOptions& options;
        const PlantBarkSheetNode& sheet;
        // 이 그래프가 적은 이 노드의 기록이다. 없으면 null이다.
        const PlantBarkRecord* record;
        // 인스턴스가 만들 머티리얼이다. 그래프면 null이다.
        const PlantSheetMaterial* material;
        // 값을 바꾼 에셋을 더한다.
        Array<AssetId>& changed;
    };

    PlantBarkExport(const Settings& settings, PlantExportItem& item, Allocator& allocator) noexcept;

    // 원본과 자리와 머티리얼을 본다. 아무것도 바꾸지 않는다.
    Result<void> Check() noexcept;
    Result<void> Bake() noexcept;

    // 그래프에 적을 새 기록이다. HasRecord일 때만 쓴다.
    const PlantBarkRecord& Record() const noexcept {
        return next_;
    }

    bool HasRecord() const noexcept {
        return hasRecord_;
    }

private:
    // 구울 그림 한 장이다.
    struct Picture {
        explicit Picture(Allocator& allocator) noexcept : name(allocator), target(allocator) {
        }

        PlantBarkChannel channel = PlantBarkChannel::BaseColor;
        String name;
        PlantBarkFormat format;
        PlantExportTarget target;
        // 기록에 있는 그림이다. 없으면 null이다.
        AssetId recorded{};
        // 쓸 에셋이다.
        AssetId id{};
        ObjectHandle object{};
        bool isSaved = false;
    };

    Result<void> Examine() noexcept;
    Result<void> ReadSources() noexcept;
    Result<void> CollectPictures() noexcept;
    Result<void> FindTargets() noexcept;
    Result<void> FindTarget(PlantAssetPlaces& places, Picture& picture) noexcept;
    // 이 노드가 path에 처음 만드는 그림의 번호다. 기록을 남기지 못했어도 다음에 우리 것인 줄 안다.
    Result<AssetId> NewPictureId(StringView path) const noexcept;
    bool IsFree(AssetId id) const noexcept;
    Result<void> ReadMaterial() noexcept;
    // 만들거나 부모를 바꿀 인스턴스의 머티리얼이다. 아니면 null이다.
    const PlantSheetMaterial* OwnMaterial() const noexcept {
        return settings_.material != nullptr && !settings_.material->id.IsNull()
                   ? settings_.material
                   : nullptr;
    }

    // 인스턴스의 머티리얼이 그래프의 것을 부모로 하는지다.
    Result<bool> HasRightParent(const PlantSheetMaterial& made) noexcept;
    Result<void> SetParent(const PlantSheetMaterial& made) noexcept;
    Result<void> MatchParameter(const Picture& picture, bool& isMatched) noexcept;
    Result<void> CheckWritable() noexcept;
    ContentHash Fingerprint() const noexcept;
    bool IsUnchanged() const noexcept;
    // strip에서 picture의 채널의 그림이다. 없으면 null이다.
    const PlantBarkTexture* FindTexture(const PlantBarkStrip& strip,
                                        const Picture& picture) const noexcept;

    Result<void> Write() noexcept;
    Result<void> OpenPicture(Picture& picture) noexcept;
    Result<void> Paint(Picture& picture) noexcept;
    Result<void> PaintStrip(PlantBarkPainter& painter, const Picture& picture,
                            usize strip) noexcept;
    Result<void> ShowPictures() noexcept;
    Result<void> Save(AssetId id, StringView path) noexcept;
    Result<void> SaveAll() noexcept;
    // isWhole이 아니면 저장한 그림만 적고 다음에 다시 굽게 한다.
    Result<void> MakeRecord(bool isWhole) noexcept;

    Settings settings_;
    EditorPackageSet& packages_;
    // 띠마다, 그 그림마다의 원본이다.
    Array<PlantBarkSource> sources_;
    Array<usize> firstSource_;
    Array<PlantBarkArea> areas_;
    Array<Picture> pictures_;
    PlantBarkMaterial material_;
    String materialPath_;
    ContentHash fingerprint_{};
    bool needsBaking_ = false;
    bool needsMaterial_ = false;
    PlantBarkRecord next_;
    bool hasRecord_ = false;
};

} // namespace rocks::plant
