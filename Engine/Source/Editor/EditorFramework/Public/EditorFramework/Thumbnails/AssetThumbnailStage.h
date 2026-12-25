#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <Object/ObjectHandle.h>
#include <UiCore/Rendering/UiTexture.h>
#include <World/World.h>

namespace rocks::editor {

// 썸네일 무대에 놓은 대상을 보는 자세다.
struct AssetThumbnailPose {
    // 대상의 World 경계와 경계 구 반지름(cm)이다.
    Box<double> bounds{};
    double radius = 0.0;
    // 카메라 방향(도)이다.
    double pitch = 0.0;
    double yaw = 0.0;
};

// 장면으로 그리는 썸네일이 돌려 쓰는 무대다(Docs/Design/RocksStrata 52.4절 3). World 하나와
// 빛·하늘·바닥·카메라이고, 썸네일 서비스가 하나를 쥐고 일감에 차례로 빌려준다. 일감은 World에
// 대상을 놓고, 경계를 알면 Frame, 렌더 타깃을 받으면 Draw, IsDrawn이 참이면 끝이다. 끝나거나
// 그만두는 일감은 TakeOff로 놓은 대상을 거둔다.
//
// 사용 예(일감):
//   auto stage = args.stage.Execute();   // 처음이면 서비스가 만든다
//   auto actor = stage.Value()->GetWorld().SpawnActor<StaticMeshActor>();
//   ...메시가 로드되면 stage->Frame({.bounds = box, .radius = r, .pitch = p, .yaw = y});
//   ...Draw에서 stage->Draw(target), IsDrawn에서 stage->IsDrawn()...
//   stage->TakeOff(Span<const ObjectHandle>(&actor, 1));   // 일감 소멸
//
// 스레드: UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API AssetThumbnailStage {
public:
    virtual ~AssetThumbnailStage() noexcept = default;

    virtual World& GetWorld() noexcept = 0;
    // 바닥과 카메라를 대상에 맞춘다. 오류: 비유한 값 InvalidArgument.
    virtual Result<void> Frame(const AssetThumbnailPose& pose) noexcept = 0;
    // 다음 장면 프레임부터 target 전체에 그린다(Stop까지).
    virtual Result<void> Draw(ui::UiTextureId target) noexcept = 0;
    // 로드·셰이더가 모두 끝난 그림이 target에 있는가다.
    virtual bool IsDrawn() const noexcept = 0;
    // 그리기를 멈춘다(여러 번 불러도 된다).
    virtual void Stop() noexcept = 0;

    // 그리기를 멈추고 actors를 World에서 없앤다. 무대의 World는 Tick하지 않으므로 파괴 정리까지
    // 여기서 끝낸다. 남겨 두면 다음 썸네일에 겹쳐 보인다. 부모와 함께 이미 사라진 Actor는
    // 건너뛴다. 실패하면 Warning을 남긴다.
    void TakeOff(Span<const ObjectHandle> actors) noexcept;
};

using AssetThumbnailStageMaker = Delegate<Result<UniquePtr<AssetThumbnailStage>>(
    Allocator& allocator, const AssetEditorPreviewArgs& preview)>;

// 무대를 만드는 법의 등록이다(ShellExtensions::RegisterAssetThumbnailStage — 하나). lease는 등록한
// 모듈의 코드 lease다(만든 무대가 사는 동안 서비스가 사본을 쥔다).
struct AssetThumbnailStageExtension {
    AssetThumbnailStageMaker make{};
    ModuleLease lease{};
};

} // namespace rocks::editor
