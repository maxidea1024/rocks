#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

// Sparks 프로그램이 함수에서 쓰는 에셋 리터럴이다(Docs/Design/SparksRelease.ko.md 4.1절).
namespace rocks {

class ScriptAssetLookup;
class ScriptProgram;

// 모듈 하나의 에셋 리터럴 참조다(참조 표 순서).
struct ScriptAssetLiteral {
    // 모듈 참조 표 번호다.
    uint32 ref = 0;
    // 경로가 가리키는 에셋이다(찾지 못했으면 빈 id).
    AssetId asset{};
    // 하드 참조(`T`·`T?` 자리의 `Asset(...)`)인지다. 거짓이면 `Soft<T>`다.
    bool hard = false;
};

// 프로그램의 에셋 리터럴 표와, 함수가 부르는 함수를 따라 클래스가 쓰는 하드 에셋을 모으는 호출
// 그래프다.
//
// 클래스가 쓰는 것은 자기와 Sparks 기반 클래스의 모든 함수(초기화·hook·handler·메서드), 그리고
// 거기서 닿는 최상위 함수·struct 메서드(다른 모듈 포함)의 하드 리터럴이다. 함수가 만드는 소유
// Component(`let Arm = Weapon()`)의 클래스도 같은 규칙으로 넣는다 — 주인과 함께 생기고 어느
// 패키지에도 적히지 않는다. 그 밖의 다른 클래스의 메서드는 따라가지 않는다 — 그 인스턴스를 담는
// 패키지가 자기 의존으로 쥔다.
//
// 사용 예(쿠킹 준비):
//   ScriptAssetUses uses(allocator);
//   if (auto built = uses.Build(program, &lookup); !built) { return built; }
//   Array<AssetId> assets(allocator);
//   (void)uses.AppendClassAssets(doorType, assets);   // 레벨이 함께 상주시킬 에셋
//
// 수명: program은 이 객체보다 오래 살고 그동안 바뀌지 않는다. Build 뒤의 읽기는 어느 스레드에서
// 불러도 된다(작업 목록을 allocator로 잡는다 — allocator는 동시 사용이 안전해야 한다).
class ROCKS_SCRIPTGAME_API ScriptAssetUses final {
public:
    explicit ScriptAssetUses(Allocator& allocator) noexcept;

    ScriptAssetUses(const ScriptAssetUses&) = delete;
    ScriptAssetUses& operator=(const ScriptAssetUses&) = delete;

    // 리터럴의 에셋을 lookup으로 찾고 호출 그래프를 만든다. lookup은 이 호출 동안만 쓴다. 찾지
    // 못한 경로와 lookup이 null인 경우는 빈 id다. 다시 부르면 바꾼다. 오류: 할당 실패(그때는 빈
    // 프로그램이다).
    Result<void> Build(const ScriptProgram& program, const ScriptAssetLookup* lookup) noexcept;

    // Build한 프로그램이다(전이거나 실패했으면 null).
    const ScriptProgram* Program() const noexcept {
        return program_;
    }

    // module번 모듈의 에셋 리터럴이다(module은 프로그램의 모듈 수 미만).
    Span<const ScriptAssetLiteral> Literals(usize module) const noexcept;

    // type 클래스가 쓰는 하드 에셋을 out 끝에 더한다(순서와 중복은 정하지 않는다 — 찾지 못한
    // 리터럴은 뺀다). type이 이 프로그램의 클래스가 아니면 아무것도 더하지 않는다. 오류: 할당 실패.
    Result<void> AppendClassAssets(TypeId type, Array<AssetId>& out) const noexcept;

    // 프로그램의 모든 WorldService 클래스(BytecodeClassService 표지)가 쓰는 하드 에셋을 out 끝에
    // 더한다(순서와 중복은 정하지 않는다). service는 레벨보다 먼저 만들어지므로 게임이 첫 World
    // 전에 올려 쥔다(4.1.1절). 오류: 할당 실패.
    Result<void> AppendServiceAssets(Array<AssetId>& out) const noexcept;

private:
    // 클래스 하나의 자리다.
    struct ClassPlace {
        usize module = 0;
        uint32 index = 0;
    };

    Result<void> BuildModule(usize module, const ScriptAssetLookup* lookup) noexcept;
    // module의 함수 참조가 가리키는 함수(전체 번호)를 참조 표 순서로 푼다(함수 참조가 아니거나
    // 프로그램에 없으면 NoFunction).
    Result<void> ResolveCallees(usize module, Array<uint32>& callees) const noexcept;
    // module의 function번 함수 명령에서 호출 대상과 하드 리터럴을 모은다.
    Result<void> ReadFunction(usize module, uint32 function, Span<const uint32> callees) noexcept;
    // 다른 모듈 함수 참조 이름(`<경로>:<이름>`)의 함수 전체 번호다(없으면 NoFunction).
    uint32 FindImported(StringView name) const noexcept;
    // 이름이 path인 모듈 번호다(없으면 모듈 수).
    usize FindModule(StringView path) const noexcept;
    bool FindClass(TypeId type, ClassPlace& out) const noexcept;
    // place 클래스가 쓰는 하드 에셋을 더한다(AppendClassAssets의 본문).
    Result<void> AppendPlaceAssets(ClassPlace place, Array<AssetId>& out) const noexcept;
    // place의 Sparks 기반 클래스다(없거나 엔진 클래스면 거짓).
    bool FindBase(const ClassPlace& place, ClassPlace& out) const noexcept;
    // module에서 name(`Class`나 `<경로>:Class`)이 가리키는 Sparks 클래스다(없으면 거짓).
    bool FindClassByName(usize module, StringView name, ClassPlace& out) const noexcept;

    // 클래스와 Sparks 기반 클래스의 함수를 work 끝에 더한다(이미 본 것은 뺀다).
    Result<void> RootClass(ClassPlace place, Array<bool>& rooted, Array<bool>& seen,
                           Array<uint32>& work) const noexcept;

    static constexpr uint32 NoFunction = NumericLimits<uint32>::Max();

    Allocator& allocator_;
    const ScriptProgram* program_ = nullptr;
    // 모듈 i의 리터럴은 literals_[literalStarts_[i] .. literalStarts_[i + 1])이다.
    Array<usize> literalStarts_;
    Array<ScriptAssetLiteral> literals_;
    // 모듈 i의 함수 f의 전체 번호는 functionStarts_[i] + f다.
    Array<uint32> functionStarts_;
    // 함수(전체 번호)를 선언한 클래스의 모듈 안 번호다(클래스 함수가 아니면 NoFunction).
    Array<uint32> owners_;
    // 모듈 i의 클래스 c의 전체 번호는 classStarts_[i] + c다(끝에 클래스 수가 하나 더 있다).
    Array<uint32> classStarts_;
    // 함수 g가 만드는 소유 Component의 클래스는 made_[madeStarts_[g] .. madeStarts_[g + 1])이다.
    Array<uint32> madeStarts_;
    Array<ClassPlace> made_;
    // 함수 g가 부르는 함수(전체 번호)와 쓰는 하드 리터럴(literals_ 번호)이다.
    Array<uint32> callStarts_;
    Array<uint32> calls_;
    Array<uint32> useStarts_;
    Array<uint32> uses_;
};

} // namespace rocks
