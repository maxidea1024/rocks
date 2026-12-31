#pragma once

#include "MeshLodImportArguments.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetDatabase/AssetImportFile.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class MeshFileReaderRegistry;
class StaticMesh;

} // namespace rocks

namespace rocks::commandlet_host {

// asset-import-lod 한 번의 일이다(Docs/Design/MeshEditor 10.15절). 읽기와 검사를 모두 끝낸 뒤
// 메시를 고치고 저장한다. 쓰기 잠금을 잡은 session 하나에 한 번 부른다.
class MeshLodImportRun {
public:
    MeshLodImportRun(EditSession& session, Span<const StringView> readerModules,
                     const MeshLodImportArguments& arguments, CommandletOutput& output) noexcept;

    // 종료 코드다. 실패한 까닭은 output에 쓴다.
    Result<int32> Run() noexcept;

private:
    // 단계 하나다. ContinueCommand면 다음 단계로 간다.
    Result<int32> OpenMesh() noexcept;
    Result<int32> ReadSource() noexcept;
    Result<int32> ReadPreviousSections() noexcept;
    Result<int32> WriteLod() noexcept;
    Result<int32> SaveMesh() noexcept;

    // 플러그인을 시작해 읽기 등록부를 찾는다. 거짓이면 failure를 채웠다.
    bool FindReaders(const MeshFileReaderRegistry*& out, Result<int32>& failure) noexcept;
    // mesh_의 값에 use(StaticMesh&)를 부른다.
    template <typename Use>
    Result<void> VisitMesh(Use use) noexcept;
    // `asset-import-lod: <오류>: <target>: <reason>` 줄이다. 메모리 부족이면 그 오류로 끝난다.
    Result<int32> Refuse(ErrorCode error, StringView target, StringView reason) noexcept;
    Result<int32> Warn(StringView target, StringView reason) noexcept;

    EditSession& session_;
    Span<const StringView> readerModules_;
    const MeshLodImportArguments& arguments_;
    CommandletOutput& output_;
    Allocator& allocator_;

    AssetId id_{};
    ObjectHandle package_{};
    ObjectHandle mesh_{};
    // 고치기 전 LOD의 수다.
    uint32 lodCount_ = 0;
    bool hasLodGroup_ = false;
    AssetImportFile file_;
    mesh_import::InterchangeMesh read_;
    // 바꾸기 전 그 LOD의 섹션 이름이다.
    Array<String> previousGroups_;
};

} // namespace rocks::commandlet_host
