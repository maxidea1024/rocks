#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UnrealExchange/ExchangeBundle.h>
#include <UnrealExchange/ExchangeControlRigModule.h>
#include <UnrealExchange/ExchangeControlRigModuleRig.h>

namespace rocks {

class AssetImportContext;

namespace exchange_detail {

// 임포트하는 조립 rig가 끼운 rig들이다(Docs/Design/UnrealExchange 28.12절). 그 rig들은 먼저
// 임포트되었거나 프로젝트에 있다. 끼울 수 없는 것이 있어도 실패로 보지 않는다. 변환이 그 모듈을
// 뺀다.
//
//   UnrealModuleRigs rigs(allocator);
//   if (auto read = rigs.Gather(context, asset, options->references); !read) { return read; }
//   input.moduleRigs = rigs.Infos();
//   ... // rig.Build(input, failure)
//   auto found = rigs.Collect(rig.Modules(), handles);
class UnrealModuleRigs {
public:
    explicit UnrealModuleRigs(Allocator& allocator) noexcept
        : allocator_(allocator), infos_(allocator), handles_(allocator) {
    }

    // asset의 모듈이 가리키는 rig를 모두 연다. 한 번만 부른다. 오류: 이름과 할당의 오류.
    Result<void> Gather(AssetImportContext& context, const ExchangeAsset& asset,
                        const OrderedMap<String, AssetId>& references) noexcept;

    Span<const ExchangeControlRigModuleRig> Infos() const noexcept {
        return infos_.View();
    }

    // 모듈마다 그 rig를 out 뒤에 더한다. 모두 Infos에서 쓸 수 있는 것이어야 한다. 오류: 아니면
    // NotFound, 할당의 오류.
    Result<void> Collect(Span<const ExchangeControlRigModule> modules,
                         Array<ObjectHandle>& out) const noexcept;

private:
    Result<void> Add(AssetImportContext& context, AssetId id) noexcept;
    // rig를 열어 info를 채우고 handle을 준다. 오류: 열 수 없음, ControlRig가 아님, 할당의 오류.
    Result<ObjectHandle> Open(AssetImportContext& context,
                              ExchangeControlRigModuleRig& info) noexcept;

    Allocator& allocator_;
    // 같은 번호의 것이 짝이다.
    Array<ExchangeControlRigModuleRig> infos_;
    Array<ObjectHandle> handles_;
};

} // namespace exchange_detail

} // namespace rocks
