#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <ScriptGame/ScriptProgram.h>

namespace rocks {

// 외부 스크립트 모듈 꾸러미 파일의 크기 상한이다. 읽기와 서명 봉투가 함께 쓴다.
inline constexpr uint64 ScriptModulePackageMaxBytes = 256ull * 1024 * 1024;

// 모듈 이름(Sparks 패키지 이름)의 최대 byte 수다.
inline constexpr usize ScriptModuleNameMaxBytes = 128;

// 모듈 이름으로 쓸 수 있는지다: 영문 대문자로 시작하는 ASCII 식별자([A-Za-z0-9_])이고 128 byte
// 이하다(SparksLanguage 3.4절의 패키지 이름).
[[nodiscard]] ROCKS_SCRIPTMODULES_API bool IsScriptModuleName(StringView name) noexcept;

// 꾸러미를 만들 때 본 게임 쪽 Sparks 모듈 하나다. 적재할 때 게임의 같은 경로 모듈이 같은 interface
// hash여야 한다(SparksLanguage 12.7절).
struct ScriptModuleDependency {
    explicit ScriptModuleDependency(Allocator& allocator) noexcept : path(allocator) {
    }

    String path;               // 모듈 import 경로
    ContentHash interfaceHash; // 그 모듈의 공개 선언 hash
};

// 외부 스크립트 모듈 꾸러미(`.sparkmod`)다(Docs/Design/SparksRelease.ko.md 7.1절). 게임을 배포한 뒤
// 따로 배포하는 Sparks 패키지 하나와, 그 패키지를 만들 때 본 게임 모듈의 interface hash 표를
// 담는다. 서명은 봉투(ScriptModuleSignature.h)가 맡고 이 파일 안에는 없다.
//
// 사용 예(파일 byte에서 읽는다 — 실행은 하지 않는다):
//
//   StringBuilder<256> reason(allocator);
//   auto package = ScriptModulePackage::Read(bytes.View(), reason);
//   if (!package) {
//       // reason: 영어 한 줄
//   }
//   const ScriptProgram& program = package.Value()->Program();
//
// 저장소는 ScriptModules 모듈의 기본 allocator다. 읽은 뒤 bytes는 놓아도 된다. 읽은 객체는 바뀌지
// 않으므로 여러 스레드가 함께 봐도 된다.
class ROCKS_SCRIPTMODULES_API ScriptModulePackage final {
public:
    // bytes를 읽는다. 모듈마다 verifier를 돌린다. 실패(reason에 영어 한 줄):
    //   - 형식 버전이나 bytecode 버전이 이 실행 파일과 다르면 Unsupported(모듈을 다시 만든다).
    //   - 그 밖의 형식 위반, crc 불일치, bytecode 거부는 CorruptData.
    //   - 할당 실패 OutOfMemory.
    static Result<UniquePtr<ScriptModulePackage>> Read(Span<const uint8> bytes,
                                                       StringBuilderBase& reason) noexcept;

    // program(모듈 작성자가 `sparks build --program`으로 만든 목록)에서 name 패키지를 꾸러미 byte로
    // out에 쓴다(앞 내용은 지운다). 그 패키지의 모듈은 묶음에 들고, 나머지 모듈은 모두 의존 표에
    // 든다. 그래서 목록에는 이 모듈과 이 모듈이 쓰는 게임 패키지만 있어야 한다. 같은 입력이면 같은
    // byte다. 실패(reason에 영어 한 줄, out의 내용은 정해지지 않는다): 이름이 규칙에 어긋나거나
    // 목록에 그 패키지의 모듈이 없으면 InvalidArgument, 크기 상한 초과 CapacityExceeded, 할당 실패
    // OutOfMemory.
    static Result<void> Write(const ScriptProgram& program, StringView name, Array<uint8>& out,
                              StringBuilderBase& reason) noexcept;

    ScriptModulePackage() noexcept;

    ScriptModulePackage(const ScriptModulePackage&) = delete;
    ScriptModulePackage& operator=(const ScriptModulePackage&) = delete;

    // 모듈 이름(Sparks 패키지 이름)이다.
    StringView Name() const noexcept {
        return name_.View();
    }

    // 모듈의 bytecode다(적재 순).
    const ScriptProgram& Program() const noexcept {
        return *program_;
    }

    // 게임 쪽 모듈의 interface hash 표다(경로 byte 순, 같은 경로는 하나다).
    Span<const ScriptModuleDependency> Dependencies() const noexcept {
        return dependencies_.View();
    }

    // 표에서 path 모듈의 행이다. 없으면 nullptr이다. 이 객체가 살아 있는 동안만 쓴다.
    const ScriptModuleDependency* FindDependency(StringView path) const noexcept;

private:
    String name_;
    Array<ScriptModuleDependency> dependencies_;
    UniquePtr<ScriptProgram> program_;
};

} // namespace rocks
