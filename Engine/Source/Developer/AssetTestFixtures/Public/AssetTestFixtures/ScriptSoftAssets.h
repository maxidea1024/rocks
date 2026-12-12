#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Object/ObjectRefs.h>

namespace rocks::asset_fixture {

// Sparks에 노출하는 에셋이다(Soft<ScriptPack> — ScriptRuntime 시험, Docs/Design/ScriptRuntime/
// 10-EI2g.ko.md: 노출 Soft 필드는 rocks::Asset 파생을 가리켜야 한다). 값 없음.
ROCKS_CLASS(ScriptType)
struct ScriptPack final : Asset {
    ROCKS_GENERATED_BODY()

    explicit ScriptPack(Allocator&) noexcept {
    }
};

// Soft 필드·인자·반환을 Sparks에 노출하는 클래스다(ScriptRuntime ScriptSoftTests — 12절 EI2f2·
// 10장 EI2g). asset은 에셋과 객체 경로를 담는다.
ROCKS_CLASS(ScriptType)
class ScriptSoftTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptSoftTarget(Allocator& allocator) noexcept
        : asset(allocator), allocator_(&allocator) {
    }

    ROCKS_PROPERTY(ScriptWritable, ScriptName = "AssetRef") SoftObjectRef<ScriptPack> asset;
    ROCKS_PROPERTY() int32 calls = 0;
    // 에셋 클래스를 객체 참조로 담는 필드다(Sparks 모듈이 쓰면 링크가 거부한다 — ScriptRuntime
    // 25장 29.9절 a2b-D1: 에셋 값은 World Registry 객체가 아니다).
    ROCKS_PROPERTY(ScriptWritable) WeakObjectRef<ScriptPack> held;

    // asset의 에셋만 담은 값이다(객체 경로는 싣지 않는다). 부를 때마다 calls가 1 오른다(const가
    // 아니다 — 파괴 지연 대상에서 건너뛰는 0 값 반환을 시험한다).
    ROCKS_FUNCTION(ScriptCallable) SoftObjectRef<ScriptPack> Same() noexcept {
        ++calls;
        SoftObjectRef<ScriptPack> copy(*allocator_);
        copy.asset = asset.asset;
        return copy;
    }

    // asset을 객체 경로까지 담은 값이다(경로 있는 반환의 host 거부 시험). 경로 복사가 실패하면
    // 에셋만 담는다(시험 allocator는 실패하지 않는다 — fixture 한정).
    ROCKS_FUNCTION(ScriptCallable) SoftObjectRef<ScriptPack> Exact() noexcept {
        SoftObjectRef<ScriptPack> copy(*allocator_);
        if (!copy.TryAssign(asset)) {
            copy.asset = asset.asset;
        }

        return copy;
    }

    // value가 asset과 같은 에셋이고 객체 경로가 없는지다.
    ROCKS_FUNCTION(ScriptCallable)
    bool Holds(const SoftObjectRef<ScriptPack>& value) const noexcept {
        return value.asset == asset.asset && value.objectPath.ByteCount() == 0;
    }

    // 에셋 클래스를 객체 참조로 받는 함수다(링크 거부 시험 — a2b-D1). pack이 null이 아닌지다.
    ROCKS_FUNCTION(ScriptCallable)
    bool Takes(WeakObjectRef<ScriptPack> pack) const noexcept {
        return !pack.Handle().IsNull();
    }

    // Result의 성공 값이 소프트 참조인 함수다(Sparks에 노출하지 않는다 — host 묶기 거부 시험,
    // SparksBinding B14). 늘 NotFound다.
    ROCKS_FUNCTION() Result<SoftObjectRef<ScriptPack>> Lookup() noexcept {
        return Result<SoftObjectRef<ScriptPack>>::Failure(ErrorCode::NotFound);
    }

private:
    ROCKS_NATIVE() Allocator* allocator_;
};

} // namespace rocks::asset_fixture
