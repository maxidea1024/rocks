#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/CodeStrip.h>

namespace rocks {

// 읽은 Sparks 프로그램이다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D4·EI6e2 상세 e2-D2·
// e2-D3). `sparks build --program`이 쓴 프로그램 목록(`Program.sparkprogram.json`)과 그 모듈 파일
// (`.sparkc`)을 읽어 적재 순서의 모듈과 묶음(연속한 같은 `cycle` — 순환 묶음, 나머지는 하나짜리)을
// 준다. 모듈은 이 객체가 소유한다: session·runtime이 모듈을 쥐는 동안 살아 있어야 한다.
//
// 사용 예(게임 프로그램 적재 — 묶음 순으로 session에 더한다):
//
//   StringBuilder<256> reason(allocator);
//   auto program =
//       ScriptProgram::Load(platform::PhysicalFileSystem(), listPath, reason);
//   if (!program) {
//       // reason: 영어 한 줄
//   }
//   const ScriptProgram& loaded = *program.Value();
//   for (usize at = 0; at < loaded.GroupCount(); ++at) {
//       (void)session.AddModules(loaded.Group(at), reason);
//   }
//
// 저장소는 ScriptGame 모듈의 기본 allocator다(allocator 인자를 받지 않는다).
//
// 읽는 동안 목록과 모듈 파일은 바뀌면 안 된다: 읽은 모듈 byte의 BLAKE3가 목록의 `fileHash`와
// 다르거나 모듈 파일이 없으면 섞인 읽기(Busy)다 — 다음 저장이 목록을 다시 맞추므로 다시 해 볼 수
// 있다.
class ROCKS_SCRIPTGAME_API ScriptProgram final {
public:
    // programFile(목록 파일 경로)을 files로 읽는다. 모듈 파일은 목록 폴더 + 항목 `file`이다.
    // 실패(reason에 영어 한 줄 — 경로 포함):
    //   - 목록 없음 NotFound, 읽기 실패는 그 원인(FileErrorCode).
    //   - 목록 16 MiB 초과·JSON 아님·형식 위반(항목 키·`fileHash` 소문자 hex 64자·`file` 상대
    //     경로·같은 `path` 둘·떨어진 `cycle`·모르는 `strip`) CorruptData, `format`이 1이 아니면
    //     Unsupported.
    //   - 모듈 파일 없음(섞인 읽기이거나 덜 복사된 출력)·`fileHash`와 다른 byte(섞인 읽기) Busy.
    //   - bytecode 버전이 이 실행 파일과 다른 모듈 파일은 Unsupported(스크립트를 다시 빌드한다).
    //   - 64 MiB 초과·그 밖의 `.sparkc` 거부·목록 `path`와 다른 모듈 경로 CorruptData, 읽기 실패는
    //     그 원인.
    //   - 할당 실패 OutOfMemory.
    static Result<UniquePtr<ScriptProgram>>
    Load(platform::FileSystem& files, StringView programFile, StringBuilderBase& reason) noexcept;

    // 쿠킹한 묶음 파일(`.sparkpack` — Docs/Design/SparksRelease.ko.md 3절)의 byte를 읽는다. 결과는
    // 같은 프로그램을 Load로 읽은 것과 같고, ModuleFile은 `<name>:<모듈 경로>`다. name은 진단에
    // 적는 이름이고, bytes는 부른 뒤 놓아도 된다. 모듈마다 verifier를 돌린다(출시 빌드도 같다).
    // 실패(reason에 영어 한 줄):
    //   - 형식 버전이나 bytecode 버전이 이 실행 파일과 다르면 Unsupported(다시 쿠킹한다).
    //   - 그 밖의 형식 위반, 모듈 hash 불일치, bytecode 거부는 CorruptData.
    //   - 할당 실패 OutOfMemory.
    //
    // 사용 예(매니페스트가 해시로 확인한 byte):
    //   auto program = ScriptProgram::LoadPack(bytes.View(), "Project-ALL", reason);
    static Result<UniquePtr<ScriptProgram>> LoadPack(Span<const uint8> bytes, StringView name,
                                                     StringBuilderBase& reason) noexcept;

    // 이 프로그램을 묶음 파일 byte로 out에 쓴다(앞 내용은 지운다). 같은 프로그램이면 같은 byte다.
    // 실패하면 out의 내용은 정해지지 않는다: 경로 없는 모듈 InvalidArgument, 모듈 65,536개·모듈
    // 하나 64 MiB·파일(선언 묶음 포함) 1 GiB 초과 CapacityExceeded, 할당 실패 OutOfMemory.
    Result<void> WritePack(Array<uint8>& out) const noexcept;

    // 빈 프로그램이다(모듈 없음 — Load가 채운다).
    ScriptProgram() noexcept;

    ScriptProgram(const ScriptProgram&) = delete;
    ScriptProgram& operator=(const ScriptProgram&) = delete;

    // 이 프로그램에서 뺀 코드다(목록의 `strip`, 없으면 None — SparksLanguage 14.7절). 실행 파일과
    // 맞는지는 실행하는 쪽이 본다(ScriptGameSubsystem). 쿠킹은 실행하지 않으므로 보지 않는다.
    sparks::CodeStrip Strip() const noexcept {
        return strip_;
    }

