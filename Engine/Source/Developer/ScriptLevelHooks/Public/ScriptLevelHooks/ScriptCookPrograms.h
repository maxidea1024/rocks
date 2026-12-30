#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <SparksVm/CodeStrip.h>

// 쿠킹 결과에 실을 Sparks 프로그램이다(Docs/Design/SparksRelease.ko.md 4절).
namespace rocks {

class ScriptProgram;

// `asset-cook --sparks-program`이 받은 프로그램 목록들을 읽어 묶음 파일(`.sparkpack`) byte로
// 만든다. 목록은 뺀 코드(`strip`)가 서로 달라야 하고, 같은 소스에서 만든 것이어야 한다(모듈의
// 경로·순서·묶음·원문 hash·interface hash가 같다).
//
// 사용 예(asset-cook 명령 호스트):
//   ScriptCookPrograms programs(allocator);
//   StringBuilder<256> reason(allocator);
//   if (auto loaded = programs.Load(platform::PhysicalFileSystem(), files, reason); !loaded) {
//       // reason: 영어 한 줄 — 명령 실패다(프로그램 없는 쿠킹 결과를 게시하지 않는다)
//   }
//   for (usize at = 0; at < programs.Count(); ++at) {
//       // programs.Strip(at), programs.Bytes(at) → CookProjectRequest::scriptPrograms
//   }
//   scripts.Start(programs.CookFile(), ...);   // 레벨의 클래스 등록에 쓸 목록
//
// 만든 스레드 전용이다. byte는 이 객체가 소유하고 소멸까지 살아 있다.
class ROCKS_SCRIPTLEVELHOOKS_API ScriptCookPrograms final {
public:
    explicit ScriptCookPrograms(Allocator& allocator) noexcept;
    ~ScriptCookPrograms();

    ScriptCookPrograms(const ScriptCookPrograms&) = delete;
    ScriptCookPrograms& operator=(const ScriptCookPrograms&) = delete;

    // listFiles(목록 파일 경로 — 하나 이상)를 files로 읽어 묶음을 만든다. 실패하면 아무것도 들고
    // 있지 않고 reason에 영어 한 줄을 적는다:
    //   - 빈 listFiles, 뺀 코드가 같은 목록 둘, 소스가 다른 목록 InvalidArgument.
    //   - 목록·모듈을 읽지 못함은 ScriptProgram::Load의 오류, 묶음을 쓰지 못함은
    //     ScriptProgram::WritePack의 오류. 할당 실패 OutOfMemory(reason 없음).
    Result<void> Load(platform::FileSystem& files, Span<const StringView> listFiles,
                      StringBuilderBase& reason) noexcept;

    // 만든 묶음 수와 index번(Load에 준 순서) 묶음의 뺀 코드·byte다. index는 Count() 미만이다.
    usize Count() const noexcept {
        return packs_.Size();
    }

    sparks::CodeStrip Strip(usize index) const noexcept {
        return packs_[index].strip;
    }

    Span<const uint8> Bytes(usize index) const noexcept {
        return packs_[index].bytes.View();
    }

    // index번 목록을 읽은 프로그램이다(쓰는 에셋을 모으는 입력 — ScriptCookScripts::AddPrograms).
    // 이 객체가 소유한다.
    const ScriptProgram& Program(usize index) const noexcept {
        return *packs_[index].program;
    }

    // 레벨을 쿠킹할 때 클래스를 등록할 목록이다: 빼지 않은 것, 서버 코드를 뺀 것, 클라이언트 코드를
    // 뺀 것 순으로 먼저 있는 것. 본문 제거는 클래스 schema를 바꾸지 않으므로 결과는 같다. Load
    // 전이면 비어 있다.
    StringView CookFile() const noexcept;

private:
    struct Pack {
        explicit Pack(Allocator& allocator) noexcept;
        ~Pack();
        Pack(Pack&&) noexcept;
        Pack& operator=(Pack&&) noexcept;

        sparks::CodeStrip strip = sparks::CodeStrip::None;
        String listFile;
        Array<uint8> bytes;
        UniquePtr<ScriptProgram> program;
    };

    Result<void> Add(StringView listFile, UniquePtr<ScriptProgram>&& program,
                     StringBuilderBase& reason) noexcept;

    Allocator& allocator_;
    Array<Pack> packs_;
};

} // namespace rocks
