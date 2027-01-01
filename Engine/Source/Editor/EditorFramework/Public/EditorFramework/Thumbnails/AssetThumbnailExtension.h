#pragma once

#include <Core/Delegate.h>
#include <Core/Function.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Task/WorkerScheduler.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks {

class AssetIndex;
class AssetManager;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class AssetThumbnailPixelJob;

// 썸네일 하나를 만드는 일감이다(Docs/Design/RocksStrata 52.4절 7). 편집기 모듈이 자기 에셋 타입의
// 그리는 법을 구현하고, 썸네일 서비스가 프레임마다 Prepare → Draw(한 번) → IsDrawn 순으로 부른다.
// 어느 함수도 기다리지 않는다. 오류를 돌려주면 그 내용의 썸네일은 만들지 못한 것이다(내용이 바뀌면
// 다시 해 본다). Unsupported는 그림이 없는 에셋이라는 뜻이다(경고하지 않는다). 부서질 때 쥔
// 것(텍스처 사용·미리보기 World)을 모두 놓는다 — 언제든 부서질 수 있다.
class ROCKS_EDITORFRAMEWORK_API AssetThumbnailJob {
public:
    virtual ~AssetThumbnailJob() noexcept = default;

    // 그릴 준비가 됐는가다(에셋 로드·업로드·셰이더). 됐으면 size에 그림 크기(픽셀, 변마다 1 이상
    // AssetThumbnailArgs::maxSize 이하)를 쓴다.
    virtual Result<bool> Prepare(IntVec2& size) noexcept = 0;
    // target(Prepare가 준 크기의 렌더 타깃) 전체에 그림을 그리게 한다.
    virtual Result<void> Draw(ui::UiTextureId target) noexcept = 0;
    // Draw가 건 그리기가 프레임에 실렸는가다. 참이면 서비스가 target을 읽는다.
    virtual Result<bool> IsDrawn() noexcept = 0;

    // 픽셀을 직접 채우는 일감이면 자기 자신이다. 그때는 Prepare 다음에 Draw·IsDrawn 대신 Paint를
    // 부른다.
    virtual AssetThumbnailPixelJob* AsPixelJob() noexcept {
        return nullptr;
    }
};

// 무대를 빌리는 함수다. 처음이면 만든다. 무대는 일감보다 오래 산다. 오류: 무대를 등록한 모듈이
// 없거나 장면 재료가 서지 않음 NotReady, 만들기의 오류.
using AssetThumbnailStageLender = Delegate<Result<AssetThumbnailStage*>()>;

// 일감의 오래 걸리는 계산을 썸네일 워커에 맡기는 함수다(52.4절 7). 맡긴 함수는 일감보다 오래 살 수
// 있으므로 일감을 가리키지 않고 필요한 것을 나누어 쥔다(SharedPtr). 일감은 부서질 때 돌려받은
// 핸들에 취소를 요청하고 기다리지 않는다. 등록한 모듈의 코드는 맡긴 함수가 끝날 때까지 남는다.
// 오류: 워커 시작의 오류, WorkerScheduler::Submit의 오류, 할당 실패.
using AssetThumbnailWork = Delegate<Result<WorkerTaskHandle>(Function<void(WorkerTaskContext&)>&&)>;

// 일감의 재료다. preview의 서비스들은 일감보다 오래 산다.
struct AssetThumbnailArgs {
    Allocator& allocator;
    AssetId asset;
    // 색인이 아는 에셋 타입이다(등록한 타입의 파생일 수 있다).
    TypeId type;
    // 대신 놓을 에셋이다(AssetThumbnailExtension::findSubject의 답 — 등록하지 않았으면 빈다).
    AssetId subject{};
    AssetEditorPreviewArgs preview{};
    // 에셋 객체를 로드하는 viewport AssetManager다(없으면 null). 저장하지 않은 변경이 있으면 그
    // 모습을 준다. 일감보다 오래 산다.
    AssetManager* assets = nullptr;
    // 에셋의 원본을 읽는 편집 패키지다(없으면 null). 잠깐 연 패키지는 같은 호출 안에서 닫는다.
    // 일감보다 오래 산다.
    EditorPackageSet* packages = nullptr;
    // 오래 걸리는 계산을 맡긴다(만드는 함수 안에서 부른다).
    AssetThumbnailWork work{};
    // 장면으로 그리는 일감이 쓰는 무대다(만드는 함수 안에서 부른다).
    AssetThumbnailStageLender stage{};
    // 그림 긴 변의 최대 픽셀 수다.
    int32 maxSize = 0;
};

using AssetThumbnailMaker =
    Delegate<Result<UniquePtr<AssetThumbnailJob>>(const AssetThumbnailArgs&)>;

// asset을 보이려고 대신 놓을 에셋을 색인에서 찾는다(애니메이션을 입힐 메시 — 52.4절 14). 빈 id면
// 놓을 것이 없다는 뜻이고 그림도 없다. 색인이 바뀔 때마다 다시 부르므로 파일을 읽지 않는다.
using AssetThumbnailSubjectFinder =
    Delegate<Result<AssetId>(const AssetIndex& index, AssetId asset)>;

// 에셋 타입의 썸네일 등록이다(ShellExtensions::RegisterAssetThumbnail — 52장 STD344). version은
// 그리는 법의 판이다. 같은 에셋의 그림이 달라지게 고치면 올린다 — 저장된 그림을 새로 만든다.
// lease는 등록한 모듈의 코드 lease다(만든 일감이 사는 동안 서비스가 사본을 쥔다).
//
// 사용 예(편집기 모듈 Startup):
//   auto token = shell->Extensions().RegisterAssetThumbnail(
//       types, {.make = AssetThumbnailMaker::CreateLambda(
//                   [](const AssetThumbnailArgs& args) noexcept { return MakeJob(args); }),
//               .version = 1,
//               .lease = context.Lease()});
struct AssetThumbnailExtension {
    AssetThumbnailMaker make{};
    // 비워도 된다. 찾은 에셋과 그 의존도 키에 들어간다.
    AssetThumbnailSubjectFinder findSubject{};
    // 참이면 대상과, 닿은 에셋 가운데 대상과 같은 타입인 것의 Soft 의존도 키에 넣는다(늦게
    // 로드하는 메시 필드를 담은 Prefab).
    bool followsSoftDependencies = false;
    // 참이면 그림에 에셋 이름이 있다(글꼴). 이름도 키에 넣어, 이름을 바꾸면 새로 만든다.
    bool showsName = false;
    // 참이면 그림은 찍어 둔 한 장이다(레벨 — 52.4절 16). 에셋 내용이 바뀌어도 그대로 두고,
    // AssetThumbnailService::Refresh를 부를 때만 새로 만든다. findSubject·followsSoftDependencies·
    // showsName은 쓰지 않는다.
    bool isSnapshot = false;
    uint32 version = 1;
    ModuleLease lease{};
};

} // namespace rocks::editor
