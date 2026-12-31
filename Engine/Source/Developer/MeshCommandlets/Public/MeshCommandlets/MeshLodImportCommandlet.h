#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::commandlet_host {

struct AssetCommandContext;

inline constexpr StringView MeshLodImportName = "asset-import-lod";

// asset-import-lod의 문맥이다. 가리키는 것은 명령보다 오래 산다.
//
//   constexpr StringView Readers[] = {"GltfImporter", "UsdImporter"};
//   MeshLodCommandContext context{&assetContext, Readers};
//   registry.Register({MeshLodImportName, "...", &RunMeshLodImportCommand, &context});
struct MeshLodCommandContext {
    const AssetCommandContext* assets = nullptr;
    // 메시 파일 읽기를 MeshFileReaderRegistry에 올리는 모듈의 이름이다. 에셋 세션은 임포터
    // 플러그인을 시작하지 않으므로 명령이 시작한다.
    Span<const StringView> readerModules{};
};

// asset-import-lod <path|AssetId> <lod> <source> [--project=<dir>] [--wait=<초>]
//
// 정적 메시의 LOD 하나를 메시 파일에서 넣고 저장한다(Docs/Design/MeshEditor 10.15절). lod가 지금
// LOD 수와 같으면 끝에 더하고, 작으면 바꾼다. 바꿀 때 화면 크기, 빌드 설정, 이름이 같은 섹션의 값은
// 지킨다. LOD 0은 asset-reimport로 바꾼다. 표준 출력은 `asset-import-lod: <path> <AssetId>`다.
//
//   asset-import-lod /Game/Trees/SM_Pine 1 Export/SM_Pine_1.glb
//
// context는 MeshLodCommandContext다. 종료 코드: 0 저장함(경고가 있어도), 1 실패(디스크의 메시는
// 그대로), 2 사용법 오류. 오류: 문맥 없음 InvalidArgument, 메모리 부족, 출력 실패.
ROCKS_MESHCOMMANDLETS_API Result<int32> RunMeshLodImportCommand(void* context,
                                                                Span<const StringView> args,
                                                                CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
