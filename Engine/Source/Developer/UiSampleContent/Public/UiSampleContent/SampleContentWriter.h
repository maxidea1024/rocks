#pragma once

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <ReflectionText/TextAssignments.h>

// 고정 id 견본 에셋을 쓰는 명령의 공용 도구다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.5절 6항 c). 명령은 에셋 표(경로·id·쓰기 함수)만 주고, 인수 읽기·쓰기
// 잠금·경로 검사·휴지통·되돌리기·출력은 RunSampleContentCommand가 맡는다. ui-sample-content,
// ui-gallery-content와 플러그인 명령 ui-inventory-content 등이 쓴다.
//
// 사용 예(명령 하나):
//   Result<int32> WriteUseAction(SampleContentWriter& writer,
//                                const SampleContentAsset& asset) noexcept {
//       return writer.WritePackage(asset, GeneratedType<input::InputAction>::Id(), "input action",
//                                  [&writer](ObjectHandle object) noexcept {
//                                      return BuildUseAction(writer.Objects(), object);
//                                  });
//   }
//   const SampleContentAsset assets[] = {{"/Game/Input/IA_Use", UseActionId, &WriteUseAction}};
//   return RunSampleContentCommand({"my-content", Usage, "/MyContent/Trash", assets}, context,
//   args,
//                                  output);
namespace rocks::commandlet_host {

class SampleContentWriter;

// 쓸 에셋 하나다. write는 이 에셋의 패키지를 만들어 저장하고 종료 코드(0 성공, 1이면 진단 줄을 이미
// 썼다)를 돌려준다. data는 write가 쓰는 자료다(빌림 — 명령이 끝날 때까지 산다).
struct SampleContentAsset {
    using WriteFunction = Result<int32> (*)(SampleContentWriter& writer,
                                            const SampleContentAsset& asset) noexcept;

    StringView path;
    AssetId id;
    WriteFunction write = nullptr;
    const void* data = nullptr;
};

// 견본 에셋 명령 하나다. 문자열과 표는 빌린다(명령이 끝날 때까지 산다).
struct SampleContentCommand {
    // 명령 이름(진단 줄 앞)과 사용법 문구다.
    StringView name;
    StringView usage;
    // --replace가 원본을 옮기는 폴더다(프로젝트 Saved 아래 — '/'로 시작, 예:
    // "/UiSampleContent/Trash").
    StringView trashFolder;
    // 쓰는 순서다(참조되는 것이 먼저 — 옮기기와 지우기는 거꾸로 한다).
    Span<const SampleContentAsset> assets;
    // 세션을 연 뒤, 아무것도 바꾸기 전에 부른다(null이면 없음). 이 프로젝트에 쓸 수 없으면 진단
    // 줄을 쓰고 failure에 종료 코드를 둔 뒤 거짓이다.
    bool (*prepare)(SampleContentWriter& writer, Result<int32>& failure) noexcept = nullptr;
    // EngineOnly면 프로젝트를 찾지 않고 엔진의 잠금 아래 `/Engine` 에셋을 쓴다. 휴지통은 엔진
    // 폴더의 Saved 아래이고 --project는 사용법 오류다.
    AssetSessionScope scope = AssetSessionScope::Project;
};

// 쓰기 함수가 받는 실행 상태다(명령 하나 동안 산다). 명령 스레드 전용이다.
class ROCKS_UISAMPLECONTENT_API SampleContentWriter {
public:
    SampleContentWriter(StringView command, CommandletOutput& output, Allocator& allocator,
                        EditSession& session) noexcept
        : command_(command), output_(&output), allocator_(&allocator), session_(&session) {
    }

    // 진단 줄 앞에 쓰는 명령 이름, 출력, 작업 메모리, 연 에셋 세션이다.
    StringView Command() const noexcept {
        return command_;
    }
    CommandletOutput& Output() const noexcept {
        return *output_;
    }
    Allocator& WorkAllocator() const noexcept {
        return *allocator_;
    }
    EditSession& Session() const noexcept {
        return *session_;
    }
    // 편집 패키지의 객체 Registry다.
    ObjectRegistry& Objects() const noexcept;

