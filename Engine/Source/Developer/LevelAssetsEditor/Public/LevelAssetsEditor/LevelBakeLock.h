#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Platform/File.h>

namespace rocks {

// Level 하나를 굽는 동안 쥐는 잠금이다(Docs/Design/Ignis 14.16.4절). 조명 굽기와 HLOD 굽기는 둘 다
// Level 파일을 고치므로 같은 Level을 함께 굽지 않는다. 다른 프로세스뿐 아니라 같은 프로세스의 다른
// LevelBakeLock과도 배타다. 잠금 파일은 LevelBakeDirectory의 `bake.lock`이고 지우지 않는다.
//
// 사용 예:
//   LevelBakeLock lock;
//   auto held = lock.TryAcquire(intermediateDirectory, level);
//   if (!held) { return held.Error(); }
//   if (!held.Value()) { /* 다른 굽기가 이 Level을 쥐고 있다 */ }
//
// 수명: 소멸할 때 놓는다. 프로세스가 죽으면 운영체제가 놓는다. 스레드: 한 객체를 여러 스레드가
// 동시에 쓰지 않는다.
class ROCKS_LEVELASSETSEDITOR_API LevelBakeLock final {
public:
    LevelBakeLock() noexcept = default;
    LevelBakeLock(const LevelBakeLock&) = delete;
    LevelBakeLock& operator=(const LevelBakeLock&) = delete;

    // level을 기다리지 않고 잠근다. 폴더가 없으면 만든다. 다른 곳에서 쥐고 있으면 거짓이다.
    // 실패: 이 객체가 이미 쥐고 있거나 level이 null이면 InvalidArgument, OutOfMemory, 폴더나 잠금
    // 파일의 IO 오류.
    Result<bool> TryAcquire(StringView intermediateDirectory, AssetId level) noexcept;

    // 놓는다. 쥐고 있지 않으면 아무 일도 하지 않는다.
    void Release() noexcept;

    bool IsHeld() const noexcept {
        return file_.IsHeld();
    }

    // 쥔 Level이다. 쥐고 있지 않으면 null이다.
    AssetId Level() const noexcept {
        return level_;
    }

private:
    platform::FileLock file_;
    AssetId level_;
};

} // namespace rocks
