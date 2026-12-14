#pragma once

#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class EnvQueryInstance;
class EnvQueryItemType;

// 실행 생성기 기반이다(UE UEnvQueryGenerator의 동작 몫 — Docs/Design/AiRuntime 11.6절). 에셋
// 생성기가 만들고 template이 가진다(불변·공유 — 질의 상태는 EnvQueryInstance에 둔다). item 형식은
// 파생이 정한다. 기반 설정(option 이름·자동 정렬·정규화)은 template 만들기가 채운다.
//
// 사용 예:
//   class MyRingRuntime final : public EnvQueryRuntimeGenerator {
//   public:
//       MyRingRuntime(Allocator& allocator, float radius) noexcept
//           : EnvQueryRuntimeGenerator(allocator, &EnvQueryItemTypePoint::Get()),
//             radius_(radius) {}
//       void GenerateItems(EnvQueryInstance& query) const noexcept override { ... }
//   };
//
// 스레드: 불변이라 공유한다. GenerateItems는 World의 게임 스레드에서 부른다.
class ROCKS_AI_API EnvQueryRuntimeGenerator {
public:
    EnvQueryRuntimeGenerator(const EnvQueryRuntimeGenerator&) = delete;
    EnvQueryRuntimeGenerator& operator=(const EnvQueryRuntimeGenerator&) = delete;

    virtual ~EnvQueryRuntimeGenerator() = default;

    // 만드는 item 형식이다(UE ItemType — null이면 무효 생성기).
    const EnvQueryItemType* ItemType() const noexcept {
        return itemType_;
    }

    // 생성기를 쓸 수 있는지다(UE IsValidGenerator — 기본 item 형식이 있음).
    virtual bool IsValidGenerator() const noexcept {
        return itemType_ != nullptr;
    }

    // query에 item을 더한다(UE GenerateItems — instance의 AddItemData로).
    virtual void GenerateItems(EnvQueryInstance& query) const noexcept = 0;

    StringView OptionName() const noexcept {
        return optionName_.View();
    }

    bool AutoSortTests() const noexcept {
        return autoSortTests_;
    }

    EnvQueryResultNormalization Normalization() const noexcept {
        return normalization_;
    }

    // 에셋 노드 이름이다(로그 — 비면 형식 이름).
    StringView NodeName() const noexcept {
        return nodeName_.View();
    }

protected:
    EnvQueryRuntimeGenerator(Allocator& allocator, const EnvQueryItemType* itemType) noexcept
        : itemType_(itemType), optionName_(allocator), nodeName_(allocator) {
    }

private:
    // template 만들기가 기반 설정을 채운다(Private/Eqs/EnvQueryTemplateBuild.cpp).
    friend class EnvQueryTemplateBuilder;

    const EnvQueryItemType* itemType_ = nullptr;
    String optionName_;
    String nodeName_;
    bool autoSortTests_ = true;
    EnvQueryResultNormalization normalization_ = EnvQueryResultNormalization::Default;
};

} // namespace rocks