    // 엔진 폴더 기준 경로 relative의 OS 경로를 out에 쓴다. 오류: 할당 실패.
    Result<void> EngineFile(StringView relative, String& out) const noexcept;

    // 이미 쓴(열려 있거나 색인에 있는) id 패키지의 대표 에셋이다. 오류: 패키지 열기·조회 오류.
    Result<ObjectHandle> OpenAsset(AssetId id) noexcept;

    // asset의 새 패키지(type)를 만들고 build(대표 에셋 handle)로 채워 저장한다. build는
    // Result<void>를 돌려준다. what은 진단에 쓰는 종류 이름이다(예: "input action"). 실패하면 줄을
    // 쓰고 1이고, 저장 전에 실패하면 파일은 생기지 않는다(저장하지 않은 새 패키지는 되돌리기가
    // 닫는다). 할당 실패와 출력 쓰기 실패는 그 오류다.
    template <class Build>
    Result<int32> WritePackage(const SampleContentAsset& asset, TypeId type, StringView what,
                               Build&& build) noexcept {
        Result<int32> failure = Result<int32>::Success(1);
        const ObjectHandle object = CreatePackage(asset, type, what, failure);
        return object.IsNull() ? Move(failure) : SavePackage(asset, what, build(object));
    }

    // 원본 파일 source(절대 OS 경로)를 importer로 asset의 경로와 id에 임포트해 저장한다. settings는
    // 임포트 옵션과 주 출력의 속성이다(AssetService::Import의 assignments). 0이면 성공이고,
    // 실패하면 줄을 쓰고 1이다(파일은 생기지 않는다). 오류: 할당·출력 쓰기 실패.
    Result<int32> ImportFile(const SampleContentAsset& asset, StringView source,
                             StringView importer,
                             Span<const reflection_text::TextAssignment> settings) noexcept;

    // session.warnings를 줄로 쓰고 비운다(0). 오류: 출력 쓰기·할당 실패.
    Result<int32> FlushWarnings() noexcept;

private:
    // 새 패키지의 대표 에셋이다(실패하면 빈 handle과 failure).
    ObjectHandle CreatePackage(const SampleContentAsset& asset, TypeId type, StringView what,
                               Result<int32>& failure) noexcept;
    // built가 성공이면 저장한다.
    Result<int32> SavePackage(const SampleContentAsset& asset, StringView what,
                              Result<void> built) noexcept;

    StringView command_;
    CommandletOutput* output_;
    Allocator* allocator_;
    EditSession* session_;
};

// 명령 하나를 실행한다: `[--project=<dir>] [--replace] [--wait=<초>]`(또는 `--help`)를 읽고,
// 프로젝트(scope가 EngineOnly면 엔진) 쓰기 잠금을 잡고, 표의 에셋을 순서대로 써서 `<경로>
// <AssetId>` 줄을 표준 출력에 낸다. context는 AssetCommandContext*다. 경로 중 하나라도 패키지가
// 있으면 아무것도 쓰지 않고 DuplicatePath 줄과 1이다. --replace면 있는 원본을 거꾸로 휴지통으로
// 옮기고(같은 id라 참조가 이어진다) 다시 쓴 뒤 휴지통 파일을 지운다. 쓰다가 실패하면 쓴 것을 지우고
// 원본을 되살린다(옮길 때 지운 별칭은 되살리지 않는다). 사용법 위반은 2다. 오류: 빈 표·쓰기 함수
// 없음 InvalidArgument, 할당·출력 쓰기 실패.
ROCKS_UISAMPLECONTENT_API Result<int32> RunSampleContentCommand(const SampleContentCommand& command,
                                                                void* context,
                                                                Span<const StringView> args,
                                                                CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
