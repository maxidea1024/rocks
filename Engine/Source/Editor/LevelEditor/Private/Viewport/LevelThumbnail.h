#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>
#include <EditorViewport/EditorViewportCamera.h>

namespace rocks::editor {

class LevelViewportTracker;

// 레벨 썸네일의 그리는 법 판이다(AssetThumbnailExtension::version).
inline constexpr uint32 LevelThumbnailVersion = 1;

// viewport 가운데의 정사각형을 imageSize 픽셀 그림에 채우는 카메라다(Docs/Design/RocksStrata
// 52.4절 16). viewSize는 viewport의 물리 픽셀 크기다. 크기가 0이면(아직 배치되지 않음) 카메라를
// 그대로 쓴다.
//   LevelThumbnailCamera(camera, IntVec2(1920, 1080), 256);  // 화각이 세로 화각으로 줄어든다
EditorViewportCamera LevelThumbnailCamera(const EditorViewportCamera& camera, IntVec2 viewSize,
                                          int32 imageSize) noexcept;

// args.asset이 지금 viewport의 세션에 열린 레벨이면 지금 viewport에서 보이는 모습을 찍는
// 일감이다(52.4절 16). 카메라는 부를 때의 것이다. 찍는 동안 레벨이 닫히면 Unsupported로 끝난다.
// viewport 패널의 세션은 일감보다 오래 산다. 오류: 다른 레벨이거나 열린 레벨·viewport가 없음
// Unsupported, 장면 렌더 서비스가 없음 NotReady, 할당 실패.
Result<UniquePtr<AssetThumbnailJob>>
MakeLevelThumbnail(const AssetThumbnailArgs& args, const LevelViewportTracker& viewports) noexcept;

} // namespace rocks::editor