    // 모듈 수와 index번(목록 순 = 적재 순) 모듈이다. index는 ModuleCount() 미만이다.
    usize ModuleCount() const noexcept {
        return modules_.Size();
    }

    const sparks::BytecodeModule& Module(usize index) const noexcept {
        return *modules_[index];
    }

    // 실행 중에 새 문장을 컴파일할 때 쓰는 선언 묶음(`.sparkdecl` — SparksRelease 8.1절)의 byte다.
    // 이 모듈은 내용을 보지 않는다(ScriptEval이 읽는다). 그 게임이 source eval을 쓰지 않으면
    // 비었다. SelectPackage와 Merge의 결과에는 없다: 묶음은 빌드한 게임 프로그램 하나의 것이다.
    Span<const uint8> Declarations() const noexcept {
        return declarations_.View();
    }

    // index번 모듈을 읽은 파일 경로다(진단).
    StringView ModuleFile(usize index) const noexcept {
        return files_[index].View();
    }

    // index번 모듈이 든 Sparks 패키지의 이름이다(목록의 `package`). 쿠킹한 묶음에는 없어 빈
    // 이름이다.
    StringView ModulePackage(usize index) const noexcept {
        return packages_[index].View();
    }

    // package 패키지의 모듈만 든 프로그램이다(적재 순서와 묶음은 그대로, 모듈 객체는 함께 쥔다).
    // 그런 모듈이 없으면 빈 프로그램이다. 외부 모듈 꾸러미를 만들 때 쓴다(ScriptModulePackage).
    // 실패: 할당 실패 OutOfMemory, 순환 묶음에 다른 패키지의 모듈이 섞였으면 InvalidArgument.
    //
    // 사용 예:
    //   auto racing = program.SelectPackage("Racing");
    Result<UniquePtr<ScriptProgram>> SelectPackage(StringView package) const noexcept;

    // programs를 받은 순서대로 이어 붙인 프로그램이다. 모듈 객체는 함께 쥐므로 바뀌지 않은 모듈은
    // reload가 그대로 둔다. 하나만 주면 그 프로그램의 사본이고(선언 묶음도 옮긴다), 모듈이 없는
    // 프로그램은 아무것도 더하지 않는다. 게임 프로그램에 외부 모듈을 붙일 때
    // 쓴다(Docs/Design/SparksRelease.ko.md 7.4절). programs에 null은 없어야 한다. 실패(할당 실패가
    // 아니면 reason에 영어 한 줄): 같은 모듈 경로가 두 프로그램에 있으면 AlreadyExists, 뺀 코드가
    // 서로 다르면 Unsupported, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   const ScriptProgram* const parts[] = {&game, &racing};
    //   auto merged = ScriptProgram::Merge(parts, reason);
    static Result<UniquePtr<ScriptProgram>> Merge(Span<const ScriptProgram* const> programs,
                                                  StringBuilderBase& reason) noexcept;

    // 묶음 수와 index번 묶음(적재 순 — ScriptSession::AddModules에 그대로 넘긴다)이다. 순환 묶음은
    // 구성원이 여럿이다. index는 GroupCount() 미만이다.
    usize GroupCount() const noexcept {
        return groupEnds_.Size();
    }

    Span<const sparks::BytecodeModule* const> Group(usize index) const noexcept;

    // previous(앞 세대)에 같은 경로의 모듈이 있고 runtime이 같은 revision으로 보면
    // (ScriptModuleRevisionChanged가 거짓) 그 객체를 함께 쥐고 이 프로그램의 자리에 쓴다. runtime
    // reload는 바뀌지 않은 모듈의 지금 객체를 계속 쓰므로, 새 세대가 그 객체를 살려 두어야 앞
    // 세대를 놓을 수 있다(34장 32.92절 EI6e3b 리뷰 M1). 이 프로그램이 읽은 같은 내용의 객체는
    // 놓인다. 실패: 할당 실패 OutOfMemory(이 프로그램은 그대로).
    //
    // 사용 예:
    //   (void)next->ShareUnchangedModules(*current);   // RequestReload(next->Modules()) 전에
    Result<void> ShareUnchangedModules(const ScriptProgram& previous) noexcept;

    // 모든 모듈이다(목록 순 — reload 요청 `ScriptSession::RequestReload`에 그대로 넘긴다).
    Span<const sparks::BytecodeModule* const> Modules() const noexcept {
        return pointers_.View();
    }

private:
    // 세대 사이에 함께 쥘 수 있다(ShareUnchangedModules).
    Array<SharedPtr<sparks::BytecodeModule>> modules_;
    Array<const sparks::BytecodeModule*> pointers_; // modules_와 같은 순서(묶음 span)
    Array<String> files_;
    Array<String> packages_;
    Array<uint8> declarations_;
    sparks::CodeStrip strip_ = sparks::CodeStrip::None;
    Array<usize> groupEnds_; // 묶음마다 끝 모듈 번호(다음 묶음의 시작)
};

} // namespace rocks
