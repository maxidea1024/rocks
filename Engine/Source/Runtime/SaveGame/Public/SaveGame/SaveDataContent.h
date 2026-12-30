#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <SaveGame/SaveData.h>
#include <SaveGame/SaveFile.h>

// SaveData 객체와 저장 내용 byte 사이의 변환이다(Docs/Design/SaveGame.ko.md 5절). 파일은 만지지
// 않는다. 게임은 보통 SaveGameSubsystem을 쓰고, 이 함수는 subsystem과 도구가 쓴다.
namespace rocks {

// 저장한 뒤 클래스가 바뀌어 그대로 되살리지 못한 값 하나다. 로드는 성공했고 그 필드는 기본값(또는
// 대체 값)이다.
struct SaveDataIssue {
    FieldDiagnosticKind kind = FieldDiagnosticKind::UnknownField;
    // 값이 있던 필드다. 지금 클래스에 없는 필드일 수 있다.
    Guid field{};
    // 뜻은 kind마다 다르다(FieldDiagnostic::value).
    int64 value = 0;
};

// 결과에 담는 문제의 최대 수다. 더 있으면 수만 센다.
inline constexpr usize MaxSaveDataIssues = 64;

struct SaveDataIssues {
    explicit SaveDataIssues(Allocator& allocator) noexcept : items(allocator) {
    }

    Array<SaveDataIssue> items;
    // items에 담지 못한 것까지 센 수다.
    uint32 total = 0;
};

// 읽은 객체를 만들 때의 조건이다.
struct SaveDataLoadOptions {
    // 저장된 클래스가 이 클래스이거나 파생이어야 한다. 비어 있으면 SaveData다.
    TypeId expectedType{};
    // 만든 객체의 Outer다. 비어 있으면 Outer가 없다.
    ObjectHandle outer{};
    // 필드를 모두 채운 뒤, OnLoaded 전에 부른다(값 보정). 실패하면 읽기도 그 오류로 실패한다.
    // null이면 부르지 않는다.
    Result<void> (*beforeLoaded)(void* context, ObjectHandle object) noexcept = nullptr;
    // OnLoaded가 돌아온 뒤에 부른다(변환이 끝까지 되었는지 확인). 실패하면 읽기도 그 오류로
    // 실패한다. null이면 부르지 않는다.
    Result<void> (*afterLoaded)(void* context, ObjectHandle object) noexcept = nullptr;
    // 두 함수에 넘기는 값이다. 읽기가 끝날 때까지 산다.
    void* hookContext = nullptr;
};

// data의 필드를 content에 담고 description의 종류, 클래스, 데이터 버전을 채운다(저장 시각은 바꾸지
// 않는다). content를 먼저 비우며 content의 할당자를 쓴다. data의 Outer와 이름은 담지 않는다.
//
// 스레드: registry의 소유 스레드에서 부른다. 돌아온 뒤에는 data를 고쳐도 content가 바뀌지 않는다.
//
// 오류: data가 SaveData가 아니면 TypeMismatch, 살아 있지 않으면 StaleHandle·Destroyed, 다른 객체를
// 가리키는 강한 참조가 있으면 InvalidArgument(필드 이름을 Error 로그에 남긴다), 내용이 상한을
// 넘으면 CapacityExceeded, 할당 실패. 실패하면 content는 비어 있다.
ROCKS_SAVEGAME_API Result<void> EncodeSaveData(ObjectRegistry& registry,
                                               const ObjectAccessContext& access, ObjectHandle data,
                                               Array<uint8>& content,
                                               SaveDescription& description) noexcept;

// content로 객체를 만들고 OnLoaded를 부른다. 바뀐 클래스의 처리(5절)는 issues에 담고 Warning 로그
// 한 줄로 남긴다. issues는 null이어도 된다.
//
// 스레드: registry의 소유 스레드에서 부른다.
//
// 오류: 내용의 종류가 객체가 아니거나 클래스가 expectedType과 맞지 않으면 TypeMismatch, 지금
// 게임에 필요한 것이 없으면(등록되지 않은 클래스, Map 키나 Set 원소가 가리키는 등록되지 않은
// 클래스, 마이그레이션 없이 올린 클래스·struct 버전) DependencyFailed와 Error 로그, 지금 클래스가
// 저장 때보다 옛 버전이면 Unsupported, 내용이 깨졌으면 CorruptData, 할당 실패. NotFound는 돌려주지
// 않는다("저장이 없음"과 섞이지 않는다). 실패하면 객체는 만들어지지 않는다.
//
// 사용 예:
//   Array<uint8> content(allocator);
//   auto read = store.Read(slot, content);
//   auto loaded = DecodeSaveData(registry, access, read.Value().header.description, content.View(),
//                                {}, allocator, nullptr);
//   if (loaded) { HeroSave& save = ...; }
ROCKS_SAVEGAME_API Result<RootRef<SaveData>>
DecodeSaveData(ObjectRegistry& registry, const ObjectAccessContext& access,
               const SaveDescription& description, Span<const uint8> content,
               const SaveDataLoadOptions& options, Allocator& allocator,
               SaveDataIssues* issues) noexcept;

} // namespace rocks
