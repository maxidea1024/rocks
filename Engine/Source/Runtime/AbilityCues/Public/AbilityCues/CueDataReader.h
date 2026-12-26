#pragma once

#include <AbilityCues/CueRuntimeElement.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

class AbilityCueReader;
class ObjectRegistry;

namespace tags {
class TagDictionary;
} // namespace tags

// 연출 항목이 에셋의 값을 실행 값으로 바꾸는 도구다(Docs/Design/Abilities 8.4절). 틀린 값은 그
// 항목의 잘못으로 모아 한 번에 알린다. 쿠킹 검사도 같은 길이라, 여기서 찾은 잘못은 쿠킹에서
// 드러난다.
//
// 사용 예:
//   if (!math::IsFinite(brightness)) {
//       if (auto told = reader.Reject("the brightness is not finite"); !told) { ... }
//   }
//   return reader.MakeElement<FlashRuntime>(brightness);
class ROCKS_ABILITYCUES_API CueDataReader {
public:
    CueDataReader(const CueDataReader&) = delete;
    CueDataReader& operator=(const CueDataReader&) = delete;

    // 실행 객체가 쓸 allocator다. 에셋의 사본보다 오래 산다.
    Allocator& GetAllocator() const noexcept;
    // 태그 번호의 사전이다. 에셋의 사본보다 오래 산다.
    const tags::TagDictionary& Dictionary() const noexcept;
    // 에셋이 있는 Registry와 그 접근 문맥이다. 항목이 갖는 다른 객체를 읽을 때 쓴다.
    ObjectRegistry& Assets() const noexcept;
    const ObjectAccessContext& Access() const noexcept;

    // 붙어 있는 동안 켜 두는 목록(loop)의 항목인지다. 끝나지 않는 소리처럼 한 번짜리 목록에 둘 수
    // 없는 값을 거를 때 본다.
    bool IsLoop() const noexcept {
        return loop_;
    }

    // 항목이 스스로 찾은 잘못이다. problem은 영어 설명이고 정적 문자열이어야 한다. 예: "the volume
    // must not be negative". 오류: 할당 실패.
    Result<void> Reject(const char* problem) const noexcept;

    // 실행 객체를 만든다.
    template <class T, class... Args>
    Result<UniquePtr<CueRuntimeElement>> MakeElement(Args&&... args) const noexcept {
        auto made = UniquePtr<T>::TryMake(GetAllocator(), Forward<Args>(args)...);
        return made ? Result<UniquePtr<CueRuntimeElement>>::Success(
                          UniquePtr<CueRuntimeElement>(Move(made.Value())))
                    : Result<UniquePtr<CueRuntimeElement>>::Failure(made.Error());
    }

private:
    friend class AbilityCueReader;

    CueDataReader(AbilityCueReader& reader, bool loop) noexcept : reader_(reader), loop_(loop) {
    }

    AbilityCueReader& reader_;
    bool loop_;
};

} // namespace rocks
