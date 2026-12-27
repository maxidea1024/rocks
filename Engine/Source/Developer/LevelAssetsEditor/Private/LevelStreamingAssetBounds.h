#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <World/ComponentAssetBoundsSource.h>

// 레벨 저장이 아직 읽지 않은 메시의 크기를 에셋에서 읽는다(Docs/Design/WorldStreaming 2.5.1절).
namespace rocks::level_detail {

// 처음에는 물어 온 에셋을 모으기만 하고(늘 거짓), Read 뒤에는 읽은 값을 준다.
class ROCKS_LEVELASSETSEDITOR_API LevelStreamingAssetBounds final
    : public ComponentAssetBoundsSource {
public:
    explicit LevelStreamingAssetBounds(Allocator& allocator) noexcept
        : allocator_(allocator), rows_(allocator) {
    }

    bool Find(const AssetId& asset, ComponentBounds& local) noexcept override;

    // 모으는 동안의 할당 실패다.
    Result<void> GatherResult() const noexcept;

    // 모은 에셋을 한 번씩 열어 크기를 읽고, 새로 연 패키지를 닫는다. 읽지 못한 에셋은 한 줄로
    // 알리고 모르는 채 둔다(level은 로그용이다). World 객체를 빌리지 않은 자리에서 부른다. 오류:
    // 할당 실패, 새로 연 패키지를 닫지 못함.
    Result<void> Read(EditorPackageSet& packages, const AssetTypeHookTable* hooks,
                      AssetId level) noexcept;

private:
    struct Row {
        AssetId asset;
        ComponentBounds bounds;
        bool found = false;
        // 읽지 못한 까닭이다(진단용).
        ErrorCode error = ErrorCode::None;
    };

    // 한 에셋을 읽는다. 할당 실패만 오류이고, 그 밖의 실패는 row에 남긴다.
    Result<void> ReadRow(EditorPackageSet& packages, const AssetTypeHookTable* hooks,
                         Row& row) noexcept;
    Result<bool> ReadBounds(EditorPackageSet& packages, const AssetTypeHookTable* hooks,
                            Row& row) noexcept;
    void ReportMissing(AssetId level) const noexcept;

    Allocator& allocator_;
    // Read 뒤에는 에셋 id 순이고 중복이 없다.
    Array<Row> rows_;
    bool gathering_ = true;
    bool failed_ = false;
};

} // namespace rocks::level_detail
