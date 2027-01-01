#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorFont/FontBakeSettings.h>
#include <FontTools/PrebakedFontOptionIssue.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <ReflectionText/TextAssignments.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

// 임포트에 넘길 굽기 설정이다. items는 앞의 두 글을 가리킨다.
struct FontBakeAssignments {
    explicit FontBakeAssignments(Allocator& allocator) noexcept
        : lines(allocator), characters(allocator), items(allocator) {
    }

    String lines;
    String characters;
    Array<reflection_text::TextAssignment> items;
};

// Bake Settings 창의 설정 문서다(Docs/Design/Font 17.6절). 자기 Registry에 FontBakeSettings
// 하나를 두고 편집 명령을 준다. 속성 격자가 이 문서를 고친다. 글꼴의 문서와 따로라 창을 취소하면
// 아무것도 바뀌지 않는다.
//
// 사용 예:
//   FontBakeDocument settings(allocator);
//   if (auto started = settings.Start(types, record.options.View()); !started) { return started; }
//   details.document = &settings.Document();
//   details.commands = &settings.Commands();
//   details.object = settings.Settings();
//   ...
//   FontBakeAssignments chosen(allocator);
//   (void)settings.Write(chosen);            // AssetWindowImport::options로 넘긴다
//
// 수명: types는 이 문서보다 오래 산다. 격자를 놓은 뒤에 부순다. UI 스레드 전용이다.
class FontBakeDocument final {
public:
    explicit FontBakeDocument(Allocator& allocator) noexcept;
    ~FontBakeDocument() noexcept;

    FontBakeDocument(const FontBakeDocument&) = delete;
    FontBakeDocument& operator=(const FontBakeDocument&) = delete;

    // 문서를 만든다. 한 번만 부르고, 아래 함수는 성공한 뒤에 부른다. recorded는 임포트 기록의
    // 옵션(ImportRecord::options)이고 비면 기본값으로 시작한다. 읽을 수 없는 기록이면 Warning을
    // 남기고 기본값이다. 오류: 두 번 AlreadyExists, FontBakeSettings가 types에 없거나 문서를
    // 만들지 못한 오류.
    Result<void> Start(TypeRegistry& types, Span<const uint8> recorded) noexcept;

    EditDocument& Document() const noexcept;
    EditCommands& Commands() noexcept {
        return *commands_;
    }

    // FontBakeSettings의 handle이다.
    ObjectHandle Settings() const noexcept {
        return settings_.Handle();
    }

    // 지금 설정으로 구울 수 없는 까닭이다. 없으면 kind가 None이다. 오류: 객체 조회의 오류.
    Result<PrebakedFontOptionIssue> Check() const noexcept;

    // 설정 전체를 임포트 옵션으로 쓴다. 기본값도 적으므로 기록된 옵션을 모두 덮는다. 오류: 객체
    // 조회와 글로 바꾸기의 오류, 할당 실패.
    Result<void> Write(FontBakeAssignments& out) const noexcept;

private:
    class SettingsDocument;

    Result<void> Make(TypeRegistry& types, Span<const uint8> recorded) noexcept;
    Result<void> Load(Span<const uint8> recorded) noexcept;
    void Stop() noexcept;

    Allocator& allocator_;
    // 아래 차례로 만들고 거꾸로 부순다.
    UniquePtr<ObjectRegistry> objects_;
    RootRef<FontBakeSettings> settings_;
    UniquePtr<SettingsDocument> document_;
    UniquePtr<EditDocuments> documents_;
    UniquePtr<EditCommands> commands_;
};

} // namespace rocks::editor
