#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>

namespace rocks::plant {

// 열린 패키지 위에서 메시 임포트 서비스를 부르는 문맥이다(Docs/Design/Foliage 19.4절). 원본 파일도
// 임포트 기록도 없다. 저장하지 않는다.
//
// 사용 예:
//   PlantExportContext context(packages, allocator);
//   auto mesh = context.AddOutput(meshId, TypeIdOf<StaticMesh>(), isNew);
//   if (mesh) { auto written = ImportStaticMesh(context, mesh.Value(), spec); }
//   ... 실패하면 context.Failure()에 까닭이 있다.
class PlantExportContext final : public AssetImportContext {
public:
    ROCKS_PLANTGRAPHEXPORT_API PlantExportContext(EditorPackageSet& packages,
                                                  Allocator& allocator) noexcept;

    // 이미 연 패키지의 대표 에셋을 출력으로 삼는다. 처음 더한 것이 진단에 적히는 주 출력이다.
    //
    // isNew: 이번에 만든 것인지다. 아니면 임포트가 사람이 고친 것을 지킨다.
    //
    // 오류: 열려 있지 않으면 NotFound, 타입이 다르면 TypeMismatch, 할당 실패.
    ROCKS_PLANTGRAPHEXPORT_API Result<ObjectHandle> AddOutput(AssetId id, TypeId type,
                                                              bool isNew) noexcept;

    const AssetDiagnostic& Failure() const noexcept {
        return failure_;
    }

    Span<const EditorWarning> Warnings() const noexcept {
        return warnings_.View();
    }

    Span<const AssetImportSource> Sources() const noexcept override;
    const void* Options() const noexcept override;
    bool IsReimport() const noexcept override;
    ObjectRegistry& Registry() noexcept override;
    const ObjectAccessContext& Access() const noexcept override;
    Result<ObjectHandle> Output(StringView key, TypeId type) noexcept override;
    Result<BulkDataRef> AddBulk(ObjectHandle output, Array<uint8>&& raw) noexcept override;
    bool IsExistingOutput(ObjectHandle output) const noexcept override;
    Result<PackageBulkSource*> OutputBulk(ObjectHandle output) noexcept override;
    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override;
    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept override;
    Result<void> AddTag(StringView key, StringView value) noexcept override;
    Span<const ImportTag> PreviousTags() const noexcept override;
    Result<ObjectHandle> OpenAsset(AssetId asset) noexcept override;
    Result<ObjectHandle> EditAsset(AssetId asset) noexcept override;
    usize GroupSize() const noexcept override;
    usize GroupIndex() const noexcept override;
    AssetId MemberAsset(usize index) const noexcept override;

private:
    struct OutputAsset {
        AssetId id{};
        TypeId type{};
        ObjectHandle asset{};
        bool isNew = false;
    };

    const OutputAsset* FindOutput(ObjectHandle asset) const noexcept;
    const OutputAsset* FindOutput(AssetId id) const noexcept;
    AssetId MainId() const noexcept;
    Result<ObjectHandle> Refuse(AssetDiagnosticCode code, ErrorCode error,
                                AssetId related) noexcept;

    EditorPackageSet& packages_;
    ObjectAccessContext access_;
    Array<OutputAsset> outputs_;
    Array<EditorWarning> warnings_;
    AssetDiagnostic failure_;
};

} // namespace rocks::plant
