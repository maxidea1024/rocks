"""PackageLauncher를 임시 폴더에서 돌려 확인한다(Docs/Design/PackageLauncher.ko.md 5절).

    python -X utf8 check_launcher.py <PackageLauncher.exe>

자식은 .NET Framework의 csc로 만든 작은 콘솔 프로그램이다. 알림 상자는 띄우지 않는다(--launcher-quiet).
"""
import os, shutil, subprocess, sys, tempfile, time

CHILD = r'''
using System; using System.IO; using System.Text; using System.Threading;
static class Child {
    static int Main(string[] a) {
        var o = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)); o.NewLine = "\n"; o.AutoFlush = true;
        int code = 0;
        o.WriteLine("folder=" + Directory.GetCurrentDirectory());
        foreach (var s in a) {
            o.WriteLine("arg=" + s);
            if (s.StartsWith("--exit=")) code = unchecked((int)Convert.ToUInt32(s.Substring(7), 16));
            if (s.StartsWith("--sleep=")) Thread.Sleep(int.Parse(s.Substring(8)));
            if (s.StartsWith("--fill=")) { var line = new string('x', 1023); for (int i = 0; i < int.Parse(s.Substring(7)); ++i) o.WriteLine(line); }
        }
        Console.Error.WriteLine("error line"); o.WriteLine("last line");
        return code;
    }
}
'''
CSC = r'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe'
NO_WINDOW = 0x08000000
failures = []


def check(name, ok, detail=''):
    print(('ok    ' if ok else 'FAIL  ') + name + ('' if ok else '  ' + str(detail)[:400]))
    if not ok:
        failures.append(name)


class Package:
    """압축본 폴더 하나다."""

    def __init__(self, root, launch='bin/Child.exe\n', name='Demo', raw=None):
        self.root, self.name = root, name
        os.makedirs(os.path.join(root, 'bin'), exist_ok=True)
        if not os.path.exists(os.path.join(root, 'bin', 'Child.exe')):  # 도는 중이면 덮을 수 없다
            shutil.copy(child, os.path.join(root, 'bin', 'Child.exe'))
        self.exe = os.path.join(root, name + '.exe')
        shutil.copy(launcher, self.exe)
        if launch is not None or raw is not None:
            with open(self.path('.launch.txt'), 'wb') as f:
                f.write(raw if raw is not None else launch.encode('utf-8'))

    def path(self, suffix):
        return os.path.join(self.root, self.name + suffix)

    def start(self, *arguments):
        return subprocess.Popen([self.exe, '--launcher-quiet', *arguments], cwd=tempfile.gettempdir(), stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, creationflags=NO_WINDOW)

    def run(self, *arguments):
        p = self.start(*arguments)
        _, notice = p.communicate(timeout=60)
        return p.returncode & 0xFFFFFFFF, notice.decode('utf-8', 'replace').strip()

    def log(self, suffix='.log'):
        try:
            with open(self.path(suffix), encoding='utf-8') as f:
                return f.read().replace('\r', '')
        except FileNotFoundError:
            return None


def arguments_of(log):
    return [l[4:] for l in (log or '').split('\n') if l.startswith('arg=')]


def children():
    out = subprocess.run(['tasklist', '/fi', 'imagename eq Child.exe', '/fo', 'csv', '/nh'], capture_output=True, creationflags=NO_WINDOW).stdout
    return out.count(b'Child.exe')


def wait_for(condition, seconds=10):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if condition():
            return True
        time.sleep(0.05)
    return False


launcher = os.path.abspath(sys.argv[1])
work = tempfile.mkdtemp(prefix='launcher-check-')
source, child = os.path.join(work, 'Child.cs'), os.path.join(work, 'Child.exe')
with open(source, 'w', encoding='utf-8') as f:
    f.write(CHILD)
subprocess.run([CSC, '/nologo', '/out:' + child, source], check=True, creationflags=NO_WINDOW)
number = 0


def folder(name=None):
    global number
    number += 1
    return os.path.join(work, name or f'p{number}')


# 설정 파일
text = '\ufeff# comment\r\n\r\n  bin/Child.exe  \r\n--one\r\ntwo words\r\n--name=a "quoted" b\\\r\n# skipped\r\n한글\r\n'
p = Package(folder(), text)
code, notice = p.run('--passed', 'x y')
check('arguments pass through, passed ones come last, --launcher-quiet stays here',
      (code, notice, arguments_of(p.log())) == (0, '', ['--one', 'two words', '--name=a "quoted" b\\', '한글', '--passed', 'x y']), (code, notice, p.log()))
check('the game starts in the folder of the package', f'folder={p.root}\n'.lower() in (p.log() or '').lower(), p.log())
check('standard error goes to the same log', 'error line' in (p.log() or '') and 'last line' in p.log(), p.log())

