#pragma once

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetFileSystemBackend.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>
#include <Task/WorkerScheduler.h>

namespace rocks {

struct LightBakeRequest;
class ModuleLoader;
class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;

// 조명 굽기 요청에 넣는 것 가운데 셸이 만들어야 하는 것이다(Docs/Design/Ignis 14.16.7절): 호스트
// 프로필, 셰이더 형식, 가져온 자료의 너겟 캐시, worker 스레드. bake-lighting 명령이 쓰는 것과
// 같아야 같은 결과가 나온다. 굽는 동안에만 있으면 되므로 굽기마다 만든다.
//
// 예:
//   ShellLightBakeInputs inputs(allocator);
//   if (auto ready = inputs.Open(modules, types, session); !ready) { ... }
//   LightBakeRequest request;
//   inputs.Fill(request);
//
// 수명: 요청으로 시작한 굽기가 끝날 때까지 산다. UI 스레드 전용이다.
class ShellLightBakeInputs {
public:
    explicit ShellLightBakeInputs(Allocator& allocator) noexcept;
    ~ShellLightBakeInputs();

    ShellLightBakeInputs(const ShellLightBakeInputs&) = delete;
    ShellLightBakeInputs& operator=(const ShellLightBakeInputs&) = delete;

    // 설정 파일을 읽고 캐시와 worker를 연다. 한 번만 부른다. 실패하면 까닭을 Error 로그에 남긴다.
    // 캐시나 worker를 열지 못한 것은 실패가 아니다(느려질 뿐이다).
    //
    // 오류: 쿠커 모듈을 올리지 못함, 프로필이나 셰이더 형식을 읽지 못함, 너겟 설정이 잘못됨,
    // OutOfMemory.
    Result<void> Open(ModuleLoader& modules, TypeRegistry& types,
                      EditorAssetSession& session) noexcept;

    // 만든 것을 요청에 넣는다.
    void Fill(LightBakeRequest& request) noexcept;

private:
    Result<void> ReadProfile(TypeRegistry& types, EditorAssetSession& session) noexcept;
    Result<void> OpenNuggets(StringView projectRoot) noexcept;

    Allocator& allocator_;
    TargetProfile profile_;
    Array<shader::ShaderFormatFacts> formats_;
    NuggetSystemClock clock_;
    NuggetCache nuggets_;
    WorkerScheduler scheduler_;
    bool hasNuggets_ = false;
    bool hasWorkers_ = false;
};

} // namespace rocks::editor
