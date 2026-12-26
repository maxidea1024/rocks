#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/TextPick.h>
#include <Platform/File.h>
#include <RasterCodec/RasterDecode.h>

namespace rocks::editor {

// 그림의 크기다(픽셀). 레이블이 더 크면 레이블과 둘레 여백이 들어갈 만큼 넓힌다.
inline constexpr uint32 TranslationScreenWidth = 640;
inline constexpr uint32 TranslationScreenHeight = 360;

// 고른 문구의 둘레를 잘라 레이블에 테두리를 그린다(Docs/Design/Localization 7.10절 "LZ18d 구현
// 규칙"). out은 RGBA8이다. 오류: 창 그림이 없거나 크기가 맞지 않음·레이블이 창 밖
// InvalidArgument, 할당 실패.
Result<void> MakeTranslationScreen(const TextPick& pick, raster::RasterImage& out) noexcept;

// 문구가 보이던 화면의 PNG 폴더다(Docs/Design/Localization 7.10절 "LZ18d 구현 규칙"). 키마다 그림
// 하나다. UI 스레드에서 쓰고, 읽고 쓰는 동안 막는다.
//
// 사용 예:
//   TranslationScreens screens(allocator, platform::PhysicalFileSystem());
//   (void)screens.SetRoot(projectDirectory);
//   raster::RasterImage image(allocator);
//   if (MakeTranslationScreen(pick, image)) { (void)screens.Save("Game.Open", image); }
//   auto found = screens.Load("Game.Open", image);   // 참이면 그림이 있다
class TranslationScreens final {
public:
    TranslationScreens(Allocator& allocator, platform::FileSystem& files) noexcept;

    TranslationScreens(const TranslationScreens&) = delete;
    TranslationScreens& operator=(const TranslationScreens&) = delete;

    // 그림을 둘 디렉터리를 정한다(그 아래 Saved/Localization/Screens). 오류: 할당 실패.
    Result<void> SetRoot(StringView root) noexcept;

    // key의 그림을 바꾼다(폴더가 없으면 만든다). 오류: EncodePng·WriteFileAtomically의 오류.
    Result<void> Save(StringView key, const raster::RasterImage& image) const noexcept;

    // key의 그림을 읽는다. 없으면 거짓이다. 오류: 파일 읽기, 깨진 PNG CorruptData, 너무 큰 그림
    // CapacityExceeded, RGBA8이 아님 Unsupported, 할당 실패. 실패하면 out의 내용은 정해지지 않는다.
    Result<bool> Load(StringView key, raster::RasterImage& out) const noexcept;

    // key의 그림 파일 경로다. 오류: 할당 실패.
    Result<void> PathOf(StringView key, String& out) const noexcept;

private:
    Allocator& allocator_;
    platform::FileSystem& files_;
    String directory_;
};

} // namespace rocks::editor
