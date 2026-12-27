#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <InputActions/InputActionSettings.h>
#include <InputActions/InputContextData.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 매핑 이름의 최대 byte 수다(UE NAME_SIZE 1024의 끝 문자를 뺀 것). 엔진의 이름 풀에는 이름 하나의
// 상한이 없다.
inline constexpr usize MaxMappingNameBytes = 1023;

// PlayerMappingSettings가 적힌 자리 하나다.
struct InputMappingPlace {
    // 액션의 설정과 컨텍스트의 기본 바인딩이 쓰는 list다. 프로필 바인딩은 1 + 프로필 번호다.
    static constexpr uint32 BaseList = 0;

    ObjectHandle object;
    uint32 list = BaseList;
    // 그 목록 안의 바인딩 번호다. 액션은 0이다.
    uint32 binding = 0;

    bool operator==(const InputMappingPlace&) const noexcept = default;
};

enum class InputMappingNameProblem : uint8 {
    None,
    TooLong,
    InUse,
    // 고른 매핑이 여럿이라 이름 하나를 나눠 갖게 된다.
    Shared
};

struct InputMappingNameVerdict {
    InputMappingNameProblem problem = InputMappingNameProblem::None;
    // InUse일 때 그 이름을 쓰는 액션이나 컨텍스트다.
    ObjectHandle user;
};

// 열려 있는 액션과 컨텍스트의 매핑 이름을 모아 새 이름을 검사한다(Docs/Design/InputActions 9.7절 —
// UE FEnhancedInputPlayerMappableNameValidator). 매핑 이름은 사용자가 바꾼 키를 저장하는 키라서 두
// 매핑이 같은 이름을 쓰면 저장이 섞인다. 이름 칸은 글이 바뀔 때마다 새로 모아
// Check를 부른다.
//
// 사용 예:
//   InputMappingNames names(allocator);
//   ... 편집 집합의 액션마다 TryAddAction, 컨텍스트마다 TryAddContext ...
//   const InputMappingNameVerdict verdict = names.Check(typed, editedPlaces, true);
//   if (verdict.problem != InputMappingNameProblem::None) {
//       ... InputMappingNameProblemText(verdict.problem, 에셋 이름)을 칸 아래에 보인다 ...
//   }
class InputMappingNames final {
public:
    explicit InputMappingNames(Allocator& allocator) noexcept;

    // 빈 이름은 모으지 않는다. 오류: 할당 실패 OutOfMemory(앞에 더한 것은 남는다).
    Result<void> TryAddAction(ObjectHandle action,
                              const input::InputActionSettings& settings) noexcept;
    // 쓰지 않는 설정(settingBehavior가 Override가 아닌 바인딩의 것)도 모은다. 다시 켜면 저장이
    // 섞인다.
    Result<void> TryAddContext(ObjectHandle context, const input::InputContextData& data) noexcept;

    // edited 자리들의 이름을 name으로 바꿔도 되는지다. 모두 이미 그 이름이면 된다. 빈 이름도
    // 된다(저장할 때 데이터 검증이 막는다). 자리가 둘 이상이면 같은 이름을 나눠 가지므로 Shared다.
    // checkUses가 거짓이면 길이만 본다. 대소문자는 가린다(저장된 키를 찾는 비교와 같다).
    InputMappingNameVerdict Check(StringView name, Span<const InputMappingPlace> edited,
                                  bool checkUses) const noexcept;

private:
    struct Use {
        explicit Use(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        InputMappingPlace place;
    };

    Result<void> Add(const Optional<input::PlayerMappingSettings>& settings,
                     const InputMappingPlace& place) noexcept;
    Result<void> AddBindings(ObjectHandle context, uint32 list,
                             Span<const input::InputBinding> bindings) noexcept;

    Allocator& allocator_;
    Array<Use> uses_;
};

// 이름 칸 아래에 보일 까닭이다. assetName은 InUse일 때 그 이름을 쓰는 에셋의 이름이다. None이면 빈
// 글이다.
Text InputMappingNameProblemText(InputMappingNameProblem problem, const Text& assetName) noexcept;

} // namespace rocks::editor
