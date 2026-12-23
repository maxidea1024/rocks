#pragma once

#include <Core/Math/Color.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 메시를 놓는 썸네일의 카메라 방향이다(도 — UE 궤도 -11.25·-157.5).
inline constexpr double MeshThumbnailPitch = -11.25;
inline constexpr double MeshThumbnailYaw = -112.5;

// 썸네일로 찍는 메시의 종류다.
enum class MeshThumbnailKind : uint8 {
    Static,
    // animation이 비면 기본 자세로 선다(물리 없음).
    Skeletal,
};

// 메시 하나를 무대에 놓고 찍는 썸네일의 값이다.
struct MeshThumbnailDesc {
    AssetId mesh{};
    MeshThumbnailKind kind = MeshThumbnailKind::Static;
    // 첫 슬롯에 입힐 머티리얼이다. 비면 메시의 머티리얼 그대로다. 비지 않으면 그 머티리얼을 풀지
    // 못했거나 셰이더를 만들지 못했을 때 실패하고, Surface 도메인이 아니면 Unsupported다.
    AssetId material{};
    // 스킨 메시에 입힐 애니메이션 클립이다. 비지 않으면 클립 한가운데의 자세로 선다. 클립을 읽지
    // 못하면 실패다. 메시와 맞지 않는 클립은 기본 자세다.
    AssetId animation{};
    // 참이면 스킨 메시의 뼈를 메시 위에 boneColor로 그린다.
    bool showsBones = false;
    Color boneColor{};
    // 카메라 방향(도)이다.
    double pitch = MeshThumbnailPitch;
    double yaw = MeshThumbnailYaw;
};

// 메시로 찍는 썸네일 일감을 만든다(Docs/Design/RocksStrata 52.4절 3 — 정적 메시·스킨
// 메시·머티리얼이 함께 쓴다). 무대는 args.stage에서 빌린다. 메시가 로드되면 카메라를 맞추고,
// 콘텐츠와 셰이더가 다 준비된 그림이 나오면 끝난다. 오류: 무대가 없음 NotReady, Actor·컴포넌트
// 만들기의 오류.
//
// 사용 예(편집기 모듈의 만드는 함수):
//   return MakeMeshThumbnail(args, {.mesh = args.asset});
ROCKS_EDITORVIEWPORT_API Result<UniquePtr<AssetThumbnailJob>>
MakeMeshThumbnail(const AssetThumbnailArgs& args, const MeshThumbnailDesc& desc) noexcept;

} // namespace rocks::editor
