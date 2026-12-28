#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

namespace rocks::sparks::tools {

// 작업 공간의 Sparks 패키지 하나다. 글자는 LevelScriptWorkspace가 가진다.
struct LevelScriptPackage {
    StringView name;
    // 패키지 폴더의 파일 시스템 경로다(Load에 준 표기).
    StringView root;
    // manifest에 오류가 없는지다. 거짓이면 이 패키지에 새 파일을 만들 수 없고 fullProfile과
    // dependencies는 비어 있다.
    bool valid = false;
    bool fullProfile = false;
    Span<const StringView> dependencies;
};

// 원문에 있는 최상위 클래스 하나다. 글자는 LevelScriptWorkspace가 가진다.
struct LevelScriptClass {
    StringView name;
    // LevelScriptWorkspace::Package의 번호다.
    usize package = 0;
    // 패키지 안 import 경로다(`Levels.Stage01`).
    StringView modulePath;
    // 파일의 경로다.
    StringView file;
    // 원문에 그 이름의 클래스가 있는지다. 구문 오류가 있는 파일은 거짓일 수 있다. 그때도 file은
    // 맞다.
    bool declared = false;
    // LevelScript에서 파생했는지다.
    bool levelScript = false;
    // `open class`인지다(다른 파일에서 상속할 수 있다).
    bool open = false;
};

// 참조 필드의 타입이 가진 이벤트 하나다. 글자는 LevelScriptWorkspace가 가진다.
struct LevelScriptReferenceEvent {
    StringView name;
    // 이벤트를 가진 클래스의 이름이다(`Actor`).
    StringView owner;
};

// 레벨 스크립트에 넣을 참조 필드의 타입이다. type과 events의 글자는 LevelScriptWorkspace가 가진다.
struct LevelScriptReferenceType {
    explicit LevelScriptReferenceType(Allocator& allocator) noexcept
        : module(allocator), events(allocator) {
    }

    void Clear() noexcept {
        type = StringView();
        module.Clear();
        events.Clear();
    }

    // 원문에 적는 타입 이름이다(`Door`).
    StringView type;
    // Sparks 클래스면 그 모듈이다(`Game/Props/Door` — LevelScriptReference::module). C++ 클래스면
    // 비어 있다.
    String module;
    // 가까운 클래스의 이벤트부터다. 같은 이름은 하나뿐이다.
    Array<LevelScriptReferenceEvent> events;
};

// 새 레벨 스크립트를 둘 경로의 상태다.
enum class LevelScriptPathState : uint8 {
    // 비었다.
    Free,
    // 마지막 마디와 이름이 같은 LevelScript 파생 클래스의 파일이 있다. 그 파일을 쓴다.
    LevelScript,
    // 다른 파일이나 폴더가 있다. 마지막 마디를 바꾸면 비어 있을 수 있다.
    Taken,
    // 앞 마디가 모듈 파일이다(`Levels.spark`가 있는데 `Levels/Stage01`). 마지막 마디를 바꿔도 같다.
    Blocked
};

// 새 파일을 임시로 컴파일한 결과다.
enum class LevelScriptFileCheck : uint8 {
    Ok,
    // 파일 경로나 클래스 이름이 이미 쓰인다. 다른 이름이면 될 수 있다.
    NameTaken,
    // 컴파일되지 않는다. 이름을 바꿔도 같다.
    Rejected
};

// 편집기의 "레벨 스크립트 열기"가 쓰는 작업 공간 조회다(Docs/Design/LevelScript 11.10절 LS4c3).
// 디스크에 저장된 원문을 한 번 읽어 컴파일하고, 패키지와 클래스와 경로를 답한다. 파일을 쓰지
// 않는다. 원문이 바뀌면 낡으므로 명령 하나 동안만 쥔다. 한 스레드에서 쓴다.
//
// 사용 예:
//   LevelScriptWorkspace scripts(allocator);
//   String problem(allocator);
//   auto loaded = scripts.Load(files, packageFolders, schemaFolders, problem);
//   if (!loaded || !loaded.Value()) { /* problem을 보이고 멈춘다 */ }
//   if (scripts.PathState(package, "Levels/Stage01") == LevelScriptPathState::Free) {
//       auto check = scripts.CheckNewFile(package, "Levels/Stage01", source, problem);
//   }
class ROCKS_SPARKSTOOLS_API LevelScriptWorkspace final {
public:
    explicit LevelScriptWorkspace(Allocator& allocator) noexcept;
    ~LevelScriptWorkspace() noexcept;

