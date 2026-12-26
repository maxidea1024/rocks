#pragma once

#include "BakeLightingArguments.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetCommandlets/CommandNuggetCache.h>
#include <Core/Text/String.h>
#include <Ignis/LightBakeSession.h>
#include <IgnisCommandlets/BakeLightingCommandlet.h>
#include <PrefabEditor/EditorLevelWorld.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks::commandlet_host {

// 연 프로젝트에서 bake-lighting 한 번을 돌린다. session과 arguments는 이 객체보다 오래 산다.
//
// 단계의 반환은 ContinueCommand면 다음 단계로 가고, 아니면 명령의 종료 코드다. 그때 실패 줄은 이미
// 썼다. 오류는 메모리 부족과 출력 실패다.
class BakeLightingRun {
public:
    BakeLightingRun(const BakeLightingCommandContext& command, EditSession& session,
                    const BakeLightingArguments& arguments, CommandletOutput& output) noexcept;

    Result<int32> Run() noexcept;

private:
    // 굽기가 읽는 컴포넌트와 에셋의 타입을 세션에 올린다.
    Result<int32> LoadTypes() noexcept;
    Result<int32> ReadProjectSettings() noexcept;
    // 호스트 프로필과 셰이더 형식 사실을 읽는다.
    Result<int32> ReadProfile() noexcept;
    Result<int32> OpenLevels() noexcept;
    Result<int32> OpenLevel(StringView name, bool isMain) noexcept;
    // 레벨 이름(논리 경로나 AssetId)의 id다. 실패하면 줄을 쓰고 code에 넣는다.
    bool ResolveLevel(StringView name, AssetId& id, Result<int32>& code) noexcept;

    Result<int32> Bake() noexcept;
    Result<int32> BakeWithProgress(LightBakeSession& bake) noexcept;
    LightBakeRequest MakeRequest() noexcept;
    // 처음 구운 Level은 자료를 가리키게 되었으므로 저장한다. 하나라도 저장하지 못하면 거짓이다.
    Result<bool> SaveLinkedLevels(const LightBakeOutcome& outcome) noexcept;

    // OutOfMemory면 그 오류고, 아니면 `<오류>: <대상>: <설명>` 줄을 쓰고 code다.
    Result<int32> Refuse(ErrorCode error, StringView target, StringView text,
                         int32 code = BakeLightingCheckFailed) noexcept;

    const BakeLightingCommandContext& command_;
    EditSession& session_;
    const BakeLightingArguments& arguments_;
    CommandletOutput& output_;
    Allocator& allocator_;
    TypeId worldSettingsType_{};
    bool isLowQualitySupported_ = true;
    String outputDirectory_;
    TargetProfile profile_;
    Array<shader::ShaderFormatFacts> formats_;
    CommandNuggetCache nuggets_;
    CookWorkScheduler scheduler_;
    EditorLevelWorld world_;
    Array<ObjectHandle> buildLevels_;
};

} // namespace rocks::commandlet_host
