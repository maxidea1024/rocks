#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 썸네일로 찍는 메시의 종류다.
enum class MeshThumbnailKind : uint8 {
    Static,
    // 기본 자세로 선다(애니메이션·물리 없음).
    Skeletal,
};

// 메시 하나를 무대에 놓고 찍는 썸네일의 값이다.
struct MeshThumbnailDesc {
    AssetId mesh{};
    MeshThumbnailKind kind = MeshThumbnailKind::Static;
    // 첫 슬롯에 입힐 머티리얼이다. 비면 메시의 머티리얼 그대로다. 비지 않으면 그 머티리얼을 풀지
    // 못했거나 셰이더를 만들지 못했을 때 실패하고, Surface 도메인이 아니면 Unsupported다.
    AssetId material{};
    // 카메라 방향(도)이다.
    double pitch = 0.0;
    double yaw = 0.0;
};

// 메시로 찍는 썸네일 일감을 만든다(Docs/Design/RocksStrata 52.4절 3 — 정적 메시·스킨
// 메시·머티리얼이 함께 쓴다). 무대는 args.stage에서 빌린다. 메시가 로드되면 카메라를 맞추고,
// 콘텐츠와 셰이더가 다 준비된 그림이 나오면 끝난다. 오류: 무대가 없음 NotReady, Actor·컴포넌트
// 만들기의 오류.
//
// 사용 예(편집기 모듈의 만드는 함수):
//   return MakeMeshThumbnail(args, {.mesh = args.asset, .pitch = -11.25, .yaw = -112.5});
ROCKS_EDITORVIEWPORT_API Result<UniquePtr<AssetThumbnailJob>>
MakeMeshThumbnail(const AssetThumbnailArgs& args, const MeshThumbnailDesc& desc) noexcept;

} // namespace rocks::editor
