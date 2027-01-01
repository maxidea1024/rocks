using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace Rocks.Tooling.Common;

/// <summary>
/// 임시 파일을 최종 경로에 게시하는 파일 교체다(빌드 액션의 출력, <see cref="AtomicFile"/>의 보고 파일). 원본을 대상 경로로 옮기고 대상이 있으면 바꾼다. Windows에서는 POSIX 의미의 이름
/// 바꾸기(<c>SetFileInformationByHandle</c>, <c>FileRenameInfoEx</c>, <c>REPLACE_IF_EXISTS | POSIX_SEMANTICS</c>)로 바꿔, 다른 프로세스(백신·
/// 인덱서)가 대상을 삭제 공유(<c>FILE_SHARE_DELETE</c>)로 열고 있어도 성공한다 — <see cref="File.Move(string, string, bool)"/>는 그때 경로 없는
/// "Access to the path is denied"로 실패한다. 대기·재시도는 하지 않는다(다른 프로그램이 흔히 읽는 파일은 부르는 쪽이
/// <see cref="SharingRetry"/>로 감싼다). 그 이름 바꾸기를 지원하지 않는 파일 시스템이면 File.Move로 돌아간다.
/// 실패하면 원본·대상 경로를 담은 IOException이고 HResult는 원인의 것이다(Docs/Design/ClangVersionSupport.ko.md 개정 6 (자)).
/// </summary>
public static class FileReplace
{
    // FILE_RENAME_INFO_EX 플래그와 정보 클래스다(winbase.h).
    private const int FileRenameInfoEx = 22;

    private const uint ReplaceIfExists = 0x1;

    private const uint PosixSemantics = 0x2;

    private const uint DeleteAccess = 0x00010000;

    private const uint ShareAll = 0x7;

    private const uint OpenExisting = 3;

    // 이 이름 바꾸기를 지원하지 않는 파일 시스템·Windows가 내는 오류다(ERROR_INVALID_PARAMETER, ERROR_NOT_SUPPORTED, ERROR_INVALID_FUNCTION).
    private static readonly int[] UnsupportedErrors = [87, 50, 1];

    public static void Move(string source, string destination)
    {
        try
        {
            if (!OperatingSystem.IsWindows() || !TryPosixRename(source, destination))
            {
                File.Move(source, destination, true);
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            throw new IOException($"Cannot publish {source} -> {destination}: {error.Message}", error) { HResult = error.HResult };
        }
    }

    // 지원하지 않으면 거짓이고, 그 밖의 실패는 IOException이다.
    private static bool TryPosixRename(string source, string destination)
    {
        using SafeFileHandle handle = CreateFileW(WindowsPath.Extended(source), DeleteAccess, ShareAll, IntPtr.Zero, OpenExisting, 0, IntPtr.Zero);
        if (handle.IsInvalid)
        {
            throw Failure(Marshal.GetLastPInvokeError());
        }

        // FILE_RENAME_INFO: Flags(4) + 맞춤(4) + RootDirectory(포인터) + FileNameLength(4) + FileName(UTF-16, 끝 0 포함).
        byte[] name = Encoding.Unicode.GetBytes(WindowsPath.Extended(destination));
        int nameOffset = 8 + IntPtr.Size + 4;
        int size = nameOffset + name.Length + 2;
        IntPtr buffer = Marshal.AllocHGlobal(size);
        try
        {
            for (int index = 0; index < size; ++index)
            {
                Marshal.WriteByte(buffer, index, 0);
            }

            Marshal.WriteInt32(buffer, 0, unchecked((int)(ReplaceIfExists | PosixSemantics)));
            Marshal.WriteInt32(buffer, 8 + IntPtr.Size, name.Length);
            Marshal.Copy(name, 0, buffer + nameOffset, name.Length);
            if (SetFileInformationByHandle(handle, FileRenameInfoEx, buffer, size))
            {
                return true;
            }

            int error = Marshal.GetLastPInvokeError();
            return UnsupportedErrors.Contains(error) ? false : throw Failure(error);
        }
        finally
        {
            Marshal.FreeHGlobal(buffer);
        }
    }

    // Win32 오류를 HRESULT(HRESULT_FROM_WIN32)와 함께 담는다.
    private static IOException Failure(int error) => new(new Win32Exception(error).Message, unchecked((int)0x80070000) | error);

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr security, uint disposition, uint flags, IntPtr template);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetFileInformationByHandle(SafeFileHandle handle, int informationClass, IntPtr information, int size);
}
