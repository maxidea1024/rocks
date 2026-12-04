#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Object/SoftObjectRef.h>

namespace rocks::reflection_fixture {

// 소프트 참조 필드·함수 fixture다(Docs/Design/ScriptRuntime/README.ko.md 12절 EI2f3 — Sparks host의
// `Soft<T>?` 대응). 함수는 객체 경로를 다루지 않는다(Sparks `Soft<T>`는 에셋 단위다).
ROCKS_CLASS()
class SoftTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit SoftTarget(Allocator& allocator) noexcept : asset(allocator), allocator_(&allocator) {
    }

    ROCKS_PROPERTY() SoftObjectRef<> asset;
    ROCKS_PROPERTY() int32 calls = 0;

    // asset의 에셋만 담은 값이다(객체 경로는 싣지 않는다). 부를 때마다 calls가 1 오른다(const가
    // 아니다 — 파괴 지연 대상에서 건너뛰는 0 값 반환을 시험한다).
    ROCKS_FUNCTION() SoftObjectRef<> Same() noexcept {
        ++calls;
        SoftObjectRef<> copy(*allocator_);
        copy.asset = asset.asset;
        return copy;
    }

    // asset을 객체 경로까지 담은 값이다(경로 있는 반환의 host 거부 시험). 경로 복사가 실패하면
    // 에셋만 담는다(시험 allocator는 실패하지 않는다 — fixture 한정).
    ROCKS_FUNCTION() SoftObjectRef<> Exact() noexcept {
        SoftObjectRef<> copy(*allocator_);
        if (!copy.TryAssign(asset)) {
            copy.asset = asset.asset;
        }

        return copy;
    }

    // value가 asset과 같은 에셋이고 객체 경로가 없는지다.
    ROCKS_FUNCTION() bool Holds(const SoftObjectRef<>& value) const noexcept {
        return value.asset == asset.asset && value.objectPath.ByteCount() == 0;
    }

    // Result의 성공 값이 소프트 참조인 함수다(Sparks에 노출하지 않는다 — host 묶기 거부 시험,
    // SparksBinding B14). 늘 NotFound다.
    ROCKS_FUNCTION() Result<SoftObjectRef<>> Lookup() noexcept {
        return Result<SoftObjectRef<>>::Failure(ErrorCode::NotFound);
    }

private:
    ROCKS_NATIVE() Allocator* allocator_;
};

} // namespace rocks::reflection_fixture
