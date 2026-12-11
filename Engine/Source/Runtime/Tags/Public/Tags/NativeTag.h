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

// 등록된 모든 NativeTag의 번호를 dictionary에서 찾아 채우고 결합 상태로 둔다. 사전에 없는 선언은
// 0과 오류 로그이고 그 수를 돌려준다. dictionary는 UnbindNativeTags까지 살아야 한다.
ROCKS_TAGS_API uint32 BindNativeTags(const TagDictionary& dictionary) noexcept;

// dictionary에 결합된 상태면 결합을 풀고 모든 번호를 0으로 되돌린다(사전 파괴 전). 다른 사전이
// 결합되어 있으면 아무것도 하지 않는다(엔진이 여럿이면 마지막에 결합한 사전이 남는다).
ROCKS_TAGS_API void UnbindNativeTags(const TagDictionary& dictionary) noexcept;

} // namespace rocks::tags

#define ROCKS_DEFINE_TAG(variable, name)                                                           \
    ::rocks::tags::NativeTag variable(name, ROCKS_MODULE_NAME_TEXT)

#define ROCKS_DECLARE_TAG(api, variable) extern api ::rocks::tags::NativeTag variable
