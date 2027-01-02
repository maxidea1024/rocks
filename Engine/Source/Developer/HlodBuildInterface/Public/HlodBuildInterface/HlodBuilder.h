#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <HlodBuildInterface/HlodBuildInput.h>
#include <HlodBuildInterface/HlodBuildOutput.h>
#include <Object/InstancedStruct.h>

namespace rocks {

class HlodLayerAsset;
class TypeRegistry;

// 셀 하나와 층 하나의 대신을 만드는 방법이다(UE UHLODBuilder — Docs/Design/Hlod 4.1절). 가진 모듈이
// HlodBuilderTable에 등록한다.
//
// 사용 예:
//   class RockBuilder final : public HlodBuilder {
//   public:
//       StringView Name() const noexcept override { return "Rocks"; }
//       uint32 Version() const noexcept override { return 1; }
//       ...
//   };
class HlodBuilder {
public:
    virtual ~HlodBuilder() = default;

    // 표와 key에 드는 이름이다. 바꾸면 이 빌더의 결과를 모두 다시 굽는다.
    virtual StringView Name() const noexcept = 0;
    // 같은 입력에서 결과가 달라지게 고칠 때마다 올린다.
    virtual uint32 Version() const noexcept = 0;

    // layer에서 이 빌더가 읽는 설정만 out에 옮긴다. Build는 층 대신 이것을 받고, 여기에 든 모든
    // 칸이 key에 든다. 굽기의 게임 스레드에서 불린다. 오류: 할당 실패, struct가 types에 없음.
    virtual Result<void> ReadSettings(const HlodLayerAsset& layer, TypeRegistry& types,
                                      Allocator& allocator,
                                      InstancedStruct<>& out) const noexcept = 0;

    // ReadSettings가 고른 settings로 구울 때 HlodMeshFacts::lodScreenSizes를 읽는지다. 거짓인데
    // 읽으면 비어 있다.
    virtual bool UsesLodScreenSizes(const InstancedStruct<>& settings) const noexcept {
        (void)settings;
        return false;
    }

    // input을 구워 out에 더한다. 작업 스레드에서 여러 셀이 함께 부르므로 input 밖의 것(World,
    // Object, 설정, CVar)을 읽거나 상태를 간직하지 않는다. 오류: 입력이 어긋남(Error 로그), 할당
    // 실패. 실패하면 out은 버린다.
    virtual Result<void> Build(Allocator& allocator, const HlodBuildInput& input,
                               HlodBuildOutput& out) const noexcept = 0;
};

} // namespace rocks