    LevelScriptWorkspace(const LevelScriptWorkspace&) = delete;
    LevelScriptWorkspace& operator=(const LevelScriptWorkspace&) = delete;

    // 원문을 읽는다. paths와 schemaFolders는 `sparks check`의 인자와 같다(패키지를 담은 폴더,
    // binding schema 폴더). 값 false는 읽지 못함이고 까닭이 problem에 있다(영어 한 문장). 원문의
    // 컴파일 오류는 실패가 아니다. paths가 비면 패키지 없이 schema만 읽는다(CanDerive만 답할 수
    // 있다). 다시 부르면 앞 결과를 버린다. 실패: 할당 실패. 읽지 못했거나 실패했으면 패키지가 없는
    // 작업 공간이다.
    Result<bool> Load(platform::FileSystem& files, Span<const StringView> paths,
                      Span<const StringView> schemaFolders, String& problem) noexcept;

    usize PackageCount() const noexcept;

    // index번 패키지다(읽은 순서). index는 PackageCount() 미만이다. 결과는 다음 Load까지 유효하다.
    LevelScriptPackage Package(usize index) const noexcept;

    // 도구 이름(`Levels.Stage01.Stage01` — 모듈 경로와 클래스 이름, TypeSchema::toolName)의
    // 클래스를 찾는다. 그 모듈의 파일이 없으면 false다. out의 글자는 다음 Load까지 유효하다.
    bool FindClass(StringView toolName, LevelScriptClass& out) const noexcept;

    // 엔진과 게임의 C++ 클래스(binding schema 이름)를 Sparks에서 상속할 수 있는지다. Sparks에
    // 노출되지 않은 이름은 거짓이다. 구현해야 하는 추상 함수가 있는지는 CheckNewFile이 본다.
    bool CanDerive(StringView engineType) const noexcept;

    // package의 레벨 스크립트가 필드로 가리킬 수 있는 타입을 찾는다. classes는 객체의 클래스부터
    // 기반까지의 도구 이름이다. Sparks가 모르는 C++ 클래스와, package가 import할 수 없는 Sparks
    // 클래스는 건너뛴다. 값 false는 맞는 것이 하나도 없음이다. 오류: 패키지가 아닌 번호
    // InvalidArgument, 할당 실패(out은 빈다). out의 글자는 다음 Load까지 유효하다.
    //
    // 사용 예:
    //   const StringView classes[] = {"Props.Door.Door", "InteractiveActor", "Actor"};
    //   LevelScriptReferenceType target(allocator);
    //   auto found = scripts.FindReferenceType(script.package, classes, target);
    Result<bool> FindReferenceType(usize package, Span<const StringView> classes,
                                   LevelScriptReferenceType& out) const noexcept;

    // package 안 경로 path(`Levels/Stage01` — 확장자 없음, 구분자 '/')의 상태다. 대소문자를
    // 무시한다. LevelScript면 found(선택)에 그 클래스를 둔다.
    LevelScriptPathState PathState(usize package, StringView path,
                                   LevelScriptClass* found = nullptr) const noexcept;

    // package의 path에 내용이 source인 파일을 더하면 컴파일되는지 본다. 원래 있던 다른 파일의
    // 오류는 보지 않는다. Ok가 아니면 problem에 까닭을 둔다(영어 한 문장). 부를 때마다 작업 공간을
    // 다시 컴파일한다. 실패: 할당 실패. 패키지가 아닌 번호와 빈 경로는 InvalidArgument다.
    Result<LevelScriptFileCheck> CheckNewFile(usize package, StringView path, StringView source,
                                              String& problem) const noexcept;

private:
    struct State;

    Allocator& allocator_;
    UniquePtr<State> state_;
};

} // namespace rocks::sparks::tools
