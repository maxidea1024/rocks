#pragma once

#include <Base/Types.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Text/StringView.h>
#include <Tags/TagId.h>

// C++에서 선언하는 태그다(Docs/Design/TagDictionary.ko.md 4절, UE UE_DEFINE_GAMEPLAY_TAG·
// FNativeGameplayTag 대응).
//
// 사용 예:
//   // InputTags.cpp
//   ROCKS_DEFINE_TAG(InputModeMenu, "Input.Mode.Menu");
//   // InputTags.h — 다른 파일·모듈과 나눌 때
//   ROCKS_DECLARE_TAG(ROCKS_INPUTACTIONS_API, InputModeMenu);
//   // 사용
//   if (state.Has(InputModeMenu.Id())) { ... }
//
// 수명: 변수는 정적 저장 기간이고 생성 때 process 전역 목록에 들어가 소멸 때(모듈 내리기) 빠진다.
// 엔진이 사전을 빌드할 때 TagDictionaryBuilder::TryAddRegisteredNatives로 목록을 원천에 넣고,
// 빌드 뒤 BindNativeTags로 번호를 채운다. 그 전과 UnbindNativeTags 뒤 Id()는 0이다. 결합 뒤에
// 적재된 모듈의 선언은 사전에 없으므로 Id()가 0이고 오류 로그를 남긴다(실행 중 재빌드는 핫
// 리로드 단계 — 알려진 한계).
//
// 스레드: Id()는 결합·해제와 함께 부르지 않는다(엔진 초기화·종료 단계에서만 결합이 바뀐다).
namespace rocks::tags {

class TagDictionary;

class ROCKS_TAGS_API NativeTag {
public:
    // name은 정적 문자열이다(이름 규칙 검사는 사전 빌드가 한다). module은 선언한 모듈 이름이다.
    NativeTag(const char* name, const char* module) noexcept;
    ~NativeTag();
    NativeTag(const NativeTag&) = delete;
    NativeTag& operator=(const NativeTag&) = delete;

    TagId Id() const noexcept {
        return id_;
    }

    StringView Name() const noexcept {
        return StringView(name_);
    }

    StringView Module() const noexcept {
        return StringView(module_);
    }

private:
    friend class NativeTagRegistry;

    const char* name_;
    const char* module_;
    TagId id_;
    NativeTag* previous_ = nullptr;
    NativeTag* next_ = nullptr;
};

// 최대로 함께 결합할 수 있는 사전 수다(한 프로세스의 Engine 수 — Docs/Design/TagDictionary.ko.md
// 7절).
inline constexpr uint32 MaxBoundTagDictionaries = 8;

// BindNativeTags 결과다.
struct NativeTagBindReport {
    // 사전에 없는 선언 수다(번호 0과 Error 로그 — 결합은 된다).
    uint32 missing = 0;
    // 이미 결합한 사전과 번호가 다른 선언 수다(태그마다 Error 로그 — 0이 아니면 결합하지 않는다).
    uint32 mismatched = 0;
    // dictionary가 결합 목록에 있다(이미 있던 경우 포함).
    bool bound = false;
};

// dictionary를 결합 목록에 더한다. 번호는 프로세스에 하나이므로 처음 결합한 사전이 모든 NativeTag의
// 번호를 채우고(사전에 없는 선언은 0과 Error 로그 — missing), 둘째부터는 같은 이름이 같은 번호인지
// 확인해 하나라도 다르면 태그마다 Error 로그 뒤 결합하지 않는다(mismatched, bound 거짓 — 번호를
// 바꾸지 않는다). 이미 결합한 사전이면 아무 일도 하지 않고 bound만 참이다. 목록이 차면
// (MaxBoundTagDictionaries) Error 로그 뒤 결합하지 않는다. 결합하지 못한 사전으로 Engine을 돌리면
// C++ 태그 비교가 틀리므로 Engine::Initialize는 bound가 거짓이면 실패한다. dictionary는
// UnbindNativeTags까지 살아야 한다.
//
// 사용 예(Engine::Initialize·Shutdown):
//   if (!BindNativeTags(*tags_).bound) { ... 초기화 실패 ... }
//   ...
//   UnbindNativeTags(*tags_);
ROCKS_TAGS_API NativeTagBindReport BindNativeTags(const TagDictionary& dictionary) noexcept;

// dictionary를 결합 목록에서 뺀다(사전 파괴 전). 결합한 사전은 모두 같은 번호이므로 남은 사전이
// 있으면 번호를 그대로 두고, 마지막 사전이 빠지면 모든 번호를 0으로 되돌린다. 결합하지 않은
// 사전이면 아무것도 하지 않는다.
ROCKS_TAGS_API void UnbindNativeTags(const TagDictionary& dictionary) noexcept;

// dictionary가 결합 목록에 있는지다(Docs/Design/TagDictionary.ko.md 7절 바깥 사전 — 남이 결합한
// 사전을 빌리는 Engine이 확인한다). 다른 스레드가 같은 사전을 결합·해제하는 중이면 그 앞뒤 어느
// 쪽이다.
//
// 사용 예:
//   if (!IsNativeTagsBound(*config.sharedTags)) { ... InvalidArgument ... }
ROCKS_TAGS_API bool IsNativeTagsBound(const TagDictionary& dictionary) noexcept;

} // namespace rocks::tags

#define ROCKS_DEFINE_TAG(variable, name)                                                           \
    ::rocks::tags::NativeTag variable(name, ROCKS_MODULE_NAME_TEXT)

#define ROCKS_DECLARE_TAG(api, variable) extern api ::rocks::tags::NativeTag variable
