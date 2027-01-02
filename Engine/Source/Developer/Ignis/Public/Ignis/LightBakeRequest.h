#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Ignis/BakeWorkerRunDesc.h>
#include <Ignis/LightBakeSettingOverrides.h>
#include <LevelAssetsEditor/LevelStreamingRowSource.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetDatabaseLock;
class AssetService;
class NuggetCache;
class SavedInstanceSourceRegistry;
struct TargetProfile;
class WorkerScheduler;

namespace shader {

struct ShaderFormatFacts;

} // namespace shader

// 굽는 동안 고친 것을 다시 읽기까지 기다리는 시간의 기본값이다.
inline constexpr uint32 DefaultLightBakeEditDelayMilliseconds = 500;
// Update 한 번에 바뀌었는지 보는 에셋의 수의 기본값이다.
inline constexpr uint32 DefaultLightBakeAssetChecksPerUpdate = 256;

// 조명 굽기 한 번의 입력이다(Docs/Design/Ignis 14.16.4절). 포인터와 formats가 가리키는 것은 세션이
// 끝날 때까지 살고 바뀌지 않는다. 글자와 그 밖의 배열은 Start가 복사한다.
struct LightBakeRequest {
    // 라이트맵을 굽는 Level이다. 비면 World의 모든 Level이다(BakeExtractOptions::buildLevels).
    Span<const ObjectHandle> buildLevels;
    // 편집 중인 프로젝트의 에셋 서비스와, 이미 잡은 그 프로젝트의 쓰기 잠금이다. 잠금이 null이면
    // 저장할 차례에 LightBakeSession::NeedsLock이 참이 되고 SetLock으로 받는다. 계산이 몇 시간
    // 걸리는 동안 다른 프로세스(쿠킹)를 막지 않으려는 에디터가 쓴다. outputDirectory가 있으면
    // 프로젝트에 쓰지 않으므로 잠금이 필요 없다.
    AssetService* assets = nullptr;
    const AssetDatabaseLock* lock = nullptr;
    // 장면 파일과 worker의 결과를 두는 폴더의 부모다. 대개 ProjectLayout::IntermediateDirectory다.
    // 실제 디스크여야 한다. 아래에 Ignis/<Level id>/<장면 revision>을 만든다.
    StringView intermediateDirectory;
    // 추출이 쓰는 것이다(BakeExtractOptions의 같은 이름).
    const TargetProfile* profile = nullptr;
    Span<const shader::ShaderFormatFacts> formats;
    WorkerScheduler* scheduler = nullptr;
    NuggetCache* nuggets = nullptr;
    // 호스트 서비스의 것이다(ModuleLoader::Services). 빠뜨리면 식생이 조용히 사라지므로 null이면
    // LightBakeSession::Start가 InvalidArgument다.
    const SavedInstanceSourceRegistry* savedInstances = nullptr;
    bool supportLowQualityLightmaps = true;
    // 이번 굽기에만 쓰는 설정이다.
    LightBakeSettingOverrides overrides;
    // worker의 스레드 수다. 0이면 논리 프로세서 수다.
    uint32 threads = 0;
    // 스트리밍 레벨의 atlas를 셀마다 나눌 때 셀을 무엇으로 세는지다(14.17.3절). 저장하지 않은
    // 편집을 구우면 World, 저장된 레벨을 그대로 구우면 SavedLevel이다. SavedLevel은 쿠킹이 쓰는
    // 행이라 메시를 읽지 않고도 셀이 쿠킹과 같다.
    LevelStreamingRowSource streamingRows = LevelStreamingRowSource::World;
    // 참이면 지금 자료가 최신일 때 굽지 않는다(결과 UpToDate).
    bool skipIfCurrent = false;
    // 참이면 끝난 뒤 중간 파일을 지우지 않는다.
    bool keepIntermediate = false;
    // 비어 있지 않으면 게시하지 않고 이 폴더에 결과를 쓴다(bake-lighting --out-only).
    StringView outputDirectory;
    // 참이면 굽는 중의 라이트맵과 볼륨을 World에 미리 보인다(14.20절). 모든 라이트맵의 초벌이 온 뒤
    // 한꺼번에 켜지고, 끝나면 게시한 결과로 바뀐다. 취소하거나 실패하면 앞의 조명으로 돌아간다.
    // World에 렌더 장면이 없으면 보이지 않을 뿐이다. 결과는 같다.
    bool preview = false;
    // 미리보기의 라이트맵에 진행 막대를 그린다. 굽는 동안 LightBakeSession::SetPreviewBars로
    // 바꾼다.
    bool showsPreviewBars = true;
    // 참이면 굽는 동안 장면을 고칠 때 고친 장면으로 다시 굽는다(14.20.9절). 저장하는 것은 마지막
    // 장면의 결과다. 이때 LightBakeSession::Start는 장면을 읽기를 기다리지 않는다. preview가
    // 거짓이거나 미리보기가 멈췄으면 따라가지 않는다. 굽는 동안
    // LightBakeSession::SetFollowingEdits로 바꾼다.
    bool followEdits = false;
    // 고친 뒤 이만큼 조용하면 다시 읽는다.
    uint32 editDelayMilliseconds = DefaultLightBakeEditDelayMilliseconds;
    // Update 한 번에 바뀌었는지 보는 에셋의 수다. 1 이상이다. 저장하기 전에는 장면의 에셋을 모두
    // 본 뒤에 저장한다.
    uint32 assetChecksPerUpdate = DefaultLightBakeAssetChecksPerUpdate;
    CancelToken cancel;
    // 비어 있으면 이 실행 파일 옆에서 IgnisWorker를 찾는다.
    StringView workerPath;
    // worker의 일이 이 시간 동안 나아가지 않거나, 판을 묻는 worker가 이 시간 안에 답하지 않으면
    // 멈춘 것으로 보고 끝낸다. 0이면 끝없이 기다린다.
    uint32 stallLimitMilliseconds = DefaultBakeWorkerStallMilliseconds;
    // worker의 명령줄 끝에 더 붙일 인자다(시험용).
    Span<const StringView> extraWorkerArguments;
    // 굽기 스레드가 끝났다고 알리기 바로 앞에 그 스레드에서 부른다(시험용 — 14.20.10절). 다시
    // 띄운 굽기마다 한 번이다. 돌아올 때까지 그 굽기는 끝나지 않은 것이고, 세션을 부수면
    // 돌아오기를 기다린다. bakeThreadEndingContext는 세션보다 오래 산다.
    void (*bakeThreadEnding)(void* context) noexcept = nullptr;
    void* bakeThreadEndingContext = nullptr;
};

} // namespace rocks