for name, raw, expected in [
        ('no program', b'# nothing\n', 'names no program'), ('empty file', b'', 'names no program'),
        ('absolute path', b'C:\\Windows\\System32\\cmd.exe\n', 'inside this folder'), ('drive relative', b'C:cmd.exe\n', 'inside this folder'),
        ('rooted', b'\\bin\\Child.exe\n', 'inside this folder'), ('rooted slash', b'/bin/Child.exe\n', 'inside this folder'),
        ('share', b'\\\\server\\share\\a.exe\n', 'inside this folder'), ('parent', b'bin/../../a.exe\n', 'inside this folder'),
        ('parent backslash', b'..\\a.exe\n', 'inside this folder'), ('not UTF-8', b'bin/Child.exe\n\xff\xfe\n', 'not UTF-8'),
        ('NUL', b'bin/Child.exe\na\0b\n', 'not UTF-8'), ('65 lines', b'bin/Child.exe\n' + b'a\n' * 64, 'too many lines'),
        ('over 16 KB', b'bin/Child.exe\n' + b'a' * 16400, 'cannot be read'), ('missing program', b'bin/None.exe\n', 'Extract the whole zip')]:
    p = Package(folder(), raw=raw)
    code, notice = p.run()
    check('refused: ' + name, code == 1 and expected in notice and not arguments_of(p.log()), (code, notice, p.log()))

p = Package(folder(), raw=b'bin/Child.exe\n' + b'a\n' * 63)
check('64 lines are allowed', p.run()[0] == 0 and len(arguments_of(p.log())) == 63, p.log())
p = Package(folder(), raw=b'bin/..name/../x\n')
check('refused: parent in the middle', p.run()[0] == 1)
p = Package(folder(), launch=None)
code, notice = p.run()
check('refused: no launch file', code == 1 and 'Demo.launch.txt was not found' in notice, (code, notice))

# 종료 코드와 로그
p = Package(folder())
code, notice = p.run('--exit=C0000005')
check('exit code and notice of a crash', code == 0xC0000005 and '0xC0000005' in notice and 'Demo.log' in notice, (hex(code), notice))
code, notice = p.run('--exit=40010004')
check('no notice after a logoff', code == 0x40010004 and notice == '', (hex(code), notice))
check('the log before is kept', '--exit=C0000005' in (p.log('.previous.log') or '') and '--exit=40010004' in (p.log() or ''), (p.log(), p.log('.previous.log')))
code, _ = p.run('--fill=10240')
check('10 MB of output', code == 0 and os.path.getsize(p.path('.log')) > 10 << 20 and p.log().endswith('last line\n'), os.path.getsize(p.path('.log')))

with open(p.path('.log'), encoding='utf-8') as held:  # 지우기를 공유하지 않고 연다: 옮길 수 없다
    code, _ = p.run('--while-held')
check('a log held by another program is continued', code == 0 and p.log().startswith('folder=') and '--while-held' in p.log() and 'xxx' in p.log(), code)

p = Package(folder())
for suffix in ('.log', '.previous.log'):  # 로그를 옮길 수도 열 수도 없다
    os.mkdir(p.path(suffix))
code, notice = p.run('--exit=7')
check('the game runs without a log', code == 7 and 'could not be written' in notice, (code, notice))

# 경로
p = Package(folder('한글 폴더 (1)'))
check('a folder with Korean and spaces', p.run('가 나')[0] == 0 and arguments_of(p.log()) == ['가 나'], p.log())
long = folder()
deep = os.path.join(long, 'd' * (255 - len(long) - len('\\bin\\Child.exe') - 1 - 5))
p = Package(deep)
check(f'a path of {len(os.path.join(deep, "bin", "Child.exe"))} characters', p.run()[0] == 0, p.log())
deeper = '\\\\?\\' + os.path.join(long, 'e' * 120, 'e' * 120)
p = Package(deeper)
try:
    code, notice = p.run()
    check('a path that is too long is explained', code == 1 and 'too long' in notice, (code, notice))
except OSError as error:
    print('skip  Windows itself does not start a program at that path:', error)

# 두 번 실행, 끝내기
before = children()
p = Package(folder())
first = p.start('--sleep=6000')
check('the game is running', wait_for(lambda: '--sleep=6000' in (p.log() or '')), p.log())
code, notice = p.run('--second')
check('the second start leaves the game and its log alone', code == 0 and 'already' in notice and '--second' not in p.log() and p.log('.previous.log') is None, (code, notice, p.log()))
other = Package(p.root, name='Other')
check('another launcher of the folder is not blocked', other.run()[0] == 0 and 'last line' in (other.log() or ''))
first.kill()
first.communicate()
check('the game ends with its launcher', wait_for(lambda: children() == before), children())
check('it starts again after that', p.run('--again')[0] == 0 and '--again' in p.log(), p.log())

shutil.rmtree('\\\\?\\' + work, ignore_errors=True)
print(f'{len(failures)} failed' if failures else 'all passed')
sys.exit(1 if failures else 0)
